"""Shared paths, tool discovery and bounded subprocess I/O for developer commands."""
from contextlib import AbstractContextManager
import os
from pathlib import Path
from queue import Empty, Queue
import shutil
import subprocess
import sys
from threading import Thread

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"


def run(command, *, cwd=ROOT, env=None, capture=False, timeout=None):
    return subprocess.run([str(arg) for arg in command], cwd=cwd, env=env,
                          check=True, capture_output=capture, text=capture,
                          encoding="utf-8" if capture else None,
                          errors="replace" if capture else None, timeout=timeout)


def executable(folder, name):
    path = Path(folder) / (name + ".exe" if WINDOWS else name)
    if not path.is_file():
        raise RuntimeError(f"Missing tool: {path}")
    return path


def java_home(value=None):
    value = value or os.environ.get("JAVA_HOME")
    if not value:
        java = shutil.which("java")
        if java:
            value = str(Path(java).resolve().parent.parent)
    if not value:
        raise RuntimeError("Pass --java-home <JDK root> or set JAVA_HOME.")
    home = Path(value).expanduser().resolve()
    if not (home / "bin").is_dir() and home.name == "bin":
        home = home.parent
    executable(home / "bin", "java")
    return home


def gradle(home, *arguments, env=None):
    # Invoke the wrapper JAR directly: no PowerShell, batch shell or shell quoting.
    return run([executable(home / "bin", "java"), "-classpath",
                ROOT / "gradle/wrapper/gradle-wrapper.jar",
                "org.gradle.wrapper.GradleWrapperMain", *arguments, "--console=plain"], env=env)


def cli(main):
    try:
        main()
    except (OSError, RuntimeError, TimeoutError, subprocess.SubprocessError) as error:
        print(f"Error: {error}", file=sys.stderr)
        raise SystemExit(1) from None


class Receiver(AbstractContextManager):
    """Drain stdout in a thread and stderr to disk so probes cannot fill a pipe."""
    def __init__(self, command, log):
        self.log_path = Path(log)
        self.log_path.parent.mkdir(parents=True, exist_ok=True)
        self.log = self.log_path.open("w", encoding="utf-8")
        try:
            self.process = subprocess.Popen([str(arg) for arg in command], cwd=ROOT,
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log,
                text=True, encoding="utf-8", errors="replace", bufsize=1,
                creationflags=subprocess.CREATE_NO_WINDOW if WINDOWS else 0)
        except BaseException:
            self.log.close()
            raise
        self.lines = Queue()
        self.reader = Thread(target=self._read, daemon=True)
        self.reader.start()

    def _read(self):
        try:
            for line in self.process.stdout:
                self.lines.put(line.rstrip("\r\n"))
        finally:
            self.lines.put(None)

    def line(self, timeout=5):
        try:
            line = self.lines.get(timeout=timeout)
        except Empty:
            raise TimeoutError(f"Receiver response timed out; see {self.log_path}") from None
        if line is None:
            raise RuntimeError(f"Receiver closed its output; see {self.log_path}")
        return line

    def send(self, command):
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()

    def port(self):
        line = self.line(10)
        if not line.startswith("PORT ") or not line[5:].isdigit():
            raise RuntimeError(f"Receiver did not publish a port; see {self.log_path}")
        port = int(line[5:])
        if not 1 <= port <= 65535:
            raise RuntimeError("Receiver published an invalid port")
        return port

    def __exit__(self, *args):
        try:
            if self.process.poll() is None:
                try:
                    self.send("stop")
                    self.process.wait(timeout=5)
                except (OSError, subprocess.TimeoutExpired):
                    self.process.kill()
                    self.process.wait(timeout=5)
        finally:
            self.reader.join(timeout=1)
            self.process.stdin.close()
            self.process.stdout.close()
            self.log.close()

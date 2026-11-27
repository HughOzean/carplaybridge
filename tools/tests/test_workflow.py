import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

from build import latest_directory, publish, optimize_resources, verify_bundle
from zipfile import ZipFile
from init_signing import initialize
from tools.workflow import Receiver, gradle


class SigningTests(unittest.TestCase):
    def test_existing_and_legacy_identities_are_never_replaced(self):
        for filename in ("playbridge-release.p12", "carplaywith-release.p12"):
            with self.subTest(filename=filename), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                (root / filename).write_bytes(b"existing identity")
                (root / "release.properties").write_text(f"storeFile={filename}\n", encoding="utf-8")
                before = {p.name: p.read_bytes() for p in root.iterdir()}
                with patch("init_signing.run") as command:
                    initialize(root, root / "unused JDK")
                command.assert_not_called()
                self.assertEqual(before, {p.name: p.read_bytes() for p in root.iterdir()})

    def test_partial_identity_fails_without_modifying_files(self):
        for filename, data in (("release.properties", b"storeFile=missing.p12\n"), ("playbridge-release.p12", b"identity")):
            with self.subTest(filename=filename), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                (root / filename).write_bytes(data)
                with patch("init_signing.run") as command, self.assertRaises(RuntimeError):
                    initialize(root, root / "unused JDK")
                command.assert_not_called()
                self.assertEqual([filename], [p.name for p in root.iterdir()])
                self.assertEqual(data, (root / filename).read_bytes())

    def test_new_identity_keeps_passwords_out_of_process_arguments(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            def keytool(command, **kwargs):
                secret = kwargs["env"]["PLAYBRIDGE_INIT_PASSWORD"]
                self.assertNotIn(secret, " ".join(map(str, command)))
                self.assertNotIn("PLAYBRIDGE_INIT_PASSWORD", os.environ)
                Path(command[command.index("-keystore") + 1]).write_bytes(b"test identity")
            with patch("init_signing.executable", return_value=root / "fake-keytool"), patch("init_signing.run", side_effect=keytool):
                initialize(root / "signing", root)
            self.assertTrue((root / "signing/release.properties").is_file())


class ProcessTests(unittest.TestCase):
    def test_receiver_drains_large_stderr_and_stops(self):
        script = "import sys\nsys.stderr.write('x'*200000);sys.stderr.flush()\nprint('PORT 12345',flush=True)\nfor s in sys.stdin:\n if s.strip()=='stop':break\n print('reply',flush=True)\n"
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "receiver.log"
            with Receiver([sys.executable, "-u", "-c", script], log) as receiver:
                self.assertEqual(12345, receiver.port())
                receiver.send("stats")
                self.assertEqual("reply", receiver.line())
            self.assertEqual(0, receiver.process.returncode)
            self.assertEqual(200000, log.stat().st_size)

    def test_receiver_output_timeout_is_bounded(self):
        script = "import sys\nfor s in sys.stdin:\n if s.strip()=='stop':break\n"
        with tempfile.TemporaryDirectory() as directory:
            with Receiver([sys.executable, "-u", "-c", script], Path(directory) / "log") as receiver:
                with self.assertRaises(TimeoutError):
                    receiver.line(timeout=0.05)
            self.assertEqual(0, receiver.process.returncode)

    def test_receiver_rejects_invalid_port(self):
        with tempfile.TemporaryDirectory() as directory:
            with Receiver([sys.executable, "-u", "-c", "print('PORT 99999')"], Path(directory) / "log") as receiver:
                with self.assertRaises(RuntimeError):
                    receiver.port()

    def test_gradle_wrapper_runs_without_a_shell(self):
        with patch("tools.workflow.executable", return_value=Path("JDK with spaces/bin/java.exe")), patch("tools.workflow.run") as command:
            gradle(Path("JDK with spaces"), "assembleRelease", "-Pplaybridge.signingProperties=private path/key.properties")
        argv = command.call_args.args[0]
        self.assertEqual("org.gradle.wrapper.GradleWrapperMain", argv[3])
        self.assertEqual("-Pplaybridge.signingProperties=private path/key.properties", argv[5])


class PackagingTests(unittest.TestCase):
    def test_unsigned_bundle_is_rejected_even_when_jarsigner_succeeds(self):
        with patch("build.executable"), patch("build.run") as command:
            command.return_value.stdout = "jar is unsigned."
            with self.assertRaisesRegex(RuntimeError, "signature verification failed"):
                verify_bundle(Path("unsigned.aab"), Path("jdk"))

    def test_bundle_without_native_library_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "release.aab"
            with ZipFile(source, "w") as bundle:
                for name in ("BundleConfig.pb", "base/manifest/AndroidManifest.xml", "base/dex/classes.dex"):
                    bundle.writestr(name, b"payload")
            with patch("build.executable"), patch("build.run") as command:
                command.return_value.stdout = "jar verified."
                with self.assertRaisesRegex(RuntimeError, "libplaybridge.so"):
                    verify_bundle(source, Path("jdk"))

    def test_resource_optimization_preserves_named_views_and_application_payloads(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, output = root / "source.apk", root / "output.apk"
            symbols = root / "R.txt"
            symbols.write_text("int id phone_name 0x7f010001\nint style AppTheme 0x7f020001\nint string title 0x7f030001\n")
            with ZipFile(source, "w") as archive:
                archive.writestr("resources.arsc", b"original resource names")
                archive.writestr("classes.dex", b"unchanged code")
            def optimizer(command):
                with ZipFile(output, "w") as archive:
                    archive.writestr("resources.arsc", b"compact")
                    archive.writestr("classes.dex", b"unchanged code")
            with patch("build.run", side_effect=optimizer):
                self.assertEqual(output, optimize_resources(source, output, root / "aapt2", symbols))
            self.assertEqual("id/phone_name#no_collapse\nstyle/AppTheme#no_collapse\n", output.with_suffix(".cfg").read_text())

    def test_resource_optimizer_cannot_silently_change_code(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, output = root / "source.apk", root / "output.apk"
            symbols = root / "R.txt"
            symbols.write_text("int id phone_name 0x7f010001\n")
            for path, code in ((source, b"original"), (output, b"modified")):
                with ZipFile(path, "w") as archive:
                    archive.writestr("resources.arsc", b"table")
                    archive.writestr("classes.dex", code)
            with patch("build.run"), self.assertRaisesRegex(RuntimeError, "classes.dex"):
                optimize_resources(source, output, root / "aapt2", symbols)

    def test_failed_publish_preserves_previous_artifact(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            target = root / "release.apk"
            target.write_bytes(b"previous verified artifact")
            with self.assertRaises(FileNotFoundError):
                publish(root / "missing.apk", target)
            self.assertEqual(b"previous verified artifact", target.read_bytes())
            self.assertEqual([target], list(root.iterdir()))

    def test_successful_publish_replaces_artifact(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "source.apk").write_bytes(b"verified artifact")
            publish(root / "source.apk", root / "out/release.apk")
            self.assertEqual(b"verified artifact", (root / "out/release.apk").read_bytes())

    def test_tool_versions_are_sorted_numerically(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ("9.0.0", "36.0.0", "36.0.0-preview"):
                (root / name).mkdir()
            self.assertEqual("36.0.0", latest_directory(root).name)


if __name__ == "__main__":
    unittest.main()

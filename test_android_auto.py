"""Test a Debug Android Auto bridge against a LAN CarPlay protocol receiver.

This command stops PlayBridge on the selected phone before and after the test.
"""
import argparse
import json
from pathlib import Path
import re
import tempfile
import time
from tools.workflow import ROOT, Receiver, cli, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device", required=True)
    parser.add_argument("--receiver-probe", type=Path, required=True)
    parser.add_argument("--receiver-address", required=True)
    parser.add_argument("--auth-directory", type=Path, required=True)
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--touch-x", type=int)
    parser.add_argument("--touch-y", type=int)
    parser.add_argument("--require-audio", action="store_true")
    parser.add_argument("--seconds", type=int, default=45)
    args = parser.parse_args()
    if not 10 <= args.seconds <= 110:
        parser.error("--seconds must be between 10 and 110")
    if (args.touch_x is None) != (args.touch_y is None):
        parser.error("supply both --touch-x and --touch-y")
    if args.touch_x is not None and not all(0 <= n <= 65535 for n in (args.touch_x, args.touch_y)):
        parser.error("touch coordinates must fit the receiver's 16-bit HID fields")
    receiver, auth = args.receiver_probe.resolve(), args.auth_directory.resolve()
    if not receiver.is_file() or not auth.is_dir():
        raise RuntimeError("Receiver executable and private test-auth directory must exist.")
    (ROOT / "build").mkdir(exist_ok=True)
    state = Path(tempfile.mkdtemp(prefix="aa-bridge-test-", dir=ROOT / "build"))
    adb = [args.adb, "-s", args.device]
    started = False
    try:
        with Receiver([receiver, "--serve", args.receiver_address, 0, auth, ROOT / "build/aa-bridge-receiver"],
                      state / "receiver.log") as process:
            port = process.port()
            # ADB reverse cannot carry the receiver's dynamic TCP ports and UDP audio.
            run([*adb, "shell", "am", "force-stop", "com.playbridge.app"], timeout=15)
            started = True
            run([*adb, "shell", "am", "start", "-W", "-n", "com.playbridge.app/com.playbridge.app.AndroidAutoBridgeProbeActivity",
                 "--es", "carplayHost", args.receiver_address, "--ei", "carplayPort", port,
                 "--ei", "durationMs", (args.seconds + 5) * 1000], timeout=20)
            pid = run([*adb, "shell", "pidof", "com.playbridge.app"], capture=True, timeout=10).stdout.strip()
            if not pid.isdigit():
                raise RuntimeError("Debug bridge did not start; check that a Debug APK is installed.")
            start = time.monotonic()
            touched = False
            while time.monotonic() - start < args.seconds:
                time.sleep(min(5, max(0, args.seconds - (time.monotonic() - start))))
                process.send("stats")
                stats = json.loads(process.line())
                print(json.dumps(stats))
                (state / "latest-stats.json").write_text(json.dumps(stats, indent=2), encoding="utf-8")
                phone_log = run([*adb, "logcat", "-d", f"--pid={pid}", "-s", "PlayBridge:I", "PlayBridgeTest:I", "AndroidRuntime:E"],
                                capture=True, timeout=15).stdout
                (state / "phone.log").write_text(phone_log, encoding="utf-8")
                if "AA_BRIDGE error " in phone_log:
                    raise RuntimeError(f"Bridge reported an error; see {state / 'phone.log'}")
                if time.monotonic() - start >= 15 and stats.get("begin", 0) == 0:
                    raise RuntimeError("CarPlay session did not start.")
                if time.monotonic() - start >= 15 and args.touch_x is not None and not touched:
                    for pressed in (1, 0):
                        report = [0, pressed, args.touch_x & 255, args.touch_x >> 8, args.touch_y & 255, args.touch_y >> 8]
                        process.send(json.dumps({"type": "hidSendReport", "params": {"report": report}}))
                        if process.line() != "sent":
                            raise RuntimeError("HID command was not sent.")
                        time.sleep(0.08)
                    touched = True
            if stats.get("video", 0) < 1 or stats.get("end", 0) != 0:
                raise RuntimeError("No decrypted video, or the bridge disconnected before the test ended.")
            if args.touch_x is not None and not re.search(r'"touches":\s*[1-9]', phone_log):
                raise RuntimeError("No touch input observed by the bridge.")
            if args.require_audio and (stats.get("audio", 0) < 1 or not re.search(r'"audioInputPackets":\s*[1-9]', phone_log)
                                       or not re.search(r'"audioSourceLevel":\s*[1-9]', phone_log)):
                raise RuntimeError("No non-silent source PCM observed; silence packets are insufficient.")
        print(f"PASS Android Auto to CarPlay encrypted video. Evidence: {state}")
    finally:
        if started:
            run([*adb, "shell", "am", "force-stop", "com.playbridge.app"], timeout=15)


if __name__ == "__main__":
    cli(main)

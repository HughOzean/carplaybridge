"""Verify first pairing and paired reconnect against a synthetic receiver."""
import argparse
from pathlib import Path
import tempfile
from tools.workflow import ROOT, Receiver, cli, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--receiver-probe", type=Path, required=True)
    parser.add_argument("--sender-probe", type=Path, default=ROOT / "native/build/tests/pairing_probe.exe")
    args = parser.parse_args()
    receiver, sender = args.receiver_probe.resolve(), args.sender_probe.resolve()
    if not receiver.is_file() or not sender.is_file():
        raise RuntimeError("Build the receiver and Windows pairing_probe executables first.")
    (ROOT / "build").mkdir(exist_ok=True)
    state = Path(tempfile.mkdtemp(prefix="pairing-test-", dir=ROOT / "build"))
    with Receiver([receiver, "--serve-synthetic-no-microphone", state / "receiver"], state / "receiver.log") as process:
        port = process.port()
        for _ in range(2):
            run([sender, "127.0.0.1", port, state / "sender"], timeout=60)
    print(f"PASS first pairing and paired reconnect. Evidence: {state}")


if __name__ == "__main__":
    cli(main)

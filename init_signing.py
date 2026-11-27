"""Create a persistent Release identity only when no signing files exist."""
import argparse
import os
from pathlib import Path
import re
import secrets
from tools.workflow import ROOT, cli, executable, java_home, run


def initialize(folder, home):
    folder = Path(folder)
    properties = folder / "release.properties"
    if properties.exists():
        match = re.search(r"^\s*storeFile\s*=\s*(.+?)\s*$", properties.read_text(encoding="utf-8-sig"), re.MULTILINE)
        if not match or not (folder / match[1].replace("\\\\", "\\").replace("\\:", ":")).is_file():
            raise RuntimeError("Incomplete signing directory. Restore the keystore from backup; no key was replaced.")
        print("Existing Release signing files retained.")
        return
    if folder.exists() and any(p.suffix.lower() in {".p12", ".jks", ".keystore"} for p in folder.iterdir()):
        raise RuntimeError("Keystore exists without release.properties. Restore the configuration; no key was replaced.")
    keytool = executable(home / "bin", "keytool")
    folder.mkdir(parents=True, exist_ok=True)
    keystore = folder / "playbridge-release.p12"
    password = secrets.token_hex(24)
    env = os.environ.copy()
    env["PLAYBRIDGE_INIT_PASSWORD"] = password
    run([keytool, "-genkeypair", "-keystore", keystore, "-storetype", "PKCS12", "-storepass:env", "PLAYBRIDGE_INIT_PASSWORD",
         "-keypass:env", "PLAYBRIDGE_INIT_PASSWORD", "-alias", "playbridge", "-keyalg", "RSA", "-keysize", "3072",
         "-validity", "10000", "-dname", "CN=PlayBridge"], env=env)
    with properties.open("x", encoding="utf-8", newline="\n") as output:
        output.write(f"storeFile=playbridge-release.p12\nstoreType=PKCS12\nstorePassword={password}\nkeyAlias=playbridge\nkeyPassword={password}\n")
    print(f"Release key created in {folder}. Back up both files together; do not commit them.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--java-home")
    args = parser.parse_args()
    initialize(ROOT / ".signing", java_home(args.java_home))


if __name__ == "__main__":
    cli(main)

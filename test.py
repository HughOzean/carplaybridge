"""Run Java unit tests and Python developer-tool tests without a phone."""
import argparse
import os
import sys
from tools.workflow import ROOT, cli, gradle, java_home, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--java-home")
    parser.add_argument("--sdk", help="Android SDK path, or set ANDROID_HOME")
    args = parser.parse_args()
    env = os.environ.copy()
    home = java_home(args.java_home)
    env["JAVA_HOME"] = str(home)
    if args.sdk:
        env["ANDROID_HOME"] = args.sdk
        env["ANDROID_SDK_ROOT"] = args.sdk
    run([sys.executable, "-m", "unittest", "discover", "-s", "tools/tests", "-v"])
    gradle(home, "testDebugUnitTest", env=env)


if __name__ == "__main__":
    cli(main)

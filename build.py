"""Build PlayBridge and publish verified APKs and AABs using Python 3.10+."""
import argparse
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile
from tools.workflow import ROOT, cli, executable, gradle, java_home, run


def version(path):
    match = re.search(r'versionName\s*=\s*"([^\"]+)"', path.read_text(encoding="utf-8"))
    if not match:
        raise RuntimeError(f"Missing versionName in {path}")
    return match[1]


def latest_directory(folder):
    versions = [(tuple(map(int, p.name.split("."))), p) for p in folder.iterdir()
                if p.is_dir() and re.fullmatch(r"\d+(?:\.\d+)+", p.name)]
    if not versions:
        raise RuntimeError(f"No installed versions in {folder}")
    return max(versions)[1]


def publish(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False, suffix=".tmp") as file:
        temporary = Path(file.name)
    try:
        shutil.copyfile(source, temporary)
        temporary.replace(target)
    finally:
        temporary.unlink(missing_ok=True)


def optimize_resources(source, output, aapt2, symbols):
    # Keep view IDs for UI automation and styles/attributes for diagnostics.
    # Other resource names are not looked up dynamically by the application.
    keep = []
    for line in symbols.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[0] == "int" and parts[1] in {"id", "style", "attr"}:
            keep.append(f"{parts[1]}/{parts[2]}#no_collapse")
    if not keep:
        raise RuntimeError("No named view resources found in the Release symbol list.")
    config = output.with_suffix(".cfg")
    config.write_text("\n".join(keep) + "\n", encoding="utf-8")
    run([aapt2, "optimize", "--collapse-resource-names", "--resources-config-path", config, "-o", output, source])
    with ZipFile(source) as original, ZipFile(output) as optimized:
        if set(original.namelist()) != set(optimized.namelist()):
            raise RuntimeError("Resource optimization changed the APK file set.")
        for name in original.namelist():
            if name != "resources.arsc" and original.read(name) != optimized.read(name):
                raise RuntimeError(f"Resource optimization changed application payload: {name}")
        before = len(original.read("resources.arsc"))
        after = len(optimized.read("resources.arsc"))
    print(f"Resource table: {before:,} -> {after:,} bytes; code and assets unchanged")
    return output if after < before else source


def verify_bundle(source, home):
    result = run([executable(home / "bin", "jarsigner"), "-J-Duser.language=en",
                  "-J-Duser.country=US", "-verify", source], capture=True)
    # jarsigner also exits successfully for unsigned archives.
    if "jar verified." not in result.stdout:
        raise RuntimeError(f"AAB signature verification failed: {source}")
    with ZipFile(source) as bundle:
        for name in ("BundleConfig.pb", "base/manifest/AndroidManifest.xml",
                     "base/dex/classes.dex", "base/lib/arm64-v8a/libplaybridge.so"):
            if name not in bundle.namelist():
                raise RuntimeError(f"AAB is missing {name}")
        if bundle.testzip() is not None:
            raise RuntimeError(f"AAB contains a corrupt entry: {source}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, default=os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT"))
    parser.add_argument("--ndk", type=Path, default=os.environ.get("ANDROID_NDK_HOME"))
    parser.add_argument("--java-home")
    parser.add_argument("--configuration", choices=("release", "debug", "all"), default="release")
    parser.add_argument("--crypto-backend", choices=("boringssl", "openssl"), default="boringssl")
    parser.add_argument("--signing-properties", type=Path, default=os.environ.get("PLAYBRIDGE_SIGNING_PROPERTIES")
                        or os.environ.get("CARPLAYWITH_SIGNING_PROPERTIES") or ROOT / ".signing/release.properties")
    parser.add_argument("--fast-package", action="store_true", help="skip maximum APK recompression")
    parser.add_argument("--xmake", default=shutil.which("xmake"))
    args = parser.parse_args()
    home = java_home(args.java_home)
    sdk = (args.sdk or Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "Android/Sdk").expanduser().resolve()
    if not (sdk / "platforms/android-35/android.jar").is_file():
        raise RuntimeError("Android SDK platform 35 is required; pass --sdk <path>.")
    ndk = (args.ndk or latest_directory(sdk / "ndk")).expanduser().resolve()
    if not (ndk / "source.properties").is_file():
        raise RuntimeError("Android NDK is required; pass --ndk <path>.")
    xmake = args.xmake or str(Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "xmake/xmake.exe")
    signing = args.signing_properties.expanduser().resolve()
    if args.configuration != "debug" and not signing.is_file():
        raise RuntimeError("Release key missing. Restore .signing, or run init_signing.py for a new project.")
    env = os.environ.copy()
    env.update(JAVA_HOME=str(home), ANDROID_HOME=str(sdk), ANDROID_SDK_ROOT=str(sdk), ANDROID_NDK_HOME=str(ndk))
    run([xmake, "f", "-y", "-p", "android", "-a", "arm64-v8a", "-m", "release", f"--ndk={ndk}",
         "--ndk_sdkver=31", "--ndk_stdcxx=c++_static", f"--crypto_backend={args.crypto_backend}"], cwd=ROOT / "native", env=env)
    run([xmake, "build", "-y", "playbridge"], cwd=ROOT / "native", env=env)
    for name in ("libcarwith_core.so", "libplaybridge_core.so"):
        (ROOT / "app/src/main/jniLibs/arm64-v8a" / name).unlink(missing_ok=True)
    for name in ("LICENSE", "OPENSSL_LICENSE.txt", "BORINGSSL_LICENSE.txt", "JSON_LICENSE.txt", "THIRD_PARTY_NOTICES.md"):
        (ROOT / "app/src/main/assets" / name).unlink(missing_ok=True)
    types = ("Debug", "Release") if args.configuration == "all" else (args.configuration.title(),)
    tasks = ["assemble" + kind for kind in types]
    if "Release" in types:
        tasks.append("bundleRelease")
    gradle(home, "clean", *tasks, f"-Pplaybridge.signingProperties={signing}", env=env)
    release_version = version(ROOT / "app/build.gradle.kts")
    pack = ROOT / "build/optimized-apk"
    pack.mkdir(parents=True, exist_ok=True)
    build_tools = latest_directory(sdk / "build-tools")
    zipalign = executable(build_tools, "zipalign")
    java = executable(home / "bin", "java")
    signer = build_tools / "lib/apksigner.jar"
    outputs = []
    for kind in types:
        source = ROOT / f"app/build/outputs/apk/{kind.lower()}/app-{kind.lower()}.apk"
        if kind == "Release":
            source = optimize_resources(source, pack / "resources.apk", executable(build_tools, "aapt2"),
                ROOT / "app/build/intermediates/runtime_symbol_list/release/processReleaseResources/R.txt")
            unsigned, aligned, signed = (pack / name for name in ("unsigned.apk", "aligned.apk", "signed.apk"))
            if not args.fast_package:
                tools = ROOT / "build/apk-tools/zopfli-0.4.1"
                if not (tools / "zopfli/__init__.py").is_file():
                    run([sys.executable, "-m", "pip", "install", "--target", tools, "--index-url", "https://pypi.org/simple",
                         "--disable-pip-version-check", "--no-compile", "--no-deps", "zopfli==0.4.1"])
                run([sys.executable, ROOT / "tools/repack_apk.py", source, unsigned, "--tools", tools])
                source = unsigned
            run([zipalign, "-f", "4", source, aligned])
            run([java, ROOT / "tools/SignApk.java", signing, signer, aligned, signed])
            source = signed
        run([java, "-jar", signer, "verify", source])
        run([zipalign, "-c", "4", source])
        outputs.append((source, ROOT / f"artifacts/PlayBridge-{release_version}-arm64-{kind.lower()}.apk"))
    if "Release" in types:
        bundle = ROOT / "app/build/outputs/bundle/release/app-release.aab"
        verify_bundle(bundle, home)
        outputs.append((bundle, ROOT / f"artifacts/PlayBridge-{release_version}-arm64-release.aab"))
    license_dir = ROOT / "licenses"
    crypto_license = "BORINGSSL_LICENSE.txt" if args.crypto_backend == "boringssl" else "OPENSSL_LICENSE.txt"
    licenses = [ROOT / "LICENSE", license_dir / crypto_license]
    licenses.extend(license_dir / name for name in (
        "THIRD_PARTY_NOTICES.md", "ANDROID_AUTO_LICENSE.txt", "ANDROID_AUTO_COPYRIGHT.txt",
        "CARBRIDGE_LICENSE.txt", "CARPTOCARL_LICENSE.txt",
    ))
    licenses.append(ROOT / "native/third_party/pdjson/UNLICENSE")
    archive = pack / "licenses.zip"
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as output:
        for path in licenses:
            output.write(path, "PDJSON_LICENSE.txt" if path.name == "UNLICENSE" else path.name)
    publish(archive, ROOT / f"artifacts/PlayBridge-{release_version}-licenses.zip")
    for source, target in outputs:
        publish(source, target)
        print(f"{target}: {target.stat().st_size:,} bytes")


if __name__ == "__main__":
    cli(main)

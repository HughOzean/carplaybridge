# Development

Run the commands below from the repository root. Install Python 3.10+, JDK 17+,
xmake 3.1+, Android SDK platform 35, Android SDK Build Tools and NDK r27.
The first build downloads Gradle and the native dependencies. BoringSSL is the
default backend, pinned to tag `0.20251124.0`. To use OpenSSL 3.5.4, add
`--crypto-backend openssl`.

## Build

```text
python build.py --configuration debug --sdk <SDK> --ndk <NDK-r27> --java-home <JDK>
adb install -r artifacts/PlayBridge-0.3.0-arm64-debug.apk
```

Debug uses the local Android debug signing key. The version and output filenames
come from `app/build.gradle.kts`. Debug produces an APK and a companion license
archive in `artifacts/`. Release also produces a signed AAB. Rerun `build.py` after changing
C++; invoking Gradle directly packages the last built native library.

## Release signing

For a new signing identity, run `python init_signing.py --java-home <JDK>`.
For updates to a previously published build, use its existing signing identity.
The default signing config is `.signing/release.properties`. You can also
provide `--signing-properties <file>` or set `PLAYBRIDGE_SIGNING_PROPERTIES`.
The keystore path in the properties file is relative to that file. Keep both
files together in a private backup.

```text
python build.py --configuration release --sdk <SDK> --ndk <NDK-r27> --java-home <JDK>
```

Release APK compression uses a pinned Zopfli package installed under the ignored
`build/` directory. Pass `--fast-package` to skip that step and its pip
dependency. Release APK resource optimization and recompression do not apply
to the AAB.

## Checks without a phone

```text
python test.py --sdk <SDK> --java-home <JDK>
```

This runs the Python tooling tests and Android Java unit tests. To run the basic
protocol tests on Windows, configure the separate native host build.

```text
cd native
xmake f -y -p windows -a x64 -m release --crypto_backend=boringssl
xmake build -y protocol_tests pairing_probe
build/tests/protocol_tests.exe tests/fixtures/audio-setup-uint64.bplist
cd ..
```

If you have a compatible independent synthetic receiver, run
`python test_pairing.py --receiver-probe <receiver.exe>`. The
[Android Auto guide](ANDROID_AUTO.md) covers the end-to-end Android Auto probe.

For an emulator UI preview on Windows, run
`gradlew.bat assembleDebug -Pplaybridge.uiPreview=true` and install
`app/build/outputs/apk/debug/app-debug.apk`. The preview uses package
`com.playbridge.app.preview` and runs without native media. Its debug probes
exercise lifecycle and UI state.

```text
adb shell am start -n com.playbridge.app.preview/com.playbridge.app.LifecycleProbeActivity
adb shell am start -n com.playbridge.app.preview/com.playbridge.app.UiRenderProbeActivity
adb logcat -d -s PlayBridgeTest:I AndroidRuntime:E
```

Report emulator, synthetic receiver, phone and physical head-unit results
separately. Include the phone model, OS, source, receiver and observed behavior.

## Pairing and background operation

Allow nearby-device, Bluetooth, Wi-Fi and notification permissions as prompted.
Android 12 may also require location permission for Wi-Fi setup. Accept Android’s
Bluetooth pairing and Wi-Fi connection dialogs, then use the receiver's Enter
CarPlay control if it requires one.

An active connection runs in a foreground service. Xiaomi or HyperOS may still
stop it in the background. In the app’s system battery settings, select
**No restrictions** if required. When MIUI blocks the CarWith activity,
enable background pop-up windows for the app. App behavior varies by phone
and OS version.

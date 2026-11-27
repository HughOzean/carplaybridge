# Android bridge for wireless CarPlay

[简体中文](README.zh-CN.md)

An experimental Android app that forwards a phone’s in-car interface, audio and
touch input through a compatible wireless CarPlay receiver. Requires Android 12
or later on an arm64 phone. The current build is labeled PlayBridge and uses
the package ID `com.playbridge.app`.

The interface is available in English and Simplified Chinese and follows the
system language by default. On Android 13 or later, you can change the app
language independently in Android Settings.

The app selects the first usable source in this order.

1. [Android Auto](docs/ANDROID_AUTO.md), with the head unit server enabled
2. Compatible Xiaomi CarWith
3. [OPPO Car+](docs/CARPLUS.md)
4. [Supported local CarLife implementations](docs/LOCAL_CARLIFE.md)

Android Auto video, music and touch were verified on a Pixel 6a with a Windows
receiver. OPPO Car+ and local CarLife have protocol test coverage. Compatibility
with OEM phones and physical car head units remains to be verified.

## Build and test

Install Python 3.10+, JDK 17+, xmake 3.1+, Android SDK platform 35 and NDK r27.
Run these commands from the repository root.

```text
python build.py --configuration debug --sdk <SDK> --ndk <NDK-r27> --java-home <JDK>
python test.py --sdk <SDK> --java-home <JDK>
```

The Debug APK is written to `artifacts/`. See the
[developer guide](docs/DEVELOPMENT.md) for setup, release signing and tests, and
the [distribution guide](docs/DISTRIBUTION.md) for publishing binaries.

## Source layout

| Path | Contents |
| --- | --- |
| `app/` | Android activity, foreground service, discovery, JNI bridge and Java tests |
| `native/` | C++20 protocol, crypto, networking, media and native tests |
| `tools/` | Python build helpers and APK packaging tools |
| `docs/` | Build, setup, and distribution guides |
| `licenses/` | Third-party licenses and attribution |

## License

The Android project uses [GPLv3](LICENSE). The Android Auto implementation
includes an upstream public test fixture under AGPL-3.0-or-later. The GPLv3
terms continue to apply to the GPL-covered parts, and AGPLv3 section 13 applies
to the combination. See the [third-party notices](licenses/THIRD_PARTY_NOTICES.md).

CarPlay and Android Auto are trademarks of their respective owners. This is
independent software. Set up and test while parked.

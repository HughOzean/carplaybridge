# Source and dependencies

The PlayBridge code is GPLv3. See the root [LICENSE](../LICENSE).

The Android Auto implementation includes the public AAP test certificate and
key from Open Headunit in
[`native/include/android_auto_test_identity.h`](../native/include/android_auto_test_identity.h).
The debug probe and Java tests also carry copies of that protocol fixture. The
upstream fixture is available under AGPL-3.0-or-later. See the
[license](ANDROID_AUTO_LICENSE.txt) and [copyright notice](ANDROID_AUTO_COPYRIGHT.txt).
The APK contains the native fixture. For the combined work, GPLv3 continues
to apply to the GPL-covered parts, and AGPLv3 section 13 applies to the
combination as provided by GPLv3 section 13. Include the licenses, notices and
complete corresponding source when distributing binaries.

Android Auto wire framing, service field numbers, media flow control and touch
encoding were researched using Open Headunit revision
`ae74788d8312dd7a735775ddc21370f1741a7af1`:
https://github.com/andreknieriem/open-headunit
Original Headunit copyright 2011–2015 Michael A. Reid; Open Headunit contributors
retain their respective copyrights. Our AAP client is a new C++ implementation;
no upstream Kotlin, Java, generated protobuf code or native binaries are bundled.

Protocol sequencing and CarWith/H.264 behavior were adapted from the local
`fw867/hypercar` reference (upstream revision f2de7e9 and locally verified fixes).
The implementation here is C++ and Java; upstream Rust code and native binaries
are not included. Reference: https://github.com/fw867/hypercar (GPL-3.0).

The iAP2 framing and link helpers in `native/include/iap2_link.h` and
`native/src/iap2_link.cpp` contain adapted GPLv3 code and retain that license.
[DiPlay](https://github.com/shihabal3amri/DiPlay) is a public iAP2 implementation
referenced during development.
No leaked AccessorySDK source or accessory
authentication identity is included in this project.

`native/third_party/pdjson/`: Public Domain JSON Parser for C, pinned at
`57eb2c440bed243665e35caf418100de0a2c1b3d`, Unlicense/public-domain dedication.
The upstream C source and header are unmodified. The complete dedication and
fallback license are in `native/third_party/pdjson/UNLICENSE`, distributed as
`PDJSON_LICENSE.txt` in the companion license archive. https://github.com/skeeto/pdjson
Upstream is archived and points to libpdjson5; this build uses the pinned JSON-only
parser. PlayBridge's value container and compact writer are original project code.
The former nlohmann JSON dependency is no longer included.

BoringSSL tag `0.20251124.0` (xmake version `2025.11.24`): default static crypto
backend, built by xmake. The upstream license includes its OpenSSL/SSLeay heritage
and additional third-party notices; see `BORINGSSL_LICENSE.txt` in full.
https://github.com/google/boringssl/tree/0.20251124.0

OpenSSL 3.5.4: optional fallback backend, Apache License 2.0, statically linked by xmake.
https://github.com/openssl/openssl/tree/openssl-3.5.4
See `OPENSSL_LICENSE.txt` for the complete license. Each APK distribution includes a companion license archive
for its selected crypto backend. Both backends use the same protocol code.

Gradle wrapper: Gradle project, Apache License 2.0. Android Gradle Plugin and
Android SDK/NDK tools are build dependencies and are not bundled in the APK.

OPPO Car+ wire profile: independently implemented with reference to carbridge,
commit `4cd2e1cde3cca3ca8cf349a43498d134be4cc6ff`, Copyright (c) 2026 carbridge contributors,
MIT. See `CARBRIDGE_LICENSE.txt`. https://github.com/jiuzihe36/carbridge

Local CarLife 3.0 profile: independently implemented with reference to CarPToCarL,
commit `1f676fa09c695078e9b07bc5fe643867365b56d5`, Copyright (c) 2026 lizhihua,
MIT. See `CARPTOCARL_LICENSE.txt`. https://github.com/jjuugk/CarPToCarL

# Android Auto → CarPlay

Android Auto is a supported source. One **PlayBridge** application
(`com.playbridge.app`) selects usable Android Auto first, then compatible CarWith, OPPO Car+ or known local CarLife components.
If no usable source is available, it asks the user to install or enable Android Auto.

## Build and run

```text
python build.py --configuration debug --sdk <SDK> --ndk <NDK-r27> --java-home <JDK>
adb install -r artifacts/PlayBridge-0.3.0-arm64-debug.apk
```

Requires Android 12+, arm64 and an enabled Android Auto installation. Enable
Android Auto developer settings and choose **Start head unit server** in its
overflow menu. Then launch PlayBridge and pair with a wireless CarPlay
receiver normally. The source connects exclusively to `127.0.0.1:5277`; it does
not start Android Auto's private wireless activities. After a failed handshake,
stop/start the head unit server if it leaves a stale connection.

## Implemented path

`Android Auto server → TCP/AAP → TLS 1.2 → bounded per-channel reassembly → H.264/PCM
→ existing CarPlay encryption and packetization`. DATA messages return one media
ACK after complete assembly; codec configuration returns none. H.264 SPS/PPS are
cached across separate messages. Offer one 1280×720, 30 fps H.264 profile, 48 kHz
stereo media PCM and 16 kHz mono speech/system PCM. No decoding/re-encoding or
local AudioTrack/audio-focus request is involved.

CarPlay single-finger HID maps to the announced 1280×720 touchscreen. The source
worker serializes TLS and input writes; pending moves coalesce in a bounded
queue. A focus notification requests stream recovery when CarPlay asks for an IDR.
There is no dedicated guaranteed AAP keyframe-request API in this implementation.

The profile announces motorcycle vehicle type and omits a headunit microphone,
following Open Headunit's phone-microphone fallback. It is a
compatibility profile, not vehicle-type detection. Car microphone uplink, calls,
multi-touch, legacy AA startup and external-phone USB/wireless input are absent.
Speech and system sounds currently share the existing prompt queue; overlapping
prompts are serialized. Only the display night-mode sensor is announced, fixed
to daytime in this implementation. No driving/GPS/vehicle telemetry is fabricated.

## Verification

```text
cd native
xmake build -y android_auto_tests
adb push build/tests/android_auto_tests /data/local/tmp/cpw_android_auto_tests
adb shell chmod 700 /data/local/tmp/cpw_android_auto_tests
adb shell /data/local/tmp/cpw_android_auto_tests
```

With the connection service stopped, this debug-only activity measures the source
without requiring CarPlay:

```text
adb shell am start -n com.playbridge.app/com.playbridge.app.AndroidAutoProbeActivity --ei durationMs 30000
adb logcat -d -s PlayBridge:I PlayBridgeTest:I AndroidRuntime:E
```

For a full LAN test with the independent Windows CarPlay protocol receiver:

```text
python test_android_auto.py --device <adb-serial> --receiver-probe <receiver.exe> --receiver-address <PC-LAN-IP> --auth-directory <private-test-auth-directory> --seconds 90 --require-audio
```

Start head unit server and complete Android Auto's first-connection prompt on the
phone. Use `--touch-x <x> --touch-y <y>` only after inspecting the UI; coordinates are
in the receiver's display space. The script stops PlayBridge before and after the test. It sends one DOWN/UP pair after 15
seconds, records filtered phone logs and decrypted receiver counters under
ignored `build/aa-bridge-test-*/`, and fails on premature disconnect. The debug
bridge also records at most 8 MiB of source H.264 in its private
`cache/aa-bridge.h264`. Regular app sessions do not record video.

### Results on 2026-11-05

Pixel 6a, Android Auto 17.9.664054, native arm64 BoringSSL build:

- Existing protocol/crypto/iAP2 tests and new AAP framing/input tests pass on phone.
- TLS 1.2, service discovery, media setup, ACKs and periodic pings work against
  the actual Android Auto head unit server. Complete first-time setup on the phone;
  receiving its welcome screen alone does not establish dashboard readiness.
- A 90-second LAN bridge run stayed connected, with 1,736 source PCM packets and
  12,557 decrypted CarPlay audio packets. Another 110-second run completed first
  setup and delivered the dashboard without disconnecting.
- The captured H.264 decodes at 1280×720. A CarPlay HID DOWN/UP on the music play
  button changes the projected UI to playing and produces non-silent media PCM.
- Google Maps on this phone reports missing location permission; a navigation
  route and speech/system PCM have not been verified. The protocol receiver
  counts decrypted media; audible playback through a physical car is unverified.

Physical CarPlay Bluetooth/Wi-Fi, screen-off/OEM behavior, navigation audio,
longer playback and recovery after abrupt network loss still need validation.

Record actual video, media/speech/system PCM, touch, pause, reconnect and
screen-off results separately. Successful compilation or synthetic tests do not
establish physical receiver compatibility or audible music/navigation.

## Reference and attribution

Protocol reference: [Open Headunit](https://github.com/andreknieriem/open-headunit/tree/ae74788d8312dd7a735775ddc21370f1741a7af1),
especially `aap/protocol/*.proto`, `AapMessageFraming`, `AapSslContext`,
`AudioMediaPayload`, `ServiceDiscoveryResponse` and `SelfLauncherV17_4`.
Only its public protocol test identity is bundled; retain the AGPL license and
copyright files in [licenses](../licenses/THIRD_PARTY_NOTICES.md). Never replace this with a private
production identity or commit APK signing keys.

## Platform TLS and APK size (0.2.2)

AAP TLS 1.2 now uses Android's public `SSLEngine`/JSSE provider, injected through
an `AapTls` boundary into the native protocol worker. The APK no longer includes
a static TLS implementation. Native BoringSSL crypto remains for CarPlay and
CarWith; no private Android `libssl.so` or `libcrypto.so` is loaded.

The existing public AAP test identity is unchanged. Its private projection trust
context is restricted to the existing loopback transport and does not change
system HTTPS trust. TLS state, buffers and certificate selection are per session.
The native worker owns sequencing; touch writes still enter its bounded queue.

Validation: 18 Java tests include mutual TLS 1.2 with client identity, handshake
fragmentation, bidirectional data, coalesced records, malformed input and session
isolation. The Android emulator's system provider also completed an in-memory
handshake and a 16,000-byte PCM roundtrip. Native tests cover the AAP/platform-TLS
boundary and the existing OPPO profile.

On 2026-11-05, Pixel 6a with AA 17.9.664054 and the Windows receiver completed the
new Release APK's projection: 1280x720 H.264, non-silent media PCM and five touch
events were recorded. Receiver video decode errors and dropped frames were zero
at the observation point. This establishes the tested combination, not every OEM
TLS provider, navigation prompt or factory-car configuration.

# OPPO Car+ → CarPlay

The Car+ source is implemented and covered by native protocol tests. No OPPO,
OnePlus or realme phone has been available for end-to-end verification yet.
Pixel testing exercises Android Auto and protocol fixtures; it does not establish
Car+ device compatibility.

## Selection and setup

One PlayBridge application chooses enabled Android Auto first, then compatible
Xiaomi CarWith, then OPPO Car+. Car+ detection requires an enabled `com.oplus.ocar`
and a usable exported CarLife entry activity, including any required permission.
There is no manufacturer-name gate. Other brands using these same components
remain candidates until tested, not confirmed compatible devices.

Complete Car+ login and first-time setup on the phone. Open PlayBridge, allow
Bluetooth and background operation, and select the phone on the CarPlay receiver.
Android Auto remains preferred when both sources are installed.

## Data path

Car+ launches through `CarlifeActivity` or `CarlifeAccessoryFoundActivity`.
The native source uses six loopback CarLife channels: command, video, media,
navigation speech, VR and touch. It tries the wireless port group starting at
7240 and the local/USB group starting at 7200, without opening a second client
on an established channel.

The profile uses CarLife 4.0, plaintext feature negotiation, VIDEO and CMD
heartbeats, H.264 passthrough and 16-bit PCM. Media and navigation speech keep
their declared rates and channel counts before entering the existing mixer.
Navigation speech is forwarded rather than drained and discarded. Unsupported
PCM formats fail explicitly. VR is drained; microphone/call uplink is absent.

The receiver supplies the initial canvas. The encoder's response determines
actual source dimensions and touch scaling. A live dimension change releases
an active finger before changing coordinates. First relayed video marks the
source connected; an encoder acknowledgement alone does not.

## Validation

```powershell
cd native
xmake build -y carplus_tests
adb push build/tests/carplus_tests /data/local/tmp/playbridge_carplus_tests
adb shell chmod 700 /data/local/tmp/playbridge_carplus_tests
adb shell /data/local/tmp/playbridge_carplus_tests
```

Tests cover handshake vectors/order, canvas and identity fields, actual dimensions,
touch DOWN/UP, both heartbeat headers, IDR requests, fragmented H.264, media and
navigation PCM, queue reset, and malformed input. Phone acceptance must separately
verify first setup, sustained video/music/navigation, edge touches, pause, screen
off and reconnect. Factory-car compatibility is a separate validation step.

Wire reference: [carbridge](https://github.com/jiuzihe36/carbridge), pinned at
`4cd2e1cde3cca3ca8cf349a43498d134be4cc6ff`, particularly `HuClient.java` and
`HuProto.java`. See the [MIT license](../licenses/CARBRIDGE_LICENSE.txt) and [third-party notices](../licenses/THIRD_PARTY_NOTICES.md).

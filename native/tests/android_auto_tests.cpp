#include "android_auto.h"
#include <iostream>
using namespace cpw;

// Protocol-only adapter: real TLS interoperability is covered by Java/provider tests.
class TestTls final : public AapTls {
public:
  bool ready = false;
  int wrapped = 0, unwrapped = 0;
  Bytes handshake(View input) override {
    if (!input.empty()) {
      check(input.size() == 1 && input[0] == 2, "unexpected test TLS input");
      ready = true;
    }
    return Bytes{uint8_t(ready ? 3 : 1)};
  }
  bool complete() override { return ready; }
  Bytes encrypt(View plain) override { ++wrapped; return cat({Bytes{0xa5}, plain}); }
  Bytes decrypt(View wire) override {
    ++unwrapped;
    check(!wire.empty() && wire[0] == 0xa5, "test TLS envelope");
    return Bytes(wire.begin() + 1, wire.end());
  }
};

template<class F> static void rejects(F test) {
  bool rejected = false;
  try { test(); } catch (const std::exception &) { rejected = true; }
  check(rejected, "malformed AAP accepted");
}
int main() {
  try {
    AapReassembler a;
    std::vector<AapMessage> delivered;
    a.message = [&](AapMessage m) { delivered.push_back(std::move(m)); };
    // Split the message type and timestamp, interleave an independent channel,
    // and accept a zero-length continuation. No partial media may escape.
    Bytes media{0, 0, 0, 0, 0, 0, 0, 0, 0, 42, 1, 2, 3, 4};
    a.accept(2, 9, media.size(), View(media).first(1));
    a.accept(6, 11, 0, Bytes{0, 0, 5, 6});
    a.accept(2, 8, 0, {});
    a.accept(2, 8, 0, View(media).subspan(1, 4));
    check(delivered.size() == 1 && delivered[0].channel == 6,
          "AAP released incomplete media");
    a.accept(2, 10, 0, View(media).subspan(5));
    check(delivered.size() == 2 && delivered[1].payload == media,
          "AAP fragmented type/timestamp/data corruption");
    a.accept(2, 11, 0, Bytes{0, 1, 0, 0, 0, 1, 0x67});
    check(delivered.back().payload[1] == 1, "AAP codec config framing");
    rejects([&] { a.accept(2, 10, 0, Bytes{1}); });
    rejects([&] { a.accept(16, 11, 0, Bytes{0, 0}); });
    rejects([&] { a.accept(2, 11, 0, Bytes{0}); });
    rejects([&] { a.accept(2, 9, AapReassembler::limit + 1, Bytes{0}); });
    {
      AapReassembler b;
      b.accept(2, 9, 4, Bytes{0});
      rejects([&] { b.accept(2, 14, 0, Bytes{1, 2, 3}); });
      rejects([&] { b.accept(2, 10, 0, Bytes{1, 2}); });
    }
    {
      AapReassembler b;
      b.accept(2, 9, 4, Bytes{0, 0});
      rejects([&] { b.accept(2, 10, 0, Bytes{1, 2, 3}); });
      rejects([&] { b.accept(2, 11, 0, Bytes{0, 0}); });
    }
    // Independent literal InputReport: timestamp=1000, touch pointer (10,20,0),
    // action index=0, DOWN=0. Guard against Android action/schema mismatches.
    check(aapTouch(1000, 0, 10, 20) ==
          unhex("08e8071a0c0a06080a1014180010001800"), "AAP touch wire vector");
    auto touch = protobuf(aapTouch(2000, 1, 9000, -4));
    auto event = protobuf(touch.at(3));
    auto point = protobuf(event.at(1));
    check(pbNumber(event, 3) == 1 && pbNumber(point, 1) == 1279 &&
          pbNumber(point, 2) == 0, "AAP UP action/coordinate clamp");
    rejects([&] { aapTouch(0, 3, 0, 0); });
    auto discovery = protobuf(aapDiscovery());
    for (int field : {2,3,4,5,6,7,8,9,10,11,17})
      check(discovery.contains(field), "AAP missing discovery required field");
    check(pbNumber(protobuf(discovery.at(17)), 9) == 3,
          "AAP phone microphone fallback profile");
    AndroidAuto client;
    std::vector<Bytes> written;
    client.write = [&](View b) { written.emplace_back(b.begin(), b.end()); };
    client.start();
    check(written.size() == 1 && written[0] == unhex("00030006000100010002"),
          "AAP version request vector");
    // TCP fragmentation across the transport header and optional version data.
    auto response = unhex("00030008000200010007ffff");
    client.feed(View(response).first(3));
    rejects([&] { client.feed(View(response).subspan(3)); });
    TestTls *tls = nullptr;
    AndroidAuto platform([&] {
      auto created = std::make_unique<TestTls>(); tls = created.get(); return created;
    });
    std::vector<Bytes> platformWrites;
    platform.write = [&](View frame) { platformWrites.emplace_back(frame.begin(), frame.end()); };
    platform.start();
    platform.feed(unhex("000300080002000100070000"));
    check(tls && !platform.authenticated() && platformWrites.back() == unhex("00030003000301"),
          "platform TLS ClientHello must retain AAP handshake framing");
    platform.feed(unhex("00030003000302"));
    check(platform.authenticated() && platformWrites.back() == unhex("0003000400040800"),
          "platform TLS completion must send AAP authentication status");
    platform.feed(unhex("000b0003a50005"));
    platform.feed(unhex("020f0003a50007"));
    check(tls->wrapped == 2 && tls->unwrapped == 2 && platformWrites.back()[0] == 2 &&
              platformWrites.back()[4] == 0xa5,
          "discovery/channel responses must pass through the platform TLS session");
    AndroidAuto premature;
    rejects([&] { premature.feed(unhex("020b00020000")); });
    std::cout << "PASS AAP reassembly, malformed lengths/flags, touch vectors, "
                 "discovery profile, TCP split/version refusal, TLS gating\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
  }
}

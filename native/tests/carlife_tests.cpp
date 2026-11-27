#include "carlife.h"
#include <iostream>
using namespace cpw;
static Bytes fields(std::initializer_list<std::pair<int, int>> values) {
  Bytes out;
  for (auto [key, value] : values) pbInt(out, key, value);
  return out;
}
int main() {
  try {
    CarLife local(CarLifeProfile::Local);
    std::vector<Bytes> sent;
    local.write = [&](int channel, View data) {
      check(channel == 0 || channel == 5, "local heartbeat must use CMD");
      sent.emplace_back(data.begin(), data.end());
    };
    int w = 0, h = 0, pcmCount = 0, frames = 0, connected = 0;
    local.dimensions = [&](int x, int y) { w = x; h = y; };
    local.audio = [&](View pcm, int rate, int channels, bool tts) {
      check(rate == (tts ? 16000 : 48000) && channels == (tts ? 1 : 2) && pcm.size() == 4,
            "local PCM format/channel mask");
      ++pcmCount;
    };
    local.audioStop = [](bool) {};
    local.video = [&](View) { ++frames; };
    local.connected = [&] { ++connected; };
    local.start(1412, 654, "02:00:00:00:00:02");
    check(sent.back() == unhex("000400000001800108031000"), "local 3.0 version vector");
    local.command(65570, {});
    check(sent.size() == 1, "premature feature acknowledgement initialized encoder");
    local.command(0x10002, fields({{1, 1}}));
    local.command(0x10004, {});
    check(integer(sent.back(), 4, 4) == 0x18052, "proactive local feature configuration");
    check(hex(sent.back()).find("434f4e4e4543545f545950451005") != std::string::npos, "wire CONNECT_TYPE=5");
    check(protobuf(View(sent[sent.size() - 2]).subspan(8)).size() == 8, "local HU info field types");
    auto beforeAck = sent.size();
    local.command(0x1004b, {});
    check(sent.size() == beforeAck + 1 && integer(sent.back(), 4, 4) == 0x1804a,
          "authentication must not bypass local feature acknowledgement");
    local.command(65570, {});
    check(integer(sent.back(), 4, 4) == 0x18007, "acknowledgement releases encoder init");
    auto init = protobuf(View(sent.back()).subspan(8));
    check(pbNumber(init, 1) == 1412 && pbNumber(init, 2) == 654, "dynamic requested canvas");
    auto afterInit = sent.size();
    local.command(65570, {});
    check(sent.size() == afterInit, "duplicate acknowledgement reinitializes encoder");
    local.command(0x10008, fields({{1, 1280}, {2, 720}, {3, 30}}));
    check(w == 1280 && h == 720 && connected == 0, "encoded size and first-frame readiness");
    local.touch(0, 1411, 653);
    auto touch = protobuf(View(sent.back()).subspan(8));
    check(pbNumber(touch, 2) == 1411 && pbNumber(touch, 3) == 653,
          "requested touch canvas must survive encoder size change");
    local.media(3, 0x40003, {});
    local.media(2, 0x30001, fields({{1, 48000}, {2, 12}, {3, 16}}));
    local.media(2, 0x30006, Bytes{1, 2, 3, 4});
    local.media(3, 0x40001, fields({{1, 16000}, {2, 16}, {3, 16}}));
    local.media(3, 0x40003, Bytes{1, 2, 3, 4});
    check(pcmCount == 2, "music and navigation PCM");
    auto video = unhex("0000016742001ff402c829f3d200000168ce3c8000000165b80000000109f000000141b80000000109f000000141b80000000109f0");
    local.media(1, 0x20001, View(video).first(5));
    local.media(1, 0x20001, View(video).subspan(5));
    check(frames > 0 && connected == 1, "local fragmented video / first frame");
    check(h264Dimensions(unhex("6742001ff402c829f3d2")) == std::pair{1412, 654}, "SPS cropped dimensions");
    check(h264Dimensions(unhex("67ffff")) == std::pair{0, 0}, "truncated SPS accepted");
    check(h264Dimensions(Bytes(100, 0)) == std::pair{0, 0}, "invalid SPS accepted");
    CarLife fallback(CarLifeProfile::Local);
    int initializations = 0;
    fallback.write = [&](int, View data) { if (integer(data, 4, 4) == 0x18007) ++initializations; };
    fallback.start(1600, 900, "02:00:00:00:00:03");
    fallback.command(0x10002, fields({{1, 1}}));
    fallback.command(0x10004, {});
    fallback.heartbeat();
    check(initializations == 0, "feature wait skipped");
    fallback.heartbeat(nowUs() + 2000001);
    fallback.command(65570, {});
    check(initializations == 1, "bounded acknowledgement fallback / late ack");
    std::cout << "PASS local CarLife 3.0 handshake, ack/fallback, canvas, SPS, PCM/TTS and first-frame readiness\n";
  } catch (const std::exception &e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}

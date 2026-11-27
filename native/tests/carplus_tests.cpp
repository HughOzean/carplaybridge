#include "carlife.h"
#include <iostream>
using namespace cpw;
template<class F> void rejects(F f) {
  bool failed = false;
  try { f(); } catch (const std::exception &) { failed = true; }
  check(failed, "invalid Car+ input accepted");
}
static Bytes values(std::initializer_list<std::pair<int, int>> entries) {
  Bytes out;
  for (auto [key, value] : entries) pbInt(out, key, value);
  return out;
}
int main() {
  try {
    CarLife source;
    std::vector<std::pair<int, Bytes>> output;
    source.write = [&](int ch, View frame) { output.emplace_back(ch, Bytes(frame.begin(), frame.end())); };
    int width = 0, height = 0, connections = 0, frames = 0;
    source.dimensions = [&](int w, int h) { width = w; height = h; };
    source.video = [&](View frame) { check(!frame.empty(), "empty frame"); ++frames; };
    source.connected = [&] { ++connections; };
    bool prompt = false;
    int rate = 0, channels = 0, stops = 0;
    Bytes received;
    source.audio = [&](View pcm, int r, int c, bool tts) {
      received.assign(pcm.begin(), pcm.end()); rate = r; channels = c; prompt = tts;
    };
    source.audioStop = [&](bool tts) { prompt = tts; ++stops; };
    source.start(1500, 800, "02:00:00:00:00:01");
    check(output.back().second == unhex("000400000001800108041000"), "Car+ 4.0 handshake vector");
    source.touch(0, 10, 20);
    check(output.size() == 1, "touch before encoder ready");
    rejects([&] { source.command(0x1004b, {}); });
    rejects([&] { source.command(0x10002, values({{1, 0}})); });
    source.command(0x10002, values({{1, 1}}));
    source.command(0x10004, {});
    check(text(protobuf(View(output.back().second).subspan(8)).at(8)) == "1500x800", "HU canvas");
    source.command(0x10051, {});
    check(pbNumber(protobuf(View(output.back().second).subspan(8)), 1) == 3, "plaintext feature profile");
    check(text(protobuf(View(output.back().second).subspan(8)).at(5)) == "02:00:00:00:00:01", "stable HU identity");
    source.command(0x1004b, {});
    check(integer(output.back().second, 4, 4) == 0x18007, "encoder request");
    rejects([&] { source.command(0x10008, values({{1, 5000}, {2, 800}})); });
    source.command(0x10008, values({{1, 1280}, {2, 720}, {3, 30}}));
    check(width == 1280 && height == 720, "actual source dimensions");
    check(integer(output.back().second, 4, 4) == 0x18009, "encoder start");
    source.touch(0, 10, 20);
    check(output.back().first == 5 && output.back().second == unhex("00060000000680010800100a1814"), "touch wire vector");
    source.touch(1, 10, 20);
    check(pbNumber(protobuf(View(output.back().second).subspan(8)), 1) == 1, "touch release");
    source.heartbeat();
    auto beat = output[output.size() - 2];
    check(beat.first == 1 && beat.second.size() == 12 && integer(beat.second, 8, 4) == 0x20002, "VIDEO heartbeat");
    check(output.back().first == 0 && output.back().second.size() == 8, "CMD heartbeat");
    source.requestKeyframe();
    check(integer(output.back().second, 4, 4) == 0x1800b, "IDR request");
    source.command(0x10008, values({{1, 1440}, {2, 800}}));
    check(width == 1440 && height == 800, "runtime dimensions");
    rejects([&] { source.media(2, 0x30006, Bytes{1, 2}); });
    source.media(2, 0x30001, values({{1, 44100}, {2, 1}, {3, 16}}));
    source.media(2, 0x30006, Bytes{1, 2, 3, 4});
    check(rate == 44100 && channels == 1 && !prompt && received == Bytes({1, 2, 3, 4}), "media PCM");
    source.media(3, 0x40001, values({{1, 16000}, {2, 1}, {3, 16}}));
    source.media(3, 0x40003, Bytes{5, 6});
    check(rate == 16000 && prompt && received == Bytes({5, 6}), "navigation PCM must not be discarded");
    source.media(3, 0x40002, {});
    check(stops == 1 && prompt, "prompt queue reset");
    rejects([&] { source.media(2, 0x30006, Bytes{1}); });
    rejects([&] { source.media(2, 0x30001, values({{1, 48000}, {2, 2}, {3, 8}})); });
    auto video = unhex("0000016742c01e00000168ce3c8000000165b80000000109f000000141b80000000109f000000141b80000000109f0");
    source.media(1, 0x20001, View(video).first(9));
    source.media(1, 0x20001, View(video).subspan(9));
    check(frames > 0 && connections == 1, "fragmented H.264 / first-frame readiness");
    rejects([&] { carlifeFrame(0, 1, Bytes(65536)); });
    rejects([&] { source.command(0x10037, {}); });
    std::cout << "PASS Car+ handshake, dimensions, touch, heartbeat, PCM/TTS, H.264 and malformed input\n";
  } catch (const std::exception &e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}

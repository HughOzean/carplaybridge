#pragma once
#include "protocol.h"
#include <array>

namespace cpw {
// Separate Car+ 4.0 and local-engine 3.0 profiles; see CARPLUS.md and LOCAL_CARLIFE.md.
enum class CarLifeProfile { CarPlus, Local };
Bytes carlifeFrame(int channel, uint32_t type, View payload = {});
class CarLife {
  const CarLifeProfile profile_;
  std::mutex control_;
  uint64_t featuresAt_ = 0;
  void features();
  void initialize();
  int requestedW_ = 0, requestedH_ = 0;
  std::string device_;
  bool matched_ = false, info_ = false, initialized_ = false;
  std::atomic<bool> ready_{false}, firstVideo_{false};
  std::array<std::mutex, 6> writes_;
  std::array<int, 5> rates_{}, channels_{};
  VideoParser parser_;
  void send(int channel, uint32_t type, View payload = {});
public:
  explicit CarLife(CarLifeProfile profile = CarLifeProfile::CarPlus) : profile_(profile) {}
  std::function<void(int, View)> write; // channel index: cmd, video, media, tts, vr, touch
  std::function<void(int, int)> dimensions;
  std::function<void(View)> video;
  std::function<void(View, int, int, bool)> audio;
  std::function<void(bool)> audioStop;
  std::function<void()> connected;
  void start(int width, int height, const std::string &device);
  void command(uint32_t type, View payload);
  void media(int channel, uint32_t type, View payload);
  void heartbeat(uint64_t now = nowUs());
  void touch(int action, int x, int y);
  void requestKeyframe();
};
} // namespace cpw

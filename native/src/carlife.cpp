#include "carlife.h"
#include <algorithm>
namespace cpw {
Bytes carlifeFrame(int channel, uint32_t type, View payload) {
  check(channel >= 0 && channel < 6, "Car+ invalid channel");
  bool control = channel == 0 || channel == 5;
  check(payload.size() <= (control ? 65535 : 4 * 1024 * 1024), "Car+ packet limit");
  Bytes frame;
  number(frame, payload.size(), control ? 2 : 4);
  number(frame, control ? 0 : nowUs() / 1000, control ? 2 : 4);
  number(frame, type, 4);
  append(frame, payload);
  return frame;
}
void CarLife::send(int channel, uint32_t type, View payload) {
  std::lock_guard lock(writes_.at(channel));
  auto frame = carlifeFrame(channel, type, payload);
  write(channel, frame);
}
void CarLife::start(int width, int height, const std::string &device) {
  std::lock_guard lock(control_);
  check(requestedW_ == 0, "Car+ session already started");
  check(width >= 2 && height >= 2 && width <= 4096 && height <= 4096,
        "Car+ invalid requested dimensions");
  requestedW_ = width;
  requestedH_ = height;
  check(!device.empty(), "Car+ missing device identity");
  device_ = device;
  Bytes version;
  pbInt(version, 1, profile_ == CarLifeProfile::Local ? 3 : 4);
  pbInt(version, 2, 0);
  send(0, 0x18001, version);
}
void CarLife::features() {
  Bytes feature;
  bool local = profile_ == CarLifeProfile::Local;
  std::vector<std::pair<std::string, int>> items{{"I_FRAME_INTERVAL", local ? 30 : 300},
      {"CONNECT_TYPE", local ? 5 : 2}};
  if (local) {
    items.emplace_back("DISABLE_RESOLUTION_OPTION", 1);
    items.emplace_back("MEDIA_LYRIC_SUPPORT", 1);
  } else items.emplace_back("USB_MTU", 16384);
  pbInt(feature, 1, items.size());
  for (auto &[name, value] : items) {
    Bytes entry;
    pbBytes(entry, 1, bytes(name));
    pbInt(entry, 2, value);
    pbBytes(feature, 2, entry);
  }
  if (local) pbInt(feature, 3, 0);
  pbBytes(feature, 4, bytes("PlayBridge"));
  pbBytes(feature, 5, bytes(device_));
  send(0, 0x18052, feature);
}
void CarLife::initialize() {
  if (initialized_) return;
  initialized_ = true;
  Bytes init;
  pbInt(init, 1, requestedW_);
  pbInt(init, 2, requestedH_);
  pbInt(init, 3, 30);
  send(0, 0x18007, init);
}
void CarLife::command(uint32_t type, View payload) {
  std::lock_guard lock(control_);
  auto fields = protobuf(payload);
  switch (type) {
  case 0x10002: {
    check(pbNumber(fields, 1, 1) == 1, "Car+ protocol version rejected");
    matched_ = true;
    Bytes stats;
    pbBytes(stats, 1, bytes("PlayBridge"));
    pbBytes(stats, 2, bytes("4.0.0"));
    pbInt(stats, 3, 16);
    pbBytes(stats, 4, bytes("20029999"));
    for (int f : {5, 6, 7}) pbInt(stats, f, 0);
    send(0, 0x18027, stats);
    break;
  }
  case 0x10004: {
    check(matched_, "Car+ device info before version match");
    Bytes hu;
    std::array<std::string, 21> values = {
        "Android", "universal", "unknown", "PlayBridge", "arm64-v8a",
        "armeabi-v7a", "carlife", std::to_string(requestedW_) + "x" + std::to_string(requestedH_),
        "PlayBridge", "universal", "PlayBridge", "carlife", "PlayBridge",
        "0.2.0", "PlayBridge", "carlife", "0", "0", "0", "0", "0"};
    size_t count = profile_ == CarLifeProfile::Local ? 8 : values.size();
    for (size_t i = 0; i < count; ++i) pbBytes(hu, i + 1, bytes(values[i]));
    info_ = true;
    send(0, 0x18003, hu);
    if (profile_ == CarLifeProfile::Local && !featuresAt_) {
      features();
      featuresAt_ = nowUs();
    }
    break;
  }
  case 0x10051: {
    check(info_, "Car+ features before device info");
    features();
    break;
  }
  case 65570:
    if (profile_ == CarLifeProfile::Local && featuresAt_) initialize();
    break;
  case 0x1004b: {
    check(info_, "Car+ authentication before device info");
    send(0, 0x1804a);
    if (profile_ == CarLifeProfile::CarPlus) initialize();
    break;
  }
  case 0x10008: {
    check(initialized_, "Car+ encoder response before init");
    auto width = pbNumber(fields, 1), height = pbNumber(fields, 2);
    check(width >= 2 && height >= 2 && width <= 4096 && height <= 4096,
          "Car+ invalid encoder dimensions");
    dimensions(int(width), int(height));
    if (!ready_.exchange(true)) send(0, 0x18009);
    break;
  }
  case 0x10018:
  case 0x1001b:
    if (matched_) send(0, 0x18025);
    break;
  case 0x10037:
  case 0x10059:
    throw std::runtime_error("CarLife disconnected. Reopen wireless connection in your phone's car app");
  default:
    break;
  }
}
void CarLife::media(int channel, uint32_t type, View payload) {
  check(channel >= 1 && channel <= 4, "Car+ invalid media channel");
  if (channel == 1) {
    if (type != 0x20001 || !ready_) return;
    for (auto &frame : parser_.push(payload)) {
      video(frame);
      if (!firstVideo_.exchange(true)) connected();
    }
    return;
  }
  if (channel == 4) return; // No microphone uplink in this profile.
  bool tts = channel == 3;
  if (type == (tts ? 0x40001u : 0x30001u)) {
    auto fields = protobuf(payload);
    auto rate = pbNumber(fields, 1), channels = pbNumber(fields, 2);
    if (profile_ == CarLifeProfile::Local) {
      if (channels == 4 || channels == 16) channels = 1;
      else if (channels == 12) channels = 2;
    }
    check(rate >= 8000 && rate <= 96000 && (channels == 1 || channels == 2) &&
              pbNumber(fields, 3, 16) == 16, "Car+ unsupported PCM format");
    rates_[channel] = int(rate);
    channels_[channel] = int(channels);
  } else if (type == (tts ? 0x40003u : 0x30006u)) {
    if (payload.empty() && profile_ == CarLifeProfile::Local) return;
    check(rates_[channel] > 0, "Car+ PCM data before format");
    check(payload.size() % (channels_[channel] * 2) == 0, "Car+ partial PCM sample");
    if (!payload.empty()) audio(payload, rates_[channel], channels_[channel], tts);
  } else if (type == (tts ? 0x40002u : 0x30002u)) {
    audioStop(tts);
  }
}
void CarLife::heartbeat(uint64_t now) {
  std::lock_guard lock(control_);
  if (profile_ == CarLifeProfile::Local && featuresAt_ && now >= featuresAt_ &&
      now - featuresAt_ >= 2000000) initialize();
  if (profile_ == CarLifeProfile::CarPlus) send(1, 0x20002);
  send(0, 0x20002);
}
void CarLife::touch(int action, int x, int y) {
  if (!ready_) return;
  check(action >= 0 && action <= 2 && x >= 0 && y >= 0, "Car+ invalid touch");
  Bytes payload;
  pbInt(payload, 1, action);
  pbInt(payload, 2, x);
  pbInt(payload, 3, y);
  send(5, 0x68001, payload);
}
void CarLife::requestKeyframe() {
  if (ready_) send(0, 0x1800b);
}
} // namespace cpw

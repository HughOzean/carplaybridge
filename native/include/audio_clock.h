#pragma once
#include <cstdint>

namespace cpw {
// RTP sample time follows elapsed playback time, even if the sender is descheduled.
// Packet sequence numbers and encryption nonces still advance only when sending.
class AudioPacketClock {
  uint64_t origin_, slot_ = 0;

public:
  static constexpr uint64_t rate = 48000, frames = 352;
  explicit AudioPacketClock(uint64_t now) : origin_(now) {}
  uint64_t deadline() const { return origin_ + slot_ * frames * 1000000 / rate; }
  uint32_t timestamp() const { return uint32_t(slot_ * frames); }
  uint64_t prepare(uint64_t now) {
    if (now <= deadline() || now - deadline() <= 40000) return 0;
    const auto elapsed = now - origin_;
    const auto dueFrames = elapsed / 1000000 * rate + elapsed % 1000000 * rate / 1000000;
    const auto due = dueFrames / frames;
    const auto skipped = due - slot_;
    slot_ = due;
    return skipped;
  }
  void advance() { ++slot_; }
};
} // namespace cpw

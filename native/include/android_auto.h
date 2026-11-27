#pragma once
#include "protocol.h"
#include <array>
#include <deque>

namespace cpw {
// Independently implemented from the AAP wire descriptions in Open Headunit.
// See ANDROID_AUTO.md for the pinned reference and limitations.
struct AapMessage {
  uint8_t channel = 0, flags = 0;
  Bytes payload; // complete plaintext, including the two-byte message type
};
class AapReassembler {
  struct Partial { Bytes data; size_t total = 0; uint8_t flags = 0; };
  std::array<Partial, 16> partial_;
public:
  static constexpr size_t limit = 4 * 1024 * 1024;
  std::function<void(AapMessage)> message;
  void accept(uint8_t channel, uint8_t flags, uint32_t total, View plain);
};
Bytes aapDiscovery();
Bytes aapTouch(uint64_t timestampNs, int action, int x, int y);

// AAP supplies its own transport framing; TLS is injected by the platform.
class AapTls {
public:
  virtual ~AapTls() = default;
  virtual Bytes handshake(View input) = 0;
  virtual bool complete() = 0;
  virtual Bytes encrypt(View plain) = 0;
  virtual Bytes decrypt(View wire) = 0;
};
using AapTlsFactory = std::function<std::unique_ptr<AapTls>()>;
class AndroidAuto {
  AapTlsFactory createTls_;
  std::unique_ptr<AapTls> tls_;
  AapReassembler messages_;
  Bytes input_, sps_, pps_;
  std::array<int, 16> sessions_{};
  std::array<bool, 16> opened_{}, started_{};
  bool version_ = false, authenticated_ = false, discovered_ = false;
  uint64_t lastPingUs_ = 0;
  std::atomic<bool> inputReady_{false};
  std::mutex pendingMutex_;
  struct Outbound { uint8_t channel; uint16_t type; Bytes body; };
  std::deque<Outbound> pending_;
  void frame(uint8_t channel, uint8_t flags, uint32_t total, View body);
  void dispatch(AapMessage message);
  void raw(uint8_t channel, uint8_t flags, View body);
  void send(uint8_t channel, uint16_t type, View body = {});
  void handshake(View input = {});
  void focus();
public:
  static constexpr int width = 1280, height = 720;
  std::function<void(View)> write;
  std::function<void(View)> video;
  std::function<void(View, int, int, int)> audio; // PCM, rate, channels, AAP channel
  std::function<void(int)> audioStop;
  std::function<void()> connected;
  explicit AndroidAuto(AapTlsFactory createTls = {});
  ~AndroidAuto();
  void start();
  void feed(View data);
  void drain(); // only the source worker calls TLS and write
  void touch(uint64_t timestampNs, int action, int x, int y);
  void requestKeyframe();
  bool authenticated() const { return authenticated_; }
};
} // namespace cpw

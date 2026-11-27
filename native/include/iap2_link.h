#pragma once
// Adapted iAP2 wire/link code under GPLv3. See licenses/THIRD_PARTY_NOTICES.md.
#include "protocol.h"
#include <deque>
namespace cpw::iap2 {
using ProtocolError = std::runtime_error;
struct Parameter {
  uint16_t id;
  Bytes value;
};
struct Message {
  uint16_t id;
  Bytes body;
};
Bytes Parameters(const std::vector<Parameter> &fields);
std::vector<Parameter> ParseParameters(const Bytes &body);
Bytes Encode(const Message &message);
class Framer {
public:
  std::vector<Message> Feed(const Bytes &chunk);

private:
  Bytes pending_;
};
// Transport-independent iAP2 link; callers provide a monotonic millisecond
// clock. No sleeping/I/O. Drain TakeOutput and feed received bytes on the same
// worker.
class Link {
public:
  void Start(uint64_t now, bool wired_initiator = false);
  std::vector<Bytes> Feed(const Bytes &chunk, uint64_t now);
  void Tick(uint64_t now);
  void Send(const Message &message, uint64_t now);
  Bytes TakeOutput();
  bool ready() const { return phase_ == 3; }

private:
  void Packet(uint8_t flags, uint8_t sequence, uint8_t session,
              const Bytes &payload = {});
  void Synchronize();
  void Flush(uint64_t now);
  struct Sent {
    uint8_t sequence;
    Bytes payload;
    uint64_t deadline;
    unsigned retries = 0;
  };
  int phase_ = 0;
  bool peer_syn_ = false;
  bool wired_ = false;
  uint8_t sequence_ = 99, received_ = 0, acknowledged_ = 99;
  size_t peer_window_ = 1, peer_payload_ = 1024;
  uint64_t retransmission_ms_ = 4000;
  unsigned max_retransmissions_ = 4;
  uint64_t next_ = 0;
  unsigned attempts_ = 0;
  Bytes pending_, output_;
  std::deque<Bytes> queued_;
  std::deque<Sent> sent_;
  std::map<uint8_t, Bytes> reorder_;
};
} // namespace cpw::iap2

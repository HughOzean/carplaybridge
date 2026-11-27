// Adapted iAP2 wire/link code under GPLv3. See licenses/THIRD_PARTY_NOTICES.md.
#include "iap2_link.h"
#include <algorithm>
#include <numeric>
namespace cpw::iap2 {
namespace {
uint16_t U16(const Bytes &b, size_t p) {
  return (uint16_t(b[p]) << 8) | b[p + 1];
}
Bytes Be16(uint16_t n) { return {uint8_t(n >> 8), uint8_t(n)}; }
Bytes Be32(uint32_t n) {
  return {uint8_t(n >> 24), uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)};
}
Bytes String(const std::string &s) {
  if (s.size() > 1024 || s.find('\0') != std::string::npos)
    throw ProtocolError("Invalid iAP2 string");
  Bytes out(s.begin(), s.end());
  out.push_back(0);
  return out;
}
void Append(Bytes &out, const Bytes &b) {
  out.insert(out.end(), b.begin(), b.end());
}
uint8_t Sum(const Bytes &b) {
  return static_cast<uint8_t>(std::accumulate(b.begin(), b.end(), unsigned{0}));
}
const Bytes &Field(const std::vector<Parameter> &fields, uint16_t id) {
  const Bytes *found = nullptr;
  for (const auto &f : fields)
    if (f.id == id) {
      if (found)
        throw ProtocolError("Duplicate iAP2 field");
      found = &f.value;
    }
  if (!found)
    throw ProtocolError("Missing iAP2 field");
  return *found;
}
const Bytes marker{0xff, 0x55, 0x02, 0, 0xee, 0x10};
} // namespace
Bytes Parameters(const std::vector<Parameter> &fields) {
  Bytes out;
  for (const auto &field : fields) {
    if (field.value.size() > 65531 ||
        out.size() + 4 + field.value.size() > 65529)
      throw ProtocolError("iAP2 body limit");
    Append(out, Be16(static_cast<uint16_t>(field.value.size() + 4)));
    Append(out, Be16(field.id));
    Append(out, field.value);
  }
  return out;
}
std::vector<Parameter> ParseParameters(const Bytes &body) {
  if (body.size() > 65529)
    throw ProtocolError("iAP2 body limit");
  std::vector<Parameter> fields;
  for (size_t offset = 0; offset < body.size();) {
    if (body.size() - offset < 4)
      throw ProtocolError("Truncated iAP2 field");
    const auto length = U16(body, offset);
    if (length < 4 || length > body.size() - offset)
      throw ProtocolError("Invalid iAP2 field length");
    if (fields.size() >= 1024)
      throw ProtocolError("iAP2 field count limit");
    fields.push_back(
        {U16(body, offset + 2),
         Bytes(body.begin() + offset + 4, body.begin() + offset + length)});
    offset += length;
  }
  return fields;
}
Bytes Encode(const Message &message) {
  if (message.body.size() > 65529)
    throw ProtocolError("iAP2 message limit");
  Bytes out{0x40, 0x40};
  Append(out, Be16(static_cast<uint16_t>(message.body.size() + 6)));
  Append(out, Be16(message.id));
  Append(out, message.body);
  return out;
}
std::vector<Message> Framer::Feed(const Bytes &chunk) {
  if (chunk.size() > 65535 || pending_.size() + chunk.size() > 131070)
    throw ProtocolError("iAP2 receive limit");
  Append(pending_, chunk);
  std::vector<Message> out;
  size_t offset = 0;
  while (pending_.size() - offset >= 6) {
    if (U16(pending_, offset) != 0x4040 || U16(pending_, offset + 2) < 6) {
      ++offset;
      continue;
    }
    const auto length = U16(pending_, offset + 2);
    if (pending_.size() - offset < length)
      break;
    out.push_back(
        {U16(pending_, offset + 4), Bytes(pending_.begin() + offset + 6,
                                          pending_.begin() + offset + length)});
    offset += length;
  }
  pending_.erase(pending_.begin(), pending_.begin() + offset);
  return out;
}
void Link::Start(uint64_t now, bool wired_initiator) {
  if (phase_)
    throw ProtocolError("iAP2 link already started");
  phase_ = 1;
  wired_ = wired_initiator;
  output_ = marker;
  next_ = now + 1000;
  if (wired_initiator) {
    phase_ = 2;
    next_ = now + 500;
    Synchronize();
  }
}
void Link::Packet(uint8_t flags, uint8_t sequence, uint8_t session,
                  const Bytes &payload) {
  const size_t n = 9 + (payload.empty() ? 0 : payload.size() + 1);
  if (n > 65535 || output_.size() + n > 1024 * 1024)
    throw ProtocolError("iAP2 output limit");
  Bytes packet{0xff,  0x5a,     uint8_t(n >> 8), uint8_t(n),
               flags, sequence, received_,       session};
  packet.push_back(uint8_t(-Sum(packet)));
  Append(packet, payload);
  if (!payload.empty())
    packet.push_back(uint8_t(-Sum(payload)));
  Append(output_, packet);
}
void Link::Synchronize() {
  Packet(0x80, sequence_, 0,
         wired_
             ? Bytes{1, 4, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 10, 0, 2}
             : Bytes{1, 4, 0xff, 0xff, 0x0f, 0xa0, 0x01, 0xf4, 4, 3, 10, 0, 2});
}
void Link::Tick(uint64_t now) {
  if (phase_ == 3 && now >= next_) {
    Packet(0x40, sequence_, 0);
    next_ = now + 1000;
  }
  if ((phase_ == 1 || phase_ == 2) && now >= next_) {
    if (++attempts_ > 30)
      throw ProtocolError("iAP2 negotiation timed out");
    if (phase_ == 1)
      Append(output_, marker);
    else
      Synchronize();
    next_ = now + (phase_ == 1 ? 1000 : 500);
  }
  for (auto &sent : sent_)
    if (now >= sent.deadline) {
      if (++sent.retries >= max_retransmissions_)
        throw ProtocolError("iAP2 packet was not acknowledged");
      Packet(0x40, sent.sequence, 10, sent.payload);
      sent.deadline = now + retransmission_ms_;
    }
  Flush(now);
}
std::vector<Bytes> Link::Feed(const Bytes &chunk, uint64_t now) {
  if (phase_ == 0 || chunk.size() > 65535 ||
      pending_.size() + chunk.size() > 131070)
    throw ProtocolError("Invalid iAP2 link input");
  Append(pending_, chunk);
  std::vector<Bytes> out;
  size_t offset = 0;
  if (phase_ == 1) {
    if (pending_.size() < marker.size())
      return out;
    if (!std::equal(marker.begin(), marker.end(), pending_.begin()))
      throw ProtocolError("Invalid iAP2 detection marker");
    offset = marker.size();
    phase_ = 2;
    attempts_ = 0;
    next_ = now + 500;
    Synchronize();
  }
  while (pending_.size() - offset >= 9) {
    if (U16(pending_, offset) != 0xff5a) {
      ++offset;
      continue;
    }
    const Bytes header(pending_.begin() + offset,
                       pending_.begin() + offset + 9);
    const size_t length = U16(header, 2);
    if (Sum(header) != 0 || length < 9) {
      ++offset;
      continue;
    }
    if (pending_.size() - offset < length)
      break;
    Bytes payload;
    if (length > 9) {
      Bytes checked(pending_.begin() + offset + 9,
                    pending_.begin() + offset + length);
      if (Sum(checked)) {
        offset += length;
        continue;
      }
      checked.pop_back();
      payload = std::move(checked);
    }
    offset += length;
    const auto flags = header[4], seq = header[5], ack = header[6],
               session = header[7];
    if (flags & 0x10)
      throw ProtocolError("iAP2 peer reset");
    if (flags & 0x80) {
      if (phase_ == 3 && seq == received_) {
        Packet(0x40, sequence_, 0);
        continue;
      }
      if (phase_ != 2 || payload.size() < 13 || (payload.size() - 10) % 3 ||
          payload[0] != 1 || !payload[1] || payload[1] > 127 ||
          U16(payload, 2) <= 10)
        throw ProtocolError("Invalid iAP2 synchronization");
      bool control = false;
      for (size_t i = 10; i < payload.size(); i += 3)
        if (payload[i] == 10 && payload[i + 1] == 0)
          control = true;
      if (!control)
        throw ProtocolError("iAP2 peer omitted control session");
      peer_window_ = std::min(size_t{30}, size_t{payload[1]});
      peer_payload_ = U16(payload, 2) - 10;
      retransmission_ms_ = U16(payload, 4);
      max_retransmissions_ = payload[8];
      if (max_retransmissions_ && !retransmission_ms_)
        throw ProtocolError("Invalid iAP2 retransmission timeout");
      received_ = seq;
      peer_syn_ = true;
      Packet(0x40, sequence_, 0);
    }
    if (flags & 0x40) {
      if (phase_ == 2 && peer_syn_ && ack == sequence_)
        phase_ = 3;
      const auto distance = uint8_t(ack - acknowledged_);
      if (distance && distance <= sent_.size()) {
        for (size_t i = 0; i < distance; ++i)
          sent_.pop_front();
        acknowledged_ = ack;
      }
    }
    if ((flags & ~0x40) == 0 && !payload.empty() && phase_ == 3 &&
        session == 10) {
      const auto distance = uint8_t(seq - received_);
      if (distance > 0 && distance <= 64) {
        if (reorder_.size() >= 64 && !reorder_.count(seq))
          throw ProtocolError("iAP2 reorder limit");
        reorder_.emplace(seq, std::move(payload));
        while (reorder_.count(uint8_t(received_ + 1))) {
          ++received_;
          out.push_back(std::move(reorder_.at(received_)));
          reorder_.erase(received_);
        }
      }
      Packet(0x40, sequence_, 0);
    }
    if (flags & 0x20)
      for (auto missing : payload)
        for (auto &sent : sent_)
          if (sent.sequence == missing) {
            if (++sent.retries >= max_retransmissions_)
              throw ProtocolError("iAP2 extended acknowledgement retry limit");
            Packet(0x40, sent.sequence, 10, sent.payload);
            sent.deadline = now + retransmission_ms_;
          }
  }
  pending_.erase(pending_.begin(), pending_.begin() + offset);
  Flush(now);
  return out;
}
void Link::Send(const Message &message, uint64_t now) {
  if (!ready())
    throw ProtocolError("iAP2 control session is not ready");
  auto bytes = Encode(message);
  const size_t parts = (bytes.size() + peer_payload_ - 1) / peer_payload_;
  if (queued_.size() + sent_.size() + parts > 64)
    throw ProtocolError("iAP2 send queue limit");
  for (size_t offset = 0; offset < bytes.size(); offset += peer_payload_)
    queued_.emplace_back(bytes.begin() + offset,
                         bytes.begin() +
                             std::min(offset + peer_payload_, bytes.size()));
  Flush(now);
}
void Link::Flush(uint64_t now) {
  while (ready() && sent_.size() < peer_window_ && !queued_.empty()) {
    auto payload = std::move(queued_.front());
    queued_.pop_front();
    ++sequence_;
    Packet(0x40, sequence_, 10, payload);
    if (max_retransmissions_)
      sent_.push_back(
          {sequence_, std::move(payload), now + retransmission_ms_});
    else
      acknowledged_ = sequence_;
  }
}
Bytes Link::TakeOutput() {
  Bytes result;
  result.swap(output_);
  return result;
}

} // namespace cpw::iap2

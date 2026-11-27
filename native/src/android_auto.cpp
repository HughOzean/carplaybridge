#include "android_auto.h"
#include <algorithm>

namespace cpw {
namespace {
Bytes values(std::initializer_list<std::pair<unsigned, uint64_t>> fields) {
  Bytes out;
  for (auto [field, value] : fields) pbInt(out, field, value);
  return out;
}
Bytes typed(uint16_t type, View body) {
  Bytes out;
  number(out, type, 2);
  append(out, body);
  return out;
}
bool mediaChannel(int ch) { return ch == 2 || (ch >= 4 && ch <= 6); }
} // namespace

void AapReassembler::accept(uint8_t channel, uint8_t flags, uint32_t total,
                            View plain) {
  check(channel < partial_.size() && !(flags & 0xf0), "AAP channel/flags");
  bool first = flags & 1, last = flags & 2;
  auto &p = partial_[channel];
  check(plain.size() <= limit, "AAP fragment limit");
  if (first) {
    check(p.total == 0, "AAP interrupted fragment run");
    if (last) {
      check(plain.size() >= 2, "AAP missing message type");
      message({channel, flags, Bytes(plain.begin(), plain.end())});
      return;
    }
    check(total >= 2 && total <= limit && plain.size() < total,
          "AAP invalid total length");
    p.total = total;
    p.flags = flags;
    p.data.assign(plain.begin(), plain.end());
    return;
  }
  check(p.total && (flags & 12) == (p.flags & 12), "AAP orphan/mixed fragment");
  check(plain.size() <= p.total - p.data.size(), "AAP fragment overflow");
  append(p.data, plain);
  if (last) {
    check(p.data.size() == p.total, "AAP incomplete message");
    auto payload = std::move(p.data);
    auto routedFlags = p.flags | 2;
    p = {};
    message({channel, uint8_t(routedFlags), std::move(payload)});
  } else check(p.data.size() < p.total, "AAP missing LAST flag");
}

Bytes aapDiscovery() {
  Bytes out;
  auto service = [&](unsigned id, unsigned kind, View body) {
    auto s = values({{1, id}});
    pbBytes(s, kind, body);
    pbBytes(out, 1, s);
  };
  Bytes sensors;
  pbBytes(sensors, 1, values({{1, 10}})); // required sensor service: display night mode
  service(1, 2, sensors);
  // One fixed H.264 profile. No codec fallback or decoder/transcoder is involved.
  auto videoConfig = values({{1, 2}, {2, 2}, {3, 0}, {4, 0}, {5, 160},
                             {8, 10000}, {10, 3}});
  auto video = values({{1, 3}, {2, 0}, {5, 1}});
  pbBytes(video, 4, videoConfig);
  service(2, 3, video);
  auto touchSize = values({{1, AndroidAuto::width}, {2, AndroidAuto::height}});
  Bytes input;
  pbBytes(input, 2, touchSize);
  service(3, 4, input);
  // Deliberately offer audio in loopback: the sink forwards to CarPlay and never
  // requests local Android AudioManager focus or plays through AudioTrack.
  for (auto [ch, kind, rate, channels] :
       {std::array<unsigned, 4>{4, 1, 16000, 1}, {5, 2, 16000, 1},
        {6, 3, 48000, 2}}) {
    auto audio = values({{1, 1}, {2, kind}});
    pbBytes(audio, 3, values({{1, rate}, {2, 16}, {3, channels}}));
    service(ch, 3, audio);
  }
  for (auto [field, name] :
       {std::pair<unsigned, const char *>{2, "PlayBridge"},
        {3, "Android Auto bridge"}, {4, "2026"}, {5, "CPW-AA-MOTO-1"},
        {7, "PlayBridge"}, {8, "AA bridge"}, {9, "0.2.0"}, {10, "1"},
        {14, "PlayBridge AA"}}) pbBytes(out, field, bytes(name));
  pbInt(out, 6, 0);
  pbInt(out, 11, 0);
  // No car microphone uplink. Open Headunit's observed motorcycle profile lets
  // the phone use its own microphone. Actual Assistant/call behavior is untested.
  Bytes info;
  pbBytes(info, 1, bytes("PlayBridge"));
  pbBytes(info, 2, bytes("Android Auto bridge"));
  pbBytes(info, 4, bytes("CPW-AA-MOTO-1"));
  pbInt(info, 9, 3);
  pbBytes(out, 17, info);
  return out;
}
Bytes aapTouch(uint64_t timestampNs, int action, int x, int y) {
  check(action >= 0 && action <= 2, "AAP touch action");
  auto point = values({{1, uint64_t(std::clamp(x, 0, AndroidAuto::width - 1))},
                       {2, uint64_t(std::clamp(y, 0, AndroidAuto::height - 1))},
                       {3, 0}});
  Bytes touch;
  pbBytes(touch, 1, point);
  pbInt(touch, 2, 0);
  pbInt(touch, 3, action);
  auto out = values({{1, timestampNs}});
  pbBytes(out, 3, touch);
  return out;
}

AndroidAuto::AndroidAuto(AapTlsFactory createTls) : createTls_(std::move(createTls)) {
  messages_.message = [this](AapMessage m) { dispatch(std::move(m)); };
}
AndroidAuto::~AndroidAuto() = default;
void AndroidAuto::raw(uint8_t channel, uint8_t flags, View body) {
  check(body.size() <= 65535, "AAP output frame limit");
  Bytes frame{channel, flags};
  number(frame, body.size(), 2);
  append(frame, body);
  write(frame);
}
void AndroidAuto::start() {
  check(!version_ && !tls_, "AAP session already started");
  raw(0, 3, typed(1, Bytes{0, 1, 0, 2}));
}
void AndroidAuto::handshake(View input) {
  auto output = tls_->handshake(input);
  if (!output.empty()) raw(0, 3, typed(3, output));
  if (tls_->complete() && !authenticated_) {
    authenticated_ = true;
    raw(0, 3, typed(4, values({{1, 0}})));
    log("AAP system TLS authenticated; waiting for service discovery");
  }
}
void AndroidAuto::send(uint8_t channel, uint16_t type, View body) {
  check(authenticated_, "AAP send before TLS");
  auto plain = typed(type, body);
  check(plain.size() <= 16000, "AAP outbound plaintext limit");
  auto wire = tls_->encrypt(plain);
  check(!wire.empty(), "AAP empty TLS write");
  raw(channel, channel && type >= 1 && type <= 26 ? 15 : 11, wire);
}
void AndroidAuto::feed(View data) {
  // A read may end anywhere, including halfway through the optional total length.
  check(data.size() <= 128 * 1024 && input_.size() + data.size() <= 256 * 1024,
        "AAP transport buffer limit");
  append(input_, data);
  size_t offset = 0;
  while (input_.size() - offset >= 4) {
    auto b = View(input_).subspan(offset);
    auto ch = b[0], flags = b[1];
    bool hasTotal = (flags & 3) == 1;
    size_t header = hasTotal ? 8 : 4, length = integer(b, 2, 2);
    if (b.size() < header + length) break;
    auto total = hasTotal ? integer(b, 4, 4) : 0;
    frame(ch, flags, total, b.subspan(header, length));
    offset += header + length;
  }
  input_.erase(input_.begin(), input_.begin() + offset);
}
void AndroidAuto::frame(uint8_t ch, uint8_t flags, uint32_t total, View body) {
  check(ch < 16 && !(flags & 0xf0), "AAP frame channel/flags");
  if (!(flags & 8)) {
    check(ch == 0 && flags == 3 && body.size() >= 2, "AAP cleartext envelope");
    auto type = integer(body, 0, 2);
    if (type == 2) {
      check(!version_ && body.size() >= 8 && integer(body, 2, 2) == 1 &&
            integer(body, 6, 2) != 65535, "AAP incompatible version");
      version_ = true;
      check(bool(createTls_), "AAP platform TLS is unavailable");
      tls_ = createTls_();
      check(bool(tls_), "AAP platform TLS initialization failed");
      handshake();
    } else if (type == 3) {
      check(version_ && !authenticated_, "AAP unexpected TLS handshake");
      handshake(body.subspan(2));
    } else check(type == 4 && authenticated_, "AAP unexpected cleartext message");
    return;
  }
  check(authenticated_ && !body.empty(), "AAP encrypted before authentication");
  auto plain = tls_->decrypt(body);
  check(plain.size() <= 65535, "AAP decrypted frame limit");
  if (!plain.empty()) messages_.accept(ch, flags, total, plain);
}
void AndroidAuto::focus() { send(2, 0x8008, values({{1, 1}, {2, 1}})); }
void AndroidAuto::dispatch(AapMessage m) {
  auto type = integer(m.payload, 0, 2);
  auto body = View(m.payload).subspan(2);
  bool control = m.channel == 0 || (m.flags & 4) || type == 7;
  if (control) {
    switch (type) {
    case 5:
      check(!discovered_, "AAP duplicate service discovery");
      send(0, 6, aapDiscovery());
      discovered_ = true;
      log("AAP offered H.264 1280x720, PCM media/speech/system, touchscreen");
      break;
    case 7:
      check(discovered_ && (m.channel == 1 || m.channel == 2 || m.channel == 3 ||
            (m.channel >= 4 && m.channel <= 6)), "AAP unannounced channel");
      opened_[m.channel] = true;
      send(m.channel, 8, values({{1, 0}}));
      break;
    case 9:
      opened_[m.channel] = started_[m.channel] = false;
      if (m.channel == 3) inputReady_ = false;
      if (m.channel >= 4 && m.channel <= 6 && audioStop) audioStop(m.channel);
      break;
    case 11: send(m.channel, 12, body); break; // preserve phone's ping token
    case 12: break;
    case 13: send(m.channel, 14, values({{1, 2}})); break;
    case 15:
      send(m.channel, 16);
      throw std::runtime_error("Android Auto ended projection");
    case 18: {
      auto request = pbNumber(protobuf(body), 1);
      send(m.channel, 19, values({{1, request == 4 ? 3u : request == 2 || request == 3 ? 2u : 1u}, {2, 0}}));
      break;
    }
    default: log("AAP control " + std::to_string(type)); break;
    }
    return;
  }
  check(opened_[m.channel], "AAP data on unopened channel");
  if (m.channel == 1 && type == 0x8001) {
    check(pbNumber(protobuf(body), 1) == 10, "AAP unannounced sensor");
    send(1, 0x8002, values({{1, 0}}));
    Bytes batch;
    pbBytes(batch, 10, values({{1, 0}})); // fixed daytime UI in this prototype
    send(1, 0x8003, batch);
    return;
  }
  if (m.channel == 3 && type == 0x8002) {
    send(3, 0x8003, values({{1, 0}}));
    inputReady_ = true;
    return;
  }
  check(mediaChannel(m.channel), "AAP unknown service message");
  if (type == 0x8000) {
    auto codec = pbNumber(protobuf(body), 1);
    check(codec == (m.channel == 2 ? 3u : 1u), "AAP refused offered codec");
    send(m.channel, 0x8003, values({{1, 2}, {2, 8}, {3, 0}}));
    if (m.channel == 2) focus();
    else send(0, 19, values({{1, 1}, {2, 1}}));
  } else if (type == 0x8001) {
    auto fields = protobuf(body);
    check(fields.contains(1) && pbNumber(fields, 2) == 0,
          "AAP invalid media start/configuration");
    sessions_[m.channel] = int(pbNumber(fields, 1));
    started_[m.channel] = true;
    log("AAP media started channel=" + std::to_string(m.channel) +
        " session=" + std::to_string(sessions_[m.channel]));
  } else if (type == 0x8002) {
    started_[m.channel] = false;
    if (m.channel >= 4 && m.channel <= 6 && audioStop) audioStop(m.channel);
  } else if (type == 0x8007 && m.channel == 2) {
    check(pbNumber(protobuf(body), 2) != 2, "Android Auto returned to its native interface");
    focus();
  } else if (type == 0 || type == 1) {
    if (type == 0) {
      check(started_[m.channel] && body.size() > 8, "AAP invalid media data");
      body = body.subspan(8); // timestamp in microseconds; CSD has no timestamp
    }
    if (m.channel == 2) {
      bool picture = false;
      Bytes access;
      for (auto &nal : nals(body)) {
        unsigned kind = nal[0] & 31;
        if (kind == 7) { if (sps_ != nal) pps_.clear(); sps_ = nal; }
        else if (kind == 8) pps_ = nal;
        else {
          picture |= kind == 1 || kind == 5;
          append(access, Bytes{0, 0, 0, 1}); append(access, nal);
        }
      }
      if (picture && !sps_.empty() && !pps_.empty()) {
        auto frame = cat({Bytes{0, 0, 0, 1}, sps_, Bytes{0, 0, 0, 1}, pps_, access});
        video(frame);
        if (connected) { auto notify = std::move(connected); connected = {}; notify(); }
      }
    } else if (type == 0) {
      int channels = m.channel == 6 ? 2 : 1;
      check(body.size() % (channels * 2) == 0, "AAP unaligned PCM");
      audio(body, channels == 2 ? 48000 : 16000, channels, m.channel);
    }
    // One credit per complete DATA, including discarded video. CSD consumes none.
    if (type == 0) send(m.channel, 0x8004,
        values({{1, uint64_t(sessions_[m.channel])}, {2, 1}}));
  } else log("AAP service message " + std::to_string(type));
}
void AndroidAuto::touch(uint64_t timestampNs, int action, int x, int y) {
  if (!inputReady_) return;
  std::lock_guard lock(pendingMutex_);
  // Coalesce moves, preserve DOWN/UP ordering. Overflow ends the session rather
  // than silently losing a release and leaving a pressed finger on the phone.
  if (action == 2 && !pending_.empty() && pending_.back().type == 0x8001 &&
      pending_.back().channel == 3) {
    auto report = protobuf(pending_.back().body);
    if (pbNumber(protobuf(report.at(3)), 3) == 2) pending_.pop_back();
  }
  check(pending_.size() < 64, "AAP input queue full");
  pending_.push_back({3, 0x8001, aapTouch(timestampNs, action, x, y)});
}
void AndroidAuto::requestKeyframe() {
  std::lock_guard lock(pendingMutex_);
  if (pending_.size() < 64) pending_.push_back({2, 0x8008, values({{1, 1}, {2, 1}})});
}
void AndroidAuto::drain() {
  if (discovered_ && nowUs() - lastPingUs_ >= 1000000) {
    lastPingUs_ = nowUs();
    send(0, 11, values({{1, lastPingUs_}}));
  }
  std::deque<Outbound> pending;
  { std::lock_guard lock(pendingMutex_); pending.swap(pending_); }
  for (auto &m : pending)
    if (opened_[m.channel]) send(m.channel, m.type, m.body);
}
} // namespace cpw

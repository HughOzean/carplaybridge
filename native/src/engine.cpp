#include "engine.h"
#include "audio_clock.h"
#include "thread_priority.h"
#include <algorithm>
#include <arpa/inet.h>
#include <openssl/evp.h>
#include <poll.h>
#include <sys/socket.h>
namespace cpw {
Engine::Engine(
    std::string host, int port, std::string directory, std::string device,
    std::function<void(const std::string &, const std::string &)> notify,
    int source, std::string capture, AapTlsFactory createTls)
    : notify_(std::move(notify)), host_(std::move(host)),
      directory_(std::move(directory)), device_(std::move(device)),
      port_(port) {
  check(source >= 0 && source <= 3, "Unsupported phone source");
  if (source == 1) androidAuto_ = std::make_unique<AndroidAuto>(std::move(createTls));
  if (source == 2) carlife_ = std::make_unique<CarLife>();
  if (source == 3) {
    localCarLife_ = true;
    carlife_ = std::make_unique<CarLife>(CarLifeProfile::Local);
  }
  if (!capture.empty()) {
    capture_.reset(std::fopen(capture.c_str(), "wb"));
    check(bool(capture_), "debug video capture open");
  }
}
Engine::~Engine() { stop(); }
void Engine::state(const std::string &code, const std::string &message) {
  log(code + ": " + message);
  notify_(code, message);
}
void Engine::worker(std::function<void()> work) {
  workers_.emplace_back([this, work = std::move(work)] {
    try {
      work();
    } catch (const std::exception &e) {
      if (!net_.stopped) {
        state("error", e.what());
        net_.stop();
      }
    }
  });
}
void Engine::start() {
  main_ = std::thread([this] {
    try {
      run();
    } catch (const std::exception &e) {
      if (!net_.stopped)
        state("error", e.what());
    }
    net_.stop();
    for (auto &w : workers_)
      if (w.joinable())
        w.join();
    state("stopped", "Connection ended");
  });
}
void Engine::stop() {
  net_.stop();
  if (main_.joinable())
    main_.join();
}
void Engine::timing(int fd) {
  while (!net_.stopped) {
    pollfd p{fd, POLLIN, 0};
    if (poll(&p, 1, 250) <= 0)
      continue;
    Bytes b(256);
    sockaddr_storage peer{};
    socklen_t len = sizeof(peer);
    auto n = recvfrom(fd, b.data(), b.size(), 0,
                      reinterpret_cast<sockaddr *>(&peer), &len);
    if (n < 32 || b[0] >> 6 != 2 || b[1] != 0xd2 || integer(b, 2, 2) != 7)
      continue;
    Bytes reply(32);
    reply[0] = 0x80;
    reply[1] = 0xd3;
    put(reply, 2, 7, 2);
    std::copy(b.begin() + 24, b.begin() + 32, reply.begin() + 8);
    put(reply, 16, ntp(nowUs()), 8);
    put(reply, 24, ntp(nowUs()), 8);
    sendto(fd, reply.data(), reply.size(), MSG_NOSIGNAL,
           reinterpret_cast<sockaddr *>(&peer), len);
  }
}
Json Engine::modes() {
  return {
      {"resources", Json::array({{{"resourceID", 1},
                                  {"entity", screenOwned_ ? 1 : 2},
                                  {"permanentEntity", screenOwned_ ? 1 : 2}},
                                 {{"resourceID", 2},
                                  {"entity", audioOwned_ ? 1 : 2},
                                  {"permanentEntity", audioOwned_ ? 1 : 2}}})},
      {"appStates",
       Json::array(
           {{{"appStateID", 1}, {"entity", 0}, {"speechMode", uint64_t(-1)}},
            {{"appStateID", 2}, {"entity", 0}},
            {{"appStateID", 3}, {"entity", 0}}})}};
}
Json Engine::event(const Json &c) {
  auto type = c.value("type", std::string{});
  auto p = c.value("params", Json::object());
  if (type == "forceKeyFrame")
    forceKeyframe_ = true;
  else if (type == "hidSendReport") {
    const Json *r = c.contains("hidReport") ? &c["hidReport"]
                    : p.contains("report")  ? &p["report"]
                                            : nullptr;
    if (r && r->is_binary())
      touch(r->get_binary());
    else if (r && r->is_array()) {
      // Some diagnostic receivers serialize HID bytes as a plist integer array.
      check(r->size() <= 96, "HID report limit");
      Bytes report;
      for (const auto &value : *r) {
        check(value.is_number_integer() && value.get<int64_t>() >= 0 &&
              value.get<int64_t>() <= 255, "HID byte range");
        report.push_back(value.get<uint8_t>());
      }
      touch(report);
    }
  } else if (type == "requestUI") {
    screenOwned_ = true;
    forceKeyframe_ = true;
    return modes();
  } else if (type == "changeModes") {
    if (p.contains("resources"))
      for (auto &r : p["resources"]) {
        int id = r.value("resourceID", 0),
            transfer = r.value("transferType", 0);
        bool owned = transfer == 3 || transfer == 4;
        if (id == 1) {
          screenOwned_ = owned;
          forceKeyframe_ = true;
        }
        if (id == 2)
          audioOwned_ = owned;
      }
    return modes();
  } else if (type == "setNightMode") {
    state("night", p.value("nightMode", false) ? "Night mode" : "Day mode");
  } else if (!type.empty())
    log("event " + type);
  return Json::object();
}
void Engine::run() {
  state("connecting", "Connecting to receiver " + host_ + ":" + std::to_string(port_));
  Channel control(net_, net_.tcp(host_, port_));
  control.command = [this](const Json &c) { return event(c); };
  auto pairing = pair(control, directory_);
  auto secret = pairing.secret;
  // Accessory authentication is a transport exchange separate from pairing
  // keys.
  auto sapPrivate = random(32), sapPublic = publicKey(sapPrivate, "X25519");
  auto sap = cat({Bytes{1}, sapPublic});
  auto auth =
      control.request("POST", "/auth-setup", sap, "application/octet-stream");
  check(auth.status() == 200 && auth.body.size() >= 40,
        "accessory auth-setup rejected");
  size_t cert = integer(auth.body, 32, 4);
  check(cert > 0 && cert <= auth.body.size() - 40 &&
            integer(auth.body, 36 + cert, 4) == 64 &&
            auth.body.size() == 40 + cert + 64,
        "invalid accessory auth envelope");
  auto timingFd = net_.udp();
  worker([this, timingFd] { timing(timingFd); });
  Json setup = {
      {"deviceID", device_},
      {"macAddress", device_},
      {"name", "PlayBridge"},
      {"model", "iPhone14,2"},
      {"osName", "iPhone OS"},
      {"osBuildVersion", "19A404"},
      {"osVersion", "15.0.2"},
      {"sourceVersion", "566.25.21"},
      {"timingPort", net_.localPort(timingFd)},
      {"sessionUUID", uuid()},
      {"sessionCorrelationUUID", uuid()},
      {"statsCollectionEnabled", false},
      {"updateSessionRequest", false},
      {"keepAliveLowPower", true},
      {"features",
       Json::array({"uiContext", "viewAreas", "focusTransfer", "h.264Level5.1",
                    "mainBuffered", "sessionManagement"})}};
  auto root = control.requestPlist("SETUP", "/setup", setup);
  auto infoReply = control.request("GET", "/info");
  check(infoReply.status() == 200, "session /info rejected");
  auto info = unplist(infoReply.body);
  std::string displayUuid = "6E4E3B31-0E5B-4A8F-9F1B-2C5D7E9A0C11";
  if (info.contains("displays") && !info["displays"].empty()) {
    auto d = info["displays"][0];
    displayW_ = d.value("widthPixels", d.value("width", 1920));
    displayH_ = d.value("heightPixels", d.value("height", 1080));
    if (d.contains("uuid") && d["uuid"].is_string())
      displayUuid = d["uuid"].get<std::string>();
  }
  check(displayW_ >= 2 && displayH_ >= 2 && displayW_ <= 16384 &&
            displayH_ <= 16384,
        "receiver display size");
  double ratio = std::min(1., 2560. / std::max(displayW_, displayH_));
  width_ = std::max(2, int(displayW_ * ratio) & ~1);
  height_ = std::max(2, int(displayH_ * ratio) & ~1);
  if (androidAuto_) {
    width_ = AndroidAuto::width;
    height_ = AndroidAuto::height;
  }
  int eventPort = root.value("eventPort", 0);
  check(eventPort > 0, "receiver event port missing");
  auto events = std::make_shared<Channel>(net_, net_.tcp(host_, eventPort));
  events->encryption(hkdf(secret, "Events-Salt", "Events-Write-Encryption-Key"),
                     hkdf(secret, "Events-Salt", "Events-Read-Encryption-Key"));
  events->command = [this](const Json &c) { return event(c); };
  worker([events, this] {
    mediaThread("CPW-events", -4);
    while (!net_.stopped) {
      auto m = events->receive(86400000);
      if (!m.line.starts_with("RTSP/") && !m.line.starts_with("HTTP/"))
        events->dispatch(m);
    }
  });
  check(control.request("RECORD", "/").status() == 200, "RECORD rejected");
  control.requestPlist("POST", "/command",
                       {{"type", "modesChanged"}, {"params", modes()}});
  uint64_t videoId = integer(random(8), 0, 8) & INT64_MAX;
  auto v = control.requestPlist(
      "SETUP", "/",
      {{"streams", Json::array({{{"type", 110},
                                 {"streamConnectionID", videoId},
                                 {"uuid", displayUuid},
                                 {"latencyMs", 25}}})}});
  int videoPort = v.at("streams").at(0).at("dataPort").get<int>();
  videoKey_ = hkdf(secret, "DataStream-Salt" + std::to_string(videoId),
                   "DataStream-Output-Encryption-Key");
  videoFd_ = net_.tcp(host_, videoPort);
  uint64_t audioId = integer(random(8), 0, 8) & INT64_MAX;
  auto a = control.requestPlist(
      "SETUP", "rtsp://" + host_ + ":" + std::to_string(port_) + "/",
      {{"streams", Json::array({{{"type", 100},
                                 {"streamConnectionID", audioId},
                                 {"audioFormat", 32768},
                                 {"audioType", "media"},
                                 {"audioLatencyMs", 250},
                                 {"input", false},
                                 {"supportsRTPPacketRedundancy", false},
                                 {"spf", 352}}})}});
  auto stream = a.at("streams").at(0);
  audioFd_ = net_.udp(host_, stream.at("dataPort").get<int>());
  int audioControl = stream.value("controlPort", 0);
  if (audioControl > 0)
    syncFd_ = net_.udp(host_, audioControl);
  audioKey_ = hkdf(secret, "DataStream-Salt" + std::to_string(audioId),
                   "DataStream-Output-Encryption-Key");
  worker([this] { audioLoop(); });
  if (androidAuto_) {
    state("androidauto", "CarPlay ready. Connecting to Android Auto");
    worker([this] { androidAuto(); });
  } else if (carlife_) {
    state(localCarLife_ ? "carlife" : "carplus", localCarLife_
        ? "CarPlay ready. Enable wireless connection in your phone's car app" : "CarPlay ready. Opening OPPO Car+");
    worker([this] { carlifeRun(); });
  } else {
    state("carwith", "CarPlay ready. Opening CarWith");
    worker([this] { carwith(); });
  }
  int keep = root.value("keepAlivePort", 0);
  int keepFd = keep > 0 ? net_.udp(host_, keep) : -1;
  uint64_t previous = 0, previousBytes = 0;
  int ticks = 0;
  while (!net_.stopped) {
    auto start = nowUs();
    if (lifeStarted_ && forceKeyframe_.exchange(false)) {
      if (androidAuto_) androidAuto_->requestKeyframe();
      else if (carlife_) carlife_->requestKeyframe();
      else sendCommand(0x1800b);
    }
    check(control.request("POST", "/feedback").status() == 200,
          "feedback rejected");
    screenKeepalive();
    if (keepFd >= 0 && ticks % 5 == 0)
      net_.datagram(keepFd, random(4));
    uint64_t count = videoFrames_, size = videoBytes_;
    Json stats = {{"fps", count - previous},
                  {"frames", count},
                  {"kbps", (size - previousBytes) * 8 / 1000},
                  {"audioPackets", audioPackets_.load()},
                  {"audioInputPackets", audioInputPackets_.load()},
                  {"audioStarvedPackets", audioStarvedPackets_.load()},
                  {"audioLatePackets", audioLatePackets_.load()},
                  {"audioSkippedPackets", audioSkippedPackets_.load()},
                  {"audioRetransmits", 0},
                  {"audioSourceLevel", audioSourceLevel_.load()},
                  {"audioOwned", audioOwned_.load()},
                  {"touches", touches_.load()},
                  {"width", width_.load()},
                  {"height", height_.load()}};
    stats["videoRelayUs"] = count ? videoWorkUs_.load() / count : 0;
    stats["source"] = androidAuto_ ? "androidauto" : localCarLife_ ? "carlife" : carlife_ ? "carplus" : "carwith";
    stats["udpDrops"] = net_.udpDrops.load();
    stats["lastUdpError"] = net_.lastUdpError.load();
    state("stats", stats.dump());
    previous = count;
    previousBytes = size;
    ++ticks;
    while (!net_.stopped && nowUs() - start < 1000000)
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}
void Engine::carlifeRun() {
  std::array<int, 6> fds{};
  fds.fill(-1);
  int offset = 0;
  const auto deadline = nowUs() + (localCarLife_ ? 90000000 : 25000000);
  while (!net_.stopped && nowUs() < deadline && fds[0] < 0) {
    // OPPO exposes wireless or local/USB CarLife ports depending on the ROM.
    for (int base : {7240, 7200}) {
      if (localCarLife_ && base != 7240) continue;
      try {
        fds[0] = net_.tcp("127.0.0.1", base, 500);
        offset = base - 7240;
        break;
      } catch (const std::exception &) { if (net_.stopped) throw; }
    }
    if (fds[0] < 0) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  check(fds[0] >= 0, localCarLife_
      ? "CarLife wireless connection is not enabled. Follow the CarLife setup guide, then reopen CarPlay on your receiver"
      : "OPPO Car+ is not ready. Complete Car+ setup and allow background activity launches");
  if (localCarLife_) state("carlife_handshake", "CarLife found. Negotiating video");
  const std::array<int, 6> ports{7240, 8240, 9240, 9241, 9242, 9340};
  for (size_t i = 1; i < fds.size(); ++i) {
    try { fds[i] = net_.tcp("127.0.0.1", ports[i] + offset); }
    catch (const std::exception &) {
      // TTS and voice uplink are not exposed by every local engine.
      if (net_.stopped || !localCarLife_) throw;
      if (i != 3 && i != 4) throw std::runtime_error(
          "CarLife is not ready. Reopen wireless connection in the original car app and try again");
    }
  }
  // The reference opens DATA too; this extension channel is optional for media/touch.
  if (localCarLife_) {
    try { net_.tcp("127.0.0.1", 9440, 500); }
    catch (const std::exception &) { if (net_.stopped) throw; }
  }
  canvasW_ = width_;
  canvasH_ = height_;
  auto &source = *carlife_;
  source.write = [this, fds](int channel, View frame) {
    if (!net_.stopped) net_.write(fds.at(channel), frame);
  };
  source.dimensions = [this](int width, int height) {
    std::lock_guard lock(touchMutex_);
    if (!localCarLife_ && touchDown_ && (width != width_ || height != height_)) {
      carlife_->touch(1, lastX_, lastY_);
      touchDown_ = false;
    }
    width_ = width;
    height_ = height;
    lifeStarted_ = true;
    if (localCarLife_ && videoFrames_ == 0) state("carlife_video", "CarLife negotiated. Waiting for the car app's video");
  };
  source.video = [this](View data) {
    auto before = videoFrames_.load();
    video(data);
    if (!before && videoFrames_ > 0) state("connected", localCarLife_
        ? "CarLife is streaming to CarPlay" : "OPPO Car+ is streaming to CarPlay");
  };
  source.audio = [this](View pcm, int rate, int channels, bool tts) {
    audioInput(pcm, rate, channels, tts);
  };
  source.audioStop = [this](bool tts) {
    std::lock_guard lock(audioMutex_);
    (tts ? tts_ : media_).clear();
  };
  source.connected = [] {}; // Readiness is published only after a frame is relayed above.
  std::vector<std::thread> children;
  auto child = [&](std::function<void()> work) {
    children.emplace_back([this, work = std::move(work)] {
      try { work(); }
      catch (const std::exception &e) {
        if (!net_.stopped) { state("error", e.what()); net_.stop(); }
      }
    });
  };
  try {
    source.start(width_, height_, device_);
    for (int channel = 1; channel <= 4; ++channel) {
      if (fds[channel] < 0) continue;
      child([this, fds, channel] {
        while (!net_.stopped) {
          auto header = net_.exact(fds[channel], 12, 86400000);
          auto size = integer(header, 0, 4);
          check(size <= 4 * 1024 * 1024, "CarLife media packet limit");
          auto payload = net_.exact(fds[channel], size, 86400000);
          carlife_->media(channel, integer(header, 8, 4), payload);
        }
      });
    }
    child([this] {
      const auto firstFrameDeadline = nowUs() + 30000000;
      while (!net_.stopped) {
        check(!localCarLife_ || videoFrames_ > 0 || nowUs() < firstFrameDeadline,
            "No CarLife video received. Enable wireless connection in the original car app, keep it running and try again");
        carlife_->heartbeat();
        for (int i = 0; i < 10 && !net_.stopped; ++i)
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
    });
    while (!net_.stopped) {
      auto header = net_.exact(fds[0], 8, 86400000);
      auto payload = net_.exact(fds[0], integer(header, 0, 2), 86400000);
      source.command(integer(header, 4, 4), payload);
    }
  } catch (const std::exception &e) {
    if (!net_.stopped) state("error", e.what());
    net_.stop();
    for (auto &thread : children) thread.join();
    throw;
  }
  for (auto &thread : children) thread.join();
}
void Engine::androidAuto() {
  int fd;
  try { fd = net_.tcp("127.0.0.1", 5277, 3000); }
  catch (const std::exception &) {
    throw std::runtime_error("Start the head unit server in Android Auto developer settings, then try again");
  }
  auto &source = *androidAuto_;
  source.write = [this, fd](View b) { net_.write(fd, b); };
  source.video = [this](View b) { video(b); };
  source.audio = [this](View b, int rate, int channels, int channel) {
    audioInput(b, rate, channels, channel != 6);
  };
  source.audioStop = [this](int channel) {
    std::lock_guard lock(audioMutex_);
    (channel == 6 ? media_ : tts_).clear();
  };
  source.connected = [this] {
    lifeStarted_ = true;
    state("connected", "Android Auto is streaming to CarPlay");
  };
  source.start();
  const auto deadline = nowUs() + 15000000;
  auto lastInput = nowUs();
  while (!net_.stopped) {
    source.drain();
    check(source.authenticated() || nowUs() < deadline, "Android Auto handshake timed out");
    check(nowUs() - lastInput < 15000000, "Android Auto data timed out");
    pollfd p{fd, POLLIN, 0};
    int ready = poll(&p, 1, 20);
    if (ready < 0 && errno == EINTR) continue;
    check(ready >= 0, "AAP socket poll");
    if (ready > 0) {
      source.feed(net_.read(fd));
      lastInput = nowUs();
    }
  }
}
static Bytes screenHeader(size_t size, int opcode, uint64_t pts = 0) {
  Bytes h(128);
  put(h, 0, size, 4, true);
  h[4] = opcode;
  put(h, 8, ntp(pts), 8, true);
  return h;
}
void Engine::video(View access) {
  if (capture_ && captured_ + access.size() <= 8 * 1024 * 1024) {
    check(std::fwrite(access.data(), 1, access.size(), capture_.get()) == access.size(),
          "debug video capture write");
    std::fflush(capture_.get());
    captured_ += access.size();
  }
  const auto started = nowUs();
  auto units = nals(access);
  bool key = false;
  Bytes s, p, payload;
  for (auto &n : units) {
    int t = n[0] & 31;
    if (t == 7)
      s = n;
    else if (t == 8)
      p = n;
    else {
      if (t == 5)
        key = true;
      number(payload, n.size(), 4);
      append(payload, n);
    }
  }
  if (localCarLife_ && !s.empty()) {
    auto [w, h] = h264Dimensions(s);
    if (w && h) { width_ = w; height_ = h; }
  }
  std::lock_guard l(screenMutex_);
  if (!screenOwned_) {
    waitingIdr_ = true;
    return;
  }
  if (!s.empty() && !p.empty() && (!configSent_ || sps_ != s || pps_ != p)) {
    sps_ = s;
    pps_ = p;
    auto config = avcc(s, p);
    auto h = screenHeader(config.size(), 1);
    h[6] = 4;
    float w = width_, height = height_;
    uint32_t bits;
    memcpy(&bits, &w, 4);
    put(h, 16, bits, 4, true);
    memcpy(&bits, &height, 4);
    put(h, 20, bits, 4, true);
    net_.write(videoFd_, cat({h, config}));
    configSent_ = true;
    waitingIdr_ = true;
    log("video config " + std::to_string(width_) + "x" +
        std::to_string(height_));
  }
  if (!configSent_ || (waitingIdr_ && !key) || payload.empty())
    return;
  waitingIdr_ = false;
  auto h = screenHeader(payload.size() + 16, 0, nowUs());
  auto encrypted = seal(videoKey_, nonce(screenCounter_++), payload, h);
  net_.write(videoFd_, cat({h, encrypted}));
  videoFrames_++;
  videoWorkUs_ += nowUs() - started;
  videoBytes_ += payload.size();
}
void Engine::screenKeepalive() {
  std::lock_guard l(screenMutex_);
  net_.write(videoFd_, screenHeader(0, 2));
}
void Engine::audioInput(View pcm, int rate, int channels, bool tts) {
  check(rate >= 8000 && rate <= 96000 && (channels == 1 || channels == 2),
        "PCM input format");
  size_t frames = pcm.size() / (2 * channels);
  if (!frames)
    return;
  std::deque<int16_t> samples;
  size_t output = frames * 48000 / rate;
  int peak = 0;
  for (size_t i = 0; i < output; i++) {
    double pos = double(i) * rate / 48000;
    size_t left = std::min(size_t(pos), frames - 1),
           right = std::min(left + 1, frames - 1);
    double frac = pos - left;
    for (int ch = 0; ch < 2; ch++) {
      int c = channels == 1 ? 0 : ch;
      int16_t a = int16_t(integer(pcm, (left * channels + c) * 2, 2, true)),
              b = int16_t(integer(pcm, (right * channels + c) * 2, 2, true));
      int16_t sample = int16_t(a + (b - a) * frac);
      peak = std::max(peak, std::abs(int(sample)));
      samples.push_back(sample);
    }
  }
  std::lock_guard l(audioMutex_);
  auto &q = tts ? tts_ : media_;
  while (q.size() + samples.size() > 96000 && !q.empty())
    q.pop_front();
  q.insert(q.end(), samples.begin(), samples.end());
  audioInputPackets_++;
  if (!tts) {
    lastMediaInputUs_ = nowUs();
    audioSourceLevel_ = peak;
  }
}
void Engine::audioLoop() {
  mediaThread("CPW-audio", -16);
  uint16_t sequence = 0, syncSequence = 0;
  uint64_t counter = 0, lastSync = 0;
  AudioPacketClock clock(nowUs());
  while (!net_.stopped) {
    const auto now = nowUs();
    if (now > clock.deadline() + 10000) audioLatePackets_++;
    const auto skipped = clock.prepare(now);
    audioSkippedPackets_ += skipped;
    const auto timestamp = clock.timestamp();
    Bytes pcm;
    {
      std::lock_guard l(audioMutex_);
      if (skipped) {
        for (auto *queue : {&media_, &tts_}) {
          const auto stale = std::min<uint64_t>(skipped * 704, queue->size());
          queue->erase(queue->begin(), queue->begin() + stale);
        }
      }
      // Exclude normal silence after a stopped source from starvation diagnostics.
      auto lastInput = lastMediaInputUs_.load();
      if (lastInput && nowUs() - lastInput < 100000 && media_.size() < 704)
        audioStarvedPackets_++;
      bool speaking = !tts_.empty();
      for (size_t i = 0; i < 704; i++) {
        int a = 0, b = 0;
        if (!media_.empty()) {
          a = media_.front();
          media_.pop_front();
        }
        if (!tts_.empty()) {
          b = tts_.front();
          tts_.pop_front();
        }
        int sample =
            std::clamp(int(a * (speaking ? 0.25 : 1)) + b, -32768, 32767);
        number(pcm, uint16_t(audioOwned_ ? sample : 0), 2);
      }
    }
    Bytes header(12);
    header[0] = 0x80;
    header[1] = 100 | (sequence == 0 ? 128 : 0);
    put(header, 2, sequence++, 2);
    put(header, 4, timestamp, 4);
    auto body =
        seal(audioKey_, nonce(counter), pcm, View(header).subspan(4, 8));
    Bytes packet = cat({header, body});
    number(packet, counter++, 8, true);
    net_.datagram(audioFd_, packet);
    audioPackets_++;
    if (syncFd_ >= 0 && nowUs() - lastSync >= 1000000) {
      lastSync = nowUs();
      Bytes sync(20);
      sync[0] = syncSequence == 0 ? 0x90 : 0x80;
      sync[1] = 0xd4;
      put(sync, 2, syncSequence++, 2);
      put(sync, 4, timestamp, 4);
      put(sync, 8, ntp(nowUs()), 8);
      put(sync, 16, timestamp + 352, 4);
      net_.datagram(syncFd_, sync);
    }
    clock.advance();
    while (!net_.stopped) {
      const auto current = nowUs(), deadline = clock.deadline();
      if (current >= deadline) break;
      std::this_thread::sleep_for(std::chrono::microseconds(
          deadline - current));
    }
  }
}
} // namespace cpw

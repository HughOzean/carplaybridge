#include "engine.h"
#include "thread_priority.h"
#include <algorithm>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
namespace cpw {
Bytes Engine::content(View b, bool encrypt) {
  std::lock_guard l(cipherMutex_);
  return aes(seed_, b, encrypt);
}
void Engine::sendCommand(uint32_t kind, View body) {
  std::lock_guard l(commandMutex_);
  if (cmdFd_ < 0 || net_.stopped)
    return;
  auto encrypted = content(body, true);
  check(encrypted.size() <= 65535, "CarWith CMD size");
  Bytes frame;
  number(frame, encrypted.size(), 2);
  number(frame, 0, 2);
  number(frame, kind, 4);
  append(frame, encrypted);
  net_.write(cmdFd_, frame);
}
void Engine::carwith() {
  int cmd = -1;
  auto deadline = nowUs() + 25000000;
  while (!net_.stopped && nowUs() < deadline) {
    try {
      cmd = net_.tcp("127.0.0.1", 7240, 1000);
      break;
    } catch (const std::exception &) {
      if (net_.stopped)
        throw;
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  }
  check(cmd >= 0, "CarWith is not ready. Allow background activity launches and try again");
  cmdFd_ = cmd;
  int video = net_.tcp("127.0.0.1", 8240), media = net_.tcp("127.0.0.1", 9240),
      tts = net_.tcp("127.0.0.1", 9241), vr = net_.tcp("127.0.0.1", 9242);
  ctrlFd_ = net_.tcp("127.0.0.1", 9340);
  int data = net_.tcp("127.0.0.1", 9440);
  std::vector<std::thread> children;
  auto child = [&](std::function<void()> f) {
    children.emplace_back([this, f = std::move(f)] {
      try {
        f();
      } catch (const std::exception &e) {
        if (!net_.stopped) {
          state("error", e.what());
          net_.stop();
        }
      }
    });
  };
  child([=, this] { carwithMedia(video, 1); });
  child([=, this] { carwithMedia(media, 2); });
  child([=, this] { carwithMedia(tts, 3); });
  for (int fd : {vr, data})
    child([=, this] {
      while (!net_.stopped)
        net_.read(fd, 65536, 86400000);
    });
  try {
    carwithCommand();
  } catch (...) {
    net_.stop();
    for (auto &t : children)
      t.join();
    throw;
  }
  net_.stop();
  for (auto &t : children)
    t.join();
}
void Engine::carwithCommand() {
  std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> rsa(nullptr,
                                                          EVP_PKEY_free);
  std::string challenge = "2.0;" + hex(random(16)), brand, model, sdk;
  bool matched = false, info = false, proof = false, admitted = false,
       featuresRequested = false, featuresSent = false, ready = false,
       init = false;
  Bytes version;
  pbInt(version, 1, 4);
  pbInt(version, 2, 1);
  sendCommand(0x18001, version);
  while (!net_.stopped) {
    auto h = net_.exact(cmdFd_, 8, 86400000);
    size_t length = integer(h, 0, 2);
    uint32_t kind = integer(h, 4, 4);
    auto body = content(net_.exact(cmdFd_, length), false);
    auto fields = protobuf(body);
    log("CarWith CMD RX " + std::to_string(kind) +
        " bytes=" + std::to_string(body.size()));
    switch (kind) {
    case 0x10002: {
      check(!matched && pbNumber(fields, 1) == 1,
            "CarWith protocol version rejected");
      matched = true;
      Bytes stats;
      pbBytes(stats, 1, bytes("playbridge"));
      pbBytes(stats, 2, bytes("4.0.0"));
      pbInt(stats, 3, 16);
      pbBytes(stats, 4, bytes("20352101"));
      for (int f : {5, 6, 7})
        pbInt(stats, f, 0);
      sendCommand(0x18027, stats);
      break;
    }
    case 0x10004: {
      check(matched && !info, "CarWith device info order");
      brand = text(fields.at(4));
      model = text(fields.at(14));
      sdk = text(fields.at(20));
      check(!brand.empty() && !model.empty() && !sdk.empty(),
            "CarWith device info incomplete");
      info = true;
      Bytes hu;
      for (auto [f, v] : std::initializer_list<std::pair<int, std::string>>{
               {1, "Android"},
               {13, "PlayBridge"},
               {14, "PlayBridge HU"},
               {19, "14"},
               {23, device_},
               {24, "PlayBridge"}})
        pbBytes(hu, f, bytes(v));
      sendCommand(0x18003, hu);
      Bytes request;
      pbBytes(request, 1, bytes(challenge));
      sendCommand(0x18048, request);
      break;
    }
    case 0x10049: {
      check(info && !proof, "CarWith proof order");
      auto expected = hex(hash(
          bytes("CARLIFE" + brand + model + sdk + challenge.substr(4)), "MD5"));
      check(text(fields.at(1)) == expected, "CarWith challenge proof failed");
      proof = true;
      Bytes result;
      pbInt(result, 1, 1);
      sendCommand(0x1804a, result);
      break;
    }
    case 0x1004b: {
      check(info && !admitted && pbNumber(fields, 1) == 1,
            "CarWith admission rejected");
      admitted = true;
      sendCommand(0x1804c);
      break;
    }
    case 0x10051: {
      check(info, "CarWith feature request order");
      featuresRequested = true;
      break;
    }
    case 0x1006a: {
      check(featuresSent && !rsa, "CarWith RSA request order");
      auto c = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>(
          EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
      EVP_PKEY *p = nullptr;
      check(c && EVP_PKEY_keygen_init(c.get()) > 0 &&
                EVP_PKEY_CTX_set_rsa_keygen_bits(c.get(), 2048) > 0 &&
                EVP_PKEY_keygen(c.get(), &p) > 0,
            "CarWith RSA key generation");
      rsa.reset(p);
      int size = i2d_PUBKEY(rsa.get(), nullptr);
      check(size > 0, "CarWith RSA public DER");
      Bytes der(size);
      auto out = der.data();
      check(i2d_PUBKEY(rsa.get(), &out) == size, "CarWith RSA DER encoding");
      Bytes response;
      pbBytes(response, 1, bytes(base64(der)));
      sendCommand(0x1806b, response);
      break;
    }
    case 0x1006c: {
      check(bool(rsa), "CarWith seed before RSA");
      auto encrypted = unbase64(text(fields.at(1)));
      auto c = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>(
          EVP_PKEY_CTX_new(rsa.get(), nullptr), EVP_PKEY_CTX_free);
      check(c && EVP_PKEY_decrypt_init(c.get()) > 0 &&
                EVP_PKEY_CTX_set_rsa_padding(c.get(), RSA_PKCS1_PADDING) > 0,
            "CarWith RSA decrypt init");
      size_t size = 0;
      check(EVP_PKEY_decrypt(c.get(), nullptr, &size, encrypted.data(),
                             encrypted.size()) > 0,
            "CarWith seed size");
      Bytes seed(size);
      check(EVP_PKEY_decrypt(c.get(), seed.data(), &size, encrypted.data(),
                             encrypted.size()) > 0,
            "CarWith seed decrypt");
      seed.resize(size);
      check(size == 16 || size == 24 || size == 32, "CarWith AES key length");
      {
        std::lock_guard l(cipherMutex_);
        check(seed_.empty(), "CarWith duplicate seed");
        seed_ = seed;
      }
      sendCommand(0x1806d);
      break;
    }
    case 0x1006e: {
      check(!ready && body.empty(), "CarWith encryption ready order");
      {
        std::lock_guard l(cipherMutex_);
        check(!seed_.empty(), "CarWith missing AES seed");
      }
      ready = true;
      break;
    }
    case 0x10008: {
      check(init && !lifeStarted_, "CarWith video init order");
      int w = pbNumber(fields, 1), h = pbNumber(fields, 2);
      check(w >= 2 && h >= 2 && w <= 4096 && h <= 4096,
            "CarWith invalid dimensions");
      width_ = w;
      height_ = h;
      lifeStarted_ = true;
      sendCommand(0x18009);
      state("connected", "CarWith connected · " + std::to_string(w) + " × " +
                             std::to_string(h));
      break;
    }
    case 0x10018:
    case 0x1001b:
      if (matched)
        sendCommand(0x18025);
      break;
    case 0x10059:
      throw std::runtime_error("CarWith exited");
    default:
      break;
    }
    if (proof && featuresRequested && !featuresSent) {
      featuresSent = true;
      Bytes entry, feature;
      pbBytes(entry, 1, bytes("CONTENT_ENCRYPTION"));
      pbInt(entry, 2, 1);
      pbInt(feature, 1, 1);
      pbBytes(feature, 2, entry);
      sendCommand(0x18052, feature);
    }
    if (proof && admitted && ready && !init) {
      init = true;
      Bytes request;
      pbInt(request, 1, width_);
      pbInt(request, 2, height_);
      pbInt(request, 3, 60);
      sendCommand(0x18007, request);
    }
  }
}
void Engine::carwithMedia(int fd, int channel) {
  mediaThread(channel == 1 ? "CPW-video" : "CPW-audio-in", channel == 1 ? -4 : -16);
  VideoParser parser;
  int rate = 48000, channels = 2;
  while (!net_.stopped) {
    auto h = net_.exact(fd, 12, 86400000);
    size_t n = integer(h, 0, 4);
    check(n <= 4 * 1024 * 1024, "CarWith media packet limit");
    uint32_t type = integer(h, 8, 4);
    auto payload = net_.exact(fd, n);
    if (channel == 1 && type == 0x20001 && !lifeStarted_)
      continue;
    bool rawPcm = channel == 2 && type == 0x30006;
    if (!rawPcm)
      payload = content(payload, false);
    if (channel == 1) {
      if (type == 0x20001)
        for (auto &access : parser.push(payload))
          video(access);
      continue;
    }
    if (type == 0x30001 || type == 0x40001) {
      auto f = protobuf(payload);
      rate = pbNumber(f, 1, 44100);
      int c = pbNumber(f, 2, 2);
      channels = (c == 1 || c == 4 || c == 16) ? 1 : 2;
      check(rate >= 8000 && rate <= 96000, "CarWith audio sample rate");
      log("CarWith PCM " + std::to_string(rate) + "Hz " +
          std::to_string(channels) + "ch");
    } else if (type == 0x30006 || type == 0x40003)
      audioInput(payload, rate, channels, channel == 3);
    else if (type == 0x30002 || type == 0x40002) {
      std::lock_guard l(audioMutex_);
      (channel == 3 ? tts_ : media_).clear();
    }
  }
}
void Engine::touch(View r) {
  if (!lifeStarted_ || r.size() < 5)
    return;
  bool pressed;
  unsigned x, y;
  if (r.size() >= 6 && r.size() % 6 == 0) {
    View finger = r.first(6);
    for (size_t p = 0; p < r.size(); p += 6)
      if (r[p + 1] & 1) {
        finger = r.subspan(p, 6);
        break;
      }
    pressed = finger[1] & 1;
    x = integer(finger, 2, 2, true);
    y = integer(finger, 4, 2, true);
  } else {
    pressed = r[0] & 1;
    x = integer(r, 1, 2, true);
    y = integer(r, 3, 2, true);
  }
  std::lock_guard l(touchMutex_);
  unsigned type;
  if (pressed) {
    type = touchDown_ ? 0x68004 : 0x68002;
    int touchW = localCarLife_ ? canvasW_ : width_.load();
    int touchH = localCarLife_ ? canvasH_ : height_.load();
    lastX_ = std::clamp<int>(uint64_t(x) * touchW / displayW_, 0, touchW - 1);
    lastY_ = std::clamp<int>(uint64_t(y) * touchH / displayH_, 0, touchH - 1);
  } else {
    if (!touchDown_)
      return;
    type = 0x68003;
  }
  touchDown_ = pressed;
  if (androidAuto_) {
    androidAuto_->touch(nowUs() * 1000, pressed ? type == 0x68002 ? 0 : 2 : 1,
                        lastX_, lastY_);
    touches_++;
    return;
  }
  if (carlife_) {
    carlife_->touch(pressed ? type == 0x68002 ? 0 : 2 : 1, lastX_, lastY_);
    touches_++;
    return;
  }
  Bytes b;
  pbInt(b, 1, lastX_);
  pbInt(b, 2, lastY_);
  auto payload = content(b, true);
  Bytes frame;
  number(frame, payload.size(), 2);
  number(frame, 0, 2);
  number(frame, type, 4);
  append(frame, payload);
  net_.write(ctrlFd_, frame);
  touches_++;
}
} // namespace cpw

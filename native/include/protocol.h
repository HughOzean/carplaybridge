#pragma once
#include "json_value.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace cpw {
using Bytes = std::vector<uint8_t>;
using View = std::span<const uint8_t>;
inline Bytes bytes(std::string_view s) { return Bytes(s.begin(), s.end()); }
inline std::string text(View b) { return {b.begin(), b.end()}; }
inline void append(Bytes &a, View b) { a.insert(a.end(), b.begin(), b.end()); }
inline Bytes cat(std::initializer_list<View> parts) {
  Bytes b;
  for (auto p : parts)
    append(b, p);
  return b;
}
inline void check(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}
uint64_t integer(View data, size_t offset, size_t size, bool little = false);
void number(Bytes &data, uint64_t value, size_t size, bool little = false);
void put(Bytes &data, size_t offset, uint64_t value, size_t size,
         bool little = false);
uint64_t nowUs();
uint64_t ntp(uint64_t micros);
void log(const std::string &message);
Bytes plist(const Json &value);
Json unplist(View data);
Bytes random(size_t count);
Bytes hash(View input, const char *algorithm = "SHA512");
Bytes hkdf(View input, std::string_view salt, std::string_view info);
Bytes nonce(uint64_t counter);
Bytes label(std::string_view value);
Bytes seal(View key, View iv, View plain, View aad = {});
Bytes open(View key, View iv, View encrypted, View aad = {});
Bytes publicKey(View key, const char *kind);
Bytes sharedKey(View privateKey, View peer);
Bytes sign(View key, View message);
bool verify(View key, View message, View signature);
Bytes aes(View key, View input, bool encrypt);
std::string hex(View value);
Bytes unhex(std::string_view value);
std::string uuid();
std::string base64(View b);
Bytes unbase64(std::string_view b);
using Fields = std::map<int, Bytes>;
Bytes tlv(const Fields &fields);
Fields untlv(View data);
void pbInt(Bytes &data, unsigned field, uint64_t value);
void pbBytes(Bytes &data, unsigned field, View value);
Fields protobuf(View data);
uint64_t pbNumber(const Fields &fields, int key, uint64_t fallback = 0);

// Session owns descriptors until every worker joins. Cancellation only
// shutdowns descriptors, so a worker cannot accidentally use a recycled
// descriptor number.
class Network {
  std::mutex mutex_;
  std::vector<int> sockets_;

public:
  std::atomic<bool> stopped{false};
  std::atomic<uint64_t> udpDrops{0};
  std::atomic<int> lastUdpError{0};
  ~Network();
  int tcp(const std::string &host, int port, int timeoutMs = 5000);
  int udp(const std::string &host = "", int port = 0);
  int localPort(int fd);
  void stop();
  void write(int fd, View data);
  Bytes read(int fd, size_t count = 65536, int timeoutMs = 15000);
  Bytes exact(int fd, size_t count, int timeoutMs = 15000);
  bool datagram(int fd, View data);
};
struct Message {
  std::string line;
  std::map<std::string, std::string> headers;
  Bytes body;
  int status() const;
};
class Channel {
  Network &net_;
  int fd_;
  unsigned sequence_ = 0;
  Bytes pending_, encrypted_, readKey_, writeKey_;
  uint64_t readCounter_ = 0, writeCounter_ = 0;
  void write(View data);

public:
  std::function<Json(const Json &)> command;
  Channel(Network &net, int fd) : net_(net), fd_(fd) {}
  void encryption(Bytes readKey, Bytes writeKey);
  Message receive(int timeoutMs = 15000);
  void reply(const Message &request, const Json &body = Json::object());
  void dispatch(const Message &message);
  Message request(const std::string &method, const std::string &path,
                  View body = {},
                  const std::string &type = "application/x-apple-binary-plist");
  Json requestPlist(const std::string &method, const std::string &path,
                    const Json &value);
};
struct Pairing {
  Bytes secret, peerPublic;
};
Pairing pair(Channel &channel, const std::string &directory);

class VideoParser {
  Bytes pending_, sps_, pps_;
  std::vector<Bytes> nals_;
  bool picture_ = false, idr_ = false;
  bool boundary(View nal) const;
  void consume(Bytes nal, std::vector<Bytes> &output);
  void flush(std::vector<Bytes> &output);

public:
  std::vector<Bytes> push(View data);
};
std::vector<Bytes> nals(View data);
std::pair<int, int> h264Dimensions(View sps); // {0,0} for truncated/unsupported SPS.
Bytes avcc(View sps, View pps);
} // namespace cpw

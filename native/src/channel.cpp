#include "protocol.h"
#include <algorithm>
namespace cpw {
static std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return s;
}
int Message::status() const {
  auto p = line.find(' ');
  return p == std::string::npos ? 0 : std::atoi(line.c_str() + p + 1);
}
void Channel::encryption(Bytes r, Bytes w) {
  check(r.size() == 32 && w.size() == 32, "control keys");
  check(pending_.empty() && encrypted_.empty(),
        "unexpected buffered pairing data");
  readKey_ = std::move(r);
  writeKey_ = std::move(w);
  readCounter_ = writeCounter_ = 0;
}
void Channel::write(View b) {
  if (writeKey_.empty()) {
    net_.write(fd_, b);
    return;
  }
  for (size_t p = 0; p < b.size();) {
    size_t n = std::min(size_t(0x4000), b.size() - p);
    Bytes aad;
    number(aad, n, 2, true);
    auto encrypted =
        seal(writeKey_, nonce(writeCounter_++), b.subspan(p, n), aad);
    net_.write(fd_, cat({aad, encrypted}));
    p += n;
  }
}
Message Channel::receive(int timeoutMs) {
  for (;;) {
    auto end = std::search(pending_.begin(), pending_.end(),
                           std::begin("\r\n\r\n"), std::end("\r\n\r\n") - 1);
    if (end != pending_.end()) {
      size_t headerSize = end - pending_.begin() + 4;
      check(headerSize <= 65536, "RTSP header too large");
      std::string header(pending_.begin(), end);
      Message m;
      size_t p = header.find("\r\n");
      m.line = header.substr(0, p);
      while (p != std::string::npos) {
        size_t start = p + 2;
        p = header.find("\r\n", start);
        auto line =
            header.substr(start, p == std::string::npos ? p : p - start);
        auto colon = line.find(':');
        if (colon == std::string::npos)
          continue;
        auto value = line.substr(colon + 1);
        value.erase(0, value.find_first_not_of(' '));
        m.headers[lower(line.substr(0, colon))] = value;
      }
      size_t length = 0;
      if (m.headers.contains("content-length")) {
        auto value = m.headers.at("content-length");
        check(!value.empty() && value.size() < 10 &&
                  std::all_of(value.begin(), value.end(),
                              [](unsigned char c) { return std::isdigit(c); }),
              "RTSP content length");
        length = std::stoull(value);
      }
      check(length <= 8 * 1024 * 1024, "RTSP body too large");
      if (pending_.size() >= headerSize + length) {
        m.body = Bytes(pending_.begin() + headerSize,
                       pending_.begin() + headerSize + length);
        pending_.erase(pending_.begin(),
                       pending_.begin() + headerSize + length);
        return m;
      }
    } else
      check(pending_.size() <= 65536, "RTSP header limit");
    auto chunk = net_.read(fd_, 65536, timeoutMs);
    if (readKey_.empty())
      append(pending_, chunk);
    else {
      append(encrypted_, chunk);
      while (encrypted_.size() >= 2) {
        size_t n = integer(encrypted_, 0, 2, true);
        check(n > 0 && n <= 0x4000, "control record size");
        if (encrypted_.size() < n + 18)
          break;
        auto plain = open(readKey_, nonce(readCounter_++),
                          View(encrypted_).subspan(2, n + 16),
                          View(encrypted_).first(2));
        append(pending_, plain);
        encrypted_.erase(encrypted_.begin(), encrypted_.begin() + n + 18);
      }
    }
  }
}
void Channel::reply(const Message &m, const Json &value) {
  Bytes body = value.is_null() ? Bytes{} : plist(value);
  std::string h =
      "RTSP/1.0 200 OK\r\nCSeq: " +
      (m.headers.contains("cseq") ? m.headers.at("cseq") : "0") +
      "\r\nContent-Type: application/x-apple-binary-plist\r\nContent-Length: " +
      std::to_string(body.size()) + "\r\n\r\n";
  write(cat({bytes(h), body}));
}
void Channel::dispatch(const Message &m) {
  Json response = Json::object();
  if (!m.body.empty() && command)
    response = command(unplist(m.body));
  reply(m, response);
}
Message Channel::request(const std::string &method, const std::string &path,
                         View body, const std::string &type) {
  auto sequence = ++sequence_;
  std::string h =
      method + " " + path + " RTSP/1.0\r\nCSeq: " + std::to_string(sequence) +
      "\r\nUser-Agent: AirPlay/566.25.21 PlayBridge/0.1\r\nContent-Type: " +
      type + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n";
  write(cat({bytes(h), body}));
  for (;;) {
    auto m = receive();
    if (m.line.starts_with("RTSP/") || m.line.starts_with("HTTP/")) {
      check(!m.headers.contains("cseq") ||
                m.headers.at("cseq") == std::to_string(sequence),
            "RTSP response sequence");
      return m;
    }
    dispatch(m);
  }
}
Json Channel::requestPlist(const std::string &method, const std::string &path,
                           const Json &value) {
  auto b = plist(value);
  auto m = request(method, path, b);
  if (m.status() != 200)
    throw std::runtime_error(method + " " + path + " rejected: " + m.line);
  return m.body.empty() ? Json::object() : unplist(m.body);
}
} // namespace cpw

#include "bootstrap.h"
#include <algorithm>
#include <ctime>
namespace cpw {
using iap2::Parameter;
static bool ipv4(std::string_view value) {
  size_t position = 0;
  for (int part = 0; part < 4; ++part) {
    unsigned number = 0, digits = 0;
    while (position < value.size() && value[position] >= '0' &&
           value[position] <= '9') {
      number = number * 10 + unsigned(value[position++] - '0');
      if (++digits > 3 || number > 255)
        return false;
    }
    if (!digits)
      return false;
    if (part < 3 && (position == value.size() || value[position++] != '.'))
      return false;
  }
  return position == value.size();
}
static Bytes terminated(const std::string &s) {
  auto b = bytes(s);
  b.push_back(0);
  return b;
}
static std::string stringField(const Bytes &b) {
  auto end = std::find(b.begin(), b.end(), 0);
  return std::string(b.begin(), end);
}
static Bytes field(const std::vector<Parameter> &p, int id) {
  for (auto &v : p)
    if (v.id == id)
      return v.value;
  return {};
}
static uint64_t fieldNumber(const std::vector<Parameter> &p, int id) {
  auto b = field(p, id);
  return !b.empty() && b.size() <= 8 ? integer(b, 0, b.size()) : 0;
}
BootstrapClient::BootstrapClient(std::string device,
                                 std::function<void(const Json &)> callback)
    : device_(std::move(device)), endpoint(std::move(callback)) {}
void BootstrapClient::send(uint16_t kind, const Bytes &body, uint64_t now) {
  link_.Send({kind, body}, now);
}
void BootstrapClient::availability(uint64_t now) {
  send(0x5702, {}, now);
  send(0x4300,
       iap2::Parameters(
           {{1, iap2::Parameters({{0, {1}}, {1, terminated(device_)}})}}),
       now);
  nextRequest_ = now + 5000;
}
void BootstrapClient::handle(const iap2::Message &message, uint64_t now) {
  std::vector<Parameter> p;
  try {
    p = iap2::ParseParameters(message.body);
  } catch (...) {
    if (message.id != 0xaa01 && message.id != 0xaa03)
      throw;
    p = {{0, message.body}};
  }
  switch (message.id) {
  case 0x1d01:
    identification_ = p;
    send(0x1d02, {}, now);
    send(0xaa00, {}, now);
    phase_ = 2;
    deadline_ = now + 15000;
    break;
  case 0xaa01:
    check(phase_ == 2 && !field(p, 0).empty(), "iAP2 certificate out of order");
    send(0xaa02, iap2::Parameters({{0, random(32)}}), now);
    phase_ = 3;
    deadline_ = now + 15000;
    break;
  case 0xaa03: {
    check(phase_ == 3 && !field(p, 0).empty(),
          "iAP2 challenge response out of order");
    // Compatibility exchange, matching the previously tested sender. This is
    // not MFi certificate-chain validation; HomeKit pairing pins the peer key.
    send(0xaa05, {}, now);
    phase_ = 4;
    deadline_ = now + 60000;
    send(0x4e0d, iap2::Parameters({{0, {1}}}), now);
    send(0x4e0c, iap2::Parameters({{0, terminated(uuid())}}), now);
    send(0x4e0a, iap2::Parameters({{0, terminated("zh")}}), now);
    Bytes epoch;
    number(epoch, std::time(nullptr), 8);
    send(0x4e0b, iap2::Parameters({{0, epoch}, {1, {0, 0}}, {2, {0}}}), now);
    send(0x4e09, iap2::Parameters({{0, terminated("PlayBridge")}}), now);
    for (auto &group : identification_)
      if (group.id >= 10 && group.id <= 12) {
        try {
          auto ea = iap2::ParseParameters(group.value);
          auto id = field(ea, 0), name = field(ea, 1);
          if (!id.empty() && !name.empty())
            send(0xea00, iap2::Parameters({{0, id}, {1, name}}), now);
        } catch (const std::exception
                     &) { /* These IDs can also contain language strings. */
        }
      }
    availability(now);
    break;
  }
  case 0xaa04:
    throw std::runtime_error("iAP2 accessory rejected authentication");
  case 0x5703:
    endpoint_["ssid"] = stringField(field(p, 1));
    endpoint_["passphrase"] = stringField(field(p, 2));
    endpoint_["security"] = fieldNumber(p, 3);
    endpoint(endpoint_);
    break;
  case 0x4301: {
    auto port = fieldNumber(p, 2);
    check(port > 0 && port <= 65535, "iAP2 invalid negotiated port");
    endpoint_["port"] = port;
    endpoint_["receiverId"] = stringField(field(p, 3));
    auto group = field(p, 1);
    auto values = p;
    if (!group.empty()) {
      auto nested = iap2::ParseParameters(group);
      values.insert(values.begin(), nested.begin(), nested.end());
      std::vector<std::string> strings;
      for (auto &item : nested) {
        auto s = stringField(item.value);
        if (!s.empty() && s.size() <= 63 && !ipv4(s) &&
            std::count(s.begin(), s.end(), ':') < 2 && item.value.back() == 0)
          strings.push_back(s);
      }
      if (!strings.empty())
        endpoint_["ssid"] = strings[0];
      if (strings.size() > 1)
        endpoint_["passphrase"] = strings[1];
      auto security = field(nested, 4);
      if (security.size() == 1)
        endpoint_["security"] = security[0];
    }
    for (auto &item : values) {
      auto s = stringField(item.value);
      if (ipv4(s)) {
        auto first = s.substr(0, s.find('.'));
        if (first == "10" || first == "192" || first == "172" ||
            first == "169") {
          endpoint_["host"] = s;
          break;
        }
      }
    }
    check(endpoint_.contains("host"), "iAP2 did not provide an IPv4 endpoint");
    endpoint(endpoint_);
    phase_ = 5;
    break;
  }
  case 0x1d03:
    throw std::runtime_error("iAP2 identification rejected");
  default:
    break;
  }
}
Bytes BootstrapClient::feed(const Bytes &data, uint64_t now) {
  // The caller owns the clock. Android elapsedRealtime includes suspend time,
  // while C++ steady_clock does not: never mix their epochs for deadlines.
  if (!started_) {
    started_ = true;
    link_.Start(now);
    deadline_ = now + 30000;
  }
  if (!data.empty())
    for (auto &payload : link_.Feed(data, now))
      for (auto &message : framer_.Feed(payload))
        handle(message, now);
  link_.Tick(now);
  if (link_.ready() && phase_ == 0) {
    phase_ = 1;
    send(0x1d00, {}, now);
    deadline_ = now + 15000;
  }
  if (phase_ >= 4 && now >= nextRequest_)
    availability(now);
  check(phase_ >= 5 || now <= deadline_, "iAP2 bootstrap timeout");
  return link_.TakeOutput();
}
} // namespace cpw

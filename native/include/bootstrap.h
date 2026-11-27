#pragma once
#include "iap2_link.h"
namespace cpw {
// Native iAP2 state is owned by one RFCOMM generation, never shared with a
// replacement socket. Android owns transport and system Wi-Fi consent only.
class BootstrapClient {
  iap2::Link link_;
  iap2::Framer framer_;
  int phase_ = 0;
  bool started_ = false;
  std::string device_;
  std::vector<iap2::Parameter> identification_;
  Json endpoint_ = Json::object();
  uint64_t nextRequest_ = 0, deadline_ = 0, nextAck_ = 0;
  std::function<void(const Json &)> endpoint;
  void send(uint16_t kind, const Bytes &body, uint64_t now);
  void handle(const iap2::Message &, uint64_t now);
  void availability(uint64_t now);

public:
  BootstrapClient(std::string device,
                  std::function<void(const Json &)> callback);
  Bytes feed(const Bytes &bytes, uint64_t now);
};
} // namespace cpw

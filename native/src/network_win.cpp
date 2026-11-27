// Windows development probe transport. Android uses network.cpp.
#ifdef _WIN32
#include "protocol.h"
#include <algorithm>
#include <climits>
#include <winsock2.h>
#include <ws2tcpip.h>
namespace cpw {
static void initialize() {
  static const bool initialized = []() {
    WSADATA data;
    check(WSAStartup(MAKEWORD(2, 2), &data) == 0, "Winsock startup");
    return true;
  }();
  (void)initialized;
}
static int descriptor(SOCKET s) {
  check(s != INVALID_SOCKET && s <= INT_MAX, "probe socket descriptor range");
  u_long nonblocking = 1;
  check(ioctlsocket(s, FIONBIO, &nonblocking) == 0, "probe socket nonblocking");
  return int(s);
}
static sockaddr_in address(const std::string &host, int port) {
  check(port >= 0 && port <= 65535, "invalid port");
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  check(host.empty() || inet_pton(AF_INET, host.c_str(), &a.sin_addr) == 1,
        "invalid IPv4 address");
  return a;
}
static void waitFor(int fd, short events, std::atomic<bool> &stopped,
                    uint64_t deadline) {
  while (!stopped) {
    auto now = nowUs();
    check(now < deadline, "probe socket timeout");
    WSAPOLLFD p{SOCKET(fd), events, 0};
    int n = WSAPoll(&p, 1,
                    int(std::min<uint64_t>(250, (deadline - now) / 1000 + 1)));
    check(n >= 0, "probe poll failed");
    if (n > 0)
      return;
  }
  throw std::runtime_error("probe stopped");
}
Network::~Network() {
  stop();
  for (int fd : sockets_)
    closesocket(fd);
}
void Network::stop() {
  stopped = true;
  std::lock_guard l(mutex_);
  for (int fd : sockets_)
    shutdown(fd, SD_BOTH);
}
int Network::tcp(const std::string &host, int port, int timeout) {
  initialize();
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  try {
    int fd = descriptor(s);
    auto a = address(host, port);
    int result = connect(s, reinterpret_cast<sockaddr *>(&a), sizeof(a));
    if (result < 0) {
      check(WSAGetLastError() == WSAEWOULDBLOCK, "probe connect failed");
      waitFor(fd, POLLOUT, stopped, nowUs() + uint64_t(timeout) * 1000);
      int error = 0, size = sizeof(error);
      check(getsockopt(s, SOL_SOCKET, SO_ERROR,
                       reinterpret_cast<char *>(&error), &size) == 0 &&
                error == 0,
            "probe connection refused");
    }
    std::lock_guard l(mutex_);
    sockets_.push_back(fd);
    return fd;
  } catch (...) {
    closesocket(s);
    throw;
  }
}
int Network::udp(const std::string &host, int port) {
  initialize();
  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  try {
    int fd = descriptor(s);
    auto a = address(host, port);
    int result = host.empty()
                     ? bind(s, reinterpret_cast<sockaddr *>(&a), sizeof(a))
                     : connect(s, reinterpret_cast<sockaddr *>(&a), sizeof(a));
    check(result == 0, "probe UDP setup");
    std::lock_guard l(mutex_);
    sockets_.push_back(fd);
    return fd;
  } catch (...) {
    closesocket(s);
    throw;
  }
}
int Network::localPort(int fd) {
  sockaddr_in a{};
  int size = sizeof(a);
  check(getsockname(fd, reinterpret_cast<sockaddr *>(&a), &size) == 0,
        "probe local port");
  return ntohs(a.sin_port);
}
void Network::write(int fd, View b) {
  size_t p = 0;
  auto deadline = nowUs() + 8000000;
  while (p < b.size()) {
    waitFor(fd, POLLOUT, stopped, deadline);
    int n = send(fd, reinterpret_cast<const char *>(b.data() + p),
                 int(b.size() - p), 0);
    if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
      continue;
    check(n > 0, "probe write failed");
    p += n;
  }
}
Bytes Network::read(int fd, size_t count, int timeout) {
  auto deadline = nowUs() + uint64_t(timeout) * 1000;
  Bytes b(count);
  for (;;) {
    waitFor(fd, POLLIN, stopped, deadline);
    int n = recv(fd, reinterpret_cast<char *>(b.data()), int(count), 0);
    if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
      continue;
    check(n > 0, "probe peer closed");
    b.resize(n);
    return b;
  }
}
Bytes Network::exact(int fd, size_t count, int timeout) {
  check(count <= 8 * 1024 * 1024, "probe packet limit");
  Bytes b;
  while (b.size() < count)
    append(b, read(fd, count - b.size(), timeout));
  return b;
}
bool Network::datagram(int fd, View b) {
  if (stopped) return false;
  int error = 0;
  for (int attempt = 0; attempt < 3; ++attempt) {
    int n = send(fd, reinterpret_cast<const char *>(b.data()), int(b.size()), 0);
    if (n == int(b.size())) return true;
    error = n < 0 ? WSAGetLastError() : WSAEMSGSIZE;
    if (error != WSAEINTR || stopped) break;
  }
  if (stopped) return false;
  lastUdpError = error;
  if (error == WSAEWOULDBLOCK || error == WSAENOBUFS || error == WSAEINTR) {
    ++udpDrops;
    return false;
  }
  throw std::runtime_error("probe UDP send error=" + std::to_string(error));
}
} // namespace cpw
#endif

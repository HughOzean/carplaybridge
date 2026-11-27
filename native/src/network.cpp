#ifndef _WIN32
#include "protocol.h"
#include <algorithm>
#include <cerrno>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
namespace cpw {
static sockaddr_in address(const std::string &host, int port) {
  check(port >= 0 && port <= 65535, "invalid port");
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  check(host.empty() || inet_pton(AF_INET, host.c_str(), &a.sin_addr) == 1,
        "use an IPv4 receiver address");
  return a;
}
static void waitFor(int fd, short events, std::atomic<bool> &stopped,
                    uint64_t deadline) {
  while (!stopped) {
    int ms = std::min<uint64_t>(
        250, (deadline > nowUs() ? (deadline - nowUs()) / 1000 : 0));
    check(ms > 0, "socket timeout");
    pollfd p{fd, events, 0};
    int n = poll(&p, 1, ms);
    if (n < 0 && errno == EINTR)
      continue;
    check(n >= 0, "socket poll failed");
    if (n > 0) {
      check(!(p.revents & POLLNVAL), "socket invalid");
      if (p.revents & (events | POLLERR | POLLHUP))
        return;
    }
  }
  throw std::runtime_error("session stopped");
}
Network::~Network() {
  stop();
  for (int fd : sockets_)
    close(fd);
}
void Network::stop() {
  stopped = true;
  std::lock_guard l(mutex_);
  for (int fd : sockets_)
    shutdown(fd, SHUT_RDWR);
}
int Network::tcp(const std::string &host, int port, int timeout) {
  auto a = address(host, port);
  int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  check(fd >= 0, "TCP socket allocation");
  try {
    fcntl(fd, F_SETFL, O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    int result = connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof(a));
    if (result < 0) {
      check(errno == EINPROGRESS, "TCP connect failed");
      waitFor(fd, POLLOUT, stopped, nowUs() + uint64_t(timeout) * 1000);
      int error = 0;
      socklen_t size = sizeof(error);
      check(getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 &&
                error == 0,
            "TCP connection refused");
    }
    std::lock_guard l(mutex_);
    check(!stopped, "session stopped");
    sockets_.push_back(fd);
    return fd;
  } catch (...) {
    close(fd);
    throw;
  }
}
int Network::udp(const std::string &host, int port) {
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  check(fd >= 0, "UDP socket allocation");
  try {
    auto a = address(host, port);
    int r = host.empty()
                ? bind(fd, reinterpret_cast<sockaddr *>(&a), sizeof(a))
                : connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof(a));
    check(r == 0, "UDP socket connect/bind");
    fcntl(fd, F_SETFL, O_NONBLOCK);
    std::lock_guard l(mutex_);
    check(!stopped, "session stopped");
    sockets_.push_back(fd);
    return fd;
  } catch (...) {
    close(fd);
    throw;
  }
}
int Network::localPort(int fd) {
  sockaddr_in a{};
  socklen_t size = sizeof(a);
  check(getsockname(fd, reinterpret_cast<sockaddr *>(&a), &size) == 0,
        "socket local port");
  return ntohs(a.sin_port);
}
void Network::write(int fd, View b) {
  auto deadline = nowUs() + 8000000;
  size_t p = 0;
  while (p < b.size()) {
    waitFor(fd, POLLOUT, stopped, deadline);
    auto n = send(fd, b.data() + p, b.size() - p, MSG_NOSIGNAL);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
      continue;
    check(n > 0, "TCP write failed");
    p += n;
  }
}
Bytes Network::read(int fd, size_t count, int timeout) {
  auto deadline = nowUs() + uint64_t(timeout) * 1000;
  Bytes b(count);
  for (;;) {
    waitFor(fd, POLLIN, stopped, deadline);
    auto n = recv(fd, b.data(), b.size(), 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
      continue;
    check(n > 0, "TCP peer closed");
    b.resize(n);
    return b;
  }
}
Bytes Network::exact(int fd, size_t count, int timeout) {
  check(count <= 8 * 1024 * 1024, "packet exceeds limit");
  Bytes b;
  while (b.size() < count)
    append(b, read(fd, count - b.size(), timeout));
  return b;
}
bool Network::datagram(int fd, View b) {
  if (stopped)
    return false;
  int error = 0;
  for (int attempt = 0; attempt < 3; ++attempt) {
    auto n = send(fd, b.data(), b.size(), MSG_NOSIGNAL);
    if (n == int64_t(b.size())) return true;
    error = n < 0 ? errno : EMSGSIZE;
    if (error != EINTR || stopped) break;
  }
  if (stopped) return false;
  lastUdpError = error;
  sockaddr_in peer{};
  socklen_t length = sizeof(peer);
  int port = getpeername(fd, reinterpret_cast<sockaddr *>(&peer), &length) == 0
                 ? ntohs(peer.sin_port) : 0;
  const auto detail = "UDP send errno=" + std::to_string(error) +
      " (" + std::strerror(error) + ") port=" + std::to_string(port);
  if (error == EAGAIN || error == EWOULDBLOCK || error == ENOBUFS || error == EINTR) {
    auto count = ++udpDrops;
    if (count == 1 || count % 128 == 0)
      log(detail + " dropped=" + std::to_string(count));
    // UDP media is time-sensitive: retain the sample clock, continue with the
    // next scheduled packet, and keep TCP/video alive.
    return false;
  }
  throw std::runtime_error(detail);
}
} // namespace cpw
#endif

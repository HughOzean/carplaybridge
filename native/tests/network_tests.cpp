#include "protocol.h"
#include <arpa/inet.h>
#include <cerrno>
#include <sys/socket.h>
#include <unistd.h>
using namespace cpw;
static int injectError = 0, remaining = 0;
extern "C" ssize_t __real_send(int, const void *, size_t, int);
extern "C" ssize_t __wrap_send(int fd, const void *data, size_t size, int flags) {
  if (remaining > 0) {
    --remaining;
    errno = injectError;
    return -1;
  }
  return __real_send(fd, data, size, flags);
}
int main() {
  int receiver = -1;
  try {
    receiver = socket(AF_INET, SOCK_DGRAM, 0);
    check(receiver >= 0, "UDP receiver");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    check(bind(receiver, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0,
          "UDP receiver bind");
    socklen_t length = sizeof(address);
    check(getsockname(receiver, reinterpret_cast<sockaddr *>(&address), &length) == 0,
          "UDP receiver port");
    timeval timeout{1, 0};
    setsockopt(receiver, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    Network net;
    auto fd = net.udp("127.0.0.1", ntohs(address.sin_port));
    auto payload = bytes("same encrypted packet and nonce");
    auto received = [&] {
      Bytes b(128);
      auto n = recv(receiver, b.data(), b.size(), 0);
      check(n > 0, "UDP packet not delivered");
      b.resize(n);
      check(b == payload, "UDP payload changed on retry");
      errno = 0;
      check(recv(receiver, b.data(), b.size(), MSG_DONTWAIT) < 0 &&
                (errno == EAGAIN || errno == EWOULDBLOCK),
            "one scheduled datagram produced a duplicate");
    };
    injectError = EINTR; remaining = 1;
    check(net.datagram(fd, payload), "EINTR was not retried");
    received();
    for (int error : {EAGAIN, ENOBUFS}) {
      injectError = error; remaining = 1;
      check(!net.datagram(fd, payload) && !net.stopped && net.lastUdpError == error,
            "temporary UDP failure terminated the session");
      check(net.datagram(fd, payload), "next datagram did not recover");
      received();
    }
    injectError = EINTR; remaining = 20;
    check(!net.datagram(fd, payload) && remaining == 17,
          "EINTR retry loop is unbounded");
    check(net.udpDrops == 3, "UDP drops not counted");
    remaining = 0;
    bool failed = false;
    try { net.datagram(-1, payload); }
    catch (const std::exception &e) {
      failed = std::string(e.what()).find("errno=") != std::string::npos &&
               std::string(e.what()).find("port=") != std::string::npos;
    }
    check(failed && net.lastUdpError == EBADF, "permanent UDP error was hidden");
    net.stop();
    check(!net.datagram(fd, payload) && net.udpDrops == 3,
          "normal cancellation counted as send failure");
    close(receiver);
    puts("PASS real UDP delivery / EINTR retry / EAGAIN and ENOBUFS recovery / "
         "bounded retries / fatal errno diagnostics / cancellation");
    return 0;
  } catch (const std::exception &e) {
    if (receiver >= 0) close(receiver);
    fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
  }
}

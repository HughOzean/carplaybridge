#include "protocol.h"
#include <filesystem>
using namespace cpw;
int main(int argc, char **argv) {
  try {
    check(argc == 4, "usage: pairing_probe host port credential-directory");
    std::filesystem::create_directories(argv[3]);
    Network net;
    Channel ch(net, net.tcp(argv[1], std::stoi(argv[2])));
    pair(ch, argv[3]);
    auto reply = ch.request("GET", "/info");
    check(reply.status() == 200, "encrypted info rejected");
    auto info = unplist(reply.body);
    check(info.is_object() && info.contains("features"),
          "encrypted response invalid");
    puts("PASS SRP pair-setup / pinned receiver signature / pair-verify / "
         "encrypted RTSP info");
    return 0;
  } catch (const std::exception &e) {
    fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
  }
}

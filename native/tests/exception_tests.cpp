#include "protocol.h"
#include <thread>

static void fail() { throw std::runtime_error("PlayBridge exception probe"); }

int main(int argc, char **) {
  // A separate invocation exercises the default terminate handler. The runner
  // must expect SIGABRT and check that the original what() text is retained.
  if (argc > 1) fail();
  bool caught = false, destroyed = false;
  struct Guard {
    bool &destroyed;
    ~Guard() { destroyed = true; }
  };
  try {
    try {
      Guard guard{destroyed};
      fail();
    } catch (...) { throw; }
  } catch (const std::exception &e) {
    caught = std::string_view(e.what()) == "PlayBridge exception probe";
  }
  cpw::check(caught && destroyed, "exception catch/rethrow/unwind");
  caught = false;
  try { auto invalid = cpw::Json::parse("{"); (void)invalid; }
  catch (const std::exception &e) {
    caught = std::string_view(e.what()).find("parse_error") != std::string_view::npos;
  }
  cpw::check(caught, "JSON exception text");
  std::thread worker([] {
    bool caught = false;
    try { fail(); }
    catch (const std::exception &) { caught = true; }
    cpw::check(caught, "thread exception");
  });
  worker.join();
  std::puts("PASS exception catch/rethrow/unwind, JSON errors and thread catch");
}

#include "protocol.h"
#include <cmath>
#include <filesystem>

using namespace cpw;
static bool rejects(std::string_view text) {
  try { auto value = Json::parse(text); (void)value; return false; }
  catch (const std::exception &) { return true; }
}
static void values() {
  const std::string oldIdentity =
      R"({"id":"12345678-1234-5678-abcd-123456789abc","private":"010203","receivers":{"id:01:02:03:04:05:06":"aabbcc"}})";
  auto identity = Json::parse(oldIdentity);
  check(identity.dump() == oldIdentity, "existing identity format changed");
  auto copy = identity;
  copy["receivers"]["new"] = "ddeeff";
  check(!identity["receivers"].contains("new"), "value copies share mutable state");
  check(Json::parse(copy.dump()) == copy, "identity persistence roundtrip");
  for (const auto &text : {"0", "-1", "9007199254740993", "9223372036854775807",
                           "-9223372036854775808", "18446744073709551615"}) {
    auto value = Json::parse(text);
    check(value.dump() == text, "integer precision lost");
  }
  for (const auto &text : {"0.0", "-0.0", "1.25", "1e-300", "1.7976931348623157e308"}) {
    auto value = Json::parse(text);
    auto restored = Json::parse(value.dump());
    check(restored.is_number_float() && value == restored, "floating roundtrip");
    check(std::signbit(value.get<double>()) == std::signbit(restored.get<double>()), "negative zero lost");
  }
  Json all = {{"array", Json::array({nullptr, true, false, 0, UINT64_MAX})},
              {"text", std::string("A\0B", 3)}, {"name", "PlayBridge 高德 🚗"}};
  check(Json::parse(all.dump()) == all && Json::parse(all.dump(true)) == all, "string/array roundtrip");
  for (unsigned char c : all.dump(true)) check(c < 128, "JNI JSON is not ASCII");
  check(Json::parse(R"({"a\u0000b":"x\u0000y"})").at(std::string("a\0b", 3)).get<std::string>() ==
          std::string("x\0y", 3), "NUL string or key truncated");
  check(Json::parse(R"({"x":1,"x":2})")["x"].get<int>() == 2, "duplicate key handling");
  check(Json::parse("\xef\xbb\xbf{}") == Json::object(), "legacy BOM rejected");
  for (auto text : {"", " ", "{", "[", "{}[]", "null x", "[1,]", "{\"a\":}",
                    "{\"a\":1,}", "{a:1}", "01", "+1", "1.", "1e", "--1", "NaN", "Infinity",
                    "1e9999", "\"\\uD800\"", "\"\\uDC00\"", "\"\\x20\"", "\"a\nb\""})
    check(rejects(text), "malformed JSON accepted");
  check(rejects(std::string("\"\xc0\xaf\"", 4)), "invalid UTF8 accepted");
  check(rejects(std::string("null\0x", 6)), "raw NUL terminates input early");
  check(rejects(std::string(50, '[') + "0" + std::string(50, ']')), "deep JSON accepted");
  Json deep;
  for (int i = 0; i < 50; ++i) deep = Json::array({std::move(deep)});
  bool failed = false;
  try { auto text = deep.dump(); (void)text; } catch (...) { failed = true; }
  check(failed, "deep output accepted");
  std::puts("PASS legacy identity, independent copies, exact integers, floats, strings, malformed input and limits");
}
int main(int argc, char **argv) {
  try {
    values();
    if (argc > 1) {
      size_t passed = 0;
      for (const auto &entry : std::filesystem::directory_iterator(argv[1])) {
        auto name = entry.path().filename().string();
        if (!name.starts_with("y_") && !name.starts_with("n_")) continue;
        std::unique_ptr<FILE, decltype(&std::fclose)> file(std::fopen(entry.path().string().c_str(), "rb"), std::fclose);
        check(bool(file), "corpus file open");
        std::string input;
        char buffer[4096]; size_t size;
        while ((size = std::fread(buffer, 1, sizeof(buffer), file.get()))) input.append(buffer, size);
        bool rejected = rejects(input);
        if (rejected != name.starts_with("n_")) {
          std::fprintf(stderr, "FAIL corpus %s\n", name.c_str());
          return 1;
        }
        ++passed;
      }
      std::printf("PASS JSONTestSuite: %zu required accept/reject cases\n", passed);
    }
  } catch (const std::exception &e) {
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
  }
}

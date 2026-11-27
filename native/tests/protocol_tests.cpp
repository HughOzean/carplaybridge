#include "bootstrap.h"
#include "audio_clock.h"
#include "protocol.h"
#include <fstream>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
using namespace cpw;
static void audioClockTest() {
  constexpr uint64_t origin = 123456789000;
  AudioPacketClock clock(origin);
  for (uint64_t i = 0; i < 30000; ++i) {
    check(clock.prepare(clock.deadline()) == 0, "on-time audio skipped samples");
    check(clock.timestamp() == uint32_t(i * 352), "RTP sample progression");
    clock.advance();
  }
  check(clock.deadline() == origin + 220000000, "fractional packet period drift");
  const auto before = clock.timestamp();
  const auto resumed = clock.deadline() + 320000;
  const auto skipped = clock.prepare(resumed);
  check(skipped == 43 && clock.timestamp() == before + skipped * 352,
        "sender stall did not advance RTP sample time");
  check(resumed >= clock.deadline() && resumed - clock.deadline() < 7334,
        "resumed audio retains accumulated timestamp lag");
  check(clock.prepare(clock.deadline() + 20000) == 0, "small jitter skipped audio");
  AudioPacketClock wrap(origin);
  const uint64_t slot = uint64_t(UINT32_MAX) / 352 + 10;
  wrap.prepare(origin + (slot * 352 * 1000000 + 47999) / 48000);
  check(wrap.timestamp() == uint32_t(slot * 352), "RTP timestamp wrap");
  puts("PASS audio sample clock / 320ms stall recovery / no fractional drift / RTP wrap");
}
static void carwithCryptoTest() {
  check(hex(hash(bytes("abc"), "MD5")) == "900150983cd24fb0d6963f7d28e17f72",
        "CarWith MD5 vector");
  Bytes ikm(22, 0x0b);
  check(hex(hkdf(ikm, text(unhex("000102030405060708090a0b0c")),
                 text(unhex("f0f1f2f3f4f5f6f7f8f9")))) ==
            "832390086cda71fb47625bb5ceb168e4c8e26a1a16ed34d9fc7fe92c14815793",
        "independent HKDF SHA512 vector");
  auto plain = unhex("00112233445566778899aabbccddeeff");
  const char *vectors[] = {"69c4e0d86a7b0430d8cdb78070b4c55a",
                           "dda97ca4864cdfe06eaf70a0ec0d7191",
                           "8ea2b7ca516745bfeafc49904b496089"};
  for (int i = 0; i < 3; ++i) {
    Bytes key(16 + 8 * i);
    for (size_t n = 0; n < key.size(); ++n)
      key[n] = uint8_t(n);
    auto encrypted = aes(key, plain, true);
    check(encrypted.size() == 32 &&
              hex(View(encrypted).first(16)) == vectors[i],
          "NIST AES ECB vector and PKCS7 padding");
    check(aes(key, encrypted, false) == plain, "CarWith AES decrypt");
  }
  using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
  using Ctx = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
  Ctx generate(EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
  EVP_PKEY *raw = nullptr;
  check(generate && EVP_PKEY_keygen_init(generate.get()) > 0 &&
            EVP_PKEY_CTX_set_rsa_keygen_bits(generate.get(), 2048) > 0 &&
            EVP_PKEY_keygen(generate.get(), &raw) > 0,
        "CarWith RSA generation");
  Key key(raw, EVP_PKEY_free);
  int length = i2d_PUBKEY(key.get(), nullptr);
  check(length > 0, "CarWith RSA DER size");
  Bytes der(length);
  auto write = der.data();
  check(i2d_PUBKEY(key.get(), &write) == length, "CarWith RSA DER export");
  const uint8_t *read = der.data();
  Key pub(d2i_PUBKEY(nullptr, &read, der.size()), EVP_PKEY_free);
  Ctx encrypt(EVP_PKEY_CTX_new(pub.get(), nullptr), EVP_PKEY_CTX_free);
  Ctx decrypt(EVP_PKEY_CTX_new(key.get(), nullptr), EVP_PKEY_CTX_free);
  check(encrypt && decrypt && EVP_PKEY_encrypt_init(encrypt.get()) > 0 &&
            EVP_PKEY_decrypt_init(decrypt.get()) > 0 &&
            EVP_PKEY_CTX_set_rsa_padding(encrypt.get(), RSA_PKCS1_PADDING) >
                0 &&
            EVP_PKEY_CTX_set_rsa_padding(decrypt.get(), RSA_PKCS1_PADDING) > 0,
        "CarWith RSA seed setup");
  Bytes encrypted(256), recovered(256);
  size_t n = encrypted.size(), m = recovered.size();
  check(EVP_PKEY_encrypt(encrypt.get(), encrypted.data(), &n, plain.data(),
                         plain.size()) > 0 &&
            EVP_PKEY_decrypt(decrypt.get(), recovered.data(), &m,
                             encrypted.data(), n) > 0,
        "CarWith RSA seed unwrap");
  recovered.resize(m);
  check(recovered == plain, "CarWith RSA seed mismatch");
  puts("PASS MD5 / HKDF SHA512 / AES128,192,256 ECB PKCS7 / RSA2048 DER seed "
       "exchange");
}
static void bootstrapTest(const std::string &host = "192.168.137.1",
                          uint64_t now = nowUs() / 1000) {
  auto z = [](const std::string &s) {
    auto b = bytes(s);
    b.push_back(0);
    return b;
  };
  Json endpoint;
  BootstrapClient phone("02:11:22:33:44:55",
                        [&](const Json &value) { endpoint = value; });
  iap2::Link accessory;
  iap2::Framer csm;
  accessory.Start(now);
  Bytes outgoing = phone.feed({}, now);
  bool authenticated = false;
  for (int round = 0;
       round < 500 && (!endpoint.is_object() || !endpoint.contains("port"));
       round++, now += 10) {
    for (auto &packet : accessory.Feed(outgoing, now))
      for (auto &message : csm.Feed(packet)) {
        switch (message.id) {
        case 0x1d00:
          accessory.Send(
              {0x1d01,
               iap2::Parameters(
                   {{0, z("Receiver")},
                    {10, iap2::Parameters({{0, {1}}, {1, z("test.carplay")}})},
                    {12, z("en")}})},
              now);
          break;
        case 0xaa00:
          accessory.Send({0xaa01, iap2::Parameters({{0, {1, 2, 3}}})}, now);
          break;
        case 0xaa02:
          accessory.Send({0xaa03, iap2::Parameters({{0, Bytes(64, 0x55)}})},
                         now);
          break;
        case 0xaa05:
          authenticated = true;
          break;
        case 0x4300: {
          check(authenticated, "endpoint requested before authentication");
          Bytes port;
          number(port, 22429, 4);
          accessory.Send(
              {0x4301,
               iap2::Parameters({{1, iap2::Parameters({{0, z("Receiver.WiFi")},
                                                       {1, z("pass:word")},
                                                       {2, {6}},
                                                       {3, z(host)},
                                                       {4, {2}}})},
                                 {2, port},
                                 {3, z("receiver-id")}})},
              now);
          break;
        }
        default:
          break;
        }
      }
    accessory.Tick(now);
    outgoing = phone.feed(accessory.TakeOutput(), now);
  }
  check(endpoint.is_object() && endpoint.value("port", 0) == 22429,
        "negotiated port lost or replaced with guessed port");
  check(endpoint.value("host", std::string{}) == host,
        "wireless endpoint address");
  check(endpoint.value("ssid", std::string{}) == "Receiver.WiFi" &&
            endpoint.value("passphrase", std::string{}) == "pass:word",
        "wireless credentials parsing");
  now += 2000;
  check(!phone.feed({}, now).empty(), "iAP2 idle keepalive missing");
  puts("PASS C++ iAP2 bootstrap / language metadata / dynamic port 22429 / "
       "Wi-Fi credentials / idle keepalive");
}
static void unicodeTest() {
  // Independently encoded with Python plistlib (binary format).
  auto sample =
      text(unhex("417fc280dfbfe0a080ed9fbfee8080efbfbff0908080f48fbfbf"
                 "e4b8ade69687f09f9a9700"));
  auto fixture = unhex("62706c69737430306f10110041007f008007ff0800d7ffe000ffff"
                       "d800dc00dbffdfff4e2d6587d83dde970000080000000000000101"
                       "00000000000000010000000000000000000000000000002d");
  check(unplist(fixture) == sample, "independent Unicode boundary fixture");
  check(unplist(plist(sample)) == sample, "Unicode boundary roundtrip");
  for (const char *invalid :
       {"80", "c0af", "e080af", "eda080", "f4908080", "e282", "f880808080"}) {
    bool rejected = false;
    try {
      plist(text(unhex(invalid)));
    } catch (const std::exception &) {
      rejected = true;
    }
    check(rejected, "invalid UTF8 accepted");
  }
  for (const auto &units : {std::vector<uint16_t>{0xd800},
                            {0xdc00},
                            {0xd800, 0x41},
                            {0xdc00, 0xd800}}) {
    auto data = bytes("bplist00");
    data.push_back(uint8_t(0x60 + units.size()));
    for (auto unit : units)
      number(data, unit, 2);
    size_t table = data.size();
    data.push_back(8);
    append(data, Bytes(6));
    data.push_back(1);
    data.push_back(1);
    number(data, 1, 8);
    number(data, 0, 8);
    number(data, table, 8);
    bool rejected = false;
    try {
      unplist(data);
    } catch (const std::exception &) {
      rejected = true;
    }
    check(rejected, "invalid UTF16 accepted");
  }
  puts("PASS independent Unicode fixture / scalar boundaries / malformed UTF8 "
       "and UTF16");
}
int main(int argc, char **argv) {
  try {
    Json original = {{"string", "PlayBridge 高德 🚗"},
                     {"bytes", Json::binary(Bytes{0, 1, 255})},
                     {"large", UINT64_MAX},
                     {"bool", true},
                     {"array", Json::array({1, 2, "x"})}};
    check(unplist(plist(original)) == original, "plist roundtrip");
    if (argc > 1) {
      std::ifstream f(argv[1], std::ios::binary);
      Bytes data((std::istreambuf_iterator<char>(f)), {});
      auto j = unplist(data);
      check(j.at("streams").at(0).at("streamConnectionID").get<uint64_t>() ==
                UINT64_MAX,
            "independent uint128 plist fixture");
    }
    auto good = plist(original);
    for (size_t n = 0; n < good.size(); n++) {
      bool rejected = false;
      try {
        unplist(View(good).first(n));
      } catch (...) {
        rejected = true;
      }
      check(rejected, "truncated plist accepted");
    }
    Bytes key = random(32), iv = nonce(42), aad = bytes("test"),
          plain = bytes("private data");
    auto cipher = seal(key, iv, plain, aad);
    check(open(key, iv, cipher, aad) == plain, "AEAD roundtrip");
    cipher[0] ^= 1;
    bool rejected = false;
    try {
      open(key, iv, cipher, aad);
    } catch (...) {
      rejected = true;
    }
    check(rejected, "AEAD tamper accepted");
    for (size_t n = 0; n < 65; n++) {
      auto p = random(n);
      check(unbase64(base64(p)) == p, "base64 boundary");
    }
    auto signing = random(32), pub = publicKey(signing, "ED25519"),
         signature = sign(signing, plain);
    check(verify(pub, plain, signature), "Ed25519 signature");
    signature[0] ^= 1;
    check(!verify(pub, plain, signature), "signature tamper");
    auto a = random(32), b = random(32);
    check(sharedKey(a, publicKey(b, "X25519")) ==
              sharedKey(b, publicKey(a, "X25519")),
          "X25519 agreement");
    Fields fields{{1, random(700)}, {6, {1}}, {10, random(64)}};
    check(untlv(tlv(fields)) == fields, "TLV fragmentation");
    Bytes sps{0x67, 0x42, 0x90, 0x0b}, pps{0x68, 1}, idr{0x65, 0x80, 7},
        slice{0x65, 0x40, 8}, p{0x41, 0x80, 9};
    Bytes stream;
    for (auto &n : {sps, pps, idr, slice, p, p}) {
      append(stream, Bytes{0, 0, 0, 1});
      append(stream, n);
    }
    std::vector<Bytes> expected;
    {
      VideoParser parser;
      expected = parser.push(stream);
    }
    check(expected.size() == 2 && nals(expected[0]).size() == 4,
          "video access units");
    for (size_t chunk = 1; chunk <= 17; chunk++) {
      VideoParser parser;
      std::vector<Bytes> out;
      for (size_t i = 0; i < stream.size(); i += chunk) {
        auto units = parser.push(
            View(stream).subspan(i, std::min(chunk, stream.size() - i)));
        out.insert(out.end(), units.begin(), units.end());
      }
      check(out == expected, "video packet fragmentation");
    }
    check(avcc(sps, pps).size() == 17, "AVC config");
    bootstrapTest();
    audioClockTest();
    bootstrapTest("192.168.137.1", 0);
    bootstrapTest("192.168.137.1", nowUs() / 1000 + 1000000000ULL);
    bootstrapTest("10.0.0.1");
    bootstrapTest("172.16.255.1");
    for (const char *host : {"192.168.1.999", "192.168.1", "192..1.2",
                             "192.168.1.1x", "192.168.1.0000"}) {
      bool rejected = false;
      try {
        bootstrapTest(host);
      } catch (const std::runtime_error &e) {
        rejected = std::string_view(e.what()) ==
                   "iAP2 did not provide an IPv4 endpoint";
      }
      check(rejected, "invalid IPv4 endpoint accepted");
    }
    unicodeTest();
    carwithCryptoTest();
    puts("PASS plist / uint64 / truncation / AEAD / Ed25519 / X25519 / TLV / "
         "base64 / fragmented multi-slice H264");
    return 0;
  } catch (const std::exception &e) {
    fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
  }
}

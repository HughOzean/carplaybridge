#include "protocol.h"
#include <openssl/bn.h>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <filesystem>
#include <windows.h>
#endif
namespace cpw {
struct Srp {
  Bytes A, K, M;
  Srp(View salt, View publicB) {
    auto ctx = std::unique_ptr<BN_CTX, decltype(&BN_CTX_free)>(BN_CTX_new(),
                                                               BN_CTX_free);
    check(bool(ctx), "SRP allocation");
    BN_CTX_start(ctx.get());
    auto bn = [&]() {
      auto p = BN_CTX_get(ctx.get());
      check(p, "SRP bigint");
      return p;
    };
    auto from = [&](View b) {
      auto p = bn();
      check(BN_bin2bn(b.data(), b.size(), p), "SRP bytes");
      return p;
    };
    auto dump = [](BIGNUM *p, int pad = 0) {
      Bytes b(pad ? pad : std::max(1, int(BN_num_bytes(p))));
      check(BN_bn2binpad(p, b.data(), b.size()) == int(b.size()),
            "SRP serialize");
      return b;
    };
    auto N = bn();
#ifdef OPENSSL_IS_BORINGSSL
    // RFC 3526 section 4, identical to the OpenSSL 3072-bit group.
    auto prime = unhex(
        "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74"
        "020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B302B0A6DF25F1437"
        "4FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
        "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF05"
        "98DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB"
        "9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B"
        "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF695581718"
        "3995497CEA956AE515D2261898FA051015728E5A8AAAC42DAD33170D04507A33"
        "A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7"
        "ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864"
        "D87602733EC86A64521F2B18177B200CBBE117577A615D6C770988C0BAD946E2"
        "08E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF");
    check(BN_bin2bn(prime.data(), prime.size(), N), "SRP prime");
#else
    check(BN_get_rfc3526_prime_3072(N), "SRP prime");
#endif
    auto g = bn();
    BN_set_word(g, 5);
    auto B = from(publicB);
    auto temp = bn();
    BN_nnmod(temp, B, N, ctx.get());
    check(!BN_is_zero(temp), "invalid SRP B");
    auto a = from(random(32));
    auto aa = bn();
    BN_mod_exp(aa, g, a, N, ctx.get());
    A = dump(aa, 384);
    auto bp = dump(B, 384);
    auto np = dump(N, 384), gp = dump(g, 384);
    auto k = from(hash(cat({np, gp})));
    auto u = from(hash(cat({A, bp})));
    auto inner = hash(bytes("Pair-Setup:3939"));
    auto x = from(hash(cat({salt, inner})));
    auto v = bn();
    BN_mod_exp(v, g, x, N, ctx.get());
    BN_mod_mul(temp, k, v, N, ctx.get());
    auto base = bn();
    BN_mod_sub(base, B, temp, N, ctx.get());
    check(!BN_is_zero(base), "invalid SRP base");
    auto exponent = bn();
    BN_mul(exponent, u, x, ctx.get());
    BN_add(exponent, exponent, a);
    auto S = bn();
    BN_mod_exp(S, base, exponent, N, ctx.get());
    K = hash(dump(S));
    auto hn = hash(dump(N)), hg = hash(dump(g));
    for (size_t i = 0; i < hn.size(); i++)
      hn[i] ^= hg[i];
    auto hi = hash(bytes("Pair-Setup"));
    M = hash(cat({hn, hi, salt, A, bp, K}));
    BN_CTX_end(ctx.get());
  }
};
Pairing pair(Channel &ch, const std::string &directory) {
  const auto path = directory + "/identity.json";
  Json identity;
  {
    std::unique_ptr<FILE, decltype(&std::fclose)> f(
        std::fopen(path.c_str(), "rb"), std::fclose);
    if (f) {
      std::string contents;
      char buffer[4096];
      size_t n;
      while ((n = std::fread(buffer, 1, sizeof(buffer), f.get())) != 0) {
        check(contents.size() + n <= 1024 * 1024, "identity file too large");
        contents.append(buffer, n);
      }
      check(!std::ferror(f.get()), "identity persistence read failed");
      identity = Json::parse(contents);
    }
  }
  if (identity.is_null()) {
    auto key = random(32);
    identity = {
        {"id", uuid()}, {"private", hex(key)}, {"receivers", Json::object()}};
  }
  auto persist = [&]() {
    auto contents = identity.dump();
    std::unique_ptr<FILE, decltype(&std::fclose)> f(
        std::fopen((path + ".tmp").c_str(), "wb"), std::fclose);
    check(bool(f), "identity persistence open failed");
    check(std::fwrite(contents.data(), 1, contents.size(), f.get()) ==
              contents.size(),
          "identity persistence write failed");
    check(std::fclose(f.release()) == 0, "identity persistence close failed");
#ifdef _WIN32
    check(MoveFileExW(std::filesystem::u8path(path + ".tmp").c_str(),
                      std::filesystem::u8path(path).c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
          "identity persistence failed");
#else
    check(std::rename((path + ".tmp").c_str(), path.c_str()) == 0,
          "identity persistence failed");
#endif
  };
  Bytes key = unhex(identity.at("private").get<std::string>()),
        pub = publicKey(key, "ED25519"),
        id = bytes(identity.at("id").get<std::string>());
  auto info = ch.request("GET", "/info");
  check(info.status() == 200, "receiver /info unavailable");
  auto meta = unplist(info.body);
  Bytes receiver;
  if (meta.contains("pk") && meta["pk"].is_binary())
    receiver = meta["pk"].get_binary();
  check(receiver.empty() || receiver.size() == 32,
        "receiver public key length");
  auto receiverId = meta.value("deviceID", std::string{});
  check(!receiverId.empty() || !receiver.empty(), "receiver identity missing");
  auto tag = receiver.empty() ? "id:" + receiverId : hex(receiver);
  if (identity["receivers"].contains(tag)) {
    auto pinned = unhex(identity["receivers"][tag].get<std::string>());
    check(pinned.size() == 32 && (receiver.empty() || receiver == pinned),
          "receiver pinned key changed");
    receiver = std::move(pinned);
  }
  auto exchange = [&](const char *url, const Fields &fields, int state) {
    auto wire = tlv(fields);
    auto reply = ch.request("POST", url, wire, "application/pairing+tlv8");
    check(reply.status() == 200, "pairing HTTP rejected");
    auto v = untlv(reply.body);
    check(!v.contains(7) && v.contains(6) && v[6] == Bytes{uint8_t(state)},
          "pairing state rejected");
    return v;
  };
  if (!identity["receivers"].contains(tag)) {
    log("pair-setup begin");
    auto m2 = exchange("/pair-setup", {{0, {0}}, {6, {1}}}, 2);
    Srp srp(m2.at(2), m2.at(3));
    auto m4 = exchange("/pair-setup", {{6, {3}}, {3, srp.A}, {4, srp.M}}, 4);
    check(m4.at(4) == hash(cat({srp.A, srp.M, srp.K})),
          "SRP server proof mismatch");
    auto enc =
        hkdf(srp.K, "Pair-Setup-Encrypt-Salt", "Pair-Setup-Encrypt-Info");
    auto signing = hkdf(srp.K, "Pair-Setup-Controller-Sign-Salt",
                        "Pair-Setup-Controller-Sign-Info");
    auto proof = sign(key, cat({signing, id, pub}));
    auto sub = tlv({{1, id}, {3, pub}, {10, proof}});
    auto m6 = exchange("/pair-setup",
                       {{6, {5}}, {5, seal(enc, label("PS-Msg05"), sub)}}, 6);
    auto peer = untlv(open(enc, label("PS-Msg06"), m6.at(5)));
    check(peer.at(3).size() == 32 &&
              (receiver.empty() || peer.at(3) == receiver),
          "receiver identity changed");
    receiver = peer.at(3);
    auto peerSigning = hkdf(srp.K, "Pair-Setup-Accessory-Sign-Salt",
                            "Pair-Setup-Accessory-Sign-Info");
    check(
        verify(receiver, cat({peerSigning, peer.at(1), receiver}), peer.at(10)),
        "pair-setup receiver signature");
    identity["receivers"][tag] = hex(receiver);
    persist();
  }
  log("pair-verify begin");
  auto ephemeral = random(32), ep = publicKey(ephemeral, "X25519");
  auto m2 = exchange("/pair-verify", {{6, {1}}, {3, ep}}, 2);
  auto remote = m2.at(3), secret = sharedKey(ephemeral, remote);
  auto enc =
      hkdf(secret, "Pair-Verify-Encrypt-Salt", "Pair-Verify-Encrypt-Info");
  auto inner = untlv(open(enc, label("PV-Msg02"), m2.at(5)));
  check(verify(receiver, cat({remote, inner.at(1), ep}), inner.at(10)),
        "pair-verify receiver signature");
  auto signature = sign(key, cat({ep, id, remote}));
  auto sub = tlv({{1, id}, {10, signature}});
  exchange("/pair-verify", {{6, {3}}, {5, seal(enc, label("PV-Msg03"), sub)}},
           4);
  ch.encryption(hkdf(secret, "Control-Salt", "Control-Read-Encryption-Key"),
                hkdf(secret, "Control-Salt", "Control-Write-Encryption-Key"));
  persist();
  log("pair-verify complete");
  return {secret, receiver};
}
} // namespace cpw

#include "protocol.h"
#include <openssl/bn.h>
#include <openssl/evp.h>
#ifdef OPENSSL_IS_BORINGSSL
#include <openssl/aead.h>
#include <openssl/hkdf.h>
#else
#include <openssl/kdf.h>
#endif
#include <openssl/rand.h>
namespace cpw {
Bytes random(size_t n) {
  Bytes b(n);
  check(RAND_bytes(b.data(), int(n)) == 1, "random generator failed");
  return b;
}
Bytes hash(View b, const char *name) {
  Bytes h(EVP_MAX_MD_SIZE);
  unsigned n = 0;
  check(EVP_Digest(b.data(), b.size(), h.data(), &n, EVP_get_digestbyname(name),
                   nullptr) == 1,
        "digest failed");
  h.resize(n);
  return h;
}
Bytes hkdf(View b, std::string_view salt, std::string_view info) {
#ifdef OPENSSL_IS_BORINGSSL
  Bytes out(32);
  check(HKDF(out.data(), out.size(), EVP_sha512(), b.data(), b.size(),
             reinterpret_cast<const uint8_t *>(salt.data()), salt.size(),
             reinterpret_cast<const uint8_t *>(info.data()), info.size()) == 1,
        "HKDF derive");
  return out;
#else
  std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> c(
      EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr), EVP_PKEY_CTX_free);
  check(bool(c), "HKDF allocation");
  check(EVP_PKEY_derive_init(c.get()) > 0 &&
            EVP_PKEY_CTX_set_hkdf_md(c.get(), EVP_sha512()) > 0 &&
            EVP_PKEY_CTX_set1_hkdf_salt(
                c.get(), reinterpret_cast<const unsigned char *>(salt.data()),
                salt.size()) > 0 &&
            EVP_PKEY_CTX_set1_hkdf_key(c.get(), b.data(), b.size()) > 0 &&
            EVP_PKEY_CTX_add1_hkdf_info(
                c.get(), reinterpret_cast<const unsigned char *>(info.data()),
                info.size()) > 0,
        "HKDF configuration");
  Bytes out(32);
  size_t n = 32;
  check(EVP_PKEY_derive(c.get(), out.data(), &n) > 0 && n == 32, "HKDF derive");
  return out;
#endif
}
Bytes nonce(uint64_t n) {
  Bytes b(4);
  number(b, n, 8, true);
  return b;
}
Bytes label(std::string_view s) {
  check(s.size() <= 12, "nonce label");
  Bytes b(12 - s.size());
  append(b, bytes(s));
  return b;
}
static Bytes crypt(View key, View iv, View input, View aad, bool encrypt) {
  check(key.size() == 32 && iv.size() == 12 && input.size() <= 8 * 1024 * 1024,
        "AEAD arguments");
  check(encrypt || input.size() >= 16, "AEAD tag missing");
#ifdef OPENSSL_IS_BORINGSSL
  std::unique_ptr<EVP_AEAD_CTX, decltype(&EVP_AEAD_CTX_free)> c(
      EVP_AEAD_CTX_new(EVP_aead_chacha20_poly1305(), key.data(), key.size(),
                       EVP_AEAD_DEFAULT_TAG_LENGTH),
      EVP_AEAD_CTX_free);
  check(bool(c), "AEAD allocation");
  Bytes out(input.size() + 16);
  size_t n = 0;
  int result = encrypt
                   ? EVP_AEAD_CTX_seal(c.get(), out.data(), &n, out.size(),
                                       iv.data(), iv.size(), input.data(),
                                       input.size(), aad.data(), aad.size())
                   : EVP_AEAD_CTX_open(c.get(), out.data(), &n, out.size(),
                                       iv.data(), iv.size(), input.data(),
                                       input.size(), aad.data(), aad.size());
  check(result == 1, "AEAD authentication failed");
  out.resize(n);
  return out;
#else
  auto c = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>(
      EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  check(bool(c), "AEAD allocation");
  check(EVP_CipherInit_ex(c.get(), EVP_chacha20_poly1305(), nullptr, key.data(),
                          iv.data(), encrypt) > 0,
        "AEAD init");
  int n = 0, total = 0;
  check(EVP_CipherUpdate(c.get(), nullptr, &n, aad.data(), aad.size()) > 0,
        "AEAD AAD");
  size_t len = input.size() - (encrypt ? 0 : 16);
  Bytes out(len + 16);
  check(EVP_CipherUpdate(c.get(), out.data(), &n, input.data(), len) > 0,
        "AEAD payload");
  total = n;
  if (!encrypt)
    check(EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_AEAD_SET_TAG, 16,
                              const_cast<uint8_t *>(input.data() + len)) > 0,
          "AEAD set tag");
  check(EVP_CipherFinal_ex(c.get(), out.data() + total, &n) > 0,
        "AEAD authentication failed");
  total += n;
  if (encrypt) {
    check(EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_AEAD_GET_TAG, 16,
                              out.data() + total) > 0,
          "AEAD get tag");
    total += 16;
  }
  out.resize(total);
  return out;
#endif
}
Bytes seal(View k, View iv, View b, View a) { return crypt(k, iv, b, a, true); }
Bytes open(View k, View iv, View b, View a) {
  return crypt(k, iv, b, a, false);
}
using PKey = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
static PKey privatePkey(View key, const char *kind) {
  check(key.size() == 32, "private key length");
  check(std::string_view(kind) == "ED25519" ||
            std::string_view(kind) == "X25519",
        "unsupported private key type");
  int type =
      std::string_view(kind) == "ED25519" ? EVP_PKEY_ED25519 : EVP_PKEY_X25519;
  PKey p(EVP_PKEY_new_raw_private_key(type, nullptr, key.data(), key.size()),
         EVP_PKEY_free);
  check(bool(p), "private key allocation");
  return p;
}
Bytes publicKey(View k, const char *kind) {
  auto p = privatePkey(k, kind);
  Bytes b(32);
  size_t n = 32;
  check(EVP_PKEY_get_raw_public_key(p.get(), b.data(), &n) > 0 && n == 32,
        "public key");
  return b;
}
Bytes sharedKey(View k, View peer) {
  check(peer.size() == 32, "peer key length");
  auto p = privatePkey(k, "X25519");
  PKey remote(
      EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, peer.data(), 32),
      EVP_PKEY_free);
  auto c = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>(
      EVP_PKEY_CTX_new(p.get(), nullptr), EVP_PKEY_CTX_free);
  check(remote && c && EVP_PKEY_derive_init(c.get()) > 0 &&
            EVP_PKEY_derive_set_peer(c.get(), remote.get()) > 0,
        "X25519 init");
  Bytes b(32);
  size_t n = 32;
  check(EVP_PKEY_derive(c.get(), b.data(), &n) > 0 && n == 32, "X25519 derive");
  return b;
}
Bytes sign(View k, View message) {
  auto p = privatePkey(k, "ED25519");
  auto c = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>(
      EVP_MD_CTX_new(), EVP_MD_CTX_free);
  check(c &&
            EVP_DigestSignInit(c.get(), nullptr, nullptr, nullptr, p.get()) > 0,
        "sign init");
  Bytes b(64);
  size_t n = 64;
  check(EVP_DigestSign(c.get(), b.data(), &n, message.data(), message.size()) >
                0 &&
            n == 64,
        "sign failed");
  return b;
}
bool verify(View k, View message, View signature) {
  if (k.size() != 32 || signature.size() != 64)
    return false;
  PKey p(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, k.data(), 32),
         EVP_PKEY_free);
  auto c = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>(
      EVP_MD_CTX_new(), EVP_MD_CTX_free);
  return p && c &&
         EVP_DigestVerifyInit(c.get(), nullptr, nullptr, nullptr, p.get()) >
             0 &&
         EVP_DigestVerify(c.get(), signature.data(), signature.size(),
                          message.data(), message.size()) == 1;
}
Bytes aes(View k, View b, bool encrypt) {
  if (b.empty() || k.empty())
    return Bytes(b.begin(), b.end());
  const EVP_CIPHER *cipher = k.size() == 16   ? EVP_aes_128_ecb()
                             : k.size() == 24 ? EVP_aes_192_ecb()
                             : k.size() == 32 ? EVP_aes_256_ecb()
                                              : nullptr;
  check(cipher, "AES key length");
  auto c = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>(
      EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  check(c && EVP_CipherInit_ex(c.get(), cipher, nullptr, k.data(), nullptr,
                               encrypt) > 0,
        "AES init");
  Bytes out(b.size() + 16);
  int n = 0, total;
  check(EVP_CipherUpdate(c.get(), out.data(), &n, b.data(), b.size()) > 0,
        "AES payload");
  total = n;
  check(EVP_CipherFinal_ex(c.get(), out.data() + total, &n) > 0, "AES padding");
  out.resize(total + n);
  return out;
}
std::string hex(View b) {
  constexpr char h[] = "0123456789abcdef";
  std::string s;
  for (auto c : b) {
    s += h[c >> 4];
    s += h[c & 15];
  }
  return s;
}
Bytes unhex(std::string_view s) {
  check(s.size() % 2 == 0, "hex length");
  Bytes b;
  auto value = [](char c) {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
      return c - 'A' + 10;
    throw std::runtime_error("hex character");
  };
  for (size_t i = 0; i < s.size(); i += 2)
    b.push_back((value(s[i]) << 4) | value(s[i + 1]));
  return b;
}
std::string uuid() {
  auto b = random(16);
  b[6] = (b[6] & 15) | 0x40;
  b[8] = (b[8] & 63) | 128;
  auto h = hex(b);
  return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" +
         h.substr(16, 4) + "-" + h.substr(20);
}
std::string base64(View b) {
  std::string s(4 * ((b.size() + 2) / 3) + 1, '\0');
  int n = EVP_EncodeBlock(reinterpret_cast<uint8_t *>(s.data()), b.data(),
                          b.size());
  check(n >= 0, "base64 encoding");
  s.resize(n);
  return s;
}
Bytes unbase64(std::string_view s) {
  check(s.size() % 4 == 0 && s.size() < 65536, "base64 length");
  Bytes b(s.size() / 4 * 3);
  int n = EVP_DecodeBlock(b.data(), reinterpret_cast<const uint8_t *>(s.data()),
                          s.size());
  check(n >= 0, "base64 data");
  if (!s.empty() && s.back() == '=')
    --n;
  if (s.size() > 1 && s[s.size() - 2] == '=')
    --n;
  b.resize(n);
  return b;
}

} // namespace cpw

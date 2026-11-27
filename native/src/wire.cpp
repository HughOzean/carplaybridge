#include "protocol.h"
#include "unicode.h"
#include <algorithm>
#include <set>
#ifdef __ANDROID__
#include <android/log.h>
#endif
namespace cpw {
uint64_t integer(View d, size_t p, size_t n, bool le) {
  check(n <= 8 && p <= d.size() && n <= d.size() - p, "truncated integer");
  uint64_t v = 0;
  for (size_t i = 0; i < n; i++)
    v = (v << 8) | d[p + (le ? n - 1 - i : i)];
  return v;
}
void number(Bytes &d, uint64_t v, size_t n, bool le) {
  for (size_t i = 0; i < n; i++)
    d.push_back(uint8_t(v >> (8 * (le ? i : n - 1 - i))));
}
void put(Bytes &d, size_t p, uint64_t v, size_t n, bool le) {
  check(p + n <= d.size(), "write out of bounds");
  for (size_t i = 0; i < n; i++)
    d[p + i] = uint8_t(v >> (8 * (le ? i : n - 1 - i)));
}
uint64_t nowUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
uint64_t ntp(uint64_t us) {
  return ((us / 1000000) << 32) | ((us % 1000000) << 32) / 1000000;
}
void log(const std::string &s) {
#ifdef __ANDROID__
  __android_log_write(ANDROID_LOG_INFO, "PlayBridge", s.c_str());
#else
  fprintf(stderr, "%s\n", s.c_str());
#endif
}
Bytes tlv(const Fields &fields) {
  Bytes b;
  for (auto &[k, v] : fields) {
    for (size_t p = 0; p < v.size() || p == 0;) {
      size_t n = std::min(size_t(255), v.size() - p);
      b.push_back(k);
      b.push_back(n);
      append(b, View(v).subspan(p, n));
      p += n;
      if (!n)
        break;
    }
  }
  return b;
}
Fields untlv(View b) {
  Fields f;
  for (size_t p = 0; p < b.size();) {
    check(p + 2 <= b.size(), "TLV header");
    int k = b[p++];
    size_t n = b[p++];
    check(n <= b.size() - p, "TLV value");
    append(f[k], b.subspan(p, n));
    p += n;
  }
  return f;
}
static void varint(Bytes &b, uint64_t v) {
  do {
    uint8_t x = v & 127;
    v >>= 7;
    b.push_back(x | (v ? 128 : 0));
  } while (v);
}
void pbInt(Bytes &b, unsigned f, uint64_t v) {
  varint(b, uint64_t(f) << 3);
  varint(b, v);
}
void pbBytes(Bytes &b, unsigned f, View v) {
  varint(b, (uint64_t(f) << 3) | 2);
  varint(b, v.size());
  append(b, v);
}
static uint64_t readVar(View b, size_t &p) {
  uint64_t n = 0;
  for (int s = 0; s < 64; s += 7) {
    check(p < b.size(), "protobuf truncated");
    uint8_t x = b[p++];
    check(s != 63 || x <= 1, "protobuf overflow");
    n |= uint64_t(x & 127) << s;
    if (!(x & 128))
      return n;
  }
  throw std::runtime_error("protobuf varint");
}
Fields protobuf(View b) {
  Fields f;
  for (size_t p = 0; p < b.size();) {
    auto tag = readVar(b, p);
    int k = tag >> 3;
    check(k > 0, "protobuf tag");
    switch (tag & 7) {
    case 0: {
      Bytes v;
      number(v, readVar(b, p), 8);
      f[k] = v;
      break;
    }
    case 2: {
      size_t n = readVar(b, p);
      check(n <= b.size() - p, "protobuf bytes");
      f[k] = Bytes(b.begin() + p, b.begin() + p + n);
      p += n;
      break;
    }
    case 1:
    case 5: {
      size_t n = (tag & 7) == 1 ? 8 : 4;
      check(n <= b.size() - p, "protobuf fixed");
      p += n;
      break;
    }
    default:
      throw std::runtime_error("protobuf wire type");
    }
  }
  return f;
}
uint64_t pbNumber(const Fields &f, int k, uint64_t d) {
  auto i = f.find(k);
  return i == f.end() || i->second.size() != 8 ? d : integer(i->second, 0, 8);
}

Bytes plist(const Json &root) {
  std::vector<Bytes> objects;
  auto length = [](Bytes &b, uint8_t type, size_t n) {
    if (n < 15)
      b.push_back(type | n);
    else {
      b.push_back(type | 15);
      b.push_back(0x13);
      number(b, n, 8);
    }
  };
  std::function<size_t(const Json &)> add = [&](const Json &j) -> size_t {
    size_t id = objects.size();
    objects.emplace_back();
    Bytes b;
    if (j.is_null())
      b = {0};
    else if (j.is_boolean())
      b = {uint8_t(j.get<bool>() ? 9 : 8)};
    else if (j.is_number_integer() || j.is_number_unsigned()) {
      b = {0x13};
      number(b, j.get<uint64_t>(), 8);
    } else if (j.is_number_float()) {
      b = {0x23};
      double v = j.get<double>();
      uint64_t x;
      memcpy(&x, &v, 8);
      number(b, x, 8);
    } else if (j.is_binary()) {
      auto &v = j.get_binary();
      length(b, 0x40, v.size());
      append(b, v);
    } else if (j.is_string()) {
      auto s = j.get<std::string>();
      bool ascii = std::all_of(s.begin(), s.end(),
                               [](unsigned char c) { return c < 128; });
      if (ascii) {
        length(b, 0x50, s.size());
        append(b, bytes(s));
      } else {
        auto u = utf16(s);
        length(b, 0x60, u.size());
        for (auto c : u)
          number(b, c, 2);
      }
    } else if (j.is_array()) {
      std::vector<size_t> refs;
      for (auto &v : j)
        refs.push_back(add(v));
      length(b, 0xa0, refs.size());
      for (auto r : refs)
        number(b, r, 4);
    } else if (j.is_object()) {
      std::vector<size_t> keys, values;
      for (const auto &[key, value] : j.members()) {
        keys.push_back(add(key));
        values.push_back(add(value));
      }
      length(b, 0xd0, keys.size());
      for (auto r : keys)
        number(b, r, 4);
      for (auto r : values)
        number(b, r, 4);
    }
    objects[id] = std::move(b);
    return id;
  };
  size_t top = add(root);
  Bytes out = bytes("bplist00");
  std::vector<size_t> offsets;
  for (auto &b : objects) {
    offsets.push_back(out.size());
    append(out, b);
  }
  size_t table = out.size();
  for (auto p : offsets)
    number(out, p, 8);
  out.resize(out.size() + 6);
  out.push_back(8);
  out.push_back(4);
  number(out, objects.size(), 8);
  number(out, top, 8);
  number(out, table, 8);
  return out;
}
Json unplist(View b) {
  check(b.size() >= 40 && text(b.first(8)) == "bplist00",
        "invalid binary plist");
  size_t t = b.size() - 32;
  size_t os = b[t + 6], rs = b[t + 7], count = integer(b, t + 8, 8),
         top = integer(b, t + 16, 8), table = integer(b, t + 24, 8);
  check(os > 0 && os <= 8 && rs > 0 && rs <= 8 && count > 0 && count <= 10000 &&
            table <= t && count <= (t - table) / os,
        "invalid plist table");
  std::set<size_t> active;
  std::function<Json(size_t, unsigned)> read = [&](size_t id,
                                                   unsigned depth) -> Json {
    check(id < count && depth < 48 && active.insert(id).second,
          "cyclic/deep plist");
    struct Guard {
      std::set<size_t> &s;
      size_t i;
      ~Guard() { s.erase(i); }
    } guard{active, id};
    size_t p = integer(b, table + id * os, os);
    check(p < table, "invalid plist offset");
    uint8_t tag = b[p++];
    size_t type = tag >> 4, n = tag & 15;
    if (type == 0)
      return tag == 9 ? Json(true) : tag == 8 ? Json(false) : Json();
    if (type == 1) {
      size_t size = size_t(1) << n;
      check(size <= 16 && p + size <= table, "plist integer width");
      if (size == 16) {
        uint64_t hi = integer(b, p, 8);
        check(hi == 0 || hi == UINT64_MAX, "plist uint128 overflow");
        p += 8;
        size = 8;
      }
      return integer(b, p, size);
    }
    if (type == 2) {
      check((n == 2 || n == 3) && p + (size_t(1) << n) <= table, "plist real");
      if (n == 3) {
        uint64_t bits = integer(b, p, 8);
        double v;
        memcpy(&v, &bits, 8);
        return v;
      }
      uint32_t bits = integer(b, p, 4);
      float v;
      memcpy(&v, &bits, 4);
      return v;
    }
    if (type == 8) {
      check(p + n + 1 <= table, "plist uid");
      return integer(b, p, n + 1);
    }
    if (n == 15) {
      check(p < table && (b[p] >> 4) == 1, "plist length");
      size_t w = size_t(1) << (b[p++] & 15);
      n = integer(b, p, w);
      p += w;
    }
    check(n <= 8 * 1024 * 1024, "plist length limit");
    if (type == 4 || type == 5) {
      check(p <= table && n <= table - p, "plist data length");
      if (type == 4)
        return Json::binary(Bytes(b.begin() + p, b.begin() + p + n));
      return text(b.subspan(p, n));
    }
    if (type == 6) {
      check(p <= table && n <= (table - p) / 2, "plist UTF16");
      std::u16string u;
      for (size_t i = 0; i < n; i++)
        u.push_back(integer(b, p + i * 2, 2));
      return utf8(u);
    }
    if (type == 10 || type == 13) {
      check(n <= 10000 && p <= table &&
                n <= (table - p) / (rs * (type == 13 ? 2 : 1)),
            "plist container length");
      Json result = type == 10 ? Json::array() : Json::object();
      for (size_t i = 0; i < n; i++) {
        auto key = read(integer(b, p + i * rs, rs), depth + 1);
        if (type == 10)
          result.push_back(key);
        else {
          check(key.is_string(), "plist dictionary key");
          result[key.get<std::string>()] =
              read(integer(b, p + (n + i) * rs, rs), depth + 1);
        }
      }
      return result;
    }
    throw std::runtime_error("unsupported plist type");
  };
  return read(top, 0);
}
} // namespace cpw

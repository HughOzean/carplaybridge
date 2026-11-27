#pragma once
#include "protocol.h"
namespace cpw {
inline std::u16string utf16(std::string_view text) {
  std::u16string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    uint32_t cp = uint8_t(text[i++]);
    size_t count = 0;
    uint32_t minimum = 0;
    if (cp >= 0xc2 && cp <= 0xdf) {
      count = 1;
      minimum = 0x80;
      cp &= 0x1f;
    } else if (cp >= 0xe0 && cp <= 0xef) {
      count = 2;
      minimum = 0x800;
      cp &= 0x0f;
    } else if (cp >= 0xf0 && cp <= 0xf4) {
      count = 3;
      minimum = 0x10000;
      cp &= 7;
    } else
      check(cp < 0x80, "invalid plist UTF8 lead");
    check(count <= text.size() - i, "truncated plist UTF8");
    for (size_t n = 0; n < count; ++n) {
      uint8_t next = uint8_t(text[i++]);
      check((next & 0xc0) == 0x80, "invalid plist UTF8 continuation");
      cp = (cp << 6) | (next & 0x3f);
    }
    check(cp >= minimum && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff),
          "invalid plist Unicode scalar");
    if (cp < 0x10000)
      out.push_back(char16_t(cp));
    else {
      cp -= 0x10000;
      out.push_back(char16_t(0xd800 + (cp >> 10)));
      out.push_back(char16_t(0xdc00 + (cp & 0x3ff)));
    }
  }
  return out;
}
inline std::string utf8(std::u16string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    uint32_t cp = text[i];
    if (cp >= 0xd800 && cp <= 0xdbff) {
      check(i + 1 < text.size() && text[i + 1] >= 0xdc00 &&
                text[i + 1] <= 0xdfff,
            "invalid plist UTF16 pair");
      cp = 0x10000 + ((cp - 0xd800) << 10) + (text[++i] - 0xdc00);
    } else
      check(cp < 0xdc00 || cp > 0xdfff, "unpaired plist UTF16 surrogate");
    if (cp < 0x80)
      out.push_back(char(cp));
    else {
      if (cp < 0x800)
        out.push_back(char(0xc0 | (cp >> 6)));
      else {
        if (cp < 0x10000)
          out.push_back(char(0xe0 | (cp >> 12)));
        else {
          out.push_back(char(0xf0 | (cp >> 18)));
          out.push_back(char(0x80 | ((cp >> 12) & 0x3f)));
        }
        out.push_back(char(0x80 | ((cp >> 6) & 0x3f)));
      }
      out.push_back(char(0x80 | (cp & 0x3f)));
    }
  }
  return out;
}
} // namespace cpw

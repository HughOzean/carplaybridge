#include "protocol.h"
namespace cpw {
std::pair<int, int> h264Dimensions(View sps) {
  try {
    check(sps.size() >= 4 && (sps[0] & 31) == 7, "invalid SPS");
    Bytes data;
    int zeros = 0;
    for (size_t i = 1; i < sps.size(); ++i) {
      if (zeros == 2 && sps[i] == 3) { zeros = 0; continue; }
      data.push_back(sps[i]);
      zeros = sps[i] == 0 ? zeros + 1 : 0;
    }
    size_t bit = 0;
    auto bits = [&](unsigned n) {
      check(n <= 32 && bit + n <= data.size() * 8, "truncated SPS");
      uint32_t value = 0;
      while (n--) { value = (value << 1) | ((data[bit / 8] >> (7 - bit % 8)) & 1); ++bit; }
      return value;
    };
    auto ue = [&]() {
      unsigned n = 0;
      while (!bits(1)) { check(++n <= 20, "SPS Golomb limit"); }
      return ((1u << n) - 1) + bits(n);
    };
    auto se = [&]() { auto n = ue(); return (n & 1) ? int((n + 1) / 2) : -int(n / 2); };
    auto profile = bits(8);
    bits(16); ue();
    unsigned chroma = 1;
    bool separate = false;
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244 ||
        profile == 44 || profile == 83 || profile == 86 || profile == 118 ||
        profile == 128 || profile == 138 || profile == 139 || profile == 134 || profile == 135) {
      chroma = ue();
      check(chroma <= 3, "SPS chroma");
      if (chroma == 3) separate = bits(1);
      ue(); ue(); bits(1);
      if (bits(1)) for (unsigned i = 0; i < (chroma == 3 ? 12u : 8u); ++i) {
        if (!bits(1)) continue;
        int last = 8, next = 8;
        for (unsigned j = 0; j < (i < 6 ? 16u : 64u); ++j) {
          if (next) next = (last + se() % 256 + 256) % 256;
          if (next) last = next;
        }
      }
    }
    ue(); auto poc = ue();
    check(poc <= 2, "SPS picture order");
    if (poc == 0) ue();
    else if (poc == 1) {
      bits(1); se(); se(); auto count = ue();
      check(count <= 256, "SPS picture cycle");
      while (count--) se();
    }
    ue(); bits(1);
    auto mbW = ue() + 1, mbH = ue() + 1;
    check(mbW <= 256 && mbH <= 256, "SPS size limit");
    unsigned frame = bits(1);
    if (!frame) bits(1);
    bits(1);
    unsigned left = 0, right = 0, top = 0, bottom = 0;
    if (bits(1)) { left = ue(); right = ue(); top = ue(); bottom = ue(); }
    if (separate) chroma = 0;
    unsigned cropX = (chroma == 1 || chroma == 2) ? 2 : 1;
    unsigned cropY = (2 - frame) * (chroma == 1 ? 2 : 1);
    int w = int(mbW * 16) - int((left + right) * cropX);
    int h = int(mbH * 16 * (2 - frame)) - int((top + bottom) * cropY);
    check(w >= 2 && h >= 2 && w <= 4096 && h <= 4096, "SPS cropped size");
    return {w, h};
  } catch (const std::exception &) { return {0, 0}; }
}
static std::vector<std::pair<size_t, size_t>> starts(View b) {
  std::vector<std::pair<size_t, size_t>> r;
  for (size_t i = 0; i + 3 <= b.size();) {
    size_t n =
        (!b[i] && !b[i + 1])
            ? (b[i + 2] == 1
                   ? 3
                   : (i + 4 <= b.size() && !b[i + 2] && b[i + 3] == 1 ? 4 : 0))
            : 0;
    if (n) {
      r.emplace_back(i, n);
      i += n;
    } else
      ++i;
  }
  return r;
}
std::vector<Bytes> nals(View b) {
  auto s = starts(b);
  std::vector<Bytes> r;
  for (size_t i = 0; i < s.size(); i++) {
    size_t p = s[i].first + s[i].second,
           end = i + 1 < s.size() ? s[i + 1].first : b.size();
    if (p < end)
      r.emplace_back(b.begin() + p, b.begin() + end);
  }
  return r;
}
static bool firstMb(View nal) {
  if (nal.size() < 2)
    return false;
  Bytes rbsp;
  int zeros = 0;
  for (size_t i = 1; i < nal.size() && rbsp.size() < 16; i++) {
    auto b = nal[i];
    if (zeros >= 2 && b == 3) {
      zeros = 0;
      continue;
    }
    rbsp.push_back(b);
    zeros = b == 0 ? zeros + 1 : 0;
  }
  return !rbsp.empty() && (rbsp[0] & 0x80);
}
bool VideoParser::boundary(View nal) const {
  if (nal.empty())
    return false;
  int t = nal[0] & 31;
  return t == 9 || (picture_ && (t == 6 || t == 7 || t == 8 ||
                                 ((t == 1 || t == 5) && firstMb(nal))));
}
void VideoParser::flush(std::vector<Bytes> &output) {
  if (picture_) {
    Bytes b;
    auto add = [&](View n) {
      append(b, Bytes{0, 0, 0, 1});
      append(b, n);
    };
    if (idr_) {
      for (auto &cache : {sps_, pps_})
        if (!cache.empty()) {
          bool found = false;
          for (auto &n : nals_)
            if ((n[0] & 31) == (cache[0] & 31))
              found = true;
          if (!found)
            add(cache);
        }
    }
    for (auto &n : nals_)
      add(n);
    output.push_back(std::move(b));
  }
  nals_.clear();
  picture_ = idr_ = false;
}
void VideoParser::consume(Bytes nal, std::vector<Bytes> &out) {
  if (nal.empty())
    return;
  if (boundary(nal))
    flush(out);
  int t = nal[0] & 31;
  if (t == 7) {
    if (sps_ != nal) {
      pps_.clear();
      std::erase_if(nals_, [](const Bytes &n) {
        return (n[0] & 31) == 7 || (n[0] & 31) == 8;
      });
    }
    sps_ = nal;
  }
  if (t == 8) {
    std::erase_if(nals_, [](const Bytes &n) { return (n[0] & 31) == 8; });
    pps_ = nal;
  }
  if (t == 1 || t == 5)
    picture_ = true;
  if (t == 5)
    idr_ = true;
  nals_.push_back(std::move(nal));
}
std::vector<Bytes> VideoParser::push(View b) {
  size_t total = pending_.size() + b.size();
  for (auto &n : nals_)
    total += n.size();
  check(total <= 4 * 1024 * 1024, "video access unit limit");
  append(pending_, b);
  auto s = starts(pending_);
  std::vector<Bytes> out;
  for (size_t i = 0; i + 1 < s.size(); i++)
    consume(Bytes(pending_.begin() + s[i].first + s[i].second,
                  pending_.begin() + s[i + 1].first),
            out);
  if (!s.empty()) {
    auto [p, n] = s.back();
    if (boundary(View(pending_).subspan(p + n)))
      flush(out);
    pending_.erase(pending_.begin(), pending_.begin() + p);
  }
  return out;
}
Bytes avcc(View s, View p) {
  check(s.size() >= 4 && s.size() <= 65535 && !p.empty() && p.size() <= 65535,
        "AVC parameter lengths");
  Bytes b{1, s[1], s[2], s[3], 255, 225};
  number(b, s.size(), 2);
  append(b, s);
  b.push_back(1);
  number(b, p.size(), 2);
  append(b, p);
  return b;
}
} // namespace cpw

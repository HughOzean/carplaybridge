#include "protocol.h"
#include "unicode.h"
#include "pdjson/pdjson.h"
#include <charconv>
#include <cmath>
#include <locale.h>

namespace cpw {
void Json::wrongType() { throw std::runtime_error("JSON value type mismatch"); }
Json::Json(std::initializer_list<std::pair<const std::string, Json>> values)
    : data_(Object(values)) {}
Json Json::object() { Json j; j.data_ = Object{}; return j; }
Json Json::array(std::initializer_list<Json> values) {
  Json j; j.data_ = Array(values); return j;
}
Json Json::binary(Binary value) { Json j; j.data_ = std::move(value); return j; }
size_t Json::size() const {
  if (is_null()) return 0;
  if (is_array()) return std::get<Array>(data_).size();
  if (is_object()) return std::get<Object>(data_).size();
  if (is_binary()) return std::get<Binary>(data_).size();
  if (is_string()) return std::get<std::string>(data_).size();
  return 1;
}
bool Json::contains(std::string_view key) const {
  return is_object() && std::get<Object>(data_).contains(key);
}
Json &Json::operator[](std::string_view key) {
  if (is_null()) data_ = Object{};
  if (!is_object()) wrongType();
  return std::get<Object>(data_)[std::string(key)];
}
const Json &Json::at(std::string_view key) const {
  if (!is_object()) wrongType();
  auto &object = std::get<Object>(data_);
  auto found = object.find(key);
  if (found == object.end()) throw std::runtime_error("JSON member missing");
  return found->second;
}
Json &Json::at(std::string_view key) {
  return const_cast<Json &>(std::as_const(*this).at(key));
}
const Json &Json::at(size_t index) const { return elements().at(index); }
Json &Json::at(size_t index) { return elements().at(index); }
void Json::push_back(Json value) {
  if (is_null()) data_ = Array{};
  elements().push_back(std::move(value));
}
const Json::Binary &Json::get_binary() const {
  if (!is_binary()) wrongType();
  return std::get<Binary>(data_);
}
const Json::Object &Json::members() const {
  if (!is_object()) wrongType();
  return std::get<Object>(data_);
}
Json::Array &Json::elements() {
  if (!is_array()) wrongType();
  return std::get<Array>(data_);
}
const Json::Array &Json::elements() const {
  if (!is_array()) wrongType();
  return std::get<Array>(data_);
}
bool Json::operator==(const Json &other) const {
  if (is_number_integer() && other.is_number_integer()) {
    if (is_number_unsigned() == other.is_number_unsigned()) return data_ == other.data_;
    const Json &s = is_number_unsigned() ? other : *this;
    const Json &u = is_number_unsigned() ? *this : other;
    return s.get<int64_t>() >= 0 && s.get<uint64_t>() == u.get<uint64_t>();
  }
  if ((is_number_integer() || is_number_float()) &&
      (other.is_number_integer() || other.is_number_float()))
    return get<double>() == other.get<double>();
  return data_ == other.data_;
}

namespace {
// libc conversion avoids pulling a second large floating-point conversion table
// into the APK. Use an explicit C numeric locale, without changing global locale.
struct NumericLocale {
#ifdef _WIN32
  _locale_t value = _create_locale(LC_NUMERIC, "C");
  ~NumericLocale() { if (value) _free_locale(value); }
  double read(const char *s, char **end) { return _strtod_l(s, end, value); }
  int write(char *s, size_t n, double d) { return _snprintf_l(s, n, "%.17g", value, d); }
#else
  locale_t value = newlocale(LC_NUMERIC_MASK, "C", nullptr);
  ~NumericLocale() { if (value) freelocale(value); }
  double read(const char *s, char **end) { return strtod_l(s, end, value); }
  int write(char *s, size_t n, double d) {
    locale_t previous = uselocale(value);
    int count = std::snprintf(s, n, "%.17g", d);
    uselocale(previous);
    return count;
  }
#endif
};
NumericLocale &numericLocale() {
  static NumericLocale locale;
  if (!locale.value) throw std::bad_alloc();
  return locale;
}
std::string token(json_stream &stream) {
  size_t n = 0;
  const char *s = json_get_string(&stream, &n);
  check(n > 0, "JSON token missing terminator");
  return {s, n - 1}; // pdjson's length includes the final NUL.
}
Json readValue(json_stream &stream, json_type type, unsigned depth, size_t &nodes) {
  check(depth < 48 && ++nodes <= 10000, "JSON nesting/value limit");
  switch (type) {
  case JSON_NULL: return {};
  case JSON_TRUE: return true;
  case JSON_FALSE: return false;
  case JSON_STRING: return token(stream);
  case JSON_NUMBER: {
    auto s = token(stream);
    if (s.find_first_of(".eE") == std::string::npos) {
      if (s.front() == '-') {
        int64_t n;
        auto r = std::from_chars(s.data(), s.data() + s.size(), n);
        if (r.ec == std::errc{} && r.ptr == s.data() + s.size()) return n;
      } else {
        uint64_t n;
        auto r = std::from_chars(s.data(), s.data() + s.size(), n);
        if (r.ec == std::errc{} && r.ptr == s.data() + s.size()) return n;
      }
    }
    char *end = nullptr;
    double n = numericLocale().read(s.c_str(), &end);
    check(end == s.data() + s.size() && std::isfinite(n), "JSON number overflow");
    return n;
  }
  case JSON_ARRAY: {
    Json value = Json::array();
    for (auto next = json_next(&stream); next != JSON_ARRAY_END; next = json_next(&stream))
      value.push_back(readValue(stream, next, depth + 1, nodes));
    return value;
  }
  case JSON_OBJECT: {
    Json value = Json::object();
    for (auto next = json_next(&stream); next != JSON_OBJECT_END; next = json_next(&stream)) {
      check(next == JSON_STRING, "JSON parse_error: expected member name");
      auto key = token(stream);
      value[key] = readValue(stream, json_next(&stream), depth + 1, nodes);
    }
    return value;
  }
  default:
    throw std::runtime_error(std::string("JSON parse_error: ") +
        (json_get_error(&stream) ? json_get_error(&stream) : "unexpected token"));
  }
}
void escaped(std::string &out, std::string_view s, bool ascii) {
  constexpr char hex[] = "0123456789abcdef";
  auto unit = [&](uint16_t c) {
    if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
    else if (c < 32 || (ascii && c >= 128)) {
      out += "\\u";
      for (int shift = 12; shift >= 0; shift -= 4) out += hex[(c >> shift) & 15];
    } else out += char(c);
  };
  out += '"';
  // Reuse the existing plist UTF validator/converter; no Unicode library.
  if (ascii) for (auto c : utf16(s)) unit(c);
  else {
    bool nonAscii = false;
    for (unsigned char c : s) { nonAscii |= c >= 128; unit(c); }
    if (nonAscii) (void)utf16(s);
  }
  out += '"';
}
void writeValue(std::string &out, const Json &value, bool ascii, unsigned depth) {
  check(depth < 48 && out.size() <= 8 * 1024 * 1024, "JSON output limit");
  if (value.is_null()) out += "null";
  else if (value.is_boolean()) out += value.get<bool>() ? "true" : "false";
  else if (value.is_number_integer()) {
    char buffer[32];
    auto end = value.is_number_unsigned()
      ? std::to_chars(buffer, buffer + sizeof(buffer), value.get<uint64_t>()).ptr
      : std::to_chars(buffer, buffer + sizeof(buffer), value.get<int64_t>()).ptr;
    out.append(buffer, end);
  } else if (value.is_number_float()) {
    double n = value.get<double>();
    if (!std::isfinite(n)) out += "null";
    else {
      char buffer[32];
      int count = numericLocale().write(buffer, sizeof(buffer), n);
      check(count > 0 && size_t(count) < sizeof(buffer), "JSON float format");
      out.append(buffer, size_t(count));
      if (std::strchr(buffer, '.') == nullptr && std::strchr(buffer, 'e') == nullptr)
        out += ".0";
    }
  } else if (value.is_string()) escaped(out, value.get<std::string>(), ascii);
  else if (value.is_array() || value.is_object()) {
    bool object = value.is_object(), first = true;
    out += object ? '{' : '[';
    auto emit = [&](const Json &child) {
      writeValue(out, child, ascii, depth + 1);
      first = false;
    };
    if (object) for (const auto &[key, child] : value.members()) {
      if (!first) out += ',';
      escaped(out, key, ascii); out += ':'; emit(child);
    } else for (const auto &child : value) {
      if (!first) out += ',';
      emit(child);
    }
    out += object ? '}' : ']';
  } else throw std::runtime_error("Binary protocol data requires plist");
}
} // namespace
Json Json::parse(std::string_view text) {
  check(text.size() <= 1024 * 1024, "JSON input limit");
  if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
  json_stream stream;
  json_open_buffer(&stream, text.data(), text.size());
  struct Guard { json_stream &s; ~Guard() { json_close(&s); } } guard{stream};
  json_set_streaming(&stream, false);
  size_t nodes = 0;
  auto value = readValue(stream, json_next(&stream), 0, nodes);
  check(json_next(&stream) == JSON_DONE, "JSON parse_error: trailing input");
  return value;
}
std::string Json::dump(bool ascii) const {
  std::string out;
  writeValue(out, *this, ascii, 0);
  check(out.size() <= 8 * 1024 * 1024, "JSON output limit");
  return out;
}
} // namespace cpw

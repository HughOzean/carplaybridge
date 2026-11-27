#pragma once
#include <cstdint>
#include <initializer_list>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace cpw {
// Protocol values include binary plist data, beyond JSON's text data model.
// Own every value: copies are independent and never reference parser storage.
class Json {
public:
  using Array = std::vector<Json>;
  using Object = std::map<std::string, Json, std::less<>>;
  using Binary = std::vector<uint8_t>;
private:
  std::variant<std::monostate, bool, int64_t, uint64_t, double,
               std::string, Array, Object, Binary> data_;
  [[noreturn]] static void wrongType();
public:
  Json() = default;
  Json(std::nullptr_t) {}
  Json(bool value) : data_(value) {}
  template<class T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>
  Json(T value) {
    if constexpr (std::is_signed_v<T>) data_ = int64_t(value);
    else data_ = uint64_t(value);
  }
  Json(double value) : data_(value) {}
  Json(const char *value) : data_(std::string(value)) {}
  Json(std::string value) : data_(std::move(value)) {}
  Json(std::initializer_list<std::pair<const std::string, Json>> values);
  static Json object();
  static Json array(std::initializer_list<Json> values = {});
  static Json binary(Binary value);
  static Json parse(std::string_view text);
  std::string dump(bool ascii = false) const;
  bool is_null() const { return data_.index() == 0; }
  bool is_boolean() const { return data_.index() == 1; }
  bool is_number_integer() const { return data_.index() == 2 || is_number_unsigned(); }
  bool is_number_unsigned() const { return data_.index() == 3; }
  bool is_number_float() const { return data_.index() == 4; }
  bool is_string() const { return data_.index() == 5; }
  bool is_array() const { return data_.index() == 6; }
  bool is_object() const { return data_.index() == 7; }
  bool is_binary() const { return data_.index() == 8; }
  size_t size() const;
  bool empty() const { return size() == 0; }
  bool contains(std::string_view key) const;
  Json &operator[](std::string_view key);
  const Json &operator[](std::string_view key) const { return at(key); }
  Json &operator[](size_t index) { return at(index); }
  const Json &operator[](size_t index) const { return at(index); }
  Json &at(std::string_view key);
  const Json &at(std::string_view key) const;
  Json &at(size_t index);
  const Json &at(size_t index) const;
  void push_back(Json value);
  const Binary &get_binary() const;
  const Object &members() const;
  Array &elements();
  const Array &elements() const;
  auto begin() { return elements().begin(); }
  auto end() { return elements().end(); }
  auto begin() const { return elements().begin(); }
  auto end() const { return elements().end(); }
  template<class T> T get() const {
    if constexpr (std::is_same_v<T, Json>) return *this;
    else if constexpr (std::is_same_v<T, std::string>) {
      if (!is_string()) wrongType();
      return std::get<std::string>(data_);
    } else if constexpr (std::is_same_v<T, bool>) {
      if (!is_boolean()) wrongType();
      return std::get<bool>(data_);
    } else if constexpr (std::is_arithmetic_v<T>) {
      // Preserve the existing plist integer bit-pattern conversions.
      if (data_.index() == 2) return static_cast<T>(std::get<int64_t>(data_));
      if (is_number_unsigned()) return static_cast<T>(std::get<uint64_t>(data_));
      if constexpr (std::is_floating_point_v<T>)
        if (is_number_float()) return static_cast<T>(std::get<double>(data_));
      wrongType();
    } else static_assert(!sizeof(T), "Unsupported protocol value conversion");
  }
  template<class T> T value(std::string_view key, T fallback) const {
    if (!is_object()) wrongType();
    return contains(key) ? at(key).get<T>() : fallback;
  }
  bool operator==(const Json &other) const;
};
} // namespace cpw

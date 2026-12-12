#include "loader_internal.hpp"

#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

namespace nd::data::loader_detail {

namespace {

bool is_hex_digit(char c) noexcept {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int hex_value(char c) noexcept {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  return c - 'A' + 10;
}

} // namespace

JsonFields::JsonFields(std::string file, const simdjson::dom::object& object,
                       std::vector<LoadIssue>& errors, std::vector<LoadIssue>& warnings,
                       std::string prefix)
    : file_(std::move(file)), object_(object), errors_(errors), warnings_(warnings),
      prefix_(std::move(prefix)) {}

std::string JsonFields::path(std::string_view name) const {
  std::string result = prefix_;
  result.append(name);
  return result;
}

bool JsonFields::has(std::string_view name) const {
  simdjson::dom::element value;
  return element(name, value);
}

bool JsonFields::element(std::string_view name, simdjson::dom::element& out) const {
  // object::operator[] возвращает simdjson_result; get() пишет значение только
  // при успехе. NO_SUCH_FIELD и есть «поля нет».
  const auto error = object_[name].get(out);
  return error == simdjson::SUCCESS;
}

void JsonFields::error(std::string_view field, std::string message) {
  errors_.push_back(LoadIssue{file_, path(field), std::move(message)});
}

void JsonFields::warn(std::string_view field, std::string message) {
  warnings_.push_back(LoadIssue{file_, path(field), std::move(message)});
}

bool JsonFields::string(std::string_view name, std::string& out, bool required) {
  simdjson::dom::element value;
  if (!element(name, value)) {
    out.clear();
    if (required) {
      error(name, "missing required string");
    }
    return !required;
  }
  std::string_view text;
  if (value.get_string().get(text) != simdjson::SUCCESS) {
    out.clear();
    error(name, "expected string");
    return false;
  }
  out.assign(text);
  return true;
}

bool JsonFields::number(std::string_view name, float& out, bool required) {
  simdjson::dom::element value;
  if (!element(name, value)) {
    if (required) {
      error(name, "missing required number");
    }
    return !required;
  }
  double parsed = 0.0;
  if (value.get_double().get(parsed) != simdjson::SUCCESS) {
    error(name, "expected number");
    return false;
  }
  out = static_cast<float>(parsed);
  return true;
}

bool JsonFields::integer(std::string_view name, std::int64_t& out, bool required) {
  simdjson::dom::element value;
  if (!element(name, value)) {
    if (required) {
      error(name, "missing required integer");
    }
    return !required;
  }
  std::int64_t parsed = 0;
  if (value.get_int64().get(parsed) == simdjson::SUCCESS) {
    out = parsed;
    return true;
  }
  // Схема требует integer, но числа с .0 из редакторов принимаем как целые.
  double as_double = 0.0;
  if (value.get_double().get(as_double) == simdjson::SUCCESS && as_double >= -9.0e18 &&
      as_double <= 9.0e18) {
    out = static_cast<std::int64_t>(as_double);
    return true;
  }
  error(name, "expected integer");
  return false;
}

bool JsonFields::boolean(std::string_view name, bool& out, bool required) {
  simdjson::dom::element value;
  if (!element(name, value)) {
    if (required) {
      error(name, "missing required boolean");
    }
    return !required;
  }
  bool parsed = false;
  if (value.get_bool().get(parsed) != simdjson::SUCCESS) {
    error(name, "expected boolean");
    return false;
  }
  out = parsed;
  return true;
}

bool JsonFields::array(std::string_view name, simdjson::dom::array& out, bool required) {
  simdjson::dom::element value;
  if (!element(name, value)) {
    if (required) {
      error(name, "missing required array");
    }
    return !required;
  }
  if (value.get_array().get(out) != simdjson::SUCCESS) {
    error(name, "expected array");
    return false;
  }
  return true;
}

bool JsonFields::object(std::string_view name, simdjson::dom::object& out, bool required) {
  simdjson::dom::element value;
  if (!element(name, value)) {
    if (required) {
      error(name, "missing required object");
    }
    return !required;
  }
  if (value.get_object().get(out) != simdjson::SUCCESS) {
    error(name, "expected object");
    return false;
  }
  return true;
}

bool JsonFields::color(std::string_view name, std::uint32_t& out, bool required) {
  std::string text;
  if (!string(name, text, required)) {
    return false;
  }
  if (text.empty() && !has(name)) {
    return true; // необязательное поле отсутствует
  }
  if (text.size() != 7 || text.front() != '#') {
    error(name, "expected color #RRGGBB");
    return false;
  }
  for (std::size_t index = 1; index < text.size(); ++index) {
    if (!is_hex_digit(text[index])) {
      error(name, "expected color #RRGGBB");
      return false;
    }
  }
  std::uint32_t value = 0;
  for (std::size_t index = 1; index < text.size(); ++index) {
    value = (value << 4) | static_cast<std::uint32_t>(hex_value(text[index]));
  }
  out = value;
  return true;
}

JsonFields JsonFields::child(std::string_view name, const simdjson::dom::object& object) const {
  std::string prefix = prefix_;
  prefix.append(name);
  prefix.push_back('.');
  return JsonFields(file_, object, errors_, warnings_, std::move(prefix));
}

JsonFields JsonFields::indexed(std::string_view name, std::size_t index,
                               const simdjson::dom::object& object) const {
  std::string prefix = prefix_;
  prefix.append(name);
  prefix.push_back('[');
  prefix.append(std::to_string(index));
  prefix.append("].");
  return JsonFields(file_, object, errors_, warnings_, std::move(prefix));
}

} // namespace nd::data::loader_detail

// Minimal JSON reader for the face worker's replies and readiness receipt.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace shiftloom::ma::perf {

struct Json {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool boolean = false;
  double number = 0.0;
  std::string text;                                 // String: decoded UTF-8
  std::vector<Json> items;                          // Array
  std::vector<std::pair<std::string, Json>> fields;  // Object; repeated keys are invalid

  const Json* get(const std::string& key) const;
  bool isNumber(double value) const { return type == Type::Number && number == value; }
  bool isString(const std::string& value) const { return type == Type::String && text == value; }
  // Strict parse of one complete document (bounded nesting and value count).
  static bool parse(const std::string& source, Json& out);
};

std::string jsonQuote(const std::string& text);

}  // namespace shiftloom::ma::perf

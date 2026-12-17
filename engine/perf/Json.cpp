#include "engine/perf/Json.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace shiftloom::ma::perf {
namespace {

constexpr int kMaxDepth = 32;
// A complete two-face reply uses fewer than 4,100 values, including XYZ
// arrays. Limit expansion separately from the transport's byte limit.
constexpr std::size_t kMaxValues = 8192;

struct Parser {
  const char* p;
  const char* end;
  std::size_t values = 0;

  void space() {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
  }
  bool eat(char c) {
    space();
    if (p < end && *p == c) {
      ++p;
      return true;
    }
    return false;
  }
  bool word(const char* w) {
    const std::size_t n = std::strlen(w);
    if (static_cast<std::size_t>(end - p) < n || std::memcmp(p, w, n) != 0) return false;
    p += n;
    return true;
  }
  bool hex4(unsigned& out) {
    if (end - p < 4) return false;
    out = 0;
    for (int i = 0; i < 4; ++i, ++p) {
      const char c = *p;
      out <<= 4;
      if (c >= '0' && c <= '9')
        out |= static_cast<unsigned>(c - '0');
      else if (c >= 'a' && c <= 'f')
        out |= static_cast<unsigned>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F')
        out |= static_cast<unsigned>(c - 'A' + 10);
      else
        return false;
    }
    return true;
  }
  static void utf8(std::string& s, unsigned c) {
    if (c < 0x80) {
      s += static_cast<char>(c);
    } else if (c < 0x800) {
      s += static_cast<char>(0xC0 | (c >> 6));
      s += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      s += static_cast<char>(0xE0 | (c >> 12));
      s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
      s += static_cast<char>(0x80 | (c & 0x3F));
    } else {
      s += static_cast<char>(0xF0 | (c >> 18));
      s += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
      s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
      s += static_cast<char>(0x80 | (c & 0x3F));
    }
  }
  bool string(std::string& out) {
    if (!eat('"')) return false;
    while (p < end) {
      const char c = *p++;
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return false;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (p >= end) return false;
      const char e = *p++;
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          unsigned u = 0;
          if (!hex4(u)) return false;
          if (u >= 0xD800 && u < 0xDC00) {
            unsigned lo = 0;
            if (!word("\\u") || !hex4(lo) || lo < 0xDC00 || lo >= 0xE000) return false;
            u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
          }
          utf8(out, u);
          break;
        }
        default: return false;
      }
    }
    return false;
  }
  bool value(Json& out, int depth) {
    if (depth > kMaxDepth || ++values > kMaxValues) return false;
    space();
    if (p >= end) return false;
    if (*p == '{') {
      ++p;
      out.type = Json::Type::Object;
      if (eat('}')) return true;
      std::set<std::string> keys;
      for (;;) {
        std::string key;
        Json item;
        if (!string(key) || !keys.insert(key).second || !eat(':') || !value(item, depth + 1)) return false;
        out.fields.emplace_back(std::move(key), std::move(item));
        if (eat('}')) return true;
        if (!eat(',')) return false;
      }
    }
    if (*p == '[') {
      ++p;
      out.type = Json::Type::Array;
      if (eat(']')) return true;
      for (;;) {
        Json item;
        if (!value(item, depth + 1)) return false;
        out.items.push_back(std::move(item));
        if (eat(']')) return true;
        if (!eat(',')) return false;
      }
    }
    if (*p == '"') {
      out.type = Json::Type::String;
      return string(out.text);
    }
    if (word("true")) {
      out.type = Json::Type::Bool;
      out.boolean = true;
      return true;
    }
    if (word("false")) {
      out.type = Json::Type::Bool;
      return true;
    }
    if (word("null")) return true;
    // Number: copied into a bounded terminated buffer; JSON uses '.' whatever the host locale is.
    std::string digits;
    while (p < end && (std::strchr("+-.eE", *p) != nullptr || (*p >= '0' && *p <= '9'))) digits += *p++;
    if (digits.empty() || digits[0] == '+' || digits[0] == '.') return false;
    double sign = 1.0, mantissa = 0.0;
    std::size_t i = 0;
    if (digits[i] == '-') {
      sign = -1.0;
      ++i;
    }
    int exponent = 0;
    bool any = false, dot = false;
    for (; i < digits.size() && digits[i] != 'e' && digits[i] != 'E'; ++i) {
      if (digits[i] == '.') {
        if (dot) return false;
        dot = true;
      } else if (digits[i] >= '0' && digits[i] <= '9') {
        any = true;
        if (mantissa < 1e18) {
          mantissa = mantissa * 10.0 + (digits[i] - '0');
          if (dot) --exponent;
        } else if (!dot) {
          ++exponent;
        }
      } else {
        return false;
      }
    }
    if (!any) return false;
    if (i < digits.size()) {
      ++i;
      int es = 1, e = 0;
      if (i < digits.size() && (digits[i] == '+' || digits[i] == '-')) es = digits[i++] == '-' ? -1 : 1;
      if (i >= digits.size()) return false;
      for (; i < digits.size(); ++i) {
        if (digits[i] < '0' || digits[i] > '9') return false;
        if (e < 100000) e = e * 10 + (digits[i] - '0');
      }
      exponent += es * e;
    }
    // Locale-independent correctly rounded conversion: an integer mantissa and exponent carry no decimal point.
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.0fe%d", mantissa, exponent);
    out.type = Json::Type::Number;
    out.number = sign * std::strtod(buffer, nullptr);
    return true;
  }
};

}  // namespace

const Json* Json::get(const std::string& key) const {
  if (type != Type::Object) return nullptr;
  for (const auto& f : fields)
    if (f.first == key) return &f.second;
  return nullptr;
}

bool Json::parse(const std::string& source, Json& out) {
  Parser parser{source.data(), source.data() + source.size()};
  out = Json();
  if (!parser.value(out, 0)) return false;
  parser.space();
  return parser.p == parser.end;
}

std::string jsonQuote(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char u[8];
      std::snprintf(u, sizeof u, "\\u%04x", static_cast<unsigned>(c));
      out += u;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

}  // namespace shiftloom::ma::perf

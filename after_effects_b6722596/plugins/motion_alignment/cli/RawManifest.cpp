#include "cli/RawManifest.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

#include "engine/NativeInput.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace shiftloom::ma {

namespace fs = std::filesystem;

// ---------------------------------------------------------------- Json value

Json Json::boolean(bool v) { Json j; j.type_ = Type::Bool; j.b_ = v; return j; }
Json Json::integer(std::int64_t v) { Json j; j.type_ = Type::Int; j.i_ = v; return j; }
Json Json::number(double v) {
  if (!std::isfinite(v)) throw std::runtime_error("JSON cannot represent a non-finite number");
  Json j; j.type_ = Type::Double; j.d_ = v; return j;
}
Json Json::string(std::string v) { Json j; j.type_ = Type::String; j.s_ = std::move(v); return j; }
Json Json::array() { Json j; j.type_ = Type::Array; return j; }
Json Json::object() { Json j; j.type_ = Type::Object; return j; }

bool Json::asBool() const {
  if (type_ != Type::Bool) throw std::runtime_error("JSON value is not a boolean");
  return b_;
}
std::int64_t Json::asInt() const {
  if (type_ != Type::Int) throw std::runtime_error("JSON value is not an integer");
  return i_;
}
double Json::asNumber() const {
  if (type_ == Type::Int) return static_cast<double>(i_);
  if (type_ == Type::Double) return d_;
  throw std::runtime_error("JSON value is not a number");
}
const std::string& Json::asString() const {
  if (type_ != Type::String) throw std::runtime_error("JSON value is not a string");
  return s_;
}
const std::vector<Json>& Json::items() const {
  if (type_ != Type::Array) throw std::runtime_error("JSON value is not an array");
  return items_;
}
void Json::push(Json v) {
  if (type_ != Type::Array) throw std::runtime_error("JSON value is not an array");
  items_.push_back(std::move(v));
}
Json& Json::set(const std::string& key, Json v) {
  if (type_ != Type::Object) throw std::runtime_error("JSON value is not an object");
  for (std::size_t i = 0; i < keys_.size(); ++i)
    if (keys_[i] == key) { items_[i] = std::move(v); return items_[i]; }
  keys_.push_back(key);
  items_.push_back(std::move(v));
  return items_.back();
}
const Json* Json::find(const std::string& key) const {
  if (type_ != Type::Object) return nullptr;
  for (std::size_t i = 0; i < keys_.size(); ++i)
    if (keys_[i] == key) return &items_[i];
  return nullptr;
}
const Json& Json::at(const std::string& key) const {
  const Json* v = find(key);
  if (v == nullptr) throw std::runtime_error("missing JSON member: " + key);
  return *v;
}
std::size_t Json::size() const { return items_.size(); }

namespace {

void escapeInto(std::string& out, const std::string& s) {
  out += '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  out += '"';
}

}  // namespace

void Json::write(std::string& out, int indent, int level) const {
  auto nl = [&](int lv) {
    if (indent > 0) { out += '\n'; out.append(static_cast<std::size_t>(indent * lv), ' '); }
  };
  switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += b_ ? "true" : "false"; break;
    case Type::Int: out += std::to_string(i_); break;
    case Type::Double: {
      char buf[64];
      auto res = std::to_chars(buf, buf + sizeof buf, d_);
      out.append(buf, res.ptr);
      break;
    }
    case Type::String: escapeInto(out, s_); break;
    case Type::Array:
      out += '[';
      for (std::size_t i = 0; i < items_.size(); ++i) {
        if (i) out += ',';
        nl(level + 1);
        items_[i].write(out, indent, level + 1);
      }
      if (!items_.empty()) nl(level);
      out += ']';
      break;
    case Type::Object:
      out += '{';
      for (std::size_t i = 0; i < items_.size(); ++i) {
        if (i) out += ',';
        nl(level + 1);
        escapeInto(out, keys_[i]);
        out += indent > 0 ? ": " : ":";
        items_[i].write(out, indent, level + 1);
      }
      if (!items_.empty()) nl(level);
      out += '}';
      break;
  }
}

std::string Json::dump(int indent) const {
  std::string out;
  write(out, indent, 0);
  return out;
}

namespace {

class Parser {
public:
  explicit Parser(const std::string& t) : t_(t) {}
  Json run() {
    skip();
    Json v = value(0);
    skip();
    if (p_ != t_.size()) fail("trailing characters");
    return v;
  }

private:
  [[noreturn]] void fail(const char* m) const {
    throw std::runtime_error(std::string("JSON parse error at byte ") + std::to_string(p_) + ": " + m);
  }
  void skip() {
    while (p_ < t_.size() && (t_[p_] == ' ' || t_[p_] == '\t' || t_[p_] == '\n' || t_[p_] == '\r')) ++p_;
  }
  bool eat(char c) {
    if (p_ < t_.size() && t_[p_] == c) { ++p_; return true; }
    return false;
  }
  void expect(const char* lit) {
    for (const char* c = lit; *c; ++c)
      if (!eat(*c)) fail("invalid literal");
  }
  Json value(int depth) {
    if (depth > 64) fail("nesting too deep");
    if (p_ >= t_.size()) fail("unexpected end");
    char c = t_[p_];
    if (c == '{') return object(depth);
    if (c == '[') return array(depth);
    if (c == '"') return Json::string(str());
    if (c == 't') { expect("true"); return Json::boolean(true); }
    if (c == 'f') { expect("false"); return Json::boolean(false); }
    if (c == 'n') { expect("null"); return Json(); }
    return number();
  }
  Json object(int depth) {
    ++p_;
    Json o = Json::object();
    skip();
    if (eat('}')) return o;
    for (;;) {
      skip();
      if (p_ >= t_.size() || t_[p_] != '"') fail("object key expected");
      std::string k = str();
      if (o.find(k) != nullptr) fail("duplicate object key");
      skip();
      if (!eat(':')) fail("':' expected");
      skip();
      o.set(k, value(depth + 1));
      skip();
      if (eat(',')) continue;
      if (eat('}')) return o;
      fail("',' or '}' expected");
    }
  }
  Json array(int depth) {
    ++p_;
    Json a = Json::array();
    skip();
    if (eat(']')) return a;
    for (;;) {
      skip();
      a.push(value(depth + 1));
      skip();
      if (eat(',')) continue;
      if (eat(']')) return a;
      fail("',' or ']' expected");
    }
  }
  static void utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  std::uint32_t hex4() {
    if (p_ + 4 > t_.size()) fail("bad \\u escape");
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      char c = t_[p_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= c - '0';
      else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
      else fail("bad \\u escape");
    }
    return v;
  }
  std::string str() {
    ++p_;
    std::string out;
    for (;;) {
      if (p_ >= t_.size()) fail("unterminated string");
      unsigned char c = static_cast<unsigned char>(t_[p_++]);
      if (c == '"') return out;
      if (c < 0x20) fail("control character in string");
      if (c != '\\') { out += static_cast<char>(c); continue; }
      if (p_ >= t_.size()) fail("unterminated escape");
      char e = t_[p_++];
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
          std::uint32_t cp = hex4();
          if (cp >= 0xD800 && cp < 0xDC00) {
            if (!(eat('\\') && eat('u'))) fail("lone surrogate");
            std::uint32_t lo = hex4();
            if (lo < 0xDC00 || lo > 0xDFFF) fail("bad surrogate pair");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            fail("lone surrogate");
          }
          if (cp == 0) fail("NUL escape not allowed");
          utf8(out, cp);
          break;
        }
        default: fail("bad escape");
      }
    }
  }
  Json number() {
    std::size_t start = p_;
    bool isInt = true;
    if (eat('-')) {}
    if (p_ >= t_.size() || !(t_[p_] >= '0' && t_[p_] <= '9')) fail("number expected");
    if (t_[p_] == '0') ++p_;
    else while (p_ < t_.size() && t_[p_] >= '0' && t_[p_] <= '9') ++p_;
    if (p_ < t_.size() && t_[p_] == '.') {
      isInt = false; ++p_;
      if (p_ >= t_.size() || !(t_[p_] >= '0' && t_[p_] <= '9')) fail("bad fraction");
      while (p_ < t_.size() && t_[p_] >= '0' && t_[p_] <= '9') ++p_;
    }
    if (p_ < t_.size() && (t_[p_] == 'e' || t_[p_] == 'E')) {
      isInt = false; ++p_;
      if (p_ < t_.size() && (t_[p_] == '+' || t_[p_] == '-')) ++p_;
      if (p_ >= t_.size() || !(t_[p_] >= '0' && t_[p_] <= '9')) fail("bad exponent");
      while (p_ < t_.size() && t_[p_] >= '0' && t_[p_] <= '9') ++p_;
    }
    const char* b = t_.data() + start;
    const char* e = t_.data() + p_;
    if (isInt) {
      std::int64_t v = 0;
      auto r = std::from_chars(b, e, v);
      if (r.ec != std::errc() || r.ptr != e) fail("integer out of range");
      return Json::integer(v);
    }
    double d = 0;
    auto r = std::from_chars(b, e, d);
    if (r.ec != std::errc() || r.ptr != e || !std::isfinite(d)) fail("number out of range");
    return Json::number(d);
  }
  const std::string& t_;
  std::size_t p_ = 0;
};

}  // namespace

Json Json::parse(const std::string& text) { return Parser(text).run(); }

// ------------------------------------------------------------------ metadata

namespace {

Json pair(std::int64_t a, std::int64_t b) {
  Json j = Json::array();
  j.push(Json::integer(a));
  j.push(Json::integer(b));
  return j;
}

Json intList(const std::int64_t* v, int n) {
  Json j = Json::array();
  for (int i = 0; i < n; ++i) j.push(Json::integer(v[i]));
  return j;
}

std::int64_t reqInt(const Json& j) { return j.asInt(); }

void readInts(const Json& j, std::int64_t* out, std::size_t n, const char* what) {
  const auto& it = j.items();
  if (it.size() != n) throw std::runtime_error(std::string("invalid frame metadata: ") + what + " has wrong length");
  for (std::size_t i = 0; i < n; ++i) out[i] = reqInt(it[i]);
}

}  // namespace

Json metaToJson(const FrameMeta& m) {
  Json o = Json::object();
  o.set("role", Json::string(m.role));
  o.set("frame", Json::integer(m.frame));
  o.set("range", pair(m.rangeFirst, m.rangeLast));
  o.set("time", pair(m.time.num, m.time.den));
  o.set("time_origin", pair(m.timeOrigin.num, m.timeOrigin.den));
  o.set("fps", pair(m.fps.num, m.fps.den));
  o.set("par", pair(m.par.num, m.par.den));
  o.set("view", Json::string(m.view));
  Json proxy = Json::array();
  for (const Rational& r : m.proxy) proxy.push(pair(r.num, r.den));
  o.set("proxy", proxy);
  o.set("format", intList(m.format, 4));
  o.set("bbox", intList(m.bbox, 4));
  Json ch = Json::array();
  for (char c : m.channels) ch.push(Json::string(std::string(1, c)));
  o.set("channels", ch);
  return o;
}

FrameMeta metaFromJson(const Json& j) {
  FrameMeta m;
  m.role = j.at("role").asString();
  m.frame = j.at("frame").asInt();
  std::int64_t range[2];
  readInts(j.at("range"), range, 2, "range");
  m.rangeFirst = range[0];
  m.rangeLast = range[1];
  auto timing = [&](const char* key, Rational& out) {
    const Json& v = j.at(key);
    if (v.type() != Json::Type::Array)
      throw std::runtime_error(std::string("invalid frame metadata: ") + key +
                               " must be a [num,den] pair (pre-R6 float timing is not accepted; re-import)");
    std::int64_t p[2];
    readInts(v, p, 2, key);
    out = {p[0], p[1]};
  };
  timing("time", m.time);
  timing("time_origin", m.timeOrigin);
  timing("fps", m.fps);
  std::int64_t par[2];
  readInts(j.at("par"), par, 2, "par");
  m.par = {par[0], par[1]};
  m.view = j.at("view").asString();
  const auto& px = j.at("proxy").items();
  if (px.size() != 2) throw std::runtime_error("invalid frame metadata: proxy must hold two pairs");
  for (int i = 0; i < 2; ++i) {
    std::int64_t r[2];
    readInts(px[i], r, 2, "proxy pair");
    m.proxy[i] = {r[0], r[1]};
  }
  readInts(j.at("format"), m.format, 4, "format");
  readInts(j.at("bbox"), m.bbox, 4, "bbox");
  m.channels.clear();
  for (const Json& c : j.at("channels").items()) m.channels += c.asString();
  const char* order = m.channels == "RGB" ? "RGB" : "RGBA";
  if (j.at("channels").size() != std::string(order).size()) throw std::runtime_error("invalid frame metadata: channels");
  for (std::size_t i = 0; i < j.at("channels").size(); ++i)
    if (j.at("channels").items()[i].asString() != std::string(1, order[i]))
      throw std::runtime_error("invalid frame metadata: channels must be R,G,B[,A]");
  validateMeta(m);
  return m;
}

std::string requireSafeRelativePath(const std::string& s) {
  auto bad = [&](const char* why) -> std::string {
    throw std::runtime_error(std::string("unsafe path in descriptor (") + why + ")");
  };
  if (s.empty()) return bad("empty");
  if (s.find('\0') != std::string::npos) return bad("NUL");
  if (s[0] == '/' || s[0] == '\\') return bad("absolute");
  if (s.find('\\') != std::string::npos) return bad("backslash");
  if (s.find(':') != std::string::npos) return bad("drive or stream separator");
  std::size_t start = 0;
  while (start <= s.size()) {
    std::size_t end = s.find('/', start);
    if (end == std::string::npos) end = s.size();
    const std::string seg = s.substr(start, end - start);
    if (seg.empty() || seg == "." || seg == "..") return bad("empty, '.' or '..' segment");
    start = end + 1;
  }
  return s;
}

fs::path resolveInside(const fs::path& base, const std::string& rel) {
  requireSafeRelativePath(rel);
  std::error_code ec;
  fs::path b = fs::weakly_canonical(base, ec);
  if (ec) throw std::runtime_error("cannot resolve directory: " + base.u8string());
  fs::path full = fs::weakly_canonical(b / fs::u8path(rel), ec);
  if (ec) throw std::runtime_error("cannot resolve path: " + rel);
  auto bi = b.begin();
  auto fi = full.begin();
  for (; bi != b.end(); ++bi, ++fi)
    if (fi == full.end() || *fi != *bi) throw std::runtime_error("path escapes its directory: " + rel);
  return full;
}

// ---------------------------------------------------------------- descriptor

std::string writeNativeDescriptor(const std::vector<DescriptorEntry>& entries) {
  Json root = Json::object();
  root.set("version", Json::integer(1));
  Json frames = Json::array();
  for (const auto& e : entries) {
    Json f = Json::object();
    f.set("meta", metaToJson(e.meta));
    f.set("raw", Json::string(e.raw));
    frames.push(f);
  }
  root.set("frames", frames);
  return root.dump(1) + "\n";
}

std::vector<DescriptorEntry> parseNativeDescriptor(const std::string& text) {
  Json root = Json::parse(text);
  if (root.at("version").asInt() != 1) throw std::runtime_error("unsupported descriptor version");
  std::vector<DescriptorEntry> out;
  for (const Json& f : root.at("frames").items()) {
    DescriptorEntry e;
    e.meta = metaFromJson(f.at("meta"));
    e.raw = requireSafeRelativePath(f.at("raw").asString());
    out.push_back(std::move(e));
  }
  if (out.empty()) throw std::runtime_error("descriptor has no frames");
  validateDescriptorLayout(out);
  return out;
}

void validateDescriptorLayout(const std::vector<DescriptorEntry>& entries) {
  if (entries.empty()) throw std::runtime_error("descriptor has no frames");
  struct RoleInfo {
    bool seen = false;
    FrameMeta ref;  // first entry of the role: constant fields are compared against it
    std::map<std::string, std::set<std::int64_t>> views;
  };
  RoleInfo roles[2];
  int phase = 0;  // targets first, then sources
  const FrameMeta* prev = nullptr;
  for (const auto& e : entries) {
    const FrameMeta& m = e.meta;
    const int idx = m.role == "target" ? 0 : 1;
    if (idx < phase) throw std::runtime_error("descriptor frames must list target before source");
    if (idx > phase) { phase = idx; prev = nullptr; }
    if (prev != nullptr) {
      if (m.frame < prev->frame || (m.frame == prev->frame && !(prev->view < m.view)))
        throw std::runtime_error("descriptor frames must ascend by frame then view (no duplicates)");
    }
    prev = &m;
    RoleInfo& r = roles[idx];
    if (!r.seen) {
      r.seen = true;
      r.ref = m;
    } else {
      auto same = [](const Rational& a, const Rational& b) { return a.num == b.num && a.den == b.den; };
      auto inconsistent = [](const char* what) {
        throw std::runtime_error(std::string("descriptor role has inconsistent ") + what);
      };
      const FrameMeta& f = r.ref;
      if (f.rangeFirst != m.rangeFirst || f.rangeLast != m.rangeLast) inconsistent("range");
      if (!same(f.fps, m.fps)) inconsistent("fps");
      if (!same(f.timeOrigin, m.timeOrigin)) inconsistent("time_origin");
      if (!same(f.par, m.par)) inconsistent("par");
      if (f.channels != m.channels) inconsistent("channels");
      if (!same(f.proxy[0], m.proxy[0]) || !same(f.proxy[1], m.proxy[1])) inconsistent("proxy");
      for (int k = 0; k < 4; ++k)
        if (f.format[k] != m.format[k]) inconsistent("format");
    }
    if (!r.views[m.view].insert(m.frame).second) throw std::runtime_error("duplicate frame/view in descriptor");
  }
  for (int i = 0; i < 2; ++i) {
    const RoleInfo& r = roles[i];
    if (!r.seen) throw std::runtime_error(std::string("descriptor lacks ") + (i == 0 ? "target" : "source") + " frames");
    for (const auto& v : r.views) {
      const std::uint64_t want = static_cast<std::uint64_t>(r.ref.rangeLast - r.ref.rangeFirst) + 1;
      if (v.second.size() != want) throw std::runtime_error("descriptor is missing frames for a view");
    }
  }
}

// ------------------------------------------------------------------ identity

ContentReport makeReport(const std::vector<DescriptorEntry>& entries, const std::vector<Digest>& digests) {
  if (entries.size() != digests.size()) throw std::runtime_error("identity: partial digests");
  ContentReport rep;
  std::vector<Digest> seq[2];
  for (std::size_t i = 0; i < entries.size(); ++i) {
    rep.frames.push_back({entries[i].meta, digests[i]});
    seq[entries[i].meta.role == "target" ? 0 : 1].push_back(digests[i]);
  }
  if (seq[0].empty() || seq[1].empty()) throw std::runtime_error("identity: both roles are required");
  rep.target = sequenceDigest("target", seq[0]);
  rep.source = sequenceDigest("source", seq[1]);
  return rep;
}

ContentReport digestDescriptor(const std::vector<DescriptorEntry>& entries, const fs::path& baseDir) {
  validateDescriptorLayout(entries);
  std::vector<Digest> digests;
  digests.reserve(entries.size());
  for (const auto& e : entries) {
    throwIfCancelled();
    NativeFrameReader reader(resolveInside(baseDir, e.raw), e.meta);
    FrameIdentity id(e.meta);
    // Full-format raster; identity masks outside bbox ∩ format to +0.
    reader.readRegion(e.meta.format[0], e.meta.format[1], e.meta.format[0] + e.meta.format[2],
                      e.meta.format[1] + e.meta.format[3],
                      [&](std::int64_t, std::int64_t, const std::uint8_t* px, std::size_t n) { id.addPixels(px, n); });
    digests.push_back(id.finish());
  }
  return makeReport(entries, digests);
}

std::string contentReportToJson(const ContentReport& rep) {
  Json root = Json::object();
  root.set("version", Json::integer(1));
  Json frames = Json::array();
  for (const auto& f : rep.frames) {
    Json o = Json::object();
    o.set("meta", metaToJson(f.meta));
    o.set("sha256", Json::string(toHex(f.digest)));
    frames.push(o);
  }
  root.set("frames", frames);
  Json seq = Json::object();
  seq.set("target", Json::string(toHex(rep.target)));
  seq.set("source", Json::string(toHex(rep.source)));
  root.set("sequences", seq);
  return root.dump(1) + "\n";
}

// --------------------------------------------------------------------- files

std::string readTextFile(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open file: " + file.u8string());
  std::ostringstream ss;
  ss << in.rdbuf();
  if (in.bad()) throw std::runtime_error("read error: " + file.u8string());
  return ss.str();
}

void writeTextFile(const fs::path& file, const std::string& text) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  if (!out) throw std::runtime_error("cannot create file: " + file.u8string());
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  out.flush();
  if (!out) throw std::runtime_error("write failed: " + file.u8string());
  out.close();
  if (out.fail()) throw std::runtime_error("close failed: " + file.u8string());
}

std::string uniqueToken() {
  std::random_device rd;
  char buf[24];
  std::snprintf(buf, sizeof buf, "%08x%08x", rd(), rd());
  return buf;
}

void writeTextFileAtomic(const fs::path& file, const std::string& text) {
  fs::path tmp = file;
  tmp += ".tmp-" + uniqueToken();
  try {
    writeTextFile(tmp, text);
    fs::rename(tmp, file);
  } catch (...) {
    std::error_code ec;
    fs::remove(tmp, ec);
    throw;
  }
}

ImportLock::ImportLock(const fs::path& file) : path_(file) {
  const std::string who = "pid-token " + uniqueToken() + "\n";
  auto refuse = [&]() {
    throw std::runtime_error("another import holds the output lock (or a stale lock was left by a crashed import): " +
                             file.u8string() + ". If you are certain no import is running, remove that file manually; "
                             "stale locks are never broken automatically.");
  };
#ifdef _WIN32
  HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    const DWORD e = GetLastError();
    if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS || e == ERROR_SHARING_VIOLATION) refuse();
    throw std::runtime_error("cannot create import lock " + file.u8string() + " (error " + std::to_string(e) + ")");
  }
  DWORD wrote = 0;
  WriteFile(h, who.data(), static_cast<DWORD>(who.size()), &wrote, nullptr);
  handle_ = reinterpret_cast<std::intptr_t>(h);
#else
  int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
  if (fd < 0) {
    if (errno == EEXIST) refuse();
    throw std::runtime_error("cannot create import lock " + file.u8string() + ": " + std::strerror(errno));
  }
  if (::write(fd, who.data(), who.size()) < 0) { /* informational only */ }
  handle_ = fd;
#endif
}

ImportLock::~ImportLock() {
  if (handle_ == -1) return;
#ifdef _WIN32
  CloseHandle(reinterpret_cast<HANDLE>(handle_));
#else
  ::close(static_cast<int>(handle_));
#endif
  std::error_code ec;
  fs::remove(path_, ec);  // only the lock this object created
  if (ec) std::fprintf(stderr, "warning: could not remove own import lock %s; remove it manually\n", path_.u8string().c_str());
}

void publishImport(const fs::path& manifestTemp, const fs::path& manifestFinal, const std::vector<JsonPublish>& compat) {
  fs::rename(manifestTemp, manifestFinal);  // single commit point; throws with previous manifest intact
  std::string failed;
  for (const JsonPublish& j : compat) {
    std::error_code ec;
    fs::rename(j.temp, j.final, ec);
    if (ec) failed += " " + j.final.u8string() + " (" + ec.message() + "; unreplaced temp: " + j.temp.u8string() + ")";
  }
  if (!failed.empty())
    throw std::runtime_error("import COMMITTED (manifest " + manifestFinal.u8string() +
                             " is complete and self-consistent) but compatibility entry points were not updated:" + failed);
}

namespace {

bool validGenerationToken(const std::string& t) {
  if (t.size() != 20 || t.compare(0, 4, "gen-") != 0) return false;
  for (std::size_t i = 4; i < t.size(); ++i) {
    const char c = t[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

bool isRealDirectory(const fs::path& p) {
  std::error_code ec;
  const fs::file_status st = fs::symlink_status(p, ec);
  return !ec && st.type() == fs::file_type::directory;  // symlink/junction/other -> false
}

bool pathInside(const fs::path& inner, const fs::path& outer) {
  auto o = outer.begin();
  auto i = inner.begin();
  for (; o != outer.end(); ++o, ++i)
    if (i == inner.end() || *i != *o) return false;
  return true;
}

}  // namespace

std::optional<PreviousGeneration> findOwnedPreviousGeneration(const fs::path& manifestPath, const fs::path& manifestDir) {
  try {
    std::error_code ec;
    if (!fs::is_regular_file(manifestPath, ec) || fs::is_symlink(manifestPath, ec)) return std::nullopt;
    const Json m = Json::parse(readTextFile(manifestPath));
    if (m.at("schema").asString() != "shiftloom.motion_alignment.raw_manifest") return std::nullopt;
    const std::int64_t version = m.at("version").asInt();
    if (version != 1 && version != 2) return std::nullopt;
    const std::string token = m.at("generation").asString();
    if (!validGenerationToken(token)) return std::nullopt;
    const std::string descPath = requireSafeRelativePath(m.at("descriptor").at("path").asString());
    const std::string contPath = requireSafeRelativePath(m.at("content").at("path").asString());
    const std::string descTail = "/" + token + "/native-frames.json";
    const std::string contTail = "/" + token + "/content.json";
    auto baseOf = [&](const std::string& path, const std::string& tail, const std::string& bare, std::string& base) {
      if (path == bare) { base.clear(); return true; }
      if (path.size() > tail.size() && path.compare(path.size() - tail.size(), tail.size(), tail) == 0) {
        base = path.substr(0, path.size() - tail.size());
        return true;
      }
      return false;
    };
    std::string baseD, baseC;
    if (!baseOf(descPath, descTail, token + "/native-frames.json", baseD)) return std::nullopt;
    if (!baseOf(contPath, contTail, token + "/content.json", baseC)) return std::nullopt;
    if (baseD != baseC) return std::nullopt;
    // Walk <manifestDir>/<base...>/<token>: every component a real directory.
    fs::path dir = manifestDir;
    std::string rel = baseD.empty() ? token : baseD + "/" + token;
    requireSafeRelativePath(rel);
    std::size_t start = 0;
    while (start <= rel.size()) {
      std::size_t end = rel.find('/', start);
      if (end == std::string::npos) end = rel.size();
      dir /= fs::u8path(rel.substr(start, end - start));
      if (!isRealDirectory(dir)) return std::nullopt;
      start = end + 1;
    }
    // Immutable documents must be regular files matching the recorded hashes.
    auto matches = [&](const char* name, const Json& ref) {
      const fs::path f = dir / name;
      const fs::file_status st = fs::symlink_status(f, ec);
      if (ec || st.type() != fs::file_type::regular) return false;
      return toHex(hashFile(f)) == ref.at("sha256").asString();
    };
    if (!matches("native-frames.json", m.at("descriptor")) || !matches("content.json", m.at("content"))) return std::nullopt;
    return PreviousGeneration{dir, token};
  } catch (...) {
    return std::nullopt;  // unparseable / unprovable: keep existing data
  }
}

std::string retirePreviousGeneration(const PreviousGeneration& prev, const fs::path& current,
                                     const std::vector<fs::path>& protectedPaths) {
  std::error_code ec;
  const fs::path cur = fs::weakly_canonical(current, ec);
  const fs::path dir = fs::weakly_canonical(prev.dir, ec);
  if (ec) return "previous generation kept (cannot resolve): " + prev.dir.u8string();
  if (dir == cur || pathInside(cur, dir)) return "previous generation kept (overlaps the new generation): " + prev.dir.u8string();
  for (const fs::path& p : protectedPaths) {
    std::error_code e2;
    const fs::path c = fs::weakly_canonical(p, e2);
    if (!e2 && (pathInside(c, dir) || pathInside(dir, c)))
      return "previous generation kept (contains or is contained by a protected path): " + prev.dir.u8string();
  }
  if (!isRealDirectory(prev.dir)) return "previous generation kept (no longer a plain directory): " + prev.dir.u8string();
  fs::remove_all(prev.dir, ec);  // does not follow symlinks
  if (ec) return "previous generation could not be fully removed (" + ec.message() + "); remaining: " + prev.dir.u8string();
  return std::string();
}

}  // namespace shiftloom::ma

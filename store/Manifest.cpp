// Versioned manifest and canonical settings/edits encoding (SERIALIZATION.md). T12.
#include "store/Internal.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

namespace shiftloom::store {
namespace {

struct Writer {
  std::string out;
  void u8(std::uint8_t v) { out += static_cast<char>(v); }
  void u32(std::uint32_t v) {
    for (int i = 0; i < 4; ++i) u8(static_cast<std::uint8_t>(v >> (8 * i)));
  }
  void u64(std::uint64_t v) {
    for (int i = 0; i < 8; ++i) u8(static_cast<std::uint8_t>(v >> (8 * i)));
  }
  void i64(std::int64_t v) { u64(static_cast<std::uint64_t>(v)); }
  void count(std::size_t n) {
    if (n > 0xFFFFFFFFu) throw StoreError(Code::InvalidArgument, "result store: record too large");
    u32(static_cast<std::uint32_t>(n));
  }
  void str(const std::string& v) {
    count(v.size());
    out += v;
  }
  void digest(const Digest& d) { out.append(reinterpret_cast<const char*>(d.data()), d.size()); }
};

[[noreturn]] void damaged() { throw StoreError(Code::DamagedManifest, "result store: damaged saved record"); }

struct Reader {
  const std::string& in;
  std::size_t at = 0, end = 0;
  const char* take(std::size_t n) {
    if (n > end - at) damaged();
    const char* p = in.data() + at;
    at += n;
    return p;
  }
  std::uint8_t u8() { return static_cast<std::uint8_t>(*take(1)); }
  std::uint32_t u32() {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= std::uint32_t(u8()) << (8 * i);
    return v;
  }
  std::uint64_t u64() {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= std::uint64_t(u8()) << (8 * i);
    return v;
  }
  std::int64_t i64() { return static_cast<std::int64_t>(u64()); }
  std::size_t count(std::size_t minItemBytes) {
    const std::size_t n = u32();
    if (n > (end - at) / minItemBytes) damaged();
    return n;
  }
  std::string str(std::size_t limit = SIZE_MAX) {
    const std::size_t n = count(1);
    if (n > limit) damaged();
    return std::string(take(n), n);
  }
  Digest digest() {
    Digest d;
    std::memcpy(d.data(), take(d.size()), d.size());
    return d;
  }
};

Settings sorted(Settings s) {
  std::sort(s.begin(), s.end());
  for (std::size_t i = 1; i < s.size(); ++i)
    if (s[i].first == s[i - 1].first) throw StoreError(Code::InvalidArgument, "result store: duplicate setting " + s[i].first);
  return s;
}

void writeSettings(Writer& w, const Settings& settings) {
  const Settings s = sorted(settings);
  w.count(s.size());
  for (const auto& kv : s) {
    w.str(kv.first);
    w.str(kv.second);
  }
}

void writeEdits(Writer& w, const Edits& e) {
  w.count(e.markerStarts.size());
  for (const Rational& t : e.markerStarts) {
    w.i64(t.num);
    w.i64(t.den);
  }
  w.str(e.frames);
  w.count(e.pairs.size());
  for (const auto& p : e.pairs) {
    w.i64(p.first);
    w.i64(p.second);
  }
  w.u8(e.holdEnabled ? 1 : 0);
  w.i64(e.holdEnabled ? e.holdFrame : 0);
}

std::string checksum(const std::string& body, std::size_t size) {
  ma::Sha256 sha;
  sha.update(body.data(), size);
  const Digest d = sha.finish();
  return std::string(reinterpret_cast<const char*>(d.data()), d.size());
}

constexpr char kPrefix[] = "SLRS:";
constexpr std::size_t kPrefixSize = 5;

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

}  // namespace

namespace detail {

std::string canonicalSettings(const Settings& settings) {
  Writer w;
  writeSettings(w, settings);
  return w.out;
}

std::string canonicalEdits(const Edits& edits) {
  Writer w;
  writeEdits(w, edits);
  return w.out;
}

bool validPayloadName(const std::string& name) {
  if (name.empty() || name.size() > 200 || name.front() == '.' || name.back() == '.') return false;
  if (!std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
      }))
    return false;
  // Windows reserved device basenames are refused case-insensitively, with or without extension
  // (CON.bin, COM1.dat, NUL ...). Trailing spaces are stripped first: Win32 name resolution ignores them.
  std::string base = name;
  while (!base.empty() && base.back() == ' ') base.pop_back();
  const std::size_t dot = base.find('.');
  if (dot != std::string::npos) base.erase(dot);
  std::string upper;
  upper.reserve(base.size());
  for (char c : base) upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" || upper == "CONOUT$" || upper == "CONIN$")
    return false;
  if (upper.size() == 4 && (upper.compare(0, 3, "COM") == 0 || upper.compare(0, 3, "LPT") == 0)) {
    const char digit = upper[3];
    if (digit >= '0' && digit <= '9') return false;
  }
  return true;
}

const char* outputStructureError(Kind kind, bool maskConnected, const OutputRecord& o) {
  for (const InputKey& key : o.required) {
    if (key.view != o.view) return "required input view does not match the output view";
    if (kind == Kind::FrameRepair) {
      if (key.role != Role::Source) return "Frame Repair requires only Source inputs";
    } else if (key.role == Role::Mask && !maskConnected) {
      return "mask input recorded without a mask";
    }
  }
  for (std::size_t i = 0; i < o.required.size(); ++i)
    for (std::size_t j = i + 1; j < o.required.size(); ++j)
      if (o.required[i] == o.required[j]) return "duplicate required input";
  const auto has = [&](Role role, std::int64_t frame) {
    return std::any_of(o.required.begin(), o.required.end(),
                       [&](const InputKey& k) { return k.role == role && k.frame == frame; });
  };
  if (kind == Kind::FrameRepair) {
    // An unrepairable frame stays a legitimate passthrough: no donors or payload are required.
    if (o.state != OutputState::Resolved) return nullptr;
    if (!has(Role::Source, o.frame)) return "a repaired frame must require its own Source frame";
    // Donor views already match o.view (checked above), so this is a same-view bracket:
    // a resolved repair needs a Source strictly below AND strictly above the output frame.
    bool below = false, above = false;
    for (const InputKey& key : o.required)
      if (key.role == Role::Source && key.frame != o.frame) {
        if (key.frame < o.frame) below = true;
        else above = true;
      }
    if (!below || !above) return "a repaired frame must require Source donors strictly below and strictly above";
    if (o.files.empty()) return "a repaired frame must carry its saved payload";
  } else {
    if (!has(Role::Target, o.frame)) return "a Motion Align frame must require its own Target frame";
    if (maskConnected && !std::any_of(o.required.begin(), o.required.end(),
                                      [](const InputKey& k) { return k.role == Role::Mask; }))
      return "a masked Motion Align frame must require its mask";
    if (o.state == OutputState::Resolved &&
        !std::any_of(o.required.begin(), o.required.end(), [](const InputKey& k) { return k.role == Role::Source; }))
      return "a resolved Motion Align frame must require at least one Source donor";
  }
  return nullptr;
}

bool validUuid(const std::string& v) {
  if (v.size() != 36) return false;
  for (std::size_t i = 0; i < v.size(); ++i) {
    const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
    if (dash ? v[i] != '-' : hexValue(v[i]) < 0) return false;
  }
  return true;
}

}  // namespace detail

bool operator==(const InputKey& a, const InputKey& b) {
  return a.role == b.role && a.frame == b.frame && a.view == b.view;
}

const OutputRecord* Manifest::find(std::int64_t frame, const std::string& view) const {
  for (const OutputRecord& o : snapshot.outputs)
    if (o.frame == frame && o.view == view) return &o;
  return nullptr;
}

Digest settingsRevision(const Settings& settings) {
  const std::string s = detail::canonicalSettings(settings);
  ma::Sha256 sha;
  sha.update(s.data(), s.size());
  return sha.finish();
}

std::string serializeManifest(const Manifest& m) {
  Writer w;
  w.out = "SLRM";
  w.u32(kManifestVersion);
  w.u8(static_cast<std::uint8_t>(m.kind));
  w.str(m.instanceUid);
  w.str(m.generationUuid);
  w.str(m.root);
  for (int i = 0; i < 4; ++i) w.i64(1);  // recorded render scale: full, [1,1] x [1,1]
  writeSettings(w, m.snapshot.settings);
  writeEdits(w, m.snapshot.edits);
  w.u8(m.snapshot.maskConnected ? 1 : 0);
  w.count(m.inputs.size());
  for (const InputRecord& in : m.inputs) {
    w.u8(static_cast<std::uint8_t>(in.key.role));
    w.i64(in.key.frame);
    w.str(in.key.view);
    w.digest(in.digest);
  }
  w.count(m.files.size());
  for (const FileRecord& f : m.files) {
    w.str(f.name);
    w.u64(f.size);
    w.digest(f.sha256);
  }
  w.count(m.snapshot.outputs.size());
  for (const OutputRecord& o : m.snapshot.outputs) {
    w.i64(o.frame);
    w.str(o.view);
    w.u8(static_cast<std::uint8_t>(o.state));
    w.count(o.required.size());
    for (const InputKey& key : o.required) {
      std::size_t i = 0;
      while (i < m.inputs.size() && !(m.inputs[i].key == key)) ++i;
      if (i == m.inputs.size()) throw StoreError(Code::InvalidArgument, "result store: required input was not recorded");
      w.count(i);
    }
    w.count(o.files.size());
    for (const std::string& name : o.files) {
      std::size_t i = 0;
      while (i < m.files.size() && m.files[i].name != name) ++i;
      if (i == m.files.size()) throw StoreError(Code::InvalidArgument, "result store: payload was not added: " + name);
      w.count(i);
    }
    w.count(o.recipe.size());
    w.out.append(o.recipe.begin(), o.recipe.end());
  }
  w.out += checksum(w.out, w.out.size());

  static const char* hex = "0123456789abcdef";
  std::string text = kPrefix;
  text.reserve(kPrefixSize + 2 * w.out.size());
  for (char c : w.out) {
    const auto b = static_cast<std::uint8_t>(c);
    text += hex[b >> 4];
    text += hex[b & 15];
  }
  return text;
}

static Manifest decodeManifest(const std::string& text, bool repair) {
  if (repair && text.size() > (8u << 20)) damaged();
  if (text.compare(0, kPrefixSize, kPrefix) != 0 || (text.size() - kPrefixSize) % 2 != 0) damaged();
  std::string bytes;
  bytes.reserve((text.size() - kPrefixSize) / 2);
  for (std::size_t i = kPrefixSize; i < text.size(); i += 2) {
    const int hi = hexValue(text[i]), lo = hexValue(text[i + 1]);
    if (hi < 0 || lo < 0) damaged();
    bytes += static_cast<char>((hi << 4) | lo);
  }
  Reader r{bytes, 0, bytes.size()};
  if (std::memcmp(r.take(4), "SLRM", 4) != 0) damaged();
  const std::uint32_t version = r.u32();
  // Version is checked before anything whose layout a newer plug-in may have changed.
  if (version > kManifestVersion)
    throw StoreError(Code::NewerVersion, "result store: made by a newer plug-in", Reason::NewerPlugin);
  if (version != kManifestVersion || bytes.size() < 40) damaged();
  const std::size_t body = bytes.size() - 32;
  if (bytes.compare(body, 32, checksum(bytes, body)) != 0) damaged();
  r.end = body;

  auto bounded = [&](size_t minimum, size_t limit) {
    auto n = r.count(minimum);
    if (repair && n > limit) damaged();
    return n;
  };
  Manifest m;
  const std::uint8_t kind = r.u8();
  if (kind != 1 && kind != 2) damaged();
  m.kind = static_cast<Kind>(kind);
  m.instanceUid = r.str(repair ? 36 : SIZE_MAX);
  m.generationUuid = r.str(repair ? 36 : SIZE_MAX);
  m.root = r.str(repair ? 4096 : SIZE_MAX);
  // Containment: the only paths ever opened are root/<uuid>/<uuid>/<plain name>.
  if (!detail::validUuid(m.instanceUid) || !detail::validUuid(m.generationUuid) || !detail::fromUtf8(m.root).is_absolute())
    damaged();
  for (int i = 0; i < 4; ++i)
    if (r.i64() != 1) damaged();
  for (std::size_t n = bounded(8, 16); n > 0; --n) {
    std::string name = r.str(repair ? 64 : SIZE_MAX);
    std::string value = r.str(repair ? 4096 : SIZE_MAX);
    m.snapshot.settings.emplace_back(std::move(name), std::move(value));
  }
  Edits& e = m.snapshot.edits;
  for (std::size_t n = bounded(16, 0); n > 0; --n) {
    Rational t;
    t.num = r.i64();
    t.den = r.i64();
    e.markerStarts.push_back(t);
  }
  e.frames = r.str(repair ? 65536 : SIZE_MAX);
  for (std::size_t n = bounded(16, 0); n > 0; --n) {
    const std::int64_t target = r.i64();
    const std::int64_t source = r.i64();
    e.pairs.emplace_back(target, source);
  }
  e.holdEnabled = r.u8() != 0;
  e.holdFrame = r.i64();
  m.snapshot.maskConnected = r.u8() != 0;
  for (std::size_t n = bounded(45, 4096); n > 0; --n) {
    InputRecord in;
    const std::uint8_t role = r.u8();
    if (role < 1 || role > 3) damaged();
    in.key.role = static_cast<Role>(role);
    in.key.frame = r.i64();
    in.key.view = r.str(repair ? 64 : SIZE_MAX);
    in.digest = r.digest();
    m.inputs.push_back(std::move(in));
  }
  for (std::size_t n = bounded(44, 4096); n > 0; --n) {
    FileRecord f;
    f.name = r.str(repair ? 64 : SIZE_MAX);
    f.size = r.u64();
    f.sha256 = r.digest();
    if (!detail::validPayloadName(f.name)) damaged();
    m.files.push_back(std::move(f));
  }
  std::set<std::pair<std::int64_t, std::string>> seen;
  for (std::size_t n = bounded(25, 4096); n > 0; --n) {
    OutputRecord o;
    o.frame = r.i64();
    o.view = r.str(repair ? 64 : SIZE_MAX);
    const std::uint8_t state = r.u8();
    if (state != 1 && state != 2) damaged();
    o.state = static_cast<OutputState>(state);
    for (std::size_t k = bounded(4, 3); k > 0; --k) {
      const std::uint32_t i = r.u32();
      if (i >= m.inputs.size()) damaged();
      o.required.push_back(m.inputs[i].key);
    }
    for (std::size_t k = bounded(4, 1); k > 0; --k) {
      const std::uint32_t i = r.u32();
      if (i >= m.files.size()) damaged();
      o.files.push_back(m.files[i].name);
    }
    const std::size_t size = bounded(1, 0);
    const auto* p = reinterpret_cast<const std::uint8_t*>(r.take(size));
    o.recipe.assign(p, p + size);
    // Restore enforces the same structural floor as publication: incomplete evidence never succeeds.
    if (!seen.emplace(o.frame, o.view).second)
      throw StoreError(Code::DamagedManifest, "result store: damaged saved record: duplicate output frame");
    if (const char* why = detail::outputStructureError(m.kind, m.snapshot.maskConnected, o))
      throw StoreError(Code::DamagedManifest, std::string("result store: damaged saved record: ") + why);
    m.snapshot.outputs.push_back(std::move(o));
  }
  if (r.at != r.end) damaged();
  return m;
}

Manifest parseManifest(const std::string& text) { return decodeManifest(text, false); }
Manifest parseRepairManifest(const std::string& text) { return decodeManifest(text, true); }

}  // namespace shiftloom::store

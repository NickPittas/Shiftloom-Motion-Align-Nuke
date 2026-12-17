// Strict RIFE session: port of the app's src/comp/frame_repair/rife.rs strict
// transport (profile, ready identity, one deadline per phase, checked close)
// with the sampled reserve checks R1..R4.
#include "framerepair/Rife.h"
#include "framerepair/Retime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <future>
#include <iterator>
#include <limits>
#include <mutex>
#include <random>
#include <set>
#include <thread>

#include "cli/RawManifest.h"
#include "framerepair/Memory.h"
#include "framerepair/Process.h"

namespace shiftloom::fr {
namespace fs = std::filesystem;
using ::shiftloom::ma::Json;
using Clock = std::chrono::steady_clock;

namespace {

constexpr const char* kProtocol = "shiftloom-rife-1";
constexpr const char* kAdapter = "shiftloom-rife-worker-1";
constexpr const char* kAdapterVfi = "shiftloom-vfi-worker-1";
constexpr const char* kTransport = "f32-extended-1";
constexpr const char* kSchema = "shiftloom-rife-profile-2";
constexpr std::uint8_t kTagJson = 'J', kTagRequest = 'F', kTagImage = 'I';
constexpr std::size_t kMaxJson = 64 * 1024;
constexpr std::uint64_t kMaxPayloadRife = 128ull * 1024 * 1024 + 64;
// GIMM-VFI and BiM-VFI: 1 GiB + 64 (T3b). An 8K float32 request is 796 MB; the u32 frame header is the only hard limit.
constexpr std::uint64_t kMaxPayloadVfi = 1024ull * 1024 * 1024 + 64;
constexpr std::uint64_t maxPayloadFor(Model model) { return model == Model::Rife ? kMaxPayloadRife : kMaxPayloadVfi; }
constexpr std::uint32_t kMaxDim = 16384;
constexpr auto kPoll = std::chrono::milliseconds(100);
constexpr auto kGrace = std::chrono::seconds(5);

std::atomic<bool> permitTaken{false};

Error engine(const std::string& message) { return Error(ErrorKind::Engine, message); }
Error cancelledError() { return Error(ErrorKind::Cancelled, "cancelled"); }

fs::path envPath(const char* name) {
#ifdef _WIN32
  const std::wstring wide(name, name + std::strlen(name));
  const wchar_t* v = _wgetenv(wide.c_str());
  return v && *v ? fs::path(v) : fs::path();
#else
  const char* v = std::getenv(name);
  return v && *v ? fs::path(v) : fs::path();
#endif
}

std::vector<std::uint8_t> readBytes(const fs::path& path, std::size_t limit) {
  if (!fs::is_regular_file(path)) throw std::runtime_error("expected a regular file");
  const auto size = fs::file_size(path);
  if (size == 0 || size > limit) throw std::runtime_error("empty or oversized RIFE file");
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open the file");
  std::vector<std::uint8_t> out(static_cast<std::size_t>(size));
  if (!in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size)) ||
      in.peek() != std::char_traits<char>::eof() || in.bad())
    throw std::runtime_error("cannot read the file or its size changed");
  return out;
}

Digest sha256(const void* data, std::size_t size) {
  ::shiftloom::ma::Sha256 h;
  h.update(data, size);
  return h.finish();
}

bool parseDigest(const Json* v, Digest& out) {
  if (!v || v->type() != Json::Type::String || v->asString().size() != 64) return false;
  const std::string& s = v->asString();
  auto nibble = [](char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (std::size_t i = 0; i < 32; ++i) {
    const int hi = nibble(s[2 * i]), lo = nibble(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  return true;
}

std::string text(const Json& object, const char* key) {
  const Json* v = object.find(key);
  return v && v->type() == Json::Type::String ? v->asString() : std::string();
}

bool isInteger(const Json& object, const char* key, std::uint64_t want) {
  const Json* v = object.find(key);
  return v && v->type() == Json::Type::Int && v->asInt() >= 0 && static_cast<std::uint64_t>(v->asInt()) == want;
}

std::string errorText(const Json& event, const std::string& label = "RIFE") {
  std::string code = text(event, "code");
  const std::string message = text(event, "message");
  if (code == "out_of_memory") return label + " ran out of memory (" + message + ")";
  if (code == "no_cuda") return label + " needs a CUDA GPU for the cuda backend and none is available";
  if (code.empty()) code = "?";
  return label + " worker error [" + code + "]: " + message;
}

// Exact port of Rust's Duration::try_from_secs_f64 (library/core/src/time.rs,
// the try_from_secs! macro for f64): nearest nanosecond with ties-to-even, so
// e.g. 0.00000000075 s is one nanosecond and 1e-20 s is zero. Returns false
// for negative, NaN, infinity and anything at or beyond 2^64 seconds — the
// inputs Rust refuses. The 128-bit products are kept as (high, low) 64-bit
// halves so the code builds everywhere, MSVC included.
void mul128(std::uint64_t a, std::uint64_t b, std::uint64_t& hi, std::uint64_t& lo) {
  constexpr std::uint64_t kMask32 = 0xFFFFFFFFull;
  const std::uint64_t a0 = a & kMask32, a1 = a >> 32, b0 = b & kMask32, b1 = b >> 32;
  const std::uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
  const std::uint64_t mid = (p00 >> 32) + (p01 & kMask32) + (p10 & kMask32);
  lo = (p00 & kMask32) | (mid << 32);
  hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

bool secondsFromFloat(double s, std::uint64_t& secsOut, std::uint32_t& nanosOut) {
  if (s < 0.0) return false;
  std::uint64_t bits;
  std::memcpy(&bits, &s, sizeof bits);
  constexpr std::uint64_t kMantMask = (1ull << 52) - 1;
  constexpr std::uint64_t kExpMask = (1ull << 11) - 1;
  const std::uint64_t mant = (bits & kMantMask) | (1ull << 52);
  const int exp = static_cast<int>((bits >> 52) & kExpMask) - 1023;
  if (exp >= 64) return false;  // overflow, infinity or NaN
  if (exp < -31) {  // below one nanosecond: cannot round up to it
    secsOut = 0;
    nanosOut = 0;
    return true;
  }
  std::uint64_t hi = 0, lo = 0;
  if (exp < 0) {
    // Under one second: exact nanoseconds are 1e9 * mant * 2^(exp - 52).
    mul128(mant, 1000000000ull, hi, lo);
    const int k = 44 + exp;  // Rust's offset + exp; exact in 128 bits
    hi = (hi << k) | (lo >> (64 - k));
    lo <<= k;
    std::uint64_t nanos = hi >> 32;  // the part above the 96-bit remainder
    const bool msb = (hi >> 31) & 1;  // the remainder's half-ns bit
    const bool tie = lo == 0 && (hi & 0x7FFFFFFFull) == 0 && msb;
    if (msb && !(nanos % 2 == 0 && tie)) ++nanos;  // ties-to-even
    if (nanos == 1000000000ull) {
      secsOut = 1;
      nanosOut = 0;
    } else {
      secsOut = 0;
      nanosOut = static_cast<std::uint32_t>(nanos);
    }
    return true;
  }
  if (exp < 52) {
    // Whole seconds plus a fraction; t is the mantissa's low (52 - exp) bits.
    secsOut = mant >> (52 - exp);
    const std::uint64_t t = (mant & ((1ull << (52 - exp)) - 1)) << exp;
    mul128(t, 1000000000ull, hi, lo);
    std::uint64_t nanos = (hi << 12) | (lo >> 52);  // the part above 2^52
    const bool msb = (lo >> 51) & 1;
    const bool tie = (lo & ((1ull << 52) - 1)) == (1ull << 51);
    if (msb && !(nanos % 2 == 0 && tie)) ++nanos;
    if (nanos == 1000000000ull) {
      secsOut += 1;
      nanosOut = 0;
    } else {
      nanosOut = static_cast<std::uint32_t>(nanos);
    }
    return true;
  }
  secsOut = mant << (exp - 52);  // no fractional part
  nanosOut = 0;
  return true;
}

// Total nanoseconds of a deadline given in seconds. Checked before any signed
// narrowing: false for negative, non-finite or unrepresentable input, and for a
// total above INT64_MAX ns (9223372036.9 s is refused, not narrowed). Shared by
// the profile validation and every use, so a deadline is applied as validated.
bool nanosFromSecs(double s, std::uint64_t& total) {
  constexpr std::uint64_t kMaxInt64 = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  std::uint64_t secs = 0;
  std::uint32_t nanos = 0;
  if (!secondsFromFloat(s, secs, nanos) || secs > kMaxInt64 / 1000000000ull) return false;
  total = secs * 1000000000ull + nanos;  // secs is at most kMaxInt64 / 1e9, so this cannot wrap
  return total <= kMaxInt64;
}

// The phase deadline from ONE fresh instant: `now + secs`, with the addition
// checked against that same instant before it is made. False when the value is
// not a deadline or the sum is not representable from now.
bool phaseDeadline(double secs, Clock::time_point& out) {
  std::uint64_t total = 0;
  if (!nanosFromSecs(secs, total) || total == 0) return false;
  const Clock::duration d =
      std::chrono::duration_cast<Clock::duration>(std::chrono::nanoseconds(static_cast<std::int64_t>(total)));
  if (d.count() <= 0) return false;  // zero after rounding to the clock's tick
  const Clock::time_point now = Clock::now();
  if (d > Clock::time_point::max() - now) return false;
  out = now + d;
  return true;
}

// A schema-2 unsigned field's literal as read from the raw record.
struct UnsignedLiteral {
  bool seen = false;
  std::uint64_t value = 0;
  std::size_t start = 0, end = 0;  // the literal's range, for substitution
};

// The name a raw JSON string token spells, decoded by the shared reader. False
// when the token is not a valid string; the full parse refuses it later.
bool memberName(const std::string& raw, std::string& name) {
  try {
    const Json s = Json::parse(raw);
    if (s.type() != Json::Type::String) return false;
    name = s.asString();
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

// Finds the top-level member `key` and reads its value as an exact unsigned
// integer literal. The shared JSON layer holds signed 64-bit integers only,
// so a literal above int64 max never reaches the parsed tree; `seen` marks
// the literals this file must carry itself, and the range lets the caller
// substitute them in the copy the shared parser sees. Nothing else is
// touched: negative, fractional, exponent, string, boolean, null, array and
// object values are left to the shared parser and the checks below, which
// refuse them exactly as the app refuses them. A literal above u64 max, or one
// with a leading zero, is refused here. Member names are decoded by the shared
// JSON reader, so an escaped spelling of a key matches the same key.
void findUnsignedMember(const std::string& t, const char* key, UnsignedLiteral& out) {
  const std::string k(key);
  const auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t i = 0;
  int depth = 0;
  while (i < t.size()) {
    if (t[i] != '"') {
      if (t[i] == '{' || t[i] == '[') ++depth;
      else if (t[i] == '}' || t[i] == ']') --depth;
      ++i;
      continue;
    }
    std::size_t j = i + 1;
    while (j < t.size() && t[j] != '"') {
      if (t[j] == '\\') ++j;
      ++j;
    }
    if (j >= t.size()) return;  // unterminated string: the parser refuses it
    std::size_t b = i;
    while (b > 0 && ws(t[b - 1])) --b;
    const bool isKey = depth == 1 && b > 0 && (t[b - 1] == '{' || t[b - 1] == ',');
    std::string name;
    if (isKey && memberName(t.substr(i, j - i + 1), name) && name == k) {
      std::size_t v = j + 1;
      while (v < t.size() && ws(t[v])) ++v;
      if (v >= t.size() || t[v] != ':') return;  // malformed: the parser refuses it
      ++v;
      while (v < t.size() && ws(t[v])) ++v;
      if (v >= t.size() || t[v] < '0' || t[v] > '9') return;  // not a plain integer
      // A token is "0" or starts with 1-9: a leading zero is refused before any substitution.
      if (t[v] == '0' && v + 1 < t.size() && t[v + 1] >= '0' && t[v + 1] <= '9')
        throw std::runtime_error("malformed record: leading zero in " + k);
      std::size_t e = v;
      std::uint64_t value = 0;
      while (e < t.size() && t[e] >= '0' && t[e] <= '9') {
        if (value > (std::numeric_limits<std::uint64_t>::max() - static_cast<std::uint64_t>(t[e] - '0')) / 10)
          throw std::runtime_error("malformed record: number out of range");
        value = value * 10 + static_cast<std::uint64_t>(t[e] - '0');
        ++e;
      }
      // The token must end at a JSON delimiter; a fraction, exponent or other
      // character is left to the parser, which refuses it, and is not substituted.
      if (e < t.size() && !(ws(t[e]) || t[e] == ',' || t[e] == '}')) return;
      out.seen = true;
      out.value = value;
      out.start = v;
      out.end = e;
      return;
    }
    i = j + 1;
  }
}

RifeProfile parseProfile(const std::string& bytes, Backend backend) {
  // Schema 2 declares grid and reserve as unsigned 64-bit. The shared JSON
  // layer holds signed 64-bit integers only, so a literal above int64 max is
  // read here from the raw record and substituted with 1 in the copy the
  // shared parser sees; the parser still enforces the record's shape,
  // duplicate keys, unknown fields and every other field's type, and the
  // exact value comes from the raw scan.
  UnsignedLiteral grid{}, reserve{};
  findUnsignedMember(bytes, "max_padded_grid", grid);
  findUnsignedMember(bytes, "reserve_bytes", reserve);
  constexpr std::uint64_t kInt64Max = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  std::string doctored;
  const std::string* text = &bytes;
  if ((grid.seen && grid.value > kInt64Max) || (reserve.seen && reserve.value > kInt64Max)) {
    doctored = bytes;
    // Substitute from the end backwards so the earlier range stays valid.
    const UnsignedLiteral* first = &grid;
    const UnsignedLiteral* second = &reserve;
    if (first->start < second->start) std::swap(first, second);
    for (const UnsignedLiteral* lit : {first, second})
      if (lit->seen && lit->value > kInt64Max) doctored.replace(lit->start, lit->end - lit->start, "1");
    text = &doctored;
  }
  const Json r = Json::parse(*text);
  static const std::set<std::string> fields = {
      "schema", "protocol", "adapter", "backend", "worker_sha256", "source_tree_sha256", "flownet_sha256",
      "runtime_lock_sha256", "manifest_sha256", "max_padded_grid", "open_deadline_secs", "request_deadline_secs",
      "cleanup_deadline_secs", "reserve_bytes", "transport", "approved"};
  if (r.type() != Json::Type::Object) throw std::runtime_error("malformed record: not an object");
  // All 16 present and nothing else; the parser already refuses duplicate keys.
  for (const std::string& f : fields) r.at(f);
  if (r.size() != fields.size()) throw std::runtime_error("malformed record: unknown field");
  if (r.at("schema").asString() != kSchema || r.at("protocol").asString() != kProtocol ||
      r.at("adapter").asString() != kAdapter)
    throw std::runtime_error("the schema, protocol or adapter does not match this build");
  if (r.at("transport").asString() != kTransport) throw std::runtime_error("the transport does not match this build");
  const std::string& name = r.at("backend").asString();
  if (name != backendLabel(backend)) throw std::runtime_error("the record is for backend \"" + name + "\"");

  RifeProfile p;
  p.backend = backend;
  // Schema 2 declares grid and reserve as unsigned 64-bit. The exact value
  // comes from the raw record when the literal was above int64 max; otherwise
  // the parsed integer is taken as-is without any signed narrowing. Zero,
  // negative and every non-integer are refused, as the app refuses them.
  auto positive = [&](const char* key, const UnsignedLiteral& raw) {
    if (raw.seen && raw.value > kInt64Max) return raw.value;
    const Json& v = r.at(key);
    if (v.type() != Json::Type::Int || v.asInt() <= 0)
      throw std::runtime_error("max_padded_grid and reserve_bytes must be above zero");
    return static_cast<std::uint64_t>(v.asInt());
  };
  p.maxPaddedGrid = positive("max_padded_grid", grid);
  p.reserveBytes = positive("reserve_bytes", reserve);
  auto digest = [&](const char* key, Digest& out) {
    if (!parseDigest(r.find(key), out)) throw std::runtime_error(std::string(key) + " is not a 32-byte hex digest");
  };
  digest("worker_sha256", p.workerSha256);
  digest("source_tree_sha256", p.sourceTreeSha256);
  digest("flownet_sha256", p.flownetSha256);
  digest("runtime_lock_sha256", p.runtimeLockSha256);
  digest("manifest_sha256", p.manifestSha256);
  // The app refuses zero, negative, non-finite and unrepresentable deadlines
  // (Duration::try_from_secs_f64, is_zero, Instant::now().checked_add). The
  // conversion is the app's own — nearest nanosecond, ties-to-even — so e.g.
  // 0.00000000075 s is one nanosecond, not zero; the baseline is now and the
  // only ceiling is representability from there, no arbitrary fraction.
  auto deadline = [&](const char* key) {
    const double s = r.at(key).asNumber();
    // The same checked phase deadline every use applies, from one fresh clock reading.
    Clock::time_point checked{};
    if (!phaseDeadline(s, checked)) throw std::runtime_error(std::string(key) + " must be a finite deadline above zero");
    return s;
  };
  p.openDeadlineSecs = deadline("open_deadline_secs");
  p.requestDeadlineSecs = deadline("request_deadline_secs");
  p.cleanupDeadlineSecs = deadline("cleanup_deadline_secs");
  // Profiles measured on a fast GPU can give just one second for a full
  // frame, including both pipe transfers. Keep bounded, cancellable waits
  // for cold CUDA initialization and slower or busy GPUs.
  if (backend == Backend::Cuda) {
    p.openDeadlineSecs = std::max(p.openDeadlineSecs, 60.0);
    p.requestDeadlineSecs = std::max(p.requestDeadlineSecs, 15.0);
  }
  if (!r.at("approved").asBool()) throw std::runtime_error("awaiting user approval of measured values");
  return p;
}

void requireReserve(const RifeProfile& profile, Model model = Model::Rife) {
  const bool cuda = profile.backend == Backend::Cuda;
  const MemoryReading reading = cuda ? freeVram() : availableRam();
  if (reading.measured && reading.bytes >= profile.reserveBytes) return;
  throw engine(std::string("insufficient ") + (cuda ? "VRAM" : "RAM") + " for " + modelLabel(model) + " " + backendLabel(profile.backend) +
               ": reserve " + std::to_string(profile.reserveBytes) + " B, available " +
               (reading.measured ? std::to_string(reading.bytes) + " B" : "unmeasurable (" + reading.reason + ")"));
}

struct Message {
  enum class Kind { Event, Frame, Bad, Eof } kind = Kind::Eof;
  Json event;
  std::vector<std::uint8_t> frame;
  std::string bad;
};

// The worker process, its pipe threads and the message queue.
class Worker {
public:
  Worker(std::unique_ptr<ChildProcess> child, std::uint64_t maxPayload)
      : child_(std::move(child)), maxPayload_(maxPayload) {
    // The nonce comes from the random device and a string append, either of
    // which can throw; drawing it before any thread exists keeps such a
    // failure from leaving a joinable thread behind (which would terminate
    // the host), and ~ChildProcess still reaps the child.
    std::random_device random;
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 8; ++i) {
      const unsigned v = random();
      for (int k = 0; k < 8; ++k) nonce_ += hex[(v >> (4 * k)) & 15u];
    }
    // Guard the whole thread start, including a partial start: if the second
    // start throws, reap() kills the child and joins whatever did start.
    try {
      stdoutThread_ = std::thread([this] { readMessages(); });
      stderrThread_ = std::thread([this] { drainLog(); });
    } catch (...) {
      reap();
      throw;
    }
  }
  ~Worker() { reap(); }

  const std::string& nonce() const { return nonce_; }
  std::uint64_t lastId() const { return nextId_; }
  bool writing() const { return writer_.joinable(); }
  ChildProcess& child() { return *child_; }

  bool exited() {
    try {
      ExitStatus status;
      return child_->tryWait(status);
    } catch (const std::exception&) {
      return false;
    }
  }

  // One JSON control op with proto, id and nonce filled in.
  void send(Json op) {
    op.set("proto", Json::string(kProtocol));
    op.set("id", Json::integer(static_cast<std::int64_t>(++nextId_)));
    op.set("nonce", Json::string(nonce_));
    const std::string body = op.dump(0);
    if (body.size() > kMaxJson) throw engine("the outgoing RIFE control message is too large");
    std::vector<std::uint8_t> frame(5 + body.size());
    putBig32(frame.data(), static_cast<std::uint32_t>(body.size() + 1));
    frame[4] = kTagJson;
    std::memcpy(frame.data() + 5, body.data(), body.size());
    if (writing() || !child_->writeAll(frame.data(), frame.size())) throw engine("writing to the worker failed");
  }

  // The binary request on its own thread so the wait stays cancellable.
  void beginWrite(std::vector<std::uint8_t> wire, std::uint64_t replyBytes) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (ended_ || !queue_.empty() || expectEvent_ || imageBytes_)
        throw engine("the RIFE worker is not ready for a new request");
      imageBytes_ = replyBytes;
      expectEvent_ = true;
    }
    writeDone_ = false;
    writeOk_ = false;
    writer_ = std::thread([this, wire = std::move(wire)] {
      const bool ok = child_->writeAll(wire.data(), wire.size());
      std::lock_guard<std::mutex> lock(mutex_);
      writeOk_ = ok;
      writeDone_ = true;
      changed_.notify_all();
    });
  }

  void endWrite() {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!changed_.wait_for(lock, kGrace, [this] { return writeDone_; }))
      throw engine("the request writer did not finish");
    lock.unlock();
    writer_.join();
    if (!writeOk_) throw engine("writing to the worker failed");
  }

  // The next message; false after `wait` without one.
  bool pop(Message& out, std::chrono::milliseconds wait) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!changed_.wait_for(lock, wait, [this] { return !queue_.empty() || ended_; })) return false;
    if (queue_.empty()) {
      out = Message{};  // Eof
      return true;
    }
    out = std::move(queue_.front());
    queue_.pop_front();
    return true;
  }

  // Wait for one event or frame by a monotonic deadline; cancel, a bad frame,
  // the end of output or the deadline are errors.
  Message next(const CancelFn& cancel, Clock::time_point deadline, const char* what) {
    for (;;) {
      if (cancel()) throw cancelledError();
      Message m;
      if (pop(m, kPoll)) {
        if (m.kind == Message::Kind::Bad) throw engine(withLog(m.bad));
        if (m.kind == Message::Kind::Eof) throw engine(withLog("the RIFE worker exited unexpectedly"));
        return m;
      }
      if (Clock::now() >= deadline) throw engine(withLog(std::string("the RIFE worker passed its deadline while ") + what));
    }
  }

  std::string withLog(const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (log_.empty()) return message;
    std::string tail;
    for (std::size_t i = log_.size() > 6 ? log_.size() - 6 : 0; i < log_.size(); ++i)
      tail += (tail.empty() ? "" : " | ") + log_[i];
    return message + " (worker log: " + tail + ")";
  }

  // Ask it to cancel (it exits between requests), then reap.
  void stop() {
    if (!writing() && !exited()) {
      try {
        Json op = Json::object();
        op.set("op", Json::string("cancel"));
        send(op);
      } catch (const std::exception&) {
      }
    }
    reap();
  }

  // Grace for the child's own exit, then kill, reap and join the pipe threads.
  void reap() noexcept {
    const auto until = Clock::now() + kGrace;
    while (Clock::now() < until && !exited()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    try {
      if (!exited()) child_->killAndWait();
    } catch (const std::exception&) {
    }
    joinThreads();
  }

  void joinThreads() noexcept {
    for (std::thread* t : {&writer_, &stdoutThread_, &stderrThread_})
      if (t->joinable()) t->join();
  }

private:
  static void putBig32(std::uint8_t* out, std::uint32_t v) {
    out[0] = static_cast<std::uint8_t>(v >> 24);
    out[1] = static_cast<std::uint8_t>(v >> 16);
    out[2] = static_cast<std::uint8_t>(v >> 8);
    out[3] = static_cast<std::uint8_t>(v);
  }

  // Bytes read (less than size only at the end of the stream), -1 on error.
  long long readExact(std::uint8_t* out, std::size_t size) {
    std::size_t filled = 0;
    while (filled < size) {
      const long got = child_->readStdout(out + filled, size - filled);
      if (got < 0) return -1;
      if (got == 0) break;
      filled += static_cast<std::size_t>(got);
    }
    return static_cast<long long>(filled);
  }

  void push(Message m) {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push_back(std::move(m));
    changed_.notify_all();
  }

  void pushBad(const std::string& why) {
    Message m;
    m.kind = Message::Kind::Bad;
    m.bad = why;
    push(std::move(m));
  }

  void readFrames() {
    for (;;) {
      std::uint8_t head[4];
      const long long got = readExact(head, 4);
      if (got == 0) return;  // clean end at a message boundary
      if (got < 0) return pushBad("reading the worker output failed");
      if (got != 4) return pushBad("truncated frame header");
      const std::uint64_t n = (std::uint64_t{head[0]} << 24) | (std::uint64_t{head[1]} << 16) |
                              (std::uint64_t{head[2]} << 8) | head[3];
      if (n == 0 || n > maxPayload_) return pushBad("the worker framed a " + std::to_string(n) + "-byte message");
      std::uint8_t tag;
      if (readExact(&tag, 1) != 1) return pushBad("missing worker message tag");
      // Consume the reply allowance before allocating the body. The pipe
      // reader must never wait for queue space during cancellation or close.
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!expectEvent_) throw engine("unsolicited RIFE response");
        if (tag == kTagImage) {
          if (n != imageBytes_) throw engine("unexpected RIFE image or incorrect size");
        } else if (tag == kTagJson && n - 1 <= kMaxJson) {
          expectEvent_ = false;
        } else {
          throw engine("invalid RIFE message tag or control size");
        }
        imageBytes_ = 0;
      }
      std::vector<std::uint8_t> frame(static_cast<std::size_t>(n));
      frame[0] = tag;
      if (readExact(frame.data() + 1, frame.size() - 1) != static_cast<long long>(n - 1))
        return pushBad("the worker output ended mid-message");
      Message m;
      if (tag == kTagJson) {
        m.kind = Message::Kind::Event;
        m.event = Json::parse(std::string(frame.begin() + 1, frame.end()));
      } else {
        m.kind = Message::Kind::Frame;
        m.frame = std::move(frame);
      }
      push(std::move(m));
    }
  }

  void readMessages() {
    try {
      readFrames();
    } catch (const std::exception& e) {
      pushBad(std::string("the worker output is unreadable: ") + e.what());
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ended_ = true;
    changed_.notify_all();
  }

  void drainLog() {
    std::string line;
    char buffer[4096];
    for (;;) {
      const long got = child_->readStderr(buffer, sizeof buffer);
      if (got <= 0) return;
      for (long i = 0; i < got; ++i) {
        if (buffer[i] != '\n') {
          if (buffer[i] != '\r' && line.size() < 2000) line += buffer[i];
          continue;
        }
        if (!line.empty()) {
          std::lock_guard<std::mutex> lock(mutex_);
          if (log_.size() >= 40) log_.pop_front();
          log_.push_back(line);
        }
        line.clear();
      }
    }
  }

  std::unique_ptr<ChildProcess> child_;
  std::uint64_t maxPayload_;
  std::thread stdoutThread_, stderrThread_, writer_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<Message> queue_;
  std::deque<std::string> log_;
  // Open returns one event. Each sequential interpolation returns one
  // image then one event, or just an error event. Close returns only EOF.
  bool expectEvent_ = true;
  std::uint64_t imageBytes_ = 0;
  bool ended_ = false;
  bool writeDone_ = false;
  bool writeOk_ = false;
  std::string nonce_;
  std::uint64_t nextId_ = 0;
};

}  // namespace

const char* backendLabel(Backend backend) { return backend == Backend::Cuda ? "cuda" : "cpu"; }

const char* modelLabel(Model model) {
  return model == Model::Gimm ? "GIMM-VFI" : model == Model::Bim ? "BiM-VFI" : "RIFE";
}

const char* modelKey(Model model) { return model == Model::Gimm ? "gimm" : model == Model::Bim ? "bim" : "rife"; }

fs::path defaultDataDir() {
  // The host may have inherited the editor's environment. Never discover
  // interpreters, model files or measured profiles via the editor.
  fs::path dir = envPath("SHIFTLOOM_PLUGIN_RUNTIME");
  if (dir.empty()) {
#ifdef _WIN32
    dir = envPath("LOCALAPPDATA");
#else
    dir = envPath("XDG_DATA_HOME");
    if (dir.empty()) {
      dir = envPath("HOME");
      if (!dir.empty()) dir /= ".local/share";
    }
#endif
    if (!dir.empty()) dir /= "ShiftloomPlugins/runtime";
  }
  if (!dir.is_absolute())
    throw engine("Set SHIFTLOOM_PLUGIN_RUNTIME to the absolute plug-in runtime directory");
  return dir;
}

RifeProfile loadRifeProfile(const fs::path& dataDir, Backend backend, Model model) {
  const std::string stem = model == Model::Rife ? std::string(backendLabel(backend))
                                                : std::string(modelKey(model)) + "-" + backendLabel(backend);
  const fs::path path = (dataDir.empty() ? defaultDataDir() : dataDir) / "rife-profiles" / (stem + ".json");
  try {
    const std::vector<std::uint8_t> bytes = readBytes(path, kMaxJson);
    return parseProfile(std::string(bytes.begin(), bytes.end()), backend);
  } catch (const std::exception& e) {
    throw engine(std::string("no qualified ") + modelLabel(model) + " profile for " + backendLabel(backend) + ": " + e.what() + " (" +
                 path.u8string() + ")");
  }
}

struct RifeSession::Impl {
  RifeProfile profile;
  RifeIdentity identity;
  Model model = Model::Rife;
  std::unique_ptr<Worker> worker;
  std::uint64_t nextSeq = 1;
  bool ownsPermit = false;
  bool settled = false;
  bool spent = false;

  // Release only on a confirmed exit; an uncertain exit keeps admission closed.
  void releaseIfExited() {
    if (ownsPermit && (!worker || worker->exited())) {
      permitTaken.store(false, std::memory_order_release);
      ownsPermit = false;
    }
  }

  void spend() noexcept {
    if (spent) return;
    spent = true;
    if (!settled) {
      settled = true;
      if (worker) {
        if (!worker->exited())
          worker->stop();
        else
          worker->joinThreads();
      }
      releaseIfExited();
    }
  }

  ~Impl() {
    if (!settled) spend();
    releaseIfExited();
    if (worker) worker->reap();
    releaseIfExited();
  }

  // The ready event, verified into a typed identity equal to the profile.
  void verifyReady(const fs::path& script, const Digest& scriptSha, std::uint64_t openId, const CancelFn& cancel,
                   Clock::time_point deadline) {
    const Message m = worker->next(cancel, deadline, ("loading the " + std::string(modelLabel(model)) + " model").c_str());
    const std::string label = modelLabel(model);
    if (m.kind == Message::Kind::Frame) throw engine(worker->withLog("the " + label + " worker sent a frame before it was ready"));
    const Json& ready = m.event;
    if (text(ready, "event") == "error") throw engine(worker->withLog(errorText(ready, label)));
    if (text(ready, "event") != "ready")
      throw engine(worker->withLog("the " + label + " worker sent an unexpected event while opening"));
    auto wrong = [&label](const char* what) { return engine("the " + label + " worker identity check failed: " + what); };
    const std::string backend = backendLabel(profile.backend);
    const char* adapter = model == Model::Rife ? kAdapter : kAdapterVfi;
    if (text(ready, "protocol") != kProtocol || text(ready, "adapter") != adapter || text(ready, "backend") != backend)
      throw wrong("protocol, adapter or backend");
    // The RIFE worker predates "model" and does not send it; the vfi worker always does.
    const Json* readyModel = ready.find("model");
    if (model == Model::Rife ? (readyModel && text(ready, "model") != "rife") : text(ready, "model") != modelKey(model))
      throw wrong("model");
    if (text(ready, "nonce") != worker->nonce()) throw wrong("nonce");
    if (!isInteger(ready, "id", openId)) throw wrong("open id");
    if (text(ready, "device") != backend) throw wrong("device type");
    identity.deviceName = text(ready, "device_name");
    identity.torch = text(ready, "torch");
    identity.python = text(ready, "python");
    if (identity.deviceName.empty() || identity.torch.empty() || identity.python.empty())
      throw wrong("device name, torch or python");
    if (!parseDigest(ready.find("source_tree_sha256"), identity.sourceTreeSha256) ||
        !parseDigest(ready.find("flownet_sha256"), identity.flownetSha256) ||
        !parseDigest(ready.find("runtime_lock_sha256"), identity.runtimeLockSha256) ||
        !parseDigest(ready.find("manifest_sha256"), identity.manifestSha256))
      throw wrong("a digest is missing or not exactly 32 bytes");
    if (text(ready, "transport") != kTransport) throw wrong("transport");
    Digest again{};
    try {
      const std::vector<std::uint8_t> bytes = readBytes(script, 1024 * 1024);
      again = sha256(bytes.data(), bytes.size());
    } catch (const std::exception& e) {
      throw engine("the " + label + " worker script could not be re-read: " + e.what());
    }
    if (again != scriptSha) throw wrong("the worker script changed after launch");
    if (scriptSha != profile.workerSha256) throw wrong("the worker script does not match the qualified profile");
    if (identity.sourceTreeSha256 != profile.sourceTreeSha256 || identity.flownetSha256 != profile.flownetSha256 ||
        identity.runtimeLockSha256 != profile.runtimeLockSha256 || identity.manifestSha256 != profile.manifestSha256)
      throw wrong("the runtime digests do not match the qualified profile");
    identity.workerSha256 = scriptSha;
  }

  Image interpolate(const Image& a, const Image& b, double t, const CancelFn& cancel) {
    if (cancel()) throw cancelledError();
    if (a.empty() || b.empty()) throw engine("an anchor picture is empty");
    if (a.width != b.width || a.height != b.height) throw engine("the anchors differ in geometry");
    const std::uint32_t w = a.width, h = a.height;
    if (w > kMaxDim || h > kMaxDim) throw engine("the anchors exceed the 16384 px side limit for RIFE interpolation");
    const std::uint64_t pixels = static_cast<std::uint64_t>(w) * h;
    if (a.data.size() != pixels || b.data.size() != pixels)
      throw engine("an anchor picture does not carry its full geometry");
    if (!std::isfinite(t) || t <= 0.0 || t >= 1.0)
      throw engine("the timestep must be a finite interior phase between 0 and 1");
    // The joint range of the pair, always including [0, 1].
    double lo = 0.0, hi = 1.0;
    for (const Image* img : {&a, &b}) {
      for (const auto& p : img->data) {
        for (int c = 0; c < 3; ++c) {
          if (!std::isfinite(p[c])) throw engine("the donor RGB must be finite");
          lo = std::min(lo, static_cast<double>(p[c]));
          hi = std::max(hi, static_cast<double>(p[c]));
        }
      }
    }
    const double span = hi - lo;
    if (!std::isfinite(span) || span < 1.0) throw engine("the donor RGB range is unusable");
    // Transport by the actual size, then the padded grid.
    const std::uint64_t request = 17 + 24 * pixels, reply = 9 + 12 * pixels;
    const std::uint64_t maxPayload = maxPayloadFor(model);
    if (request > maxPayload)
      throw engine("the interpolation request would be " + std::to_string(request) + " bytes; the limit is " +
                   std::to_string(maxPayload));
    if (reply > maxPayload)
      throw engine("the interpolated frame would be " + std::to_string(reply) + " bytes; the limit is " +
                   std::to_string(maxPayload));
    const std::uint64_t pw = (std::uint64_t{w} + 63) / 64 * 64, ph = (std::uint64_t{h} + 63) / 64 * 64;
    if (pw * ph > profile.maxPaddedGrid)
      throw engine("the padded grid " + std::to_string(pw) + "x" + std::to_string(ph) +
                   " exceeds the qualified maximum of " + std::to_string(profile.maxPaddedGrid) + " px");
    // The CUDA reserve includes the model and reusable PyTorch allocations.
    // Once admitted, the worker reports actual allocation failures itself.
    if (profile.backend == Backend::Cpu) requireReserve(profile, model);

    // Length prefix, 'F', >IId, then both donors as HWC little-endian RGB
    // (every supported host is little-endian).
    std::vector<std::uint8_t> wire(4 + static_cast<std::size_t>(request));
    std::uint8_t* out = wire.data();
    auto big = [&out](std::uint64_t v, int bytes) {
      for (int i = bytes - 1; i >= 0; --i) *out++ = static_cast<std::uint8_t>(v >> (8 * i));
    };
    big(request, 4);
    *out++ = kTagRequest;
    big(w, 4);
    big(h, 4);
    std::uint64_t bits = 0;
    std::memcpy(&bits, &t, 8);
    big(bits, 8);
    for (const Image* img : {&a, &b}) {
      for (const auto& p : img->data) {
        float rgb[3];
        for (int c = 0; c < 3; ++c) {
          rgb[c] = static_cast<float>((static_cast<double>(p[c]) - lo) / span);
          if (!(rgb[c] >= 0.0f && rgb[c] <= 1.0f)) throw engine("internal error: a donor value left the wire range");
        }
        std::memcpy(out, rgb, sizeof rgb);
        out += sizeof rgb;
      }
    }

    Clock::time_point deadline{};
    if (!phaseDeadline(profile.requestDeadlineSecs, deadline))
      throw engine("the RIFE request deadline is not representable from now");
    worker->beginWrite(std::move(wire), reply);
    std::vector<std::uint8_t> frame;
    Json result;
    for (;;) {
      Message m = worker->next(cancel, deadline, "interpolating");
      if (m.kind == Message::Kind::Frame) {
        if (!frame.empty()) throw engine("the worker returned two frames for one request");
        frame = std::move(m.frame);
        continue;
      }
      if (text(m.event, "event") == "error") throw engine(worker->withLog(errorText(m.event, modelLabel(model))));
      if (text(m.event, "event") != "result")
        throw engine(worker->withLog("the " + std::string(modelLabel(model)) + " worker sent an unexpected event while interpolating"));
      result = std::move(m.event);
      break;
    }
    if (frame.empty()) throw engine("the worker reported a result before sending the frame");
    auto read32 = [&frame](std::size_t at) {
      return (std::uint32_t{frame[at]} << 24) | (std::uint32_t{frame[at + 1]} << 16) |
             (std::uint32_t{frame[at + 2]} << 8) | frame[at + 3];
    };
    if (frame.size() < 9 || read32(1) != w || read32(5) != h || frame.size() != reply)
      throw engine("the interpolated frame has the wrong geometry or size");
    const Json* id = result.find("id");
    const Json* range = result.find("range");
    const bool ok = isInteger(result, "seq", nextSeq) && text(result, "nonce") == worker->nonce() &&
                    isInteger(result, "width", w) && isInteger(result, "height", h) &&
                    text(result, "sha256") == ::shiftloom::ma::toHex(sha256(frame.data(), frame.size())) && id &&
                    id->type() == Json::Type::Null && text(result, "dtype") == "float32" &&
                    text(result, "layout") == "HWC" && range && range->type() == Json::Type::Array &&
                    range->items().size() == 2 && range->items()[0].isNumber() && range->items()[0].asNumber() == 0.0 &&
                    range->items()[1].isNumber() && range->items()[1].asNumber() == 1.0;
    if (!ok) throw engine(worker->withLog("the interpolated frame does not match the worker's result event"));
    Image image(w, h);
    for (std::size_t i = 0; i < image.data.size(); ++i) {
      float rgb[3];
      std::memcpy(rgb, frame.data() + 9 + 12 * i, sizeof rgb);
      for (int c = 0; c < 3; ++c) {
        const float restored = static_cast<float>(lo + static_cast<double>(rgb[c]) * span);
        if (!std::isfinite(rgb[c]) || !std::isfinite(restored))
          throw engine("the interpolated picture is not finite; it is rejected, never clamped");
        image.data[i][c] = restored;
      }
      image.data[i][3] = 0.0f;
    }
    worker->endWrite();
    if (profile.backend == Backend::Cpu) requireReserve(profile, model);
    if (cancel()) throw cancelledError();
    ++nextSeq;
    return image;
  }
};

RifeSession::RifeSession(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RifeSession::~RifeSession() = default;
const RifeProfile& RifeSession::profile() const { return impl_->profile; }
const RifeIdentity& RifeSession::identity() const { return impl_->identity; }
Model RifeSession::model() const { return impl_->model; }

namespace {
// One caller at a time. Never retain host worlds, cancellation callbacks or
// frame buffers between requests. Only the CUDA session stays warm.
class RetimeWorker {
 public:
  using Session = std::unique_ptr<RifeSession>;
  using Task = std::packaged_task<Image(Session&)>;
  std::timed_mutex admission;

  ~RetimeWorker() { stop(); }

  void stop() {
    if (!thread_.joinable()) return;
    {
      std::lock_guard<std::mutex> guard(mutex_);
      stopping_ = true;
    }
    wake_.notify_one();
    thread_.join();
    stopping_ = false;
  }

  // Admission serializes callers. A cancelled AE request may still be
  // draining the pipe. Keep at most one waiting request behind it.
  std::future<Image> submit(Task task, bool persistent, const CancelFn& cancel) {
    auto result = task.get_future();
    if (!thread_.joinable()) thread_ = std::thread([this, persistent] { loop(persistent); });
    {
      std::unique_lock<std::mutex> lock(mutex_);
      while (pending_.valid()) {
        wake_.wait_for(lock, std::chrono::milliseconds(20));
        lock.unlock();
        if (cancel()) throw cancelledError();
        lock.lock();
      }
      pending_ = std::move(task);
    }
    wake_.notify_one();
    return result;
  }

  bool started() const { return thread_.joinable(); }
  bool stopping() const { return stopping_.load(); }

  Image run(Task task, std::atomic<bool>& abort, const CancelFn& cancel) {
    auto result = submit(std::move(task), false, cancel);
    // Always join the request before the caller's images leave scope.
    try {
      while (result.wait_for(std::chrono::milliseconds(20)) != std::future_status::ready)
        if (cancel()) abort = true;
    } catch (...) {
      abort = true;
      result.wait();
      throw;
    }
    auto image = result.get();
    if (abort || cancel()) throw cancelledError();
    return image;
  }

 private:
  void loop(bool persistent) {
    Session session;
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      auto ready = [&] { return stopping_ || pending_.valid(); };
      if (session && !persistent) wake_.wait_for(lock, std::chrono::seconds(10), ready);
      else wake_.wait(lock, ready);
      if (!pending_.valid()) {
        lock.unlock();
        if (session) {
          try { session->shutdownChecked([] { return false; }); }
          catch (...) { /* Destruction reaps a spent worker and enforces the permit. */ }
          session.reset();
        }
        lock.lock();
        if (stopping_) return;
        continue;
      }
      Task job = std::move(pending_);
      lock.unlock();
      wake_.notify_one();
      job(session);
      lock.lock();
    }
  }

  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable wake_;
  Task pending_;
  std::atomic<bool> stopping_{false};
};

RetimeWorker& retimer() {
  static RetimeWorker instance;
  return instance;
}

// The warm session serves one model. When another model is asked for, close the
// warm one (errors as at the idle shutdown) so its permit is released, then reopen.
void switchRetimeModel(RetimeWorker::Session& session, Model model) {
  if (!session || session->model() == model) return;
  try { session->shutdownChecked([] { return false; }); }
  catch (...) { /* Destruction reaps a spent worker and enforces the permit. */ }
  session.reset();
}

std::unique_lock<std::timed_mutex> acquireRetime(const CancelFn& cancel) {
  std::unique_lock<std::timed_mutex> lock(retimer().admission, std::defer_lock);
  do {
    if (cancel()) throw cancelledError();
  } while (!lock.try_lock_for(std::chrono::milliseconds(20)));
  return lock;
}
}  // namespace

Image RifeSession::retimeFrame(const Image& a, const Image& b, double phase, const fs::path& worker, const CancelFn& cancel, Model model) {
  auto guard = acquireRetime(cancel);
  std::atomic<bool> abort{false};
  return retimer().run(RetimeWorker::Task([&](RetimeWorker::Session& session) {
    const CancelFn stopped = [&] { return abort.load(); };
    try {
      switchRetimeModel(session, model);
      if (!session) session = openExclusive({{}, worker, model}, Backend::Cuda, stopped);
      return session->interpolate(a, b, phase, stopped);
    } catch (...) {
      session.reset();
      throw;
    }
  }), abort, cancel);
}

void RifeSession::warmRetime(const fs::path& worker, Model model) {
  auto& owner = retimer();
  std::unique_lock<std::timed_mutex> guard(owner.admission, std::try_to_lock);
  if (!guard || owner.started()) return;
  // Speculative startup only. If it fails the first real render retries
  // through the normal checked open and reports the error to the host.
  owner.submit(RetimeWorker::Task([worker, model](RetimeWorker::Session& session) {
    session = openExclusive({{}, worker, model}, Backend::Cuda, [] { return retimer().stopping(); });
    return Image{};
  }), true, [] { return false; });
}

Image RifeSession::retimePreview(Image a, Image b, double phase, const fs::path& worker, const CancelFn& cancel, Model model) {
  auto guard = acquireRetime(cancel);
  auto obsolete = std::make_shared<std::atomic<bool>>(false);
  // Only owned pixels cross the thread boundary. An AE edit can abandon the
  // future without closing the model or leaving a stale reply in the pipe.
  auto result = retimer().submit(RetimeWorker::Task(
      [a = std::move(a), b = std::move(b), phase, worker, model, obsolete](RetimeWorker::Session& session) mutable {
        const CancelFn closing = [] { return retimer().stopping(); };
        if (*obsolete || closing()) throw cancelledError();
        switchRetimeModel(session, model);
        if (!session) session = openExclusive({{}, worker, model}, Backend::Cuda, closing);
        if (*obsolete || closing()) throw cancelledError();
        return retimeWith(std::move(a), std::move(b), phase, [&](const Image& x, const Image& y, double t) {
          if (*obsolete) throw cancelledError();
          try {
            return session->interpolate(x, y, t, closing);
          } catch (...) {
            session.reset();
            throw;
          }
        });
      }), true, cancel);
  while (result.wait_for(std::chrono::milliseconds(20)) != std::future_status::ready) {
    if (cancel()) {
      *obsolete = true;
      throw cancelledError();
    }
  }
  if (cancel()) throw cancelledError();
  return result.get();
}

void RifeSession::stopRetime() {
  std::lock_guard<std::timed_mutex> lock(retimer().admission);
  retimer().stop();
}

std::unique_ptr<RifeSession> RifeSession::open(const RifeConfig& config, Backend backend, const CancelFn& cancel) {
  // Analyze and Generate own their own checked batch lifetime. A warm
  // interactive model must relinquish the single process permit first.
  auto guard = acquireRetime(cancel);
  retimer().stop();
  return openExclusive(config, backend, cancel);
}

std::unique_ptr<RifeSession> RifeSession::openExclusive(const RifeConfig& config, Backend backend, const CancelFn& cancel) {
  const fs::path dataDir = config.dataDir.empty() ? defaultDataDir() : config.dataDir;
  auto impl = std::make_unique<Impl>();
  const Model model = config.model;
  const std::string label = modelLabel(model);
  if (model != Model::Rife && backend != Backend::Cuda)
    throw engine(label + " runs on CUDA only; the CPU backend is not available for " + label);
  impl->model = model;
  impl->profile = loadRifeProfile(dataDir, backend, model);  // re-read on every open

  const fs::path runtime = dataDir / "python" / (model == Model::Rife ? "rife" : "vfi");
  const fs::path script = model == Model::Rife ? config.workerScript
                                               : config.workerScript.parent_path() / "vfi_worker.py";
  const std::string setup = model == Model::Rife ? "RIFE setup" : "setup (python -I runtime/setup.py vfi)";
#ifdef _WIN32
  const fs::path python = runtime / "venv" / "Scripts" / "python.exe";
#else
  const fs::path python = runtime / "venv" / "bin" / "python";
#endif
  std::error_code ec;
  if (config.workerScript.empty() || !fs::is_regular_file(script, ec))
    throw engine(model == Model::Rife ? std::string("the RIFE worker tools/rife_worker.py is not installed; run the RIFE setup")
                                      : "the " + label + " worker " + script.u8string() + " is not installed");
  ec.clear();
  const fs::file_status pythonStatus = fs::status(python, ec);
  if (!fs::is_regular_file(pythonStatus)) {
    const std::string state = (!fs::status_known(pythonStatus) && ec) ? " is not readable: " + ec.message() : " is missing";
    throw engine("the " + label + " runtime is not set up (" + python.u8string() + state + "); run the " + setup + " first");
  }
  const bool staged = fs::is_regular_file(runtime / "manifest.json", ec) &&
                      (model == Model::Rife ? fs::is_regular_file(runtime / "source" / "RIFE_HDv3.py", ec) &&
                                                  fs::is_regular_file(runtime / "source" / "weights" / "flownet.pkl", ec)
                                            : fs::is_directory(runtime / "source" / modelKey(model), ec));
  if (!staged)
    throw engine("the staged " + label + " runtime is incomplete; run the " + setup + " first");

  bool expected = false;
  if (!permitTaken.compare_exchange_strong(expected, true))
    throw engine("another RIFE session already owns the shared model; it must finish first (busy)");
  impl->ownsPermit = true;
  // From here Impl's destructor settles the child and releases the permit.
  Digest scriptSha{};
  try {
    const std::vector<std::uint8_t> bytes = readBytes(script, 1024 * 1024);
    scriptSha = sha256(bytes.data(), bytes.size());
  } catch (const std::exception& e) {
    throw engine("the " + label + " worker script could not be read: " + e.what());
  }
  if (cancel()) throw cancelledError();
  // GIMM/BiM on CUDA are warn-only (spec: "if it really runs out you get the out-of-memory error"); the worker reports a real OOM.
  if (!(model != Model::Rife && impl->profile.backend == Backend::Cuda))
    requireReserve(impl->profile, model);  // R1: nothing is spawned on failure

  ChildProcess::Options options;
  options.dropPythonPath = true;
  try {
    impl->worker = std::make_unique<Worker>(ChildProcess::spawn(
        python, {python.u8string(), "-I", script.u8string()}, options), maxPayloadFor(model));
  } catch (const SpawnError& e) {
    if (e.notFound())
      throw engine("the " + label + " python interpreter was not found at " + python.u8string() + "; run the " + setup + " first");
    throw engine("the " + label + " worker could not be started: " + e.what());
  }
  if (cancel()) throw cancelledError();
  Json op = Json::object();
  op.set("op", Json::string("open"));
  op.set("runtime_dir", Json::string(runtime.u8string()));
  op.set("backend", Json::string(backendLabel(backend)));
  if (model != Model::Rife) op.set("model", Json::string(modelKey(model)));
  impl->worker->send(op);
  const std::uint64_t openId = impl->worker->lastId();
  Clock::time_point openDeadline{};
  if (!phaseDeadline(impl->profile.openDeadlineSecs, openDeadline))
    throw engine("the " + label + " open deadline is not representable from now");
  impl->verifyReady(script, scriptSha, openId, cancel, openDeadline);
  if (backend == Backend::Cpu) requireReserve(impl->profile, model);
  return std::unique_ptr<RifeSession>(new RifeSession(std::move(impl)));
}

Image RifeSession::interpolate(const Image& a, const Image& b, double t, const CancelFn& cancel) {
  if (impl_->settled) throw engine("the strict RIFE session has been closed");
  if (impl_->spent) throw engine("the strict RIFE session is spent");
  try {
    return impl_->interpolate(a, b, t, cancel);
  } catch (...) {
    impl_->spend();
    throw;
  }
}

void RifeSession::shutdownChecked(const CancelFn& cancel) {
  Impl& s = *impl_;
  if (s.settled) throw engine("the strict RIFE session has been closed");
  if (s.spent) throw engine("the strict RIFE session is spent");
  auto fail = [&s](Error error) {
    s.spend();
    return error;
  };
  if (cancel()) throw fail(cancelledError());
  if (s.worker->writing()) throw fail(engine("the strict RIFE session has a request in flight"));
  Clock::time_point deadline{};
  if (!phaseDeadline(s.profile.cleanupDeadlineSecs, deadline))
    throw fail(engine("the RIFE cleanup deadline is not representable from now"));
  try {
    Json op = Json::object();
    op.set("op", Json::string("close"));
    s.worker->send(op);
  } catch (const std::exception& e) {
    throw fail(engine(std::string("closing the RIFE worker: ") + e.what()));
  }
  // The worker's own exit, stdin still open: cooperative, no kill.
  ExitStatus status;
  for (;;) {
    if (cancel()) throw fail(cancelledError());
    bool done = false;
    try {
      done = s.worker->child().tryWait(status);
    } catch (const std::exception& e) {
      throw fail(engine(std::string("the RIFE worker could not be observed: ") + e.what()));
    }
    if (done) break;
    if (Clock::now() >= deadline)
      // The destructor stays the single cleanup owner.
      throw engine(s.worker->withLog("the RIFE worker did not exit within its cleanup deadline"));
    std::this_thread::sleep_for(kPoll);
  }
  auto closed = [&s](const std::string& why) {
    s.settled = true;
    s.releaseIfExited();
    return engine(s.worker->withLog(why));
  };
  if (!status.success) throw closed("the RIFE worker exited without a clean close (" + status.text + ")");
  for (;;) {
    Message m;
    if (s.worker->pop(m, kPoll)) {
      if (m.kind == Message::Kind::Eof) break;
      throw closed("the RIFE worker sent a message after its close");
    }
    if (Clock::now() >= deadline)
      throw engine(s.worker->withLog("the RIFE worker's output did not close within the cleanup deadline"));
  }
  s.worker->joinThreads();
  s.settled = true;
  s.releaseIfExited();
}

}  // namespace shiftloom::fr

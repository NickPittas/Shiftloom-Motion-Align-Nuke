// Strict RIFE session: port of the app's src/comp/frame_repair/rife.rs strict
// transport (profile, ready identity, one deadline per phase, checked close)
// with the sampled reserve checks R1..R4.
#include "framerepair/Rife.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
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
constexpr const char* kTransport = "f32-extended-1";
constexpr const char* kSchema = "shiftloom-rife-profile-2";
constexpr std::uint8_t kTagJson = 'J', kTagRequest = 'F', kTagImage = 'I';
constexpr std::size_t kMaxJson = 64 * 1024;
constexpr std::uint64_t kMaxPayload = 128ull * 1024 * 1024 + 64;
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

std::vector<std::uint8_t> readBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open the file");
  std::vector<std::uint8_t> out((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (in.bad()) throw std::runtime_error("cannot read the file");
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

std::string errorText(const Json& event) {
  std::string code = text(event, "code");
  const std::string message = text(event, "message");
  if (code == "out_of_memory") return "RIFE ran out of memory (" + message + ")";
  if (code == "no_cuda") return "RIFE needs a CUDA GPU for the cuda backend and none is available";
  if (code.empty()) code = "?";
  return "RIFE worker error [" + code + "]: " + message;
}

Clock::duration seconds(double s) {
  return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s));
}

RifeProfile parseProfile(const std::string& bytes, Backend backend) {
  const Json r = Json::parse(bytes);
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
  // Schema 2 declares grid and reserve as unsigned 64-bit. The shared JSON
  // layer holds non-negative integers only (larger literals are refused at
  // parse), so a non-negative integer is taken as-is without any signed
  // narrowing; anything else is a malformed record.
  auto positive = [&](const char* key) {
    const Json& v = r.at(key);
    if (v.type() != Json::Type::Int || v.asInt() < 0)
      throw std::runtime_error("max_padded_grid and reserve_bytes must be above zero");
    return static_cast<std::uint64_t>(v.asInt());
  };
  p.maxPaddedGrid = positive("max_padded_grid");
  p.reserveBytes = positive("reserve_bytes");
  auto digest = [&](const char* key, Digest& out) {
    if (!parseDigest(r.find(key), out)) throw std::runtime_error(std::string(key) + " is not a 32-byte hex digest");
  };
  digest("worker_sha256", p.workerSha256);
  digest("source_tree_sha256", p.sourceTreeSha256);
  digest("flownet_sha256", p.flownetSha256);
  digest("runtime_lock_sha256", p.runtimeLockSha256);
  digest("manifest_sha256", p.manifestSha256);
  // The app refuses zero, negative, non-finite and unrepresentable deadlines
  // (Duration::try_from_secs_f64, is_zero, Instant::checked_add). The baseline
  // is now and the only ceiling is representability from there — no arbitrary
  // fraction of the clock.
  const Clock::duration room = Clock::time_point::max() - Clock::now();
  const long double maxSecs = static_cast<long double>(Clock::duration::max().count()) *
                              static_cast<long double>(Clock::duration::period::num) /
                              static_cast<long double>(Clock::duration::period::den);
  auto deadline = [&](const char* key) {
    const double s = r.at(key).asNumber();
    if (!std::isfinite(s) || s <= 0.0)
      throw std::runtime_error(std::string(key) + " must be a finite deadline above zero");
    if (static_cast<long double>(s) > maxSecs)
      throw std::runtime_error(std::string(key) + " must be a finite deadline above zero");
    const Clock::duration d = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s));
    if (d.count() <= 0 || d > room)
      throw std::runtime_error(std::string(key) + " must be a finite deadline above zero");
    return s;
  };
  p.openDeadlineSecs = deadline("open_deadline_secs");
  p.requestDeadlineSecs = deadline("request_deadline_secs");
  p.cleanupDeadlineSecs = deadline("cleanup_deadline_secs");
  if (!r.at("approved").asBool()) throw std::runtime_error("awaiting user approval of measured values");
  return p;
}

void requireReserve(const RifeProfile& profile) {
  const bool cuda = profile.backend == Backend::Cuda;
  const MemoryReading reading = cuda ? freeVram() : availableRam();
  if (reading.measured && reading.bytes >= profile.reserveBytes) return;
  throw engine(std::string("insufficient ") + (cuda ? "VRAM" : "RAM") + " for RIFE " + backendLabel(profile.backend) +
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
  explicit Worker(std::unique_ptr<ChildProcess> child) : child_(std::move(child)) {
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
  void beginWrite(std::vector<std::uint8_t> wire) {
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
      if (n == 0 || n > kMaxPayload) return pushBad("the worker framed a " + std::to_string(n) + "-byte message");
      std::vector<std::uint8_t> frame(static_cast<std::size_t>(n));
      if (readExact(frame.data(), frame.size()) != static_cast<long long>(n))
        return pushBad("the worker output ended mid-message");
      Message m;
      if (frame[0] == kTagJson) {
        if (frame.size() - 1 > kMaxJson) return pushBad("the worker sent an oversized JSON message");
        m.kind = Message::Kind::Event;
        m.event = Json::parse(std::string(frame.begin() + 1, frame.end()));
      } else if (frame[0] == kTagImage) {
        m.kind = Message::Kind::Frame;
        m.frame = std::move(frame);
      } else {
        return pushBad("the worker sent an unexpected frame tag");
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
  std::thread stdoutThread_, stderrThread_, writer_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<Message> queue_;
  std::deque<std::string> log_;
  bool ended_ = false;
  bool writeDone_ = false;
  bool writeOk_ = false;
  std::string nonce_;
  std::uint64_t nextId_ = 0;
};

}  // namespace

const char* backendLabel(Backend backend) { return backend == Backend::Cuda ? "cuda" : "cpu"; }

fs::path defaultDataDir() {
  const fs::path override_ = envPath("SHIFTLOOM_DATA_DIR");
  if (!override_.empty()) return override_;
  auto home = [] {
#ifdef _WIN32
    fs::path h = envPath("USERPROFILE");
    if (h.empty()) h = envPath("HOME");
#else
    fs::path h = envPath("HOME");
    if (h.empty()) h = envPath("USERPROFILE");
#endif
    return h.empty() ? fs::path(".") : h;
  };
#ifdef _WIN32
  fs::path base = envPath("APPDATA");
  if (base.empty()) base = home() / "AppData" / "Roaming";
  return base / "Shiftloom";
#else
  fs::path base = envPath("XDG_DATA_HOME");
  if (base.empty()) base = home() / ".local/share";
  const fs::path dir = base / "Shiftloom", legacy = base / "shiftloom";
  std::error_code ec;
  return !fs::exists(dir, ec) && fs::is_directory(legacy, ec) ? legacy : dir;
#endif
}

RifeProfile loadRifeProfile(const fs::path& dataDir, Backend backend) {
  const fs::path path = (dataDir.empty() ? defaultDataDir() : dataDir) / "rife-profiles" /
                        (std::string(backendLabel(backend)) + ".json");
  try {
    const std::vector<std::uint8_t> bytes = readBytes(path);
    return parseProfile(std::string(bytes.begin(), bytes.end()), backend);
  } catch (const std::exception& e) {
    throw engine(std::string("no qualified RIFE profile for ") + backendLabel(backend) + ": " + e.what() + " (" +
                 path.u8string() + ")");
  }
}

struct RifeSession::Impl {
  RifeProfile profile;
  RifeIdentity identity;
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
    const Message m = worker->next(cancel, deadline, "loading the RIFE model");
    if (m.kind == Message::Kind::Frame) throw engine(worker->withLog("the RIFE worker sent a frame before it was ready"));
    const Json& ready = m.event;
    if (text(ready, "event") == "error") throw engine(worker->withLog(errorText(ready)));
    if (text(ready, "event") != "ready")
      throw engine(worker->withLog("the RIFE worker sent an unexpected event while opening"));
    auto wrong = [](const char* what) { return engine(std::string("the RIFE worker identity check failed: ") + what); };
    const std::string backend = backendLabel(profile.backend);
    if (text(ready, "protocol") != kProtocol || text(ready, "adapter") != kAdapter || text(ready, "backend") != backend)
      throw wrong("protocol, adapter or backend");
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
      const std::vector<std::uint8_t> bytes = readBytes(script);
      again = sha256(bytes.data(), bytes.size());
    } catch (const std::exception& e) {
      throw engine(std::string("the RIFE worker script could not be re-read: ") + e.what());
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
    if (request > kMaxPayload)
      throw engine("the interpolation request would be " + std::to_string(request) + " bytes; the limit is " +
                   std::to_string(kMaxPayload));
    if (reply > kMaxPayload)
      throw engine("the interpolated frame would be " + std::to_string(reply) + " bytes; the limit is " +
                   std::to_string(kMaxPayload));
    const std::uint64_t pw = (std::uint64_t{w} + 63) / 64 * 64, ph = (std::uint64_t{h} + 63) / 64 * 64;
    if (pw * ph > profile.maxPaddedGrid)
      throw engine("the padded grid " + std::to_string(pw) + "x" + std::to_string(ph) +
                   " exceeds the qualified maximum of " + std::to_string(profile.maxPaddedGrid) + " px");
    requireReserve(profile);  // R3: nothing has been sent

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

    const auto deadline = Clock::now() + seconds(profile.requestDeadlineSecs);
    worker->beginWrite(std::move(wire));
    std::vector<std::uint8_t> frame;
    Json result;
    for (;;) {
      Message m = worker->next(cancel, deadline, "interpolating");
      if (m.kind == Message::Kind::Frame) {
        if (!frame.empty()) throw engine("the worker returned two frames for one request");
        frame = std::move(m.frame);
        continue;
      }
      if (text(m.event, "event") == "error") throw engine(worker->withLog(errorText(m.event)));
      if (text(m.event, "event") != "result")
        throw engine(worker->withLog("the RIFE worker sent an unexpected event while interpolating"));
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
    requireReserve(profile);  // R4: the picture is discarded on failure
    if (cancel()) throw cancelledError();
    ++nextSeq;
    return image;
  }
};

RifeSession::RifeSession(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RifeSession::~RifeSession() = default;
const RifeProfile& RifeSession::profile() const { return impl_->profile; }
const RifeIdentity& RifeSession::identity() const { return impl_->identity; }

std::unique_ptr<RifeSession> RifeSession::open(const RifeConfig& config, Backend backend, const CancelFn& cancel) {
  const fs::path dataDir = config.dataDir.empty() ? defaultDataDir() : config.dataDir;
  auto impl = std::make_unique<Impl>();
  impl->profile = loadRifeProfile(dataDir, backend);  // re-read on every open

  const fs::path runtime = dataDir / "python" / "rife";
#ifdef _WIN32
  const fs::path python = runtime / "venv" / "Scripts" / "python.exe";
#else
  const fs::path python = runtime / "venv" / "bin" / "python";
#endif
  std::error_code ec;
  if (config.workerScript.empty() || !fs::is_regular_file(config.workerScript, ec))
    throw engine("the RIFE worker tools/rife_worker.py is not installed; run the RIFE setup");
  if (!fs::is_regular_file(python, ec))
    throw engine("the RIFE runtime is not set up (" + python.u8string() + " is missing); run the RIFE setup first");
  if (!fs::is_regular_file(runtime / "manifest.json", ec) ||
      !fs::is_regular_file(runtime / "source" / "RIFE_HDv3.py", ec) ||
      !fs::is_regular_file(runtime / "source" / "weights" / "flownet.pkl", ec))
    throw engine("the staged RIFE runtime is incomplete; run the RIFE setup first");

  bool expected = false;
  if (!permitTaken.compare_exchange_strong(expected, true))
    throw engine("another RIFE session already owns the shared model; it must finish first (busy)");
  impl->ownsPermit = true;
  // From here Impl's destructor settles the child and releases the permit.
  Digest scriptSha{};
  try {
    const std::vector<std::uint8_t> bytes = readBytes(config.workerScript);
    scriptSha = sha256(bytes.data(), bytes.size());
  } catch (const std::exception& e) {
    throw engine(std::string("the RIFE worker script could not be read: ") + e.what());
  }
  if (cancel()) throw cancelledError();
  requireReserve(impl->profile);  // R1: nothing is spawned on failure

  ChildProcess::Options options;
  options.dropPythonPath = true;
  try {
    impl->worker = std::make_unique<Worker>(ChildProcess::spawn(
        python, {python.u8string(), "-I", config.workerScript.u8string()}, options));
  } catch (const SpawnError& e) {
    if (e.notFound())
      throw engine("the RIFE python interpreter was not found at " + python.u8string() + "; run the RIFE setup first");
    throw engine(std::string("the RIFE worker could not be started: ") + e.what());
  }
  if (cancel()) throw cancelledError();
  Json op = Json::object();
  op.set("op", Json::string("open"));
  op.set("runtime_dir", Json::string(runtime.u8string()));
  op.set("backend", Json::string(backendLabel(backend)));
  impl->worker->send(op);
  const std::uint64_t openId = impl->worker->lastId();
  impl->verifyReady(config.workerScript, scriptSha, openId, cancel,
                    Clock::now() + seconds(impl->profile.openDeadlineSecs));
  requireReserve(impl->profile);  // R2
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
  const auto deadline = Clock::now() + seconds(s.profile.cleanupDeadlineSecs);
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

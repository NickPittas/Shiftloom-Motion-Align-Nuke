// Shiftloom Motion Align - After Effects 26.5 SmartFX adapter (T22). See MotionAlignAE.h.
//
// Structure of this file
//   A. host-neutral helpers: exact rationals, SDK suite RAII, ICC working-space classification, pixel-world conversion
//   B. persisted state (versioned text inside an invisible non-time-varying ARB) and the ARB callbacks
//   C. Analyze (UI thread, PF_Cmd_USER_CHANGED_PARAM): role resolution, checkout, Q capture, solve, atomic publish
//   D. SmartPreRender / SmartRender, command dispatch and plug-in registration
//
// Threading: Analyze runs on the UI thread and is the only place that calls AEGP. The engine solve and field regeneration run on a
// helper thread that polls owned atomics only; PF_ABORT / PF_PROGRESS are called by the calling (UI or render) thread. Render
// commands only read the checked-out ARB (immutable parsed state shared by shared_ptr) and the checked-out layers; nothing in the
// render path mutates per-job shared state (MFR safe). There is no sequence data and no idle hook.
#include "AEConfig.h"
#include "AE_EffectVers.h"
#include "AE_PluginData.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_Macros.h"
#include "AE_EffectCBSuites.h"
#include "AE_GeneralPlug.h"
#include "AE_EffectSuites.h"

#include "after_effects/MotionAlignAE.h"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "engine/ContentIdentity.h"
#include "engine/Decision.h"
#include "engine/NativeInput.h"
#include "engine/FastSolve.h"
#include "engine/Proxy.h"

namespace ma = shiftloom::ma;

static_assert(shiftloom::ma::ae::kEffectVersion == 525825, "PiPL version");
static_assert(shiftloom::ma::ae::kOutFlags == (PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_NON_PARAM_VARY | PF_OutFlag_WIDE_TIME_INPUT),
              "out flags");
static_assert(shiftloom::ma::ae::kOutFlags2 == (PF_OutFlag2_SUPPORTS_THREADED_RENDERING | PF_OutFlag2_AUTOMATIC_WIDE_TIME_INPUT |
                                                PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_SMART_RENDER),
              "out flags 2");

namespace {

using shiftloom::ma::ae::kParamAnalyze;
using shiftloom::ma::ae::kParamCount;
using shiftloom::ma::ae::kParamDetectCuts;
using shiftloom::ma::ae::kParamInput;
using shiftloom::ma::ae::kParamSource;
using shiftloom::ma::ae::kParamState;
using shiftloom::ma::ae::kParamStatus;
using shiftloom::ma::ae::kParamWholeFrames;

// A refusal is an honest, user-facing "this cannot be done as supported" (never a silent fallback).
struct Refusal : std::runtime_error {
  using std::runtime_error::runtime_error;
};
struct Aborted {};  // the user cancelled (PF_ABORT / PF_PROGRESS)

[[noreturn]] void refuse(const std::string& why) { throw Refusal(why); }

// ======================================================================================================================
// A1. Exact rationals (int64, always reduced, den > 0). Every overflow refuses.
// ======================================================================================================================
struct Q {
  std::int64_t n = 0, d = 1;
};

bool mulOv(std::int64_t a, std::int64_t b, std::int64_t& r) {
  long long hi = 0;
  const long long lo = _mul128(a, b, &hi);
  r = lo;
  return hi != (lo >> 63);
}
bool addOv(std::int64_t a, std::int64_t b, std::int64_t& r) {
  const std::uint64_t ua = static_cast<std::uint64_t>(a), ub = static_cast<std::uint64_t>(b);
  r = static_cast<std::int64_t>(ua + ub);
  return ((a ^ r) & (b ^ r)) < 0;
}
std::int64_t gcd64(std::int64_t a, std::int64_t b) {
  a = a < 0 ? -a : a;
  b = b < 0 ? -b : b;
  while (b != 0) {
    const std::int64_t t = a % b;
    a = b;
    b = t;
  }
  return a;
}
Q qMake(std::int64_t n, std::int64_t d) {
  if (d == 0 || n == std::numeric_limits<std::int64_t>::min() || d == std::numeric_limits<std::int64_t>::min()) refuse("internal: invalid time rational");
  if (d < 0) {
    n = -n;
    d = -d;
  }
  const std::int64_t g = gcd64(n, d);
  if (g > 1) {
    n /= g;
    d /= g;
  }
  return Q{n, d};
}
Q qAdd(const Q& a, const Q& b) {
  const std::int64_t g = gcd64(a.d, b.d), ad = a.d / g, bd = b.d / g;
  std::int64_t t1, t2, num, den;
  if (mulOv(a.n, bd, t1) || mulOv(b.n, ad, t2) || addOv(t1, t2, num) || mulOv(a.d, bd, den)) refuse("time arithmetic overflowed (times are not exactly representable)");
  return qMake(num, den);
}
Q qNeg(const Q& a) { return Q{-a.n, a.d}; }
Q qSub(const Q& a, const Q& b) { return qAdd(a, qNeg(b)); }
Q qMul(const Q& a, const Q& b) {
  std::int64_t n, d;
  if (mulOv(a.n, b.n, n) || mulOv(a.d, b.d, d)) refuse("time arithmetic overflowed (times are not exactly representable)");
  return qMake(n, d);
}
Q qDiv(const Q& a, const Q& b) {
  if (b.n == 0) refuse("internal: division by a zero time");
  return qMul(a, qMake(b.d, b.n));
}
bool qEq(const Q& a, const Q& b) { return a.n == b.n && a.d == b.d; }
Q qFromInt(std::int64_t v) { return Q{v, 1}; }
// Exact floor / ceil of a reduced rational (den > 0), correct for negative numerators and free of numerator+denominator overflow.
std::int64_t qFloor(const Q& a) {
  std::int64_t f = a.n / a.d;
  if (a.n % a.d != 0 && a.n < 0) --f;
  return f;
}
std::int64_t qCeil(const Q& a) {
  std::int64_t c = a.n / a.d;
  if (a.n % a.d != 0 && a.n > 0) ++c;
  return c;
}
bool qLess(const Q& a, const Q& b) { return qSub(a, b).n < 0; }
Q qFromTime(const A_Time& t) {
  if (t.scale == 0) refuse("the host reported a time with scale 0");
  return qMake(static_cast<std::int64_t>(t.value), static_cast<std::int64_t>(t.scale));
}
A_Time qToTime(const Q& q) {
  if (q.d > static_cast<std::int64_t>(std::numeric_limits<A_u_long>::max()) || q.n > std::numeric_limits<A_long>::max() || q.n < std::numeric_limits<A_long>::min())
    refuse("a time is not representable as a host time (value/scale exceeds 32 bits)");
  A_Time t;
  t.value = static_cast<A_long>(q.n);
  t.scale = static_cast<A_u_long>(q.d);
  return t;
}
std::string qStr(const Q& q) { return std::to_string(q.n) + "/" + std::to_string(q.d); }
ma::Rational toRational(const Q& q) { return ma::Rational{q.n, q.d}; }

// Exact rational for a double produced by dividing integers (continued fractions, bit-exact round trip, bounded denominator).
bool exactRate(double f, Q& out) {
  if (!(f > 0.0) || !std::isfinite(f)) return false;
  std::int64_t h0 = 0, h1 = 1, k0 = 1, k1 = 0;
  double x = f;
  for (int i = 0; i < 48; ++i) {
    const double a = std::floor(x);
    if (a > 1.0e9) return false;
    const std::int64_t ai = static_cast<std::int64_t>(a);
    const std::int64_t h2 = ai * h1 + h0, k2 = ai * k1 + k0;
    if (k2 > 1000000) return false;
    h0 = h1; h1 = h2; k0 = k1; k1 = k2;
    if (k1 > 0 && static_cast<double>(h1) / static_cast<double>(k1) == f) {
      out = qMake(h1, k1);
      return true;
    }
    const double frac = x - a;
    if (frac < 1.0e-12) return false;
    x = 1.0 / frac;
  }
  return false;
}

// ======================================================================================================================
// A2. Host SDK helpers
// ======================================================================================================================
template <class S>
class SuiteRef {
 public:
  SuiteRef(SPBasicSuite* b, const char* name, int version) : b_(b), name_(name), version_(version) {
    const void* p = nullptr;
    if (b_ && b_->AcquireSuite(name_, version_, &p) == 0) s_ = static_cast<const S*>(p);
  }
  ~SuiteRef() {
    if (s_) b_->ReleaseSuite(name_, version_);
  }
  SuiteRef(const SuiteRef&) = delete;
  SuiteRef& operator=(const SuiteRef&) = delete;
  const S* get() const { return s_; }
  const S* operator->() const { return s_; }
  explicit operator bool() const { return s_ != nullptr; }

 private:
  SPBasicSuite* b_;
  const char* name_;
  int version_;
  const S* s_ = nullptr;
};

struct Defer {
  std::function<void()> f;
  explicit Defer(std::function<void()> fn) : f(std::move(fn)) {}
  ~Defer() {
    if (f) f();
  }
  Defer(const Defer&) = delete;
  Defer& operator=(const Defer&) = delete;
};

void ck(A_Err err, const char* what) {
  if (err != A_Err_NONE) refuse(std::string("After Effects reported an error (") + std::to_string(static_cast<int>(err)) + ") during: " + what);
}

AEGP_PluginID g_pluginId = 0;  // set once in GLOBAL_SETUP (single-threaded); read-only afterwards

void setMessage(PF_OutData* out, const std::string& msg) {
  std::snprintf(out->return_msg, sizeof(out->return_msg), "%s", msg.c_str());
  out->out_flags |= PF_OutFlag_DISPLAY_ERROR_MESSAGE;
}

// Non-modal diagnostic channel (debugger / DebugView); never shown as a host dialog.
void diag(const std::string& msg) {
#ifdef _WIN32
  OutputDebugStringA(("Shiftloom Motion Align: " + msg + "\n").c_str());
#else
  (void)msg;
#endif
}

// User-facing Analyze outcome log: %APPDATA%\Shiftloom\logs\motion-align-ae.log (rolled to motion-align-ae.old.log above 1 MiB).
// Best effort and silent: no allocation, no dialogs, no retries; any failure just skips the file. Called only from userChangedParam.
void logAnalyze(const char* outcome, const char* reason, const char* suffix = "") noexcept {
#ifdef _WIN32
  if (!outcome) outcome = "";
  if (!reason) reason = "";
  if (!suffix) suffix = "";
  const size_t rlen = std::strlen(reason);
  const size_t slen = std::strlen(suffix);
  {  // debugger channel, regardless of file availability
    char pre[160];
    std::snprintf(pre, sizeof pre, "Shiftloom Motion Align: %s: ", outcome);
    OutputDebugStringA(pre);
    char piece[1001];
    for (size_t off = 0; off < rlen;) {
      const size_t n = (rlen - off < 1000) ? (rlen - off) : 1000;
      std::memcpy(piece, reason + off, n);
      piece[n] = '\0';
      OutputDebugStringA(piece);
      off += n;
    }
    OutputDebugStringA(suffix);
    OutputDebugStringA("\n");
  }
  wchar_t app[1024];
  const DWORD an = GetEnvironmentVariableW(L"APPDATA", app, 1024);
  if (an == 0 || an >= 1024) return;
  wchar_t d1[1100], d2[1100], f1[1100], f2[1100];
  if (swprintf(d1, 1100, L"%ls\\Shiftloom", app) < 0) return;
  if (swprintf(d2, 1100, L"%ls\\Shiftloom\\logs", app) < 0) return;
  if (swprintf(f1, 1100, L"%ls\\Shiftloom\\logs\\motion-align-ae.log", app) < 0) return;
  if (swprintf(f2, 1100, L"%ls\\Shiftloom\\logs\\motion-align-ae.old.log", app) < 0) return;
  CreateDirectoryW(d1, nullptr);
  CreateDirectoryW(d2, nullptr);
  const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  HANDLE h = CreateFileW(f1, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, share, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  LARGE_INTEGER sz;
  if (GetFileSizeEx(h, &sz) && sz.QuadPart > (1LL << 20)) {
    CloseHandle(h);
    MoveFileExW(f1, f2, MOVEFILE_REPLACE_EXISTING);  // on failure, append to the existing file anyway
    h = CreateFileW(f1, FILE_APPEND_DATA, share, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
  }
  SYSTEMTIME t;
  GetLocalTime(&t);
  char buf[4096];
  const int hn = std::snprintf(buf, sizeof buf, "%04u-%02u-%02u %02u:%02u:%02u.%03u [AE %lu] %s: ", static_cast<unsigned>(t.wYear),
                               static_cast<unsigned>(t.wMonth), static_cast<unsigned>(t.wDay), static_cast<unsigned>(t.wHour),
                               static_cast<unsigned>(t.wMinute), static_cast<unsigned>(t.wSecond), static_cast<unsigned>(t.wMilliseconds),
                               static_cast<unsigned long>(GetCurrentProcessId()), outcome);
  auto put = [&](const char* p, size_t n) {
    while (n) {
      const DWORD c = n > 0x10000000u ? 0x10000000u : static_cast<DWORD>(n);
      DWORD w = 0;
      if (!WriteFile(h, p, c, &w, nullptr) || w == 0) return;
      p += w;
      n -= w;
    }
  };
  if (hn > 0 && static_cast<size_t>(hn) < sizeof buf) {
    const size_t hl = static_cast<size_t>(hn);
    if (hl + rlen + slen + 2 <= sizeof buf) {
      std::memcpy(buf + hl, reason, rlen);
      std::memcpy(buf + hl + rlen, suffix, slen);
      buf[hl + rlen + slen] = '\r';
      buf[hl + rlen + slen + 1] = '\n';
      put(buf, hl + rlen + slen + 2);
    } else {
      put(buf, hl);
      put(reason, rlen);
      put(suffix, slen);
      put("\r\n", 2);
    }
  }
  CloseHandle(h);
#else
  (void)outcome;
  (void)reason;
  (void)suffix;
#endif
}

// Solver -> UI hand-off. The solver lanes only store into these atomics (owned state, no host calls); the UI thread reads them.
struct ProgressSink {
  std::atomic<std::uint64_t> done{0}, total{0};  // cumulative solver work units (monotonic)
  std::atomic<const char*> stage{""};            // static literal supplied by the engine
};

// Runs `work` on a helper thread while the calling (UI) thread calls `pump()` about every 20 ms; pump() returns true when the user
// asked to cancel, which sets the engine's cancel flag. The helper is always joined before returning.
template <class P, class F>
void runOnHelper(std::atomic<bool>& cancel, P&& pump, F&& work) {
  std::exception_ptr ep;
  std::atomic<bool> finished{false};
  std::thread worker([&] {
    try {
      work();
    } catch (...) {
      ep = std::current_exception();
    }
    finished.store(true, std::memory_order_release);
  });
  try {
    while (!finished.load(std::memory_order_acquire)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      if (pump()) cancel.store(true, std::memory_order_relaxed);
    }
  } catch (...) {
    cancel.store(true, std::memory_order_relaxed);
    worker.join();
    throw;
  }
  worker.join();
  if (ep) std::rethrow_exception(ep);
}

// The Analyze progress / cancel surface (UI thread only; every host call here is a main-thread call).
// Preferred path: the application progress dialog (PFAppSuite6). Its title is fixed for the life of one dialog and the API takes only
// (count, total) afterwards, so what the user can see is a titled dialog with a completed-fraction bar and a Cancel button; any phase
// text is the title. The title therefore changes only by replacing the dialog, and only after the new phase has lasted kLabelHold
// (short phases never flash). Fallback when the suite is unavailable: PF_PROGRESS / PF_ABORT, whose visibility in this command is not
// demonstrated; phases are then only reported on the non-modal diagnostic channel.
// The counts are completed work units (frames captured, solver tiles / rows / recipe frames, one reserved publication unit), never an
// elapsed-time estimate. One host checkout is indivisible, so the bar can only move between checkouts.
class AnalyzeProgress {
 public:
  explicit AnalyzeProgress(PF_InData* in) : in_(in), app_(in->pica_basicP, kPFAppSuite, kPFAppSuiteVersion6) {
    last_ = wantSince_ = std::chrono::steady_clock::now();
    want_ = shown_ = "Motion Align: preparing Analyze";
    if (!create(shown_)) diag("progress dialog unavailable; falling back to PF_PROGRESS / PF_ABORT");
    update(true);  // visible and pumped before any other host call
  }
  ~AnalyzeProgress() { destroy(); }
  AnalyzeProgress(const AnalyzeProgress&) = delete;
  AnalyzeProgress& operator=(const AnalyzeProgress&) = delete;

  // Fixed once the frame counts are known: captures + solver units + one publication unit.
  void setTotal(std::uint64_t total) { total_ = std::max<std::uint64_t>(total, 1); }
  std::uint64_t total() const { return total_; }
  void setLabel(const char* label) {
    const std::string l = std::string("Motion Align: ") + label;
    if (l == want_) return;
    want_ = l;
    wantSince_ = std::chrono::steady_clock::now();
    diag(l);
  }
  // Throttled (~100 ms). `done` never decreases. Returns true once the user has asked to cancel (sticky).
  bool pump(std::uint64_t done, bool force = false) {
    done_ = std::max(done_, std::min(done, total_ > 0 ? total_ : done));
    update(force);
    return cancelled_;
  }
  bool cancelled() const { return cancelled_; }
  // All work, including publication, is complete.
  void finish() {
    done_ = total_;
    update(true);
  }

 private:
  static std::vector<A_UTF16Char> utf16(const std::string& a) {
    std::vector<A_UTF16Char> v;
    for (char c : a) v.push_back(static_cast<A_UTF16Char>(static_cast<unsigned char>(c)));
    v.push_back(0);
    return v;
  }
  bool create(const std::string& title) {
    if (!app_) return false;
    const std::vector<A_UTF16Char> t = utf16(title), c = utf16("Cancel");
    PF_AppProgressDialogP h = nullptr;
    if (app_->PF_CreateNewAppProgressDialog(t.data(), c.data(), FALSE, &h) != PF_Err_NONE || !h) return false;
    dlg_ = h;
    return true;
  }
  void destroy() {
    if (dlg_) app_->PF_DisposeAppProgressDialog(dlg_);
    dlg_ = nullptr;
  }
  void update(bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (dlg_ && want_ != shown_ && now - wantSince_ >= kLabelHold) {  // phase has lasted: replace the dialog (cumulative count carries over)
      destroy();
      if (create(want_)) shown_ = want_;
      else diag("progress dialog could not be recreated; falling back to PF_PROGRESS / PF_ABORT");
      force = true;
    }
    if (!force && now - last_ < std::chrono::milliseconds(100)) return;
    last_ = now;
    const std::uint64_t t = total_ > 0 ? total_ : 1;
    const A_long tl = static_cast<A_long>(std::min<std::uint64_t>(t, 1000000000u));
    const A_long dl = static_cast<A_long>(std::min<std::uint64_t>(total_ > 0 ? done_ : 0, static_cast<std::uint64_t>(tl)));
    if (dlg_) {
      if (app_->PF_AppProgressDialogUpdate(dlg_, dl, tl) == PF_Interrupt_CANCEL) cancelled_ = true;
    } else {
      if (PF_PROGRESS(in_, dl, tl) != PF_Err_NONE || PF_ABORT(in_) != PF_Err_NONE) cancelled_ = true;
    }
  }

  static constexpr std::chrono::milliseconds kLabelHold{500};
  PF_InData* in_;
  SuiteRef<PFAppSuite6> app_;
  PF_AppProgressDialogP dlg_ = nullptr;
  std::chrono::steady_clock::time_point last_, wantSince_;
  std::string want_, shown_;
  std::uint64_t total_ = 0, done_ = 0;
  bool cancelled_ = false;
};

const char* solverLabel(const char* stage) {
  const std::string s = stage ? stage : "";
  if (s == "waiting") return "waiting for another Motion Align computation";
  if (s == "shots") return "finding shot changes";
  if (s == "descriptors") return "building frame descriptors";
  if (s == "correlation") return "comparing Source and Target frames";
  if (s == "matching") return "matching frames";
  if (s == "exposure") return "fitting exposure";
  if (s == "timing") return "timing the Target frames";
  if (s == "repair") return "building the correction recipes";
  return "starting the solve";
}

std::mutex g_policyMu;
void ensureFastPolicy() {
  std::lock_guard<std::mutex> lk(g_policyMu);
  ma::FastPolicyRequest req;
  ma::FastPolicyIdentity id;
  std::string err;
  if (!ma::initializeFastPolicy(req, id, err)) refuse("the private OpenCV computation policy could not be established (no OpenCV setting was changed): " + err);
}

std::string hex(const ma::Digest& d) { return ma::toHex(d); }
bool unhex(const std::string& s, ma::Digest& d) {
  if (s.size() != 64) return false;
  auto v = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
  for (std::size_t i = 0; i < 32; ++i) {
    const int a = v(s[2 * i]), b = v(s[2 * i + 1]);
    if (a < 0 || b < 0) return false;
    d[i] = static_cast<std::uint8_t>(a * 16 + b);
  }
  return true;
}
std::string sha256Hex(const void* data, std::size_t n) {
  ma::Sha256 s;
  s.update(data, n);
  return hex(s.finish());
}

// ======================================================================================================================
// A3. Working-space ICC classification (primaries + transfer curve, per channel). No gamma approximation, no pixel-depth guess.
// ======================================================================================================================
std::uint32_t be32(const std::uint8_t* p) {
  return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) | (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}
std::uint16_t be16(const std::uint8_t* p) { return static_cast<std::uint16_t>((p[0] << 8) | p[1]); }
double s15f16(const std::uint8_t* p) { return static_cast<double>(static_cast<std::int32_t>(be32(p))) / 65536.0; }

double srgbEotf(double x) { return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4); }
double bt709Eotf(double x) { return x < 0.081 ? x / 4.5 : std::pow((x + 0.099) / 1.099, 1.0 / 0.45); }
double gamma24Eotf(double x) { return x > 0.0 ? std::pow(x, 2.4) : 0.0; }

struct ColorClass {
  ma::AnalysisColor color = ma::AnalysisColor::LinearRec709;
  std::string trc;  // "linear" | "srgb" | "bt709" | "gamma2.4"
};

// Classifies one TRC tag (decode direction: encoded -> linear, as stored in an ICC matrix/TRC profile).
std::string classifyCurve(const std::uint8_t* tag, std::size_t len) {
  if (len < 12) refuse("working-space ICC profile: a TRC tag is truncated");
  const std::uint32_t sig = be32(tag);
  std::function<double(double)> f;
  std::vector<double> table;
  double plainGamma = 0.0;  // set for a single-gamma 'curv' tag that is not 1.0 (compared numerically)
  if (sig == 0x63757276u) {  // 'curv'
    const std::uint32_t count = be32(tag + 8);
    if (count > (len - 12) / 2) refuse("working-space ICC profile: a 'curv' TRC tag is truncated");
    if (count == 0) {
      f = [](double x) { return x; };
    } else if (count == 1) {
      if (len < 14) refuse("working-space ICC profile: a 'curv' TRC tag is truncated");
      const double g = be16(tag + 12) / 256.0;
      if (std::fabs(g - 1.0) > 1e-9) {
        plainGamma = g;
        f = [g](double x) { return x > 0.0 ? std::pow(x, g) : 0.0; };
      } else {
        f = [](double x) { return x; };
      }
    } else {
      table.resize(count);
      for (std::uint32_t i = 0; i < count; ++i) table[i] = be16(tag + 12 + 2 * i) / 65535.0;
      f = [&table](double x) {
        const double p = x * static_cast<double>(table.size() - 1);
        const std::size_t i = std::min<std::size_t>(static_cast<std::size_t>(p), table.size() - 2);
        const double t = p - static_cast<double>(i);
        return table[i] * (1.0 - t) + table[i + 1] * t;
      };
    }
  } else if (sig == 0x70617261u) {  // 'para'
    const std::uint16_t ft = be16(tag + 8);
    static const int kCount[5] = {1, 3, 4, 5, 7};
    if (ft > 4) refuse("working-space ICC profile: unknown parametric curve function type");
    const std::size_t need = 12 + 4 * static_cast<std::size_t>(kCount[ft]);
    if (len < need) refuse("working-space ICC profile: a 'para' TRC tag is truncated");
    double p[7] = {0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < kCount[ft]; ++i) p[i] = s15f16(tag + 12 + 4 * i);
    const double g = p[0], a = p[1], b = p[2], c = p[3], d = p[4], e = p[5], ff = p[6];
    f = [=](double x) -> double {
      switch (ft) {
        case 0: return std::pow(x, g);
        case 1: return (a != 0.0 && x >= -b / a) ? std::pow(a * x + b, g) : 0.0;
        case 2: return (a != 0.0 && x >= -b / a) ? std::pow(a * x + b, g) + c : c;
        case 3: return x >= d ? std::pow(a * x + b, g) : c * x;
        default: return x >= d ? std::pow(a * x + b, g) + e : c * x + ff;
      }
    };
  } else {
    refuse("working-space ICC profile: the TRC tag is neither 'curv' nor 'para'");
  }
  constexpr int N = 2049;
  double e[4] = {0, 0, 0, 0};
  double prev = -1.0;
  for (int i = 0; i < N; ++i) {
    const double x = static_cast<double>(i) / (N - 1);
    const double y = f(x);
    if (!std::isfinite(y)) refuse("working-space ICC profile: the TRC is not finite over [0,1]");
    if (y < prev - 1e-6) refuse("working-space ICC profile: the TRC is not monotonic (direction/bounds unsupported)");
    prev = y;
    e[0] = std::max(e[0], std::fabs(y - x));
    e[1] = std::max(e[1], std::fabs(y - srgbEotf(x)));
    e[2] = std::max(e[2], std::fabs(y - bt709Eotf(x)));
    e[3] = std::max(e[3], std::fabs(y - gamma24Eotf(x)));
  }
  if (std::fabs(f(0.0)) > 2e-3 || std::fabs(f(1.0) - 1.0) > 2e-3) refuse("working-space ICC profile: the TRC does not span 0..1 (bounds unsupported)");
  const double tol = table.empty() ? 1.0e-3 : 2.0e-3;
  int hits = 0, kind = -1;
  for (int k = 0; k < 4; ++k)
    if (e[k] <= tol) {
      ++hits;
      kind = k;
    }
  if (hits != 1) {
    char b[320];
    if (plainGamma != 0.0)
      std::snprintf(b, sizeof b, "working-space ICC profile has a plain power-law TRC (gamma %.4f); only exact linear, sRGB, BT.709 and Rec.709 gamma 2.4 transfer curves are supported (no other gamma approximation)", plainGamma);
    else
      std::snprintf(b, sizeof b, "working-space ICC profile TRC is not exactly linear, sRGB, BT.709 or gamma 2.4 (max error vs linear %.4g, sRGB %.4g, BT.709 %.4g, gamma 2.4 %.4g)", e[0], e[1], e[2], e[3]);
    refuse(b);
  }
  return kind == 0 ? "linear" : kind == 1 ? "srgb" : kind == 2 ? "bt709" : "gamma2.4";
}

ColorClass classifyIcc(const std::vector<std::uint8_t>& icc) {
  if (icc.size() < 132) refuse("working-space ICC profile is missing or too small");
  const std::uint8_t* d = icc.data();
  if (be32(d + 36) != 0x61637370u) refuse("working-space ICC profile has no 'acsp' signature");
  if (be32(d) > icc.size() || be32(d) < 132) refuse("working-space ICC profile size field is inconsistent");
  if (be32(d + 16) != 0x52474220u) refuse("working-space ICC profile is not an RGB profile");
  if (be32(d + 20) != 0x58595A20u) refuse("working-space ICC profile does not use an XYZ connection space");
  const std::uint32_t tags = be32(d + 128);
  if (tags == 0 || tags > 256 || 132 + static_cast<std::size_t>(tags) * 12 > icc.size()) refuse("working-space ICC profile tag table is invalid");
  auto find = [&](std::uint32_t sig, const std::uint8_t*& p, std::size_t& len) {
    for (std::uint32_t i = 0; i < tags; ++i) {
      const std::uint8_t* t = d + 132 + 12 * i;
      if (be32(t) != sig) continue;
      const std::uint32_t off = be32(t + 4), sz = be32(t + 8);
      if (off > icc.size() || sz > icc.size() - off) refuse("working-space ICC profile has a tag outside the profile");
      p = d + off;
      len = sz;
      return true;
    }
    return false;
  };
  // sRGB / Rec.709 colorants, D50-adapted (ICC sRGB v4): the only primaries this adapter classifies.
  static const double kPrim[3][3] = {{0.4360747, 0.2225045, 0.0139322}, {0.3850649, 0.7168786, 0.0971045}, {0.1430804, 0.0606169, 0.7141733}};
  static const std::uint32_t kXyz[3] = {0x7258595Au, 0x6758595Au, 0x6258595Au};  // rXYZ gXYZ bXYZ
  static const std::uint32_t kTrc[3] = {0x72545243u, 0x67545243u, 0x62545243u};  // rTRC gTRC bTRC
  for (int c = 0; c < 3; ++c) {
    const std::uint8_t* p = nullptr;
    std::size_t len = 0;
    if (!find(kXyz[c], p, len) || len < 20 || be32(p) != 0x58595A20u) refuse("working-space ICC profile is not matrix/TRC based (no colorant tags); LUT profiles are not supported");
    for (int k = 0; k < 3; ++k)
      if (std::fabs(s15f16(p + 8 + 4 * k) - kPrim[c][k]) > 0.0025) refuse("working-space ICC profile primaries are not Rec.709/sRGB primaries");
  }
  std::string trc[3];
  for (int c = 0; c < 3; ++c) {
    const std::uint8_t* p = nullptr;
    std::size_t len = 0;
    if (!find(kTrc[c], p, len)) refuse("working-space ICC profile has no per-channel TRC tags");
    trc[c] = classifyCurve(p, len);
  }
  if (trc[0] != trc[1] || trc[1] != trc[2]) refuse("working-space ICC profile channels use different transfer curves");
  ColorClass cc;
  cc.trc = trc[0];
  cc.color = trc[0] == "linear" ? ma::AnalysisColor::LinearRec709 : trc[0] == "srgb" ? ma::AnalysisColor::SRGBEncodedRec709 : trc[0] == "gamma2.4" ? ma::AnalysisColor::Gamma24Rec709 : ma::AnalysisColor::BT709Encoded;
  return cc;
}

// ======================================================================================================================
// A4. Pixel worlds: format, normalisation to top-down float RGBA, raw-row digest
// ======================================================================================================================
struct WorldFmt {
  int depth = 0;          // 8 | 16 | 32
  std::size_t pixel = 0;  // bytes per pixel
};

WorldFmt worldFormat(const PF_WorldSuite2* ws, const PF_EffectWorld* w) {
  PF_PixelFormat pf = PF_PixelFormat_INVALID;
  if (!ws || ws->PF_GetPixelFormat(w, &pf) != PF_Err_NONE) refuse("could not read the pixel format of a checked-out world");
  WorldFmt f;
  switch (pf) {
    case PF_PixelFormat_ARGB32: f.depth = 8; f.pixel = sizeof(PF_Pixel8); break;
    case PF_PixelFormat_ARGB64: f.depth = 16; f.pixel = sizeof(PF_Pixel16); break;
    case PF_PixelFormat_ARGB128: f.depth = 32; f.pixel = sizeof(PF_PixelFloat); break;
    default: refuse("the checked-out world has an unsupported pixel format (only ARGB 8/16/32-bpc is supported)");
  }
  return f;
}

// Interleaved RGBA float, TOP-DOWN (stored row order), native alpha, unclamped. 8-bit: /255; 16-bit: /32768; float: as is.
// Returns false when any sample is non-finite.
bool worldToFloatTopDown(const PF_EffectWorld& w, const WorldFmt& f, std::vector<float>& out) {
  const std::size_t W = static_cast<std::size_t>(w.width), H = static_cast<std::size_t>(w.height);
  out.resize(W * H * 4);
  bool finite = true;
  for (std::size_t y = 0; y < H; ++y) {
    const std::uint8_t* row = static_cast<const std::uint8_t*>(static_cast<const void*>(w.data)) + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(w.rowbytes);
    float* o = out.data() + y * W * 4;
    if (f.depth == 8) {
      const PF_Pixel8* p = reinterpret_cast<const PF_Pixel8*>(row);
      for (std::size_t x = 0; x < W; ++x, o += 4) {
        o[0] = p[x].red / 255.0f; o[1] = p[x].green / 255.0f; o[2] = p[x].blue / 255.0f; o[3] = p[x].alpha / 255.0f;
      }
    } else if (f.depth == 16) {
      const PF_Pixel16* p = reinterpret_cast<const PF_Pixel16*>(row);
      for (std::size_t x = 0; x < W; ++x, o += 4) {
        o[0] = p[x].red / 32768.0f; o[1] = p[x].green / 32768.0f; o[2] = p[x].blue / 32768.0f; o[3] = p[x].alpha / 32768.0f;
      }
    } else {
      const PF_PixelFloat* p = reinterpret_cast<const PF_PixelFloat*>(row);
      for (std::size_t x = 0; x < W; ++x, o += 4) {
        o[0] = p[x].red; o[1] = p[x].green; o[2] = p[x].blue; o[3] = p[x].alpha;
        if (!(std::isfinite(o[0]) && std::isfinite(o[1]) && std::isfinite(o[2]) && std::isfinite(o[3]))) finite = false;
      }
    }
  }
  return finite;
}

// Digest of the raw rows (rowbytes padding excluded) + depth + size. Detects any change of the pixels the render actually reads.
ma::Digest worldDigest(const PF_EffectWorld& w, const WorldFmt& f) {
  ma::Sha256 s;
  const char tag[] = "shiftloom.motion_alignment.ae_frame v1";
  s.update(tag, sizeof tag);
  const std::uint32_t hdr[3] = {static_cast<std::uint32_t>(f.depth), static_cast<std::uint32_t>(w.width), static_cast<std::uint32_t>(w.height)};
  s.update(hdr, sizeof hdr);
  const std::size_t bytes = static_cast<std::size_t>(w.width) * f.pixel;
  for (A_long y = 0; y < w.height; ++y)
    s.update(static_cast<const std::uint8_t*>(static_cast<const void*>(w.data)) + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(w.rowbytes), bytes);
  return s.finish();
}

// In place: top-down rows -> bottom-up rows (the engine's host convention).
void flipRowsInPlace(std::vector<float>& rgba, std::size_t w, std::size_t h) {
  const std::size_t rowFloats = w * 4;
  std::vector<float> tmp(rowFloats);
  for (std::size_t y = 0; y < h / 2; ++y) {
    float* a = rgba.data() + y * rowFloats;
    float* b = rgba.data() + (h - 1 - y) * rowFloats;
    std::memcpy(tmp.data(), a, rowFloats * sizeof(float));
    std::memcpy(a, b, rowFloats * sizeof(float));
    std::memcpy(b, tmp.data(), rowFloats * sizeof(float));
  }
}

// RAII checked-out parameter (PF_CHECKOUT_PARAM / PF_CHECKIN_PARAM on every exit path).
class ParamCheckout {
 public:
  explicit ParamCheckout(PF_InData* in) : in_(in) { std::memset(&def_, 0, sizeof def_); }
  ~ParamCheckout() { release(); }
  ParamCheckout(const ParamCheckout&) = delete;
  ParamCheckout& operator=(const ParamCheckout&) = delete;
  PF_Err get(A_long index, A_long time, A_long step, A_u_long scale) {
    release();
    std::memset(&def_, 0, sizeof def_);
    const PF_Err e = PF_CHECKOUT_PARAM(in_, index, time, step, scale, &def_);
    held_ = (e == PF_Err_NONE);
    return e;
  }
  void release() {
    if (held_) {
      PF_CHECKIN_PARAM(in_, &def_);
      held_ = false;
    }
  }
  PF_ParamDef& def() { return def_; }

 private:
  PF_InData* in_;
  PF_ParamDef def_;
  bool held_ = false;
};

}  // namespace

// ======================================================================================================================
// B. Persisted state: a versioned text payload in an invisible, non-time-varying arbitrary-data parameter.
//    Holds the serialized fast recipe (engine serializeFastRecipe), the exact role bindings (stable layer/item ids, stage, native
//    geometry, frame range, exact time mapping, depth, interpretation, colour identity) and one raw-row digest + the effect-layer
//    checkout time per frame of each role. The Q planes are NOT persisted (they are regenerated from the checked-out frames).
// ======================================================================================================================
namespace {

constexpr const char kStateMagic[] = "SHIFTLOOM-MA-AE-STATE";
constexpr std::size_t kMaxFrames = 1000000;

struct RoleRecord {
  std::string name;  // "target" | "source"
  std::int64_t layerId = 0, itemId = 0, itemType = 0;
  std::int64_t width = 0, height = 0;
  Q par{1, 1}, fd{1, 1}, inPt{0, 1}, dur{0, 1}, offset{0, 1}, stretch{1, 1};
  std::int64_t k0 = 0, n = 0;  // first native frame index and count
  int depth = 0;               // bits per channel the analysis ran at (8 | 16 | 32)
  std::string interp;          // interpretation summary (recorded, compared by the user-visible text only)
  std::vector<Q> te;           // checkout time per frame, in the EFFECT layer's time
  std::vector<ma::Digest> digest;
};

struct State {
  bool analyzed = false;
  std::string id;  // SHA-256 of the exact payload text (keys the field cache)
  std::int64_t stage = 0;
  std::int64_t compItemId = 0;
  std::string colorId;
  ma::AnalysisColor color = ma::AnalysisColor::LinearRec709;
  std::string iccSha;
  RoleRecord target, source;
  ma::FastSolveResult result;
  std::string summary;
};

std::string pctEsc(const std::string& s) {
  std::string o;
  char b[4];
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c == ':' || c == '=') o += static_cast<char>(c);
    else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; }
  }
  return o.empty() ? std::string("%") : o;
}
bool pctUnesc(const std::string& s, std::string& o) {
  o.clear();
  if (s == "%") return true;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '%') { o += s[i]; continue; }
    if (i + 3 > s.size()) return false;
    unsigned v = 0;
    if (std::sscanf(s.substr(i + 1, 2).c_str(), "%2x", &v) != 1) return false;
    o += static_cast<char>(v);
    i += 2;
  }
  return true;
}

std::string emptyStateText() { return std::string(kStateMagic) + " " + std::to_string(shiftloom::ma::ae::kStateFormatVersion) + "\nstate empty\n"; }

void putRole(std::ostringstream& o, const RoleRecord& r) {
  o << "role " << r.name << "\n";
  o << "ids " << r.layerId << " " << r.itemId << " " << r.itemType << "\n";
  o << "size " << r.width << " " << r.height << "\n";
  o << "par " << qStr(r.par) << "\nfd " << qStr(r.fd) << "\nrange " << r.k0 << " " << r.n << "\n";
  o << "in " << qStr(r.inPt) << "\ndur " << qStr(r.dur) << "\noffset " << qStr(r.offset) << "\nstretch " << qStr(r.stretch) << "\n";
  o << "depth " << r.depth << "\ninterp " << pctEsc(r.interp) << "\n";
  o << "te " << r.te.size();
  for (const Q& t : r.te) o << " " << qStr(t);
  o << "\ndigest " << r.digest.size();
  for (const ma::Digest& d : r.digest) o << " " << hex(d);
  o << "\n";
}

std::string serializeState(const State& s) {
  std::ostringstream o;
  o << kStateMagic << " " << shiftloom::ma::ae::kStateFormatVersion << "\nstate analyzed\n";
  o << "stage " << s.stage << "\ncomp " << s.compItemId << "\n";
  o << "color " << static_cast<int>(s.color) << " " << pctEsc(s.colorId) << "\nicc " << s.iccSha << "\nsummary " << pctEsc(s.summary) << "\n";
  putRole(o, s.target);
  putRole(o, s.source);
  const std::string rt = ma::serializeFastRecipe(s.result);
  o << "recipe " << rt.size() << "\n" << rt << "\n";
  return o.str();
}

class LineReader {
 public:
  explicit LineReader(const std::string& t) : in_(t) {}
  // Reads one line "key rest"; returns the rest stream. Throws Refusal on mismatch.
  std::istringstream expect(const char* key) {
    std::string line;
    if (!std::getline(in_, line)) refuse(std::string("saved state is truncated before '") + key + "'");
    const std::string k = key;
    if (line.compare(0, k.size(), k) != 0 || (line.size() > k.size() && line[k.size()] != ' ')) refuse(std::string("saved state: expected '") + key + "'");
    return std::istringstream(line.size() > k.size() ? line.substr(k.size() + 1) : std::string());
  }
  std::string line() {
    std::string l;
    if (!std::getline(in_, l)) refuse("saved state is truncated");
    return l;
  }
  std::string bytes(std::size_t n) {
    std::string b(n, '\0');
    in_.read(&b[0], static_cast<std::streamsize>(n));
    if (static_cast<std::size_t>(in_.gcount()) != n) refuse("saved state: recipe text is truncated");
    return b;
  }
  std::istream& stream() { return in_; }

 private:
  std::istringstream in_;
};

Q readQ(std::istream& s) {
  std::string t;
  if (!(s >> t)) refuse("saved state: missing rational");
  const std::size_t p = t.find('/');
  if (p == std::string::npos) refuse("saved state: malformed rational");
  try {
    return qMake(std::stoll(t.substr(0, p)), std::stoll(t.substr(p + 1)));
  } catch (const std::exception&) {
    refuse("saved state: malformed rational");
  }
}

void getRole(LineReader& r, RoleRecord& o, const char* expectName) {
  { auto s = r.expect("role"); s >> o.name; if (o.name != expectName) refuse("saved state: role order"); }
  { auto s = r.expect("ids"); if (!(s >> o.layerId >> o.itemId >> o.itemType)) refuse("saved state: ids"); }
  { auto s = r.expect("size"); if (!(s >> o.width >> o.height) || o.width <= 0 || o.height <= 0 || o.width > 65536 || o.height > 65536) refuse("saved state: size"); }
  { auto s = r.expect("par"); o.par = readQ(s); }
  { auto s = r.expect("fd"); o.fd = readQ(s); if (o.fd.n <= 0) refuse("saved state: frame duration"); }
  { auto s = r.expect("range"); if (!(s >> o.k0 >> o.n) || o.n < 2 || o.n > static_cast<std::int64_t>(kMaxFrames) || o.k0 < 0) refuse("saved state: range"); }
  { auto s = r.expect("in"); o.inPt = readQ(s); }
  { auto s = r.expect("dur"); o.dur = readQ(s); }
  { auto s = r.expect("offset"); o.offset = readQ(s); }
  { auto s = r.expect("stretch"); o.stretch = readQ(s); }
  { auto s = r.expect("depth"); if (!(s >> o.depth) || (o.depth != 8 && o.depth != 16 && o.depth != 32)) refuse("saved state: depth"); }
  { auto s = r.expect("interp"); std::string e; s >> e; if (!pctUnesc(e, o.interp)) refuse("saved state: interpretation text"); }
  {
    auto s = r.expect("te");
    std::size_t c = 0;
    if (!(s >> c) || c != static_cast<std::size_t>(o.n)) refuse("saved state: checkout time count");
    o.te.clear();
    o.te.reserve(c);
    for (std::size_t i = 0; i < c; ++i) o.te.push_back(readQ(s));
  }
  {
    auto s = r.expect("digest");
    std::size_t c = 0;
    if (!(s >> c) || c != static_cast<std::size_t>(o.n)) refuse("saved state: digest count");
    o.digest.assign(c, ma::Digest{});
    for (std::size_t i = 0; i < c; ++i) {
      std::string h;
      if (!(s >> h) || !unhex(h, o.digest[i])) refuse("saved state: digest");
    }
  }
}

// Strict parse. Refuses (with the reason) on anything unsupported; never guesses.
std::shared_ptr<State> parseState(const std::string& text) {
  LineReader r(text);
  const std::string first = r.line();
  const std::string magic = kStateMagic;
  if (first.compare(0, magic.size(), magic) != 0) refuse("the saved Motion Align state is not recognised; press Analyze");
  int version = 0;
  try { version = std::stoi(first.substr(magic.size())); } catch (const std::exception&) { refuse("the saved Motion Align state header is malformed; press Analyze"); }
  if (version != shiftloom::ma::ae::kStateFormatVersion)
    refuse("the saved Motion Align state has format version " + std::to_string(version) + " (this build reads version " + std::to_string(shiftloom::ma::ae::kStateFormatVersion) + "); press Analyze");
  auto st = std::make_shared<State>();
  std::string kind;
  { auto s = r.expect("state"); s >> kind; }
  if (kind == "empty") return st;
  if (kind != "analyzed") refuse("the saved Motion Align state is malformed; press Analyze");
  st->analyzed = true;
  { auto s = r.expect("stage"); if (!(s >> st->stage)) refuse("saved state: stage"); }
  { auto s = r.expect("comp"); if (!(s >> st->compItemId)) refuse("saved state: comp"); }
  {
    auto s = r.expect("color");
    int c = 0;
    std::string e;
    if (!(s >> c >> e) || c < 0 || c > 3 || !pctUnesc(e, st->colorId)) refuse("saved state: colour");
    st->color = static_cast<ma::AnalysisColor>(c);
  }
  { auto s = r.expect("icc"); s >> st->iccSha; }
  { auto s = r.expect("summary"); std::string e; s >> e; if (!pctUnesc(e, st->summary)) refuse("saved state: summary"); }
  getRole(r, st->target, "target");
  getRole(r, st->source, "source");
  std::size_t len = 0;
  { auto s = r.expect("recipe"); if (!(s >> len) || len == 0 || len > (std::size_t(1) << 28)) refuse("saved state: recipe length"); }
  const std::string rt = r.bytes(len);
  std::string err;
  if (!ma::parseFastRecipe(rt, st->result, err)) refuse("the saved recipe could not be read: " + err);
  if (st->result.recipes.size() != static_cast<std::size_t>(st->target.n)) refuse("saved state: recipe count does not match the Target range");
  for (std::size_t i = 0; i < st->result.recipes.size(); ++i) {
    const ma::FastRecipe& rc = st->result.recipes[i];
    if (rc.targetIndex != i || rc.targetFrame != st->target.k0 + static_cast<std::int64_t>(i)) refuse("saved state: recipe/Target frame binding");
    const unsigned nd = rc.method == ma::FastMethod::DoubleWarp ? 2u : 1u;
    for (unsigned k = 0; k < nd; ++k)
      if (rc.donorIndex[k] >= static_cast<std::uint64_t>(st->source.n) || rc.donorFrame[k] != st->source.k0 + static_cast<std::int64_t>(rc.donorIndex[k]))
        refuse("saved state: recipe/Source frame binding");
  }
  return st;
}

std::mutex g_stateMu;
std::list<std::pair<std::string, std::shared_ptr<const State>>> g_states;  // small MRU of parsed immutable states

// Parses (cached by content hash), then enforces the computation policy of an analysed state. Refuses with a precise message.
std::shared_ptr<const State> loadState(const std::string& text) {
  const std::string key = sha256Hex(text.data(), text.size());
  {
    std::lock_guard<std::mutex> lk(g_stateMu);
    for (auto it = g_states.begin(); it != g_states.end(); ++it)
      if (it->first == key) {
        g_states.splice(g_states.begin(), g_states, it);
        return it->second;
      }
  }
  std::shared_ptr<State> st = parseState(text);
  st->id = key;
  if (st->analyzed) {
    ensureFastPolicy();
    std::string why;
    if (!ma::fastPolicyMatches(st->result.policy, why)) refuse("the saved analysis was solved under a different computation policy (" + why + "); press Analyze again");
  }
  std::lock_guard<std::mutex> lk(g_stateMu);
  g_states.emplace_front(key, st);
  while (g_states.size() > 4) g_states.pop_back();
  return st;
}

// ---- ARB handle helpers ------------------------------------------------------------------------------------------------
using HandleSuite = SuiteRef<PF_HandleSuite1>;

PF_Handle newHandleText(const PF_HandleSuite1* hs, const std::string& text) {
  PF_Handle h = hs->host_new_handle(static_cast<A_HandleSize>(text.size()));
  if (!h) return nullptr;
  void* p = hs->host_lock_handle(h);
  if (!p) {
    hs->host_dispose_handle(h);
    return nullptr;
  }
  std::memcpy(p, text.data(), text.size());
  hs->host_unlock_handle(h);
  return h;
}

std::string readHandleText(const PF_HandleSuite1* hs, PF_Handle h) {
  if (!h) refuse("the Motion Align state parameter has no data");
  const std::size_t n = static_cast<std::size_t>(hs->host_get_handle_size(h));
  const void* p = hs->host_lock_handle(h);
  if (!p) refuse("the Motion Align state parameter could not be locked");
  std::string s(static_cast<const char*>(p), n);
  hs->host_unlock_handle(h);
  return s;
}

std::string arbPrintText(const std::string& text) {
  if (text.find("state analyzed") != std::string::npos) {
    const std::size_t p = text.find("summary ");
    std::string e = p == std::string::npos ? std::string() : text.substr(p + 8, text.find('\n', p) - p - 8), s;
    pctUnesc(e, s);
    return "Shiftloom Motion Align state v1: analyzed. " + s;
  }
  return "Shiftloom Motion Align state v1: empty";
}

// PF_Cmd_ARBITRARY_CALLBACK. Every selector is implemented; the parameter is non-time-varying so interpolation keeps the left value.
PF_Err arbCallback(PF_InData* in, PF_OutData* out, void* extra) {
  (void)out;
  PF_ArbParamsExtra* x = static_cast<PF_ArbParamsExtra*>(extra);
  if (!x) return PF_Err_BAD_CALLBACK_PARAM;
  HandleSuite hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  try {
    switch (x->which_function) {
      case PF_Arbitrary_NEW_FUNC: {
        PF_Handle h = newHandleText(hs.get(), emptyStateText());
        if (!h) return PF_Err_OUT_OF_MEMORY;
        *x->u.new_func_params.arbPH = h;
        return PF_Err_NONE;
      }
      case PF_Arbitrary_DISPOSE_FUNC:
        if (x->u.dispose_func_params.arbH) hs->host_dispose_handle(x->u.dispose_func_params.arbH);
        return PF_Err_NONE;
      case PF_Arbitrary_COPY_FUNC: {
        const PF_Handle src = x->u.copy_func_params.src_arbH;
        PF_Handle h = newHandleText(hs.get(), src ? readHandleText(hs.get(), src) : emptyStateText());
        if (!h) return PF_Err_OUT_OF_MEMORY;
        *x->u.copy_func_params.dst_arbPH = h;
        return PF_Err_NONE;
      }
      case PF_Arbitrary_FLAT_SIZE_FUNC:
        *x->u.flat_size_func_params.flat_data_sizePLu = static_cast<A_u_long>(hs->host_get_handle_size(x->u.flat_size_func_params.arbH));
        return PF_Err_NONE;
      case PF_Arbitrary_FLATTEN_FUNC: {
        const std::string t = readHandleText(hs.get(), x->u.flatten_func_params.arbH);
        if (x->u.flatten_func_params.buf_sizeLu < t.size()) return PF_Err_BAD_CALLBACK_PARAM;
        std::memcpy(x->u.flatten_func_params.flat_dataPV, t.data(), t.size());
        return PF_Err_NONE;
      }
      case PF_Arbitrary_UNFLATTEN_FUNC: {
        // Unreadable / newer payloads are preserved verbatim and refused with a clear message when they are used.
        const std::string t = x->u.unflatten_func_params.buf_sizeLu == 0
                                  ? emptyStateText()
                                  : std::string(static_cast<const char*>(x->u.unflatten_func_params.flat_dataPV), x->u.unflatten_func_params.buf_sizeLu);
        PF_Handle h = newHandleText(hs.get(), t);
        if (!h) return PF_Err_OUT_OF_MEMORY;
        *x->u.unflatten_func_params.arbPH = h;
        return PF_Err_NONE;
      }
      case PF_Arbitrary_INTERP_FUNC: {
        PF_Handle h = newHandleText(hs.get(), readHandleText(hs.get(), x->u.interp_func_params.left_arbH));
        if (!h) return PF_Err_OUT_OF_MEMORY;
        *x->u.interp_func_params.interpPH = h;
        return PF_Err_NONE;
      }
      case PF_Arbitrary_COMPARE_FUNC:
        *x->u.compare_func_params.compareP = readHandleText(hs.get(), x->u.compare_func_params.a_arbH) == readHandleText(hs.get(), x->u.compare_func_params.b_arbH)
                                                 ? PF_ArbCompare_EQUAL
                                                 : PF_ArbCompare_NOT_EQUAL;
        return PF_Err_NONE;
      case PF_Arbitrary_PRINT_SIZE_FUNC:
        *x->u.print_size_func_params.print_sizePLu = static_cast<A_u_long>(arbPrintText(readHandleText(hs.get(), x->u.print_size_func_params.arbH)).size() + 1);
        return PF_Err_NONE;
      case PF_Arbitrary_PRINT_FUNC: {
        const std::string t = arbPrintText(readHandleText(hs.get(), x->u.print_func_params.arbH));
        if (x->u.print_func_params.print_sizeLu == 0) return PF_Err_BAD_CALLBACK_PARAM;
        const std::size_t n = std::min<std::size_t>(t.size(), x->u.print_func_params.print_sizeLu - 1);
        std::memcpy(x->u.print_func_params.print_bufferPC, t.data(), n);
        x->u.print_func_params.print_bufferPC[n] = '\0';
        return PF_Err_NONE;
      }
      case PF_Arbitrary_SCAN_FUNC:
        return PF_Err_CANNOT_PARSE_KEYFRAME_TEXT;  // state is never typed or keyframed
      default:
        return PF_Err_BAD_CALLBACK_PARAM;
    }
  } catch (const Refusal&) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (const std::bad_alloc&) {
    return PF_Err_OUT_OF_MEMORY;
  }
}

}  // namespace

// ======================================================================================================================
// C. Analyze (UI thread). Everything that needs AEGP happens here, once, and is frozen into the saved state.
// ======================================================================================================================
namespace {

constexpr std::size_t kQBytes = static_cast<std::size_t>(ma::kProxyWidth) * ma::kProxyHeight;

struct Suites {
  SuiteRef<AEGP_PFInterfaceSuite1> pfi;
  SuiteRef<AEGP_LayerSuite9> layer;
  SuiteRef<AEGP_CompSuite13> comp;
  SuiteRef<AEGP_ItemSuite9> item;
  SuiteRef<AEGP_StreamSuite7> stream;
  SuiteRef<AEGP_EffectSuite5> effect;
  SuiteRef<AEGP_FootageSuite5> footage;
  SuiteRef<AEGP_ColorSettingsSuite6> color;
  SuiteRef<AEGP_MemorySuite1> mem;
  SuiteRef<PF_WorldSuite2> world;

  explicit Suites(SPBasicSuite* b)
      : pfi(b, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1),
        layer(b, kAEGPLayerSuite, kAEGPLayerSuiteVersion9),
        comp(b, kAEGPCompSuite, kAEGPCompSuiteVersion13),
        item(b, kAEGPItemSuite, kAEGPItemSuiteVersion9),
        stream(b, kAEGPStreamSuite, kAEGPStreamSuiteVersion7),
        effect(b, kAEGPEffectSuite, kAEGPEffectSuiteVersion5),
        footage(b, kAEGPFootageSuite, kAEGPFootageSuiteVersion5),
        color(b, kAEGPColorSettingsSuite, kAEGPColorSettingsSuiteVersion6),
        mem(b, kAEGPMemorySuite, kAEGPMemorySuiteVersion1),
        world(b, kPFWorldSuite, kPFWorldSuiteVersion2) {
    if (!pfi) refuse("this After Effects build does not provide the AEGP PF Interface Suite v1");
    if (!layer) refuse("this After Effects build does not provide the AEGP Layer Suite v9");
    if (!comp) refuse("this After Effects build does not provide the AEGP Comp Suite v13");
    if (!item) refuse("this After Effects build does not provide the AEGP Item Suite v9");
    if (!stream) refuse("this After Effects build does not provide the AEGP Stream Suite v7 (layer render stage)");
    if (!effect) refuse("this After Effects build does not provide the AEGP Effect Suite v5");
    if (!footage) refuse("this After Effects build does not provide the AEGP Footage Suite v5");
    if (!color) refuse("this After Effects build does not provide the Color Settings Suite v6");
    if (!mem) refuse("this After Effects build does not provide the AEGP Memory Suite v1");
    if (!world) refuse("this After Effects build does not provide the PF World Suite v2");
  }
};

struct RoleGeom {
  RoleRecord rec;
  AEGP_LayerH layer = nullptr;
  AEGP_CompH comp = nullptr;
  std::int64_t compItemId = 0;
};

const char* roleLabel(const std::string& name) { return name == "target" ? "Target" : "Source"; }

// Resolves one role's layer into its exact native frame model. Anything ambiguous or unsupported is refused with the reason.
RoleGeom resolveRole(Suites& s, AEGP_LayerH layer, const std::string& name) {
  const std::string L = roleLabel(name);
  RoleGeom g;
  g.layer = layer;
  g.rec.name = name;
  AEGP_LayerIDVal lid = 0;
  ck(s.layer->AEGP_GetLayerID(layer, &lid), "AEGP_GetLayerID");
  g.rec.layerId = lid;
  ck(s.layer->AEGP_GetLayerParentComp(layer, &g.comp), "AEGP_GetLayerParentComp");
  {
    AEGP_ItemH ci = nullptr;
    A_long cid = 0;
    ck(s.comp->AEGP_GetItemFromComp(g.comp, &ci), "AEGP_GetItemFromComp");
    ck(s.item->AEGP_GetItemID(ci, &cid), "AEGP_GetItemID(comp)");
    g.compItemId = cid;
  }

  AEGP_LayerFlags flags = 0;
  ck(s.layer->AEGP_GetLayerFlags(layer, &flags), "AEGP_GetLayerFlags");
  if (flags & AEGP_LayerFlag_TIME_REMAPPING) refuse(L + " layer uses time remapping; the frame mapping would be ambiguous (unsupported)");
  if (flags & (AEGP_LayerFlag_FRAME_BLENDING | AEGP_LayerFlag_ADVANCED_FRAME_BLENDING)) refuse(L + " layer uses frame blending; blended frames are not native frames (unsupported)");
  if (flags & AEGP_LayerFlag_COLLAPSE) refuse(L + " layer is collapsed / continuously rasterized; its native pixels are not defined (unsupported)");
  if (flags & (AEGP_LayerFlag_ADJUSTMENT_LAYER | AEGP_LayerFlag_NULL_LAYER)) refuse(L + " layer is an adjustment or null layer and has no source frames");

  A_Ratio stretch;
  ck(s.layer->AEGP_GetLayerStretch(layer, &stretch), "AEGP_GetLayerStretch");
  g.rec.stretch = qMake(stretch.num, static_cast<std::int64_t>(stretch.den));
  if (!qEq(g.rec.stretch, qFromInt(1))) refuse(L + " layer is time-stretched (" + qStr(g.rec.stretch) + "); only 100% stretch is supported");

  AEGP_ItemH item = nullptr;
  ck(s.layer->AEGP_GetLayerSourceItem(layer, &item), "AEGP_GetLayerSourceItem");
  if (!item) refuse(L + " layer has no source item (solid, text, shape or camera layers are unsupported)");
  AEGP_ItemType it = AEGP_ItemType_NONE;
  ck(s.item->AEGP_GetItemType(item, &it), "AEGP_GetItemType");
  if (it != AEGP_ItemType_FOOTAGE && it != AEGP_ItemType_COMP) refuse(L + " layer source is neither footage nor a composition");
  g.rec.itemType = it;
  A_long iid = 0;
  ck(s.item->AEGP_GetItemID(item, &iid), "AEGP_GetItemID");
  g.rec.itemId = iid;
  A_long iw = 0, ih = 0;
  ck(s.item->AEGP_GetItemDimensions(item, &iw, &ih), "AEGP_GetItemDimensions");
  if (iw < 8 || ih < 8) refuse(L + " source is too small to analyse");
  g.rec.width = iw;
  g.rec.height = ih;
  A_Ratio par;
  ck(s.item->AEGP_GetItemPixelAspectRatio(item, &par), "AEGP_GetItemPixelAspectRatio");
  if (par.num <= 0 || par.den == 0) refuse(L + " source reports an invalid pixel aspect ratio");
  g.rec.par = qMake(par.num, static_cast<std::int64_t>(par.den));
  A_Time dur;
  ck(s.item->AEGP_GetItemDuration(item, &dur), "AEGP_GetItemDuration");
  const Q itemDur = qFromTime(dur);

  std::ostringstream interp;
  if (it == AEGP_ItemType_FOOTAGE) {
    AEGP_ItemFlags iflags = 0;
    ck(s.item->AEGP_GetItemFlags(item, &iflags), "AEGP_GetItemFlags");
    if (iflags & (AEGP_ItemFlag_MISSING | AEGP_ItemFlag_MISSING_PROXY)) refuse(L + " footage is missing");
    if (iflags & AEGP_ItemFlag_USING_PROXY) refuse(L + " footage is displaying its proxy; the native frames are not in use (unsupported)");
    if (!(iflags & AEGP_ItemFlag_HAS_VIDEO)) refuse(L + " footage has no video");
    if (iflags & AEGP_ItemFlag_STILL) refuse(L + " footage is a still image; a frame sequence is required");
    AEGP_FootageH fh = nullptr;
    ck(s.footage->AEGP_GetMainFootageFromItem(item, &fh), "AEGP_GetMainFootageFromItem");
    AEGP_FootageSignature sig = AEGP_FootageSignature_NONE;
    ck(s.footage->AEGP_GetFootageSignature(fh, &sig), "AEGP_GetFootageSignature");
    if (sig == AEGP_FootageSignature_SOLID || sig == AEGP_FootageSignature_MISSING) refuse(L + " footage is a solid or placeholder");
    AEGP_FootageInterp fi;
    std::memset(&fi, 0, sizeof fi);
    ck(s.footage->AEGP_GetFootageInterpretation(item, FALSE, &fi), "AEGP_GetFootageInterpretation");
    if (fi.il.type != FIEL_Type_FRAME_RENDERED) refuse(L + " footage is interpreted as interlaced / field-separated (unsupported interpreted footage)");
    if (fi.pd != AEGP_PulldownPhase_NO_PULLDOWN) refuse(L + " footage has a pulldown interpretation (unsupported interpreted footage)");
    if (fi.loop.loops != 1) refuse(L + " footage is looped in its interpretation (unsupported interpreted footage)");
    if (fi.pix_aspect_ratio.num <= 0 || fi.pix_aspect_ratio.den == 0 ||
        !qEq(qMake(fi.pix_aspect_ratio.num, static_cast<std::int64_t>(fi.pix_aspect_ratio.den)), g.rec.par))
      refuse(L + " footage interpretation pixel aspect differs from the item pixel aspect");
    Q fps;
    // A conform rate of exactly zero means "no conform override": the interpreted rate is the native rate.
    const double selRate = (fi.conform_fpsF == 0.0) ? fi.native_fpsF : fi.conform_fpsF;
    if (!exactRate(selRate, fps)) {
      std::ostringstream rr;
      rr.precision(17);
      rr << L << " footage frame rate is not an exact rational (ambiguous frame times): conform_fpsF=" << fi.conform_fpsF << " native_fpsF=" << fi.native_fpsF;
      refuse(rr.str());
    }
    g.rec.fd = qDiv(qFromInt(1), fps);
    interp << "footage;conform=" << qStr(fps) << ";native=" << fi.native_fpsF << ";alpha=" << fi.al.flags << ";depth=" << fi.depthL << ";field=" << static_cast<int>(fi.il.type);
  } else {
    AEGP_CompH ch = nullptr;
    ck(s.comp->AEGP_GetCompFromItem(item, &ch), "AEGP_GetCompFromItem");
    A_Time fdur;
    ck(s.comp->AEGP_GetCompFrameDuration(ch, &fdur), "AEGP_GetCompFrameDuration");
    g.rec.fd = qFromTime(fdur);
    if (g.rec.fd.n <= 0) refuse(L + " composition reports an invalid frame duration");
    interp << "comp;frameduration=" << qStr(g.rec.fd);
  }
  g.rec.interp = interp.str();

  A_Time t;
  ck(s.layer->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_LayerTime, &t), "AEGP_GetLayerInPoint");
  g.rec.inPt = qFromTime(t);
  ck(s.layer->AEGP_GetLayerDuration(layer, AEGP_LTimeMode_LayerTime, &t), "AEGP_GetLayerDuration");
  g.rec.dur = qFromTime(t);
  ck(s.layer->AEGP_GetLayerOffset(layer, &t), "AEGP_GetLayerOffset");
  g.rec.offset = qFromTime(t);

  if (g.rec.inPt.n < 0) refuse(L + " layer starts before its source begins (negative source time)");
  if (qSub(qAdd(g.rec.inPt, g.rec.dur), itemDur).n > 0) refuse(L + " layer extends past the end of its source (frames would be held or looped)");
  // Native frames touched by the half-open active interval [in, in+dur): first = floor(in/fd), end (exclusive) = ceil((in+dur)/fd).
  const std::int64_t k0 = qFloor(qDiv(g.rec.inPt, g.rec.fd)), kEnd = qCeil(qDiv(qAdd(g.rec.inPt, g.rec.dur), g.rec.fd));
  if (kEnd - k0 < 2) refuse(L + " layer has fewer than two frames");
  if (kEnd - k0 > static_cast<std::int64_t>(kMaxFrames)) refuse(L + " layer has too many frames");
  g.rec.k0 = k0;
  g.rec.n = kEnd - k0;
  return g;
}

// Checkout time scaled to one common integer scale (time and step share the scale).
struct CoTime {
  A_long time = 0, step = 0;
  A_u_long scale = 1;
};
CoTime makeCoTime(const Q& te, const Q& fd) {
  const std::int64_t g = gcd64(te.d, fd.d);
  std::int64_t L;
  if (mulOv(te.d / g, fd.d, L) || L <= 0 || L > static_cast<std::int64_t>(std::numeric_limits<A_u_long>::max()))
    refuse("a frame time is not representable at a common host time scale");
  std::int64_t t, st;
  if (mulOv(te.n, L / te.d, t) || mulOv(fd.n, L / fd.d, st) || t > std::numeric_limits<A_long>::max() || t < std::numeric_limits<A_long>::min() ||
      st > std::numeric_limits<A_long>::max() || st <= 0)
    refuse("a frame time does not fit the host time range at its exact scale");
  CoTime c;
  c.time = static_cast<A_long>(t);
  c.step = static_cast<A_long>(st);
  c.scale = static_cast<A_u_long>(L);
  return c;
}

struct ColorBinding {
  ma::AnalysisColor color = ma::AnalysisColor::LinearRec709;
  std::string id, iccSha;
};

ColorBinding bindColor(Suites& s, AEGP_CompH comp) {
  A_Boolean ocio = FALSE;
  ck(s.color->AEGP_IsOCIOColorManagementUsed(g_pluginId, &ocio), "AEGP_IsOCIOColorManagementUsed");
  if (ocio) refuse("OCIO color management is active and no OCIO binding is implemented; the analysis colour cannot be established");
  A_Boolean aware = FALSE;
  if (s.color->AEGPD_IsColorSpaceAwareEffectsEnabled(g_pluginId, &aware) != A_Err_NONE)
    refuse("the project's color-space-aware effects mode could not be read; the analysis colour cannot be established");
  AEGP_ColorProfileP prof = nullptr;
  ck(s.color->AEGP_GetNewWorkingSpaceColorProfile(g_pluginId, comp, &prof), "AEGP_GetNewWorkingSpaceColorProfile");
  if (!prof) refuse("the working-space colour profile is absent");
  Defer dp([&] { s.color->AEGP_DisposeColorProfile(prof); });
  A_Boolean isRgb = FALSE;
  ck(s.color->AEGP_IsRGBColorProfile(prof, &isRgb), "AEGP_IsRGBColorProfile");
  if (!isRgb) refuse("the working-space colour profile is not an RGB profile");
  AEGP_MemHandle mh = nullptr;
  ck(s.color->AEGP_GetNewICCProfileFromColorProfile(g_pluginId, prof, &mh), "AEGP_GetNewICCProfileFromColorProfile");
  if (!mh) refuse("the working-space ICC profile data is absent");
  Defer dm([&] { s.mem->AEGP_FreeMemHandle(mh); });
  AEGP_MemSize sz = 0;
  ck(s.mem->AEGP_GetMemHandleSize(mh, &sz), "AEGP_GetMemHandleSize");
  void* p = nullptr;
  ck(s.mem->AEGP_LockMemHandle(mh, &p), "AEGP_LockMemHandle");
  std::vector<std::uint8_t> icc;
  if (p && sz > 0 && sz < (64u << 20)) icc.assign(static_cast<const std::uint8_t*>(p), static_cast<const std::uint8_t*>(p) + sz);
  s.mem->AEGP_UnlockMemHandle(mh);
  const ColorClass cc = classifyIcc(icc);
  ColorBinding b;
  b.color = cc.color;
  b.iccSha = sha256Hex(icc.data(), icc.size());
  b.id = "ae-working-space-icc;sha256=" + b.iccSha + ";primaries=rec709;trc=" + cc.trc + ";ocio=off;csaware=" + (aware ? "1" : "0");
  return b;
}

ma::FrameMeta makeMeta(const RoleRecord& r, std::int64_t idx) {
  ma::FrameMeta m;
  m.role = r.name;
  m.frame = r.k0 + idx;
  m.rangeFirst = r.k0;
  m.rangeLast = r.k0 + r.n - 1;
  m.time = toRational(qMul(qFromInt(m.frame), r.fd));
  m.timeOrigin = ma::Rational{0, 1};
  m.fps = toRational(qDiv(qFromInt(1), r.fd));
  m.par = toRational(r.par);
  m.view = "main";
  m.proxy[0] = m.proxy[1] = ma::Rational{1, 1};
  m.format[0] = 0; m.format[1] = 0; m.format[2] = r.width; m.format[3] = r.height;
  m.bbox[0] = 0; m.bbox[1] = 0; m.bbox[2] = r.width; m.bbox[3] = r.height;
  m.channels = "RGBA";
  return m;
}

struct CaptureCtx {
  PF_InData* in;
  const PF_WorldSuite2* ws;
  ma::AnalysisColor color;
  std::vector<float> buf;
  int depth = 0;  // fixed by the first captured frame; every later frame must match
};

// One explicit-time checkout of one role frame. RAII check-in on every exit. Produces the Q plane and the raw-row digest.
void captureFrame(CaptureCtx& c, A_long paramIndex, const CoTime& ct, const RoleRecord& rec, std::int64_t frameNo, std::uint8_t* q8, ma::Digest& digest) {
  if (PF_ABORT(c.in) != PF_Err_NONE) throw Aborted{};
  ParamCheckout co(c.in);
  const PF_Err e = co.get(paramIndex, ct.time, ct.step, ct.scale);
  const std::string where = std::string(roleLabel(rec.name)) + " frame " + std::to_string(frameNo);
  if (e == PF_Interrupt_CANCEL) throw Aborted{};
  if (e != PF_Err_NONE) refuse("checking out the " + where + " failed (host error " + std::to_string(static_cast<int>(e)) + ")");
  const PF_LayerDef& ld = co.def().u.ld;
  if (!ld.data) refuse(where + ": the host returned no pixels (no layer chosen, layer unavailable, or time outside the layer)");
  if (ld.width != rec.width || ld.height != rec.height || ld.origin_x != 0 || ld.origin_y != 0)
    refuse(where + ": the checked-out world is " + std::to_string(ld.width) + "x" + std::to_string(ld.height) + " but the native layer is " + std::to_string(rec.width) + "x" +
           std::to_string(rec.height) + "; set the composition resolution to Full and make sure no earlier effect resizes the layer");
  if (ld.pix_aspect_ratio.den == 0 || ld.pix_aspect_ratio.num <= 0 ||
      !qEq(qMake(ld.pix_aspect_ratio.num, static_cast<std::int64_t>(ld.pix_aspect_ratio.den)), rec.par))
    refuse(where + ": the checked-out pixel aspect ratio differs from the item's");
  const WorldFmt f = worldFormat(c.ws, &ld);
  if (c.depth == 0) c.depth = f.depth;
  else if (c.depth != f.depth) refuse(where + ": the pixel depth changed during Analyze");
  const bool finite = worldToFloatTopDown(ld, f, c.buf);
  bool nonFinite = false;
  ma::buildAnalysisQ8(c.buf.data(), 4, static_cast<int>(ld.width), static_cast<int>(ld.height), false, c.color, q8, nonFinite);
  if (!finite || nonFinite) refuse(where + " contains non-finite (NaN/Inf) pixels; the analysis refuses it");
  digest = worldDigest(ld, f);
}

// Memory admission before any large allocation (both Q sequences + one float frame).
void admit(std::uint64_t frames, std::uint64_t maxFramePixels) {
  MEMORYSTATUSEX ms;
  ms.dwLength = sizeof ms;
  if (!GlobalMemoryStatusEx(&ms)) return;  // cannot measure: the vector allocations below still fail cleanly
  const std::uint64_t need = frames * kQBytes + maxFramePixels * 16;
  if (need > ms.ullAvailPhys / 2) refuse("not enough free memory for the analysis planes (" + std::to_string(need) + " bytes needed)");
}

struct AnalyzeResult {
  std::string message;
  std::string frames;      // per-frame log text of the published result; empty when it could not be formatted (diagnostic only)
  bool uncertain = false;  // at least one frame of the published result is not a confident match
};

// Per-frame diagnostic of the exact published result. Never throws: any allocation or formatting failure just yields an empty text.
std::string describeFrames(const State& s, bool detectCuts, bool wholeFrames) noexcept {
  try {
    const ma::FastSolveResult& r = s.result;
    const RoleRecord& t = s.target;
    const RoleRecord& sr = s.source;
    std::string o;
    o.reserve(256 + r.recipes.size() * 40);
    char b[512];
    // Comp time of a role's first frame: its checkout time in the effect layer's time plus the effect layer's offset in the comp.
    const Q tc = t.te.empty() ? Q{0, 1} : qAdd(t.te[0], t.offset);
    const Q sc = sr.te.empty() ? Q{0, 1} : qAdd(sr.te[0], t.offset);
    const double tfps = t.fd.n != 0 ? static_cast<double>(t.fd.d) / static_cast<double>(t.fd.n) : 0.0;
    std::snprintf(b, sizeof b, "Target first frame at comp time %.6f s (%s s), Target %.6f fps; Source first frame at comp time %.6f s (%s s); T and S count from 0 at each role's first analysed frame (Target frame index %lld, Source frame index %lld); detect cuts %s, whole frames %s",
                  static_cast<double>(tc.n) / static_cast<double>(tc.d), qStr(tc).c_str(), tfps, static_cast<double>(sc.n) / static_cast<double>(sc.d), qStr(sc).c_str(),
                  static_cast<long long>(t.k0), static_cast<long long>(sr.k0), detectCuts ? "on" : "off", wholeFrames ? "on" : "off");
    o += b;
    o += "; Target shots";
    for (const ma::ShotSpan& sp : r.targetShots) { std::snprintf(b, sizeof b, " T%u-T%u", static_cast<unsigned>(sp.begin), static_cast<unsigned>(sp.end) - 1u); o += b; }
    o += "; Source shots";
    for (const ma::ShotSpan& sp : r.sourceShots) { std::snprintf(b, sizeof b, " S%u-S%u", static_cast<unsigned>(sp.begin), static_cast<unsigned>(sp.end) - 1u); o += b; }
    o += ":";
    static const char* const kTier[] = {"", "accepted", "timed", "approximate", "interpolated", "open-end", "unsupported"};
    for (std::size_t i = 0; i < r.recipes.size(); ++i) {
      const ma::FastRecipe& rc = r.recipes[i];
      const bool timed = i < r.timing.size();
      const ma::FastTimingTier tier = timed ? r.timing[i].tier : ma::FastTimingTier::NotRun;
      const bool uncertain = timed ? !(tier == ma::FastTimingTier::Accepted || tier == ma::FastTimingTier::Timed) : rc.flagged;
      const char* method = rc.method == ma::FastMethod::Direct ? "direct" : rc.method == ma::FastMethod::SingleWarp ? "single warp" : "blend";
      if (rc.method == ma::FastMethod::DoubleWarp)
        std::snprintf(b, sizeof b, " T%zu=S%u+S%u", i, static_cast<unsigned>(rc.donorIndex[0]), static_cast<unsigned>(rc.donorIndex[1]));
      else
        std::snprintf(b, sizeof b, " T%zu=S%u", i, static_cast<unsigned>(rc.donorIndex[0]));
      o += b;
      if (timed && static_cast<std::size_t>(tier) < sizeof kTier / sizeof kTier[0] && tier != ma::FastTimingTier::NotRun) { o += ' '; o += kTier[static_cast<std::size_t>(tier)]; }
      o += ' ';
      o += method;
      if (timed && r.timing[i].held) o += " held";
      if (uncertain) o += " UNCERTAIN";
      o += ';';
    }
    return o;
  } catch (...) {
    return std::string();
  }
}

// Resolves the effect, the Source selection, both roles and the colour binding. Everything is read here, at the explicit moment the
// user pressed Analyze, and nothing from this function is consulted by render.
AnalyzeResult analyze(PF_InData* in, PF_ParamDef* params[], bool& detectCutsAttempt, bool& wholeFramesAttempt) {
  const bool detectCuts = params[kParamDetectCuts]->u.bd.value != 0;  // snapshot both flags first: one mode for the whole attempt and its log
  const bool wholeFrames = params[kParamWholeFrames]->u.bd.value != 0;
  detectCutsAttempt = detectCuts;
  wholeFramesAttempt = wholeFrames;
  const auto t0 = std::chrono::steady_clock::now();
  AnalyzeProgress pg(in);  // UI Analyze command only; created and pumped before any other host call, disposed on every exit
  if (in->downsample_x.num != in->downsample_x.den || in->downsample_y.num != in->downsample_y.den)
    refuse("the composition is not at Full resolution; set Resolution to Full before Analyze (the analysis needs native pixels)");
  Suites s(in->pica_basicP);
  ensureFastPolicy();

  AEGP_LayerH effLayer = nullptr;
  ck(s.pfi->AEGP_GetEffectLayer(in->effect_ref, &effLayer), "AEGP_GetEffectLayer");
  if (!effLayer) refuse("the effect's layer could not be resolved");
  RoleGeom tg = resolveRole(s, effLayer, "target");

  // Native Source layer picker: layer id + stage (StreamSuite7) of the effect's own parameter stream.
  AEGP_EffectRefH eff = nullptr;
  ck(s.pfi->AEGP_GetNewEffectForEffect(g_pluginId, in->effect_ref, &eff), "AEGP_GetNewEffectForEffect");
  Defer dEff([&] { s.effect->AEGP_DisposeEffect(eff); });
  AEGP_StreamRefH st = nullptr;
  ck(s.stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, eff, kParamSource, &st), "AEGP_GetNewEffectStreamByIndex(Source)");
  Defer dSt([&] { s.stream->AEGP_DisposeStream(st); });
  AEGP_StreamValue2 val;
  std::memset(&val, 0, sizeof val);
  AEGP_LayerParamStage stage = AEGP_LayerParamStage_SOURCE;
  ck(s.stream->AEGP_GetStreamLayerParamAndStageValue(g_pluginId, st, &val, &stage), "AEGP_GetStreamLayerParamAndStageValue(Source)");
  const AEGP_LayerIDVal srcId = val.val.layer_id;
  s.stream->AEGP_DisposeStreamValue(&val);
  if (srcId == AEGP_LayerIDVal_NONE) refuse("no Source layer is chosen; pick the generated layer in the Source parameter");
  if (stage != AEGP_LayerParamStage_SOURCE) refuse("the Source layer's stage must be \"Source\" (masks and effects are not supported yet)");
  if (srcId == tg.rec.layerId) refuse("the Source layer is the layer that carries this effect; choose a different layer");
  AEGP_LayerH srcLayer = nullptr;
  if (s.layer->AEGP_GetLayerFromLayerID(tg.comp, srcId, &srcLayer) != A_Err_NONE || !srcLayer) refuse("the chosen Source layer is not in this composition");
  RoleGeom sg = resolveRole(s, srcLayer, "source");
  if (sg.compItemId != tg.compItemId) refuse("the Source layer belongs to another composition");

  // Exact time mapping. Target frame times are the effect layer's own times; Source times are routed
  // source layer time -> comp time -> effect layer time through the host and checked against the exact rational arithmetic.
  tg.rec.te.clear();
  sg.rec.te.clear();
  // Each frame is captured at max(ordinal * fd, in): the first one may be a partial native interval; none is at or after the exclusive out.
  auto captureTime = [](const RoleRecord& r, std::int64_t i) {
    const Q nominal = qMul(qFromInt(r.k0 + i), r.fd);
    return qLess(nominal, r.inPt) ? r.inPt : nominal;
  };
  for (std::int64_t i = 0; i < tg.rec.n; ++i) tg.rec.te.push_back(captureTime(tg.rec, i));
  for (std::int64_t i = 0; i < sg.rec.n; ++i) {
    const Q sTime = captureTime(sg.rec, i);
    A_Time lt = qToTime(sTime), ct;
    ck(s.layer->AEGP_ConvertLayerToCompTime(sg.layer, &lt, &ct), "AEGP_ConvertLayerToCompTime(Source)");
    const Q compQ = qFromTime(ct);
    if (!qEq(compQ, qAdd(sTime, sg.rec.offset))) refuse("Source frame " + std::to_string(sg.rec.k0 + i) + ": the host's layer-to-comp time is not the exact 100% mapping (ambiguous time)");
    A_Time et;
    ck(s.layer->AEGP_ConvertCompToLayerTime(effLayer, &ct, &et), "AEGP_ConvertCompToLayerTime(effect layer)");
    const Q teQ = qFromTime(et);
    if (!qEq(teQ, qSub(compQ, tg.rec.offset))) refuse("Source frame " + std::to_string(sg.rec.k0 + i) + ": the host's comp-to-layer time is not the exact mapping (ambiguous time)");
    sg.rec.te.push_back(teQ);
  }

  const ColorBinding cb = bindColor(s, tg.comp);

  const std::uint64_t nT = static_cast<std::uint64_t>(tg.rec.n), nS = static_cast<std::uint64_t>(sg.rec.n);
  admit(nT + nS, static_cast<std::uint64_t>(std::max(tg.rec.width * tg.rec.height, sg.rec.width * sg.rec.height)));
  std::vector<std::uint8_t> targetQ, sourceQ;
  try {
    targetQ.resize(static_cast<std::size_t>(nT) * kQBytes);
    sourceQ.resize(static_cast<std::size_t>(nS) * kQBytes);
  } catch (const std::bad_alloc&) {
    refuse("not enough memory for the analysis planes");
  }
  tg.rec.digest.assign(static_cast<std::size_t>(nT), ma::Digest{});
  sg.rec.digest.assign(static_cast<std::size_t>(nS), ma::Digest{});

  CaptureCtx cc;
  cc.in = in;
  cc.ws = s.world.get();
  cc.color = cb.color;
  const std::uint64_t totalCaptures = nT + nS;
  ma::FastSolveOptions opt;  // solve mode decided from the snapshots before the progress total (the timing stage adds its own units)
  opt.detectCuts = detectCuts;
  opt.bestEffortTiming = true;
  opt.targetMask = nullptr;
  opt.wholeSourceFrames = wholeFrames;
  const std::uint64_t solveUnits = ma::fastSolveWorkUnits(static_cast<std::size_t>(nT), static_cast<std::size_t>(nS), ma::fastTimingStageActive(opt, static_cast<std::size_t>(nT)));
  pg.setTotal(totalCaptures + solveUnits + 1);  // + one reserved unit: publication of the new state
  std::uint64_t done = 0;
  auto tick = [&] {
    ++done;
    if (pg.pump(done)) throw Aborted{};
  };
  pg.setLabel("reading Source frames");
  if (pg.pump(0, true)) throw Aborted{};  // totals shown, cancel honoured before the first checkout
  // Source frames: explicit effect-layer time of each donor candidate. Layer-parameter checkout index = kParamSource.
  for (std::int64_t i = 0; i < sg.rec.n; ++i) {
    const CoTime ct = makeCoTime(sg.rec.te[static_cast<std::size_t>(i)], sg.rec.fd);
    captureFrame(cc, kParamSource, ct, sg.rec, sg.rec.k0 + i, sourceQ.data() + static_cast<std::size_t>(i) * kQBytes, sg.rec.digest[static_cast<std::size_t>(i)]);
    tick();
  }
  pg.setLabel("reading Target frames");
  // Target frames: the effect's own input (pre-effect), index 0, at the effect layer's frame times.
  for (std::int64_t i = 0; i < tg.rec.n; ++i) {
    const CoTime ct = makeCoTime(tg.rec.te[static_cast<std::size_t>(i)], tg.rec.fd);
    captureFrame(cc, kParamInput, ct, tg.rec, tg.rec.k0 + i, targetQ.data() + static_cast<std::size_t>(i) * kQBytes, tg.rec.digest[static_cast<std::size_t>(i)]);
    tick();
  }
  tg.rec.depth = sg.rec.depth = cc.depth;

  // Solve on a helper thread; this (UI) thread owns every host call, including the progress dialog and its Cancel.
  pg.setLabel("starting the solve");
  if (pg.pump(done, true)) throw Aborted{};
  ma::FastRoleInput ti, si;
  ti.frames.reserve(static_cast<std::size_t>(nT));
  si.frames.reserve(static_cast<std::size_t>(nS));
  for (std::int64_t i = 0; i < tg.rec.n; ++i) ti.frames.push_back(makeMeta(tg.rec, i));
  for (std::int64_t i = 0; i < sg.rec.n; ++i) si.frames.push_back(makeMeta(sg.rec, i));
  ti.q = targetQ.data();
  si.q = sourceQ.data();
  const std::string identity = cb.id + ";depth=" + std::to_string(cc.depth);
  ti.analysisIdentity = si.analysisIdentity = identity;
  std::atomic<bool> cancel{false};
  ProgressSink prog;
  opt.cancelRequested = [&cancel] { return cancel.load(std::memory_order_relaxed); };
  opt.progress = [&prog](const char* stage, std::uint64_t d, std::uint64_t t) {  // solver lanes: owned atomics only
    prog.stage.store(stage, std::memory_order_relaxed);
    std::uint64_t cur = prog.done.load(std::memory_order_relaxed);
    while (d > cur && !prog.done.compare_exchange_weak(cur, d, std::memory_order_relaxed)) {}
    prog.total.store(t, std::memory_order_relaxed);
  };
  ma::FastSolveResult r;
  runOnHelper(cancel, [&] {
    pg.setLabel(solverLabel(prog.stage.load(std::memory_order_relaxed)));
    return pg.pump(totalCaptures + std::min(prog.done.load(std::memory_order_relaxed), solveUnits));
  }, [&] { r = ma::fastSolve(ti, si, opt); });
  switch (r.status) {
    case ma::FastSolveResult::Status::Ok: break;
    case ma::FastSolveResult::Status::Cancelled: throw Aborted{};
    case ma::FastSolveResult::Status::Refused: refuse("the solver refused this pair: " + r.message);
    case ma::FastSolveResult::Status::InvalidInput: refuse("the solver rejected the input: " + r.message);
    default: refuse(r.message.empty() ? std::string("the solver failed") : "the solver failed: " + r.message);
  }

  auto st2 = std::make_shared<State>();
  st2->analyzed = true;
  st2->stage = stage;
  st2->compItemId = tg.compItemId;
  st2->colorId = identity;
  st2->color = cb.color;
  st2->iccSha = cb.iccSha;
  st2->target = std::move(tg.rec);
  st2->source = std::move(sg.rec);
  st2->result = std::move(r);
  {
    const ma::FastCounters& c = st2->result.counters;
    // Confidence from the actual tiers (Accepted + Timed); a solve without the timing stage falls back to the flagged frames.
    const std::uint64_t nTf = static_cast<std::uint64_t>(st2->target.n);
    const std::uint64_t confident = st2->result.timing.empty() ? (nTf > c.flagged ? nTf - c.flagged : 0) : c.timingAccepted + c.timingTimed;
    char b[600];
    std::snprintf(b, sizeof b, "Target %lldx%lld %lld frames; Source %lldx%lld %lld frames; direct %llu, single warp %llu, double warp %llu; confident %llu, uncertain %llu; flagged %llu (unresolved %llu)",
                  static_cast<long long>(st2->target.width), static_cast<long long>(st2->target.height), static_cast<long long>(st2->target.n),
                  static_cast<long long>(st2->source.width), static_cast<long long>(st2->source.height), static_cast<long long>(st2->source.n),
                  static_cast<unsigned long long>(c.methodDirect), static_cast<unsigned long long>(c.methodSingleWarp), static_cast<unsigned long long>(c.methodDoubleWarp),
                  static_cast<unsigned long long>(confident), static_cast<unsigned long long>(nTf > confident ? nTf - confident : 0),
                  static_cast<unsigned long long>(c.flagged), static_cast<unsigned long long>(c.flaggedUnresolved));
    st2->summary = b;
  }
  if (pg.pump(totalCaptures + solveUnits, true)) throw Aborted{};  // last chance to cancel; nothing has been published yet
  const std::string payload = serializeState(*st2);
  // Validate the exact bytes that would be published before touching the saved parameter.
  {
    std::shared_ptr<State> back = parseState(payload);
    std::string why;
    if (!back->analyzed || back->result.recipes.size() != st2->result.recipes.size() || !ma::fastPolicyMatches(back->result.policy, why))
      refuse("internal: the new state failed its round-trip check (" + why + "); the previous state was kept");
    if (ma::serializeFastRecipe(back->result) != ma::serializeFastRecipe(st2->result)) refuse("internal: the recipe did not round-trip; the previous state was kept");
  }
  // Atomic publish at the live callback: resize + copy into the host-owned handle of the state parameter (UI thread only).
  HandleSuite hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) refuse("the handle suite is unavailable");
  PF_Handle* slot = &params[kParamState]->u.arb_d.value;
  if (!*slot) refuse("the state parameter has no data handle");
  if (hs->host_resize_handle(static_cast<A_HandleSize>(payload.size()), slot) != PF_Err_NONE) refuse("could not store the analysis (out of memory); the previous state was kept");
  void* dst = hs->host_lock_handle(*slot);
  if (!dst) refuse("could not lock the state parameter; the state may be incomplete, press Analyze again");
  std::memcpy(dst, payload.data(), payload.size());
  hs->host_unlock_handle(*slot);
  params[kParamState]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;

  pg.setLabel("publishing the analysis");
  pg.finish();  // the reserved publication unit: only reached after the state was stored

  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  char tail[200];
  std::snprintf(tail, sizeof tail, "; detect cuts %s, shots %llu/%llu, whole frames %s (%.1f s)", detectCuts ? "on" : "off",
                static_cast<unsigned long long>(st2->result.targetShots.size()), static_cast<unsigned long long>(st2->result.sourceShots.size()),
                wholeFrames ? "on" : "off", secs);
  AnalyzeResult ar;
  ar.message = st2->summary + tail;
  {  // uncertainty of the published result (same rule as the summary)
    const ma::FastCounters& c = st2->result.counters;
    const std::uint64_t nTf = static_cast<std::uint64_t>(st2->target.n);
    ar.uncertain = st2->result.timing.empty() ? c.flagged > 0 : nTf > c.timingAccepted + c.timingTimed;
  }
  ar.frames = describeFrames(*st2, detectCuts, wholeFrames);  // exact published result; noexcept, never fails the Analyze
  return ar;
}

}  // namespace

// ======================================================================================================================
// D. SmartFX render, command dispatch, registration
// ======================================================================================================================
namespace {

// Everything PreRender decides and SmartRender needs: immutable, owned by the host via pre_render_data.
struct RenderPlan {
  std::shared_ptr<const State> st;
  std::size_t ti = 0;                 // Target ordinal (frame - first)
  unsigned nd = 1;                    // donors used (1 = direct / single warp, 2 = double warp)
  ma::FastMethod method = ma::FastMethod::Direct;
  std::uint32_t donorIdx[2] = {0, 0};
  A_long outW = 0, outH = 0;          // Target native size
  bool empty = false;                 // not yet analysed: ordinary lifecycle; PreRender succeeded with an empty result, nothing is corrected
};
void deletePlan(void* p) { delete static_cast<RenderPlan*>(p); }

constexpr A_long kIdTarget = 0, kIdDonor0 = 1, kIdDonor1 = 2;  // registered checkout ids

struct FieldCache {
  std::mutex mu;
  std::list<std::pair<std::string, std::shared_ptr<const std::vector<float>>>> items;  // verified host-convention fields
};
FieldCache& fieldCache() {
  static FieldCache c;
  return c;
}

ma::Digest zeroDigest() { return ma::Digest{}; }

PF_Err smartPreRender(PF_InData* in, PF_OutData* out, PF_PreRenderExtra* x) {
  (void)out;
  auto plan = std::make_unique<RenderPlan>();
  {
    ParamCheckout co(in);
    const PF_Err e = co.get(kParamState, in->current_time, in->time_step, in->time_scale);
    if (e != PF_Err_NONE) refuse("the Motion Align state parameter could not be checked out (host error " + std::to_string(static_cast<int>(e)) + ")");
    HandleSuite hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (!hs) refuse("the handle suite is unavailable");
    plan->st = loadState(readHandleText(hs.get(), co.def().u.arb_d.value));
  }  // the parameter is checked in here; the parsed state is immutable and owned by the plan
  const State& st = *plan->st;
  if (!st.analyzed) {
    // An empty result rectangle tells After Effects there are no pixels to composite.
    const PF_LRect none = {0, 0, 0, 0};
    plan->empty = true;
    x->output->result_rect = none;
    x->output->max_result_rect = {0, 0, in->width > 0 ? in->width : 0, in->height > 0 ? in->height : 0};
    x->output->solid = FALSE;
    x->output->flags = 0;
    x->output->pre_render_data = plan.release();
    x->output->delete_pre_render_data_func = deletePlan;
    return PF_Err_NONE;
  }
  if (in->time_scale == 0) refuse("the host reported time scale 0");
  const Q tq = qMake(in->current_time, in->time_scale);
  if (qLess(tq, st.target.inPt) || !qLess(tq, qAdd(st.target.inPt, st.target.dur)))
    refuse("the render time " + qStr(tq) + " s is outside the active Target layer interval");
  const std::int64_t k = qFloor(qDiv(tq, st.target.fd));
  if (k < st.target.k0 || k >= st.target.k0 + st.target.n)
    refuse("Target frame " + std::to_string(k) + " is outside the analysed range " + std::to_string(st.target.k0) + ".." + std::to_string(st.target.k0 + st.target.n - 1));
  plan->ti = static_cast<std::size_t>(k - st.target.k0);
  const ma::FastRecipe& rc = st.result.recipes[plan->ti];
  plan->method = rc.method;
  plan->nd = rc.method == ma::FastMethod::DoubleWarp ? 2u : 1u;
  plan->donorIdx[0] = rc.donorIndex[0];
  plan->donorIdx[1] = rc.donorIndex[1];
  plan->outW = static_cast<A_long>(st.target.width);
  plan->outH = static_cast<A_long>(st.target.height);

  const PF_LRect fullT = {0, 0, static_cast<A_long>(st.target.width), static_cast<A_long>(st.target.height)};  // left, top, right, bottom
  const PF_LRect fullS = {0, 0, static_cast<A_long>(st.source.width), static_cast<A_long>(st.source.height)};
  PF_CheckoutResult cr;
  {
    PF_RenderRequest req = x->input->output_request;
    req.rect = fullT;
    std::memset(&cr, 0, sizeof cr);
    const PF_Err e = x->cb->checkout_layer(in->effect_ref, kParamInput, kIdTarget, &req, in->current_time, in->time_step, in->time_scale, &cr);
    if (e != PF_Err_NONE) refuse("the Target layer could not be requested (host error " + std::to_string(static_cast<int>(e)) + ")");
  }
  for (unsigned d = 0; d < plan->nd; ++d) {
    const Q te = st.source.te[plan->donorIdx[d]];
    const CoTime ct = makeCoTime(te, st.source.fd);
    PF_RenderRequest req = x->input->output_request;
    req.rect = fullS;  // the full native donor: Q regeneration and warping need the whole frame
    PF_CheckoutResult dr;
    std::memset(&dr, 0, sizeof dr);
    const PF_Err e = x->cb->checkout_layer(in->effect_ref, kParamSource, d == 0 ? kIdDonor0 : kIdDonor1, &req, ct.time, ct.step, ct.scale, &dr);
    if (e != PF_Err_NONE) refuse("the Source donor frame " + std::to_string(st.source.k0 + plan->donorIdx[d]) + " could not be requested (host error " + std::to_string(static_cast<int>(e)) + ")");
  }

  const PF_LRect rq = x->input->output_request.rect;
  PF_LRect res;
  res.left = std::max(rq.left, fullT.left);
  res.top = std::max(rq.top, fullT.top);
  res.right = std::min(rq.right, fullT.right);
  res.bottom = std::min(rq.bottom, fullT.bottom);
  if (res.right < res.left) res.right = res.left;
  if (res.bottom < res.top) res.bottom = res.top;
  x->output->result_rect = res;
  x->output->max_result_rect = fullT;
  x->output->solid = FALSE;
  x->output->flags = 0;
  x->output->pre_render_data = plan.release();
  x->output->delete_pre_render_data_func = deletePlan;
  return PF_Err_NONE;
}

// A checked-out layer, checked back in on every exit.
struct LayerPix {
  PF_InData* in;
  PF_SmartRenderCallbacks* cb;
  A_long id;
  PF_EffectWorld* w = nullptr;
  bool held = false;
  LayerPix(PF_InData* i, PF_SmartRenderCallbacks* c, A_long idv) : in(i), cb(c), id(idv) {}
  ~LayerPix() {
    if (held) cb->checkin_layer_pixels(in->effect_ref, id);
  }
  LayerPix(const LayerPix&) = delete;
  LayerPix& operator=(const LayerPix&) = delete;
  void get() {
    const PF_Err e = cb->checkout_layer_pixels(in->effect_ref, id, &w);
    held = (e == PF_Err_NONE);
    if (e != PF_Err_NONE) refuse("checking out layer pixels failed (host error " + std::to_string(static_cast<int>(e)) + ")");
  }
};

WorldFmt verifyWorld(const PF_WorldSuite2* ws, const PF_EffectWorld* w, const RoleRecord& role, int depth, const ma::Digest& expect, const std::string& what) {
  if (!w || !w->data) refuse(what + ": the host returned no pixels");
  if (w->width != role.width || w->height != role.height || w->origin_x != 0 || w->origin_y != 0)
    refuse(what + ": the checked-out world is " + std::to_string(w->width) + "x" + std::to_string(w->height) + " (origin " + std::to_string(w->origin_x) + "," + std::to_string(w->origin_y) +
           ") but the analysed native layer is " + std::to_string(role.width) + "x" + std::to_string(role.height) +
           "; reduced resolution / cropped regions are unsupported - render at Full resolution");
  if (w->pix_aspect_ratio.den == 0 || w->pix_aspect_ratio.num <= 0 || !qEq(qMake(w->pix_aspect_ratio.num, static_cast<std::int64_t>(w->pix_aspect_ratio.den)), role.par))
    refuse(what + ": the pixel aspect ratio differs from the analysed one");
  const WorldFmt f = worldFormat(ws, w);
  if (f.depth != depth) refuse(what + ": the project is now " + std::to_string(f.depth) + "-bit but the analysis ran at " + std::to_string(depth) + "-bit; press Analyze again");
  if (worldDigest(*w, f) != expect) refuse(what + " has changed since Analyze (pixel digest mismatch); press Analyze again. Pixel changes that do not alter the frames this render reads are not detected.");
  return f;
}

std::uint8_t quant8(float v) {
  if (!(v > 0.0f)) return 0;
  const float s = v * 255.0f + 0.5f;
  return s >= 255.0f ? 255 : static_cast<std::uint8_t>(s);
}
std::uint16_t quant16(float v) {
  if (!(v > 0.0f)) return 0;
  const float s = v * 32768.0f + 0.5f;
  return s >= 32768.0f ? 32768 : static_cast<std::uint16_t>(s);
}

PF_Err smartRender(PF_InData* in, PF_OutData* out, PF_SmartRenderExtra* x) {
  (void)out;
  const RenderPlan* plan = static_cast<const RenderPlan*>(x->input->pre_render_data);
  if (!plan || !plan->st) refuse("internal: SmartRender ran without PreRender data");
  if (plan->empty) {
    // PreRender declared an empty result, so no output checkout or pixel write is needed.
    return PF_Err_NONE;
  }
  const State& st = *plan->st;
  SuiteRef<PF_WorldSuite2> ws(in->pica_basicP, kPFWorldSuite, kPFWorldSuiteVersion2);
  if (!ws) refuse("the PF World Suite v2 is unavailable");
  if (PF_ABORT(in) != PF_Err_NONE) return PF_Interrupt_CANCEL;

  const ma::FastRecipe& rc = st.result.recipes[plan->ti];
  LayerPix tgt(in, x->cb, kIdTarget), d0(in, x->cb, kIdDonor0), d1(in, x->cb, kIdDonor1);
  tgt.get();
  verifyWorld(ws.get(), tgt.w, st.target, st.target.depth, st.target.digest[plan->ti], "Target frame " + std::to_string(rc.targetFrame));
  LayerPix* dl[2] = {&d0, &d1};
  ma::NativeFrameBuffer nfb[2];
  std::vector<std::vector<std::uint8_t>> donorQ(2);
  std::vector<std::uint8_t> targetQ;
  const bool needQ = plan->method != ma::FastMethod::Direct;
  for (unsigned d = 0; d < plan->nd; ++d) {
    dl[d]->get();
    const std::string what = "Source donor frame " + std::to_string(rc.donorFrame[d]);
    const WorldFmt f = verifyWorld(ws.get(), dl[d]->w, st.source, st.source.depth, st.source.digest[plan->donorIdx[d]], what);
    const bool finite = worldToFloatTopDown(*dl[d]->w, f, nfb[d].rgba);
    if (!finite) refuse(what + " contains non-finite pixels");
    if (needQ) {
      donorQ[d].resize(kQBytes);
      bool nf = false;
      ma::buildAnalysisQ8(nfb[d].rgba.data(), 4, dl[d]->w->width, dl[d]->w->height, false, st.color, donorQ[d].data(), nf);
      if (nf) refuse(what + " contains non-finite pixels");
    }
    flipRowsInPlace(nfb[d].rgba, static_cast<std::size_t>(dl[d]->w->width), static_cast<std::size_t>(dl[d]->w->height));  // host (bottom-up) convention
    nfb[d].meta = makeMeta(st.source, static_cast<std::int64_t>(plan->donorIdx[d]));
  }
  if (needQ) {
    std::vector<float> tf;
    const WorldFmt f = worldFormat(ws.get(), tgt.w);
    if (!worldToFloatTopDown(*tgt.w, f, tf)) refuse("Target frame " + std::to_string(rc.targetFrame) + " contains non-finite pixels");
    targetQ.resize(kQBytes);
    bool nf = false;
    ma::buildAnalysisQ8(tf.data(), 4, tgt.w->width, tgt.w->height, false, st.color, targetQ.data(), nf);
    if (nf) refuse("Target frame " + std::to_string(rc.targetFrame) + " contains non-finite pixels");
  }

  // Selected fields, regenerated from the exact Q planes the recipe was solved on; the digest is verified before use.
  std::shared_ptr<const std::vector<float>> field[2];
  if (needQ) {
    for (unsigned d = 0; d < plan->nd; ++d) {
      const std::string key = st.id + "|t" + std::to_string(plan->ti) + "|d" + std::to_string(plan->donorIdx[d]);
      {
        FieldCache& fc = fieldCache();
        std::lock_guard<std::mutex> lk(fc.mu);
        for (auto it = fc.items.begin(); it != fc.items.end(); ++it)
          if (it->first == key) {
            fc.items.splice(fc.items.begin(), fc.items, it);
            field[d] = it->second;
            break;
          }
      }
      if (field[d]) continue;
      auto f = std::make_shared<std::vector<float>>(ma::kFieldFloats, 0.0f);
      std::atomic<bool> cancel{false};
      bool ok = false;
      std::string err;
      runOnHelper(cancel, [in] { return PF_ABORT(in) != PF_Err_NONE; }, [&] {
        ok = ma::regenerateFastHostField(targetQ.data(), donorQ[d].data(), rc.fieldDigest[d], f->data(), [&cancel] { return cancel.load(std::memory_order_relaxed); }, err);
      });
      if (!ok) {
        if (cancel.load()) return PF_Interrupt_CANCEL;
        refuse("the selected motion field for Target frame " + std::to_string(rc.targetFrame) + " could not be verified (" + err + "); the frames no longer match the analysis - press Analyze again");
      }
      field[d] = f;
      FieldCache& fc = fieldCache();
      std::lock_guard<std::mutex> lk(fc.mu);
      fc.items.emplace_front(key, f);
      while (fc.items.size() > 6) fc.items.pop_back();
    }
  }
  if (PF_ABORT(in) != PF_Err_NONE) return PF_Interrupt_CANCEL;

  PF_EffectWorld* outW = nullptr;
  {
    const PF_Err e = x->cb->checkout_output(in->effect_ref, &outW);
    if (e != PF_Err_NONE || !outW || !outW->data) refuse("the output buffer could not be checked out");
  }
  const WorldFmt of = worldFormat(ws.get(), outW);
  if (of.depth != st.target.depth)
    refuse("the project is now " + std::to_string(of.depth) + "-bit but the analysis ran at " + std::to_string(st.target.depth) + "-bit; press Analyze again");

  // Output coverage in layer coordinates (top-down). The origin is the world's own when the host sets it, otherwise the request
  // rectangle (clipped to the layer). When the request does not start at the layer origin and the buffer size disagrees with the
  // request, the placement is ambiguous and the render is refused rather than guessed.
  const std::int64_t W = st.target.width, H = st.target.height;
  const std::int64_t ow = outW->width, oh = outW->height;
  std::int64_t ox = outW->origin_x, oy = outW->origin_y;
  if (ox == 0 && oy == 0) {
    const PF_LRect rq = x->input->output_request.rect;
    const std::int64_t rl = std::max<std::int64_t>(rq.left, 0), rt = std::max<std::int64_t>(rq.top, 0);
    const std::int64_t rr = std::min<std::int64_t>(rq.right, W), rb = std::min<std::int64_t>(rq.bottom, H);
    if ((rl != 0 || rt != 0) && (ow != rr - rl || oh != rb - rt))
      refuse("unexpected output buffer geometry " + std::to_string(ow) + "x" + std::to_string(oh) + " for the requested region; the placement is ambiguous");
    ox = rl;
    oy = rt;
  }
  const std::int64_t cl = std::max<std::int64_t>(ox, 0), cr = std::min<std::int64_t>(ox + ow, W);
  const std::int64_t ct = std::max<std::int64_t>(oy, 0), cb = std::min<std::int64_t>(oy + oh, H);
  const bool any = cl < cr && ct < cb;

  std::vector<float> buf;
  if (any) {
    ma::FrameMeta tmeta = makeMeta(st.target, static_cast<std::int64_t>(plan->ti));
    ma::RenderDecisionInput ri;
    ri.kind = plan->method == ma::FastMethod::Direct ? ma::OptionKind::Direct : plan->method == ma::FastMethod::SingleWarp ? ma::OptionKind::SingleWarp : ma::OptionKind::DoubleWarp;
    ri.u = static_cast<float>(1.0 - rc.blendWeight);  // renderDecision: out = (1-u)*donor[0] + u*donor[1]; donor order preserved
    ri.region = ma::Region{cl, H - cb, cr, H - ct};   // host rows are bottom-up
    ri.targetIndex = plan->ti;
    ri.targetMeta = &tmeta;
    ri.wantOutputDigest = false;
    for (unsigned d = 0; d < plan->nd; ++d) {
      ri.donors[d].sourceIndex = plan->donorIdx[d];
      ri.donors[d].frame = &nfb[d];
      ri.donors[d].field = needQ ? field[d]->data() : nullptr;
    }
    buf.resize(static_cast<std::size_t>(cr - cl) * static_cast<std::size_t>(cb - ct) * 4);
    ma::ReconstructionCounters counters;
    try {
      ma::renderDecision(ri, buf.data(), counters);
    } catch (const ma::GeometryError& e) {
      refuse(std::string("unsupported geometry between Target and Source: ") + e.what());
    } catch (const ma::Cancelled&) {
      return PF_Interrupt_CANCEL;
    } catch (const std::runtime_error& e) {
      refuse(std::string("the reconstruction failed: ") + e.what());
    }
  }
  if (PF_ABORT(in) != PF_Err_NONE) return PF_Interrupt_CANCEL;

  // Write once: 8/16-bit are quantised exactly once from the float result, float is written unclamped. Outside the layer: +0.
  for (std::int64_t y = 0; y < oh; ++y) {
    const std::int64_t ly = oy + y;
    std::uint8_t* row = static_cast<std::uint8_t*>(static_cast<void*>(outW->data)) + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(outW->rowbytes);
    const bool rowIn = any && ly >= ct && ly < cb;
    const float* srow = rowIn ? buf.data() + static_cast<std::size_t>(cb - 1 - ly) * static_cast<std::size_t>(cr - cl) * 4 : nullptr;
    for (std::int64_t xx = 0; xx < ow; ++xx) {
      const std::int64_t lx = ox + xx;
      const float* p = (rowIn && lx >= cl && lx < cr) ? srow + static_cast<std::size_t>(lx - cl) * 4 : nullptr;
      const float r = p ? p[0] : 0.0f, g = p ? p[1] : 0.0f, b = p ? p[2] : 0.0f, a = p ? p[3] : 0.0f;
      if (of.depth == 8) {
        PF_Pixel8* o = reinterpret_cast<PF_Pixel8*>(row) + xx;
        o->alpha = quant8(a); o->red = quant8(r); o->green = quant8(g); o->blue = quant8(b);
      } else if (of.depth == 16) {
        PF_Pixel16* o = reinterpret_cast<PF_Pixel16*>(row) + xx;
        o->alpha = quant16(a); o->red = quant16(r); o->green = quant16(g); o->blue = quant16(b);
      } else {
        PF_PixelFloat* o = reinterpret_cast<PF_PixelFloat*>(row) + xx;
        o->alpha = a; o->red = r; o->green = g; o->blue = b;
      }
    }
  }
  return PF_Err_NONE;
}

// ---- commands --------------------------------------------------------------------------------------------------------------
enum StatusValue : A_long { kStNone = 1, kStAnalyzed = 2, kStRefused = 3, kStCancelled = 4, kStSourceChanged = 5, kStAnalyzedUncertain = 6 };

void addParamOrThrow(PF_InData* in, PF_ParamDef& def) {
  const PF_Err e = PF_ADD_PARAM(in, -1, &def);
  if (e != PF_Err_NONE) throw std::runtime_error("PF_ADD_PARAM failed (" + std::to_string(static_cast<int>(e)) + ")");
}

PF_Err globalSetup(PF_InData* in, PF_OutData* out) {
  out->my_version = shiftloom::ma::ae::kEffectVersion;
  out->out_flags = shiftloom::ma::ae::kOutFlags;
  out->out_flags2 = shiftloom::ma::ae::kOutFlags2;
  SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  if (!util) {
    setMessage(out, "Shiftloom Motion Align: the AEGP Utility Suite is unavailable in this After Effects build.");
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  AEGP_PluginID id = 0;
  if (util->AEGP_RegisterWithAEGP(nullptr, shiftloom::ma::ae::kEffectName, &id) != A_Err_NONE) {
    setMessage(out, "Shiftloom Motion Align: could not register with the AEGP layer.");
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  g_pluginId = id;
  return PF_Err_NONE;
}

PF_Err paramsSetup(PF_InData* in, PF_OutData* out) {
  PF_ParamDef def;
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_LAYER;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Source");
  def.u.ld.dephault = PF_LayerDefault_NONE;
  def.flags = PF_ParamFlag_SUPERVISE | PF_ParamFlag_CANNOT_TIME_VARY;
  def.uu.id = shiftloom::ma::ae::kIdSource;
  addParamOrThrow(in, def);

  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Motion alignment");
  def.u.button_d.u.namesptr = "Analyze";
  def.flags = PF_ParamFlag_SUPERVISE;
  def.uu.id = shiftloom::ma::ae::kIdAnalyze;
  addParamOrThrow(in, def);

  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_POPUP;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Status");
  def.u.pd.num_choices = 6;
  def.u.pd.dephault = kStNone;
  def.u.pd.value = kStNone;
  def.u.pd.u.namesptr = "Not analyzed|Analyzed|Refused: see log file|Analyze cancelled|Settings changed: Analyze again|Analyzed: some frames uncertain, see log";
  def.flags = PF_ParamFlag_CANNOT_TIME_VARY;
  def.ui_flags = PF_PUI_DISABLED;
  def.uu.id = shiftloom::ma::ae::kIdStatus;
  addParamOrThrow(in, def);

  HandleSuite hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) throw std::runtime_error("the PF Handle Suite is unavailable");
  PF_Handle dflt = newHandleText(hs.get(), emptyStateText());
  if (!dflt) throw std::bad_alloc();
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_ARBITRARY_DATA;
  def.flags = PF_ParamFlag_CANNOT_TIME_VARY;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Shiftloom state");
  def.ui_width = 0;
  def.ui_height = 0;
  def.ui_flags = PF_PUI_NO_ECW_UI | PF_PUI_INVISIBLE;
  def.u.arb_d.value = nullptr;
  def.u.arb_d.pad = 0;
  def.u.arb_d.dephault = dflt;
  def.u.arb_d.id = shiftloom::ma::ae::kIdState;
  def.uu.id = shiftloom::ma::ae::kIdState;
  def.u.arb_d.refconPV = nullptr;
  addParamOrThrow(in, def);
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_CHECKBOX;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Detect cuts");
  def.u.bd.value = 0;
  def.u.bd.dephault = 0;
  def.u.bd.u.nameptr = "";
  def.flags = PF_ParamFlag_SUPERVISE | PF_ParamFlag_CANNOT_TIME_VARY;
  def.uu.id = shiftloom::ma::ae::kIdDetectCuts;
  addParamOrThrow(in, def);
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_CHECKBOX;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Keep whole Source frames");
  def.u.bd.value = 0;
  def.u.bd.dephault = 0;
  def.u.bd.u.nameptr = "";
  def.flags = PF_ParamFlag_SUPERVISE | PF_ParamFlag_CANNOT_TIME_VARY;
  def.uu.id = shiftloom::ma::ae::kIdWholeFrames;
  addParamOrThrow(in, def);
  out->num_params = kParamCount;
  return PF_Err_NONE;
}

void setStatus(PF_ParamDef* params[], A_long v) {
  params[kParamStatus]->u.pd.value = v;
  params[kParamStatus]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
}

PF_Err userChangedParam(PF_InData* in, PF_OutData* /*out*/, PF_ParamDef* params[], void* extra) {
  const PF_UserChangedParamExtra* ux = static_cast<const PF_UserChangedParamExtra*>(extra);
  if (!ux) return PF_Err_NONE;
  if (ux->param_index == kParamAnalyze) {
    bool detectCuts = false, wholeFrames = false;
    try {
      const AnalyzeResult r = analyze(in, params, detectCuts, wholeFrames);
      setStatus(params, r.uncertain ? kStAnalyzedUncertain : kStAnalyzed);
      logAnalyze("Analyzed", r.message.c_str());
      if (!r.frames.empty()) logAnalyze("Frames", r.frames.c_str());
    } catch (const Aborted&) {
      setStatus(params, kStCancelled);
      logAnalyze("Cancelled", "cancelled by the user");
    } catch (const Refusal& r) {
      setStatus(params, kStRefused);
      logAnalyze("Refused", r.what(),
                 detectCuts ? (wholeFrames ? " (detect cuts on, whole frames on)" : " (detect cuts on, whole frames off)")
                            : (wholeFrames ? " (detect cuts off, whole frames on)" : " (detect cuts off, whole frames off)"));
    } catch (const std::bad_alloc&) {
      setStatus(params, kStRefused);
      logAnalyze("Failed", "out of memory");
    } catch (const std::exception& e) {
      setStatus(params, kStRefused);
      logAnalyze("Failed", e.what());
    } catch (...) {
      setStatus(params, kStRefused);
      logAnalyze("Failed", "unknown internal error");
    }
  } else if (ux->param_index == kParamSource || ux->param_index == kParamDetectCuts || ux->param_index == kParamWholeFrames) {
    const A_long sv = params[kParamStatus]->u.pd.value;
    if (sv == kStAnalyzed || sv == kStAnalyzedUncertain) setStatus(params, kStSourceChanged);
  }
  return PF_Err_NONE;
}

PF_Err renderGuard(PF_OutData* out, const std::function<PF_Err()>& fn) {
  try {
    return fn();
  } catch (const Aborted&) {
    return PF_Interrupt_CANCEL;
  } catch (const Refusal& r) {
    setMessage(out, std::string("Shiftloom Motion Align: ") + r.what());
    return PF_Err_BAD_CALLBACK_PARAM;
  } catch (const std::bad_alloc&) {
    setMessage(out, "Shiftloom Motion Align: out of memory while rendering this frame.");
    return PF_Err_OUT_OF_MEMORY;
  } catch (const std::exception& e) {
    setMessage(out, std::string("Shiftloom Motion Align: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
}

}  // namespace

SHIFTLOOM_MA_AE_EXPORT PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr, SPBasicSuite* inSPBasicSuitePtr,
                                                       const char* inHostName, const char* inHostVersion) {
  (void)inSPBasicSuitePtr;
  (void)inHostName;
  (void)inHostVersion;
  PF_Err result = PF_Err_INVALID_CALLBACK;
  PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, shiftloom::ma::ae::kEffectName, shiftloom::ma::ae::kEffectName, shiftloom::ma::ae::kCategory,
                          AE_RESERVED_INFO, "EffectMain", "https://shiftloom.invalid/motion-align");
  return result;
}

SHIFTLOOM_MA_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output, void* extra) {
  (void)output;
  try {
    switch (cmd) {
      case PF_Cmd_ABOUT:
        std::snprintf(out_data->return_msg, sizeof(out_data->return_msg),
                      "Shiftloom Motion Align 1.0\rSynchronous CPU motion alignment: reconstructs the Target's timing from the Source layer's native frames. Press Analyze after choosing the Source layer."
                      "\rLog: %%APPDATA%%\\Shiftloom\\logs\\motion-align-ae.log");
        return PF_Err_NONE;
      case PF_Cmd_GLOBAL_SETUP:
        return globalSetup(in_data, out_data);
      case PF_Cmd_PARAMS_SETUP:
        return paramsSetup(in_data, out_data);
      case PF_Cmd_ARBITRARY_CALLBACK:
        return arbCallback(in_data, out_data, extra);
      case PF_Cmd_USER_CHANGED_PARAM:
        return userChangedParam(in_data, out_data, params, extra);
      case PF_Cmd_SMART_PRE_RENDER:
        return renderGuard(out_data, [&] { return smartPreRender(in_data, out_data, static_cast<PF_PreRenderExtra*>(extra)); });
      case PF_Cmd_SMART_RENDER:
        return renderGuard(out_data, [&] { return smartRender(in_data, out_data, static_cast<PF_SmartRenderExtra*>(extra)); });
      case PF_Cmd_RENDER:
        setMessage(out_data, "Shiftloom Motion Align requires SmartFX rendering (After Effects 26.5).");
        return PF_Err_BAD_CALLBACK_PARAM;
      default:
        return PF_Err_NONE;
    }
  } catch (const std::bad_alloc&) {
    return PF_Err_OUT_OF_MEMORY;
  } catch (const std::exception& e) {
    setMessage(out_data, std::string("Shiftloom Motion Align: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (...) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
}

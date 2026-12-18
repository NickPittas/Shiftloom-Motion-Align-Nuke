// Shiftloom Motion Align 2 - After Effects SmartFX adapter (plan R3.1 T17). See MotionAlign2AE.h.
//
// Structure of this file
//   A. host-neutral helpers: exact rationals, SDK suite RAII, handle helpers, pixel conversion
//   B. transient UI identity (sequence data, captured at the permitted DRAW event) and the hidden manifest callbacks
//   C. parameter setup, stream visibility, supervised callbacks and the drawn Status/Results rows
//      (no PFInterfaceSuite1 outside DRAW / FRAME_SETUP / RENDER)
//   D. Analyse (UI thread): reacquire the effect from the captured identity, resolve both layers, run the shared engine,
//      publish through the store, then switch the manifest parameter
//   E. SmartPreRender / SmartRender: verify the saved result through the store, reconstruct through the shared engine
//
// Threading: Analyse runs on the UI thread. Every frame read (the only AEGP render call) happens on the UI thread, and progress
// and Cancel are pumped from those reads. The engine's solver threads only see atomics; they never call the host.
#include "AEConfig.h"
#include "AE_EffectVers.h"
#include "AE_PluginData.h"
#include "entry.h"  // SDK Examples/Headers: PF_REGISTER_EFFECT_EXT2 / AE_RESERVED_INFO (same precedent as the frozen MotionAlignAE and FrameRepairAE)
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_Macros.h"
#include "AE_EffectCBSuites.h"
#include "AE_GeneralPlug.h"
#include "after_effects/Panel.h"
#include "AE_EffectSuites.h"
// The SDK copy in this tree names DRAWBOT_UTF16Char in DrawString but does not define it. UTF-16 code units are unsigned short.
typedef unsigned short DRAWBOT_UTF16Char;
#include "adobesdk/DrawbotSuite.h"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <emmintrin.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include "engine/ContentIdentity.h"
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "after_effects/WorldLayout.h"
#include "after_effects_ma2/MotionAlign2AE.h"
#include "engine/ContentIdentity.h"
#include "engine/perf/Analysis.h"
#include "engine/perf/Coverage.h"
#include "engine/perf/Dispatch.h"
#include "engine/perf/LiveFile.h"
#include "engine/Proxy.h"
#include "engine/perf/Canvas.h"
#include "engine/perf/Face.h"
#include "engine/perf/People.h"
#include "engine/perf/Reconstruction.h"
#include "engine/perf/RifeBinding.h"
#include "engine/perf/Sampling.h"
#include "engine/perf/Timing.h"
#include "framerepair/Rife.h"
#include "store/ResultStore.h"
#include "store/Internal.h"

namespace ma = shiftloom::ma;
namespace perf = shiftloom::ma::perf;
namespace store = shiftloom::store;
namespace ma2 = shiftloom::ma2::ae;

static_assert(ma2::kEffectVersion == 525825, "PiPL version");
static_assert(ma2::kOutFlags == (PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_SEND_UPDATE_PARAMS_UI | PF_OutFlag_NON_PARAM_VARY | PF_OutFlag_WIDE_TIME_INPUT | PF_OutFlag_CUSTOM_UI),
              "out flags");
static_assert(ma2::kOutFlags2 == (PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG | PF_OutFlag2_SUPPORTS_THREADED_RENDERING | PF_OutFlag2_AUTOMATIC_WIDE_TIME_INPUT |
                                  PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_SMART_RENDER),
              "out flags 2");

namespace {

// A refusal is an honest, user-facing "cannot be done as supported" (never a silent fallback).
struct Refusal : std::runtime_error {
  using std::runtime_error::runtime_error;
};
struct Aborted {};  // the user cancelled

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
  if (d == 0 || n == std::numeric_limits<std::int64_t>::min() || d == std::numeric_limits<std::int64_t>::min())
    refuse("internal: invalid time rational");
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
  if (mulOv(a.n, bd, t1) || mulOv(b.n, ad, t2) || addOv(t1, t2, num) || mulOv(a.d, bd, den))
    refuse("time arithmetic overflowed (times are not exactly representable)");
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
Q qFromInt(std::int64_t v) { return Q{v, 1}; }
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
  if (q.d > static_cast<std::int64_t>(std::numeric_limits<A_u_long>::max()) || q.n > std::numeric_limits<A_long>::max() ||
      q.n < std::numeric_limits<A_long>::min())
    refuse("a time is not representable as a host time (value/scale exceeds 32 bits)");
  A_Time t;
  t.value = static_cast<A_long>(q.n);
  t.scale = static_cast<A_u_long>(q.d);
  return t;
}
std::string qStr(const Q& q) { return std::to_string(q.n) + "/" + std::to_string(q.d); }
Q qParse(const std::string& s) {
  const std::size_t slash = s.find('/');
  if (slash == std::string::npos) refuse("damaged time text in the saved result");
  return qMake(std::stoll(s.substr(0, slash)), std::stoll(s.substr(slash + 1)));
}
// Exact rational for a frame rate produced by dividing integers (continued fractions, bounded denominator).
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
    h0 = h1;
    h1 = h2;
    k0 = k1;
    k1 = k2;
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

void ck(A_Err err, const char* what) {
  if (err != A_Err_NONE) refuse(std::string("After Effects reported an error (") + std::to_string(static_cast<int>(err)) + ") during: " + what);
}

AEGP_PluginID g_pluginId = 0;  // set once in GLOBAL_SETUP (single-threaded); read-only afterwards
#include "after_effects/Storage.inl"


void setMessage(PF_OutData* out, const std::string& msg) {
  std::snprintf(out->return_msg, sizeof(out->return_msg), "%s", msg.c_str());
  out->out_flags |= PF_OutFlag_DISPLAY_ERROR_MESSAGE;
}

// Non-modal diagnostic channel (debugger / DebugView); never shown as a host dialog.
// Also appended (UTC timestamped) to %LOCALAPPDATA%\\ShiftloomPlugins\\logs\\motion-align-ae.log and, once Analyse has
// created its job folder, to a motion-align-ae.log inside it. Analyse-time markers only: never call on the render path.
std::mutex g_diagMutex;
std::filesystem::path g_diagJobLog;  // guarded by g_diagMutex
void diagAppend(const std::filesystem::path& file, const std::string& text) {
  std::error_code ec;
  if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
  std::ofstream out(file, std::ios::app | std::ios::binary);
  if (out) out << text;
}
void diag(const std::string& msg) {
  const std::string line = "[Shiftloom Motion Align 2] " + msg + "\n";
  OutputDebugStringA(line.c_str());
  try {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char stamp[40];
    std::snprintf(stamp, sizeof stamp, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    const std::string text = std::string(stamp) + line;
    std::lock_guard<std::mutex> lock(g_diagMutex);
    if (const char* local = std::getenv("LOCALAPPDATA"))
      diagAppend(std::filesystem::path(local) / "ShiftloomPlugins" / "logs" / "motion-align-ae.log", text);
    if (!g_diagJobLog.empty()) diagAppend(g_diagJobLog, text);
  } catch (...) {  // diagnostics never throw
  }
}
void diagSetJobLog(const std::filesystem::path& dir) {
  std::lock_guard<std::mutex> lock(g_diagMutex);
  g_diagJobLog = dir.empty() ? std::filesystem::path() : dir / "motion-align-ae.log";
}

// Runs its function when it leaves scope (balanced cleanup of DRAWBOT resources in the row draw, section C2).
struct Defer {
  std::function<void()> fn;
  explicit Defer(std::function<void()> f) : fn(std::move(f)) {}
  ~Defer() {
    if (fn) fn();
  }
  Defer(const Defer&) = delete;
  Defer& operator=(const Defer&) = delete;
};

#include "after_effects/PanelHost.inl"
// Handle helpers (PF handle suite). Text handles hold the hidden manifest; the state is never typed or keyframed.
PF_Handle newHandleText(const PF_HandleSuite1* hs, const std::string& text) {
  // An empty arbitrary parameter still needs lockable storage. The sentinel
  // is in-memory only. All nonempty manifest bytes stay unchanged.
  PF_Handle h = hs->host_new_handle(static_cast<A_HandleSize>(text.empty() ? 1 : text.size()));
  if (!h) return nullptr;
  void* p = hs->host_lock_handle(h);
  if (!p) {
    hs->host_dispose_handle(h);
    return nullptr;
  }
  if (text.empty()) *static_cast<char*>(p) = 0;
  else std::memcpy(p, text.data(), text.size());
  hs->host_unlock_handle(h);
  return h;
}
std::string readHandleText(const PF_HandleSuite1* hs, PF_Handle h) {
  if (!h) return std::string();
  const std::size_t n = static_cast<std::size_t>(hs->host_get_handle_size(h));
  if (!n) return {};  // Legacy empty handle.
  std::string text(n, 0);
  const void* p = hs->host_lock_handle(h);
  if (!p) refuse("the Motion Align 2 state parameter could not be locked");
  std::memcpy(text.data(), p, n);
  hs->host_unlock_handle(h);
  if (n == 1 && text[0] == 0) text.clear();
  return text;
}

// ======================================================================================================================
// B. Transient UI identity (sequence data). Captured at the permitted DRAW event; identifiers only, never raw handles.
// ======================================================================================================================
// If AE cannot even lock the sequence handle, no field in it can invalidate the
// last draw. Retire that generation of transient captures until each redraws.
// Zero always means invalid. The sequence handle holds UiIdentity first, then (finding #11) the last explicit Analysis
// popup value; an older, shorter handle is upgraded in place by sequenceResetup and reads as "none" until upgraded.
std::atomic<std::uint32_t> uiGeneration{1};

struct UiIdentity {
  std::uint32_t magic = 0x4D413249;     // "MA2I"
  std::uint32_t valid = 0;              // generation of the last successful DRAW
  std::int64_t compItemId = 0;          // comp item ID of the layer that carries this effect
  std::int64_t layerId = 0;             // layer ID of the Source layer (this effect's layer)
  std::int32_t detectCutsStreamId = 0;  // AEGP_GetUniqueStreamID of this instance's Detect cuts stream
};

// Incoming sequence handles are already locked by AE. Do not disturb nested calls.
UiIdentity readUi(const PF_HandleSuite1* hs, PF_Handle h) {
  UiIdentity u;
  if (!h || static_cast<std::size_t>(hs->host_get_handle_size(h)) < sizeof(UiIdentity)) return UiIdentity();
  const void* p = *h;
  if (!p) return UiIdentity();
  std::memcpy(&u, p, sizeof u);
  if (u.magic != 0x4D413249 || u.valid != uiGeneration.load()) return UiIdentity();
  return u;
}
bool writeUi(const PF_HandleSuite1* hs, PF_Handle h, const UiIdentity& u) {
  if (!h || static_cast<std::size_t>(hs->host_get_handle_size(h)) < sizeof(UiIdentity)) return false;
  void* p = *h;
  if (!p) return false;
  std::memcpy(p, &u, sizeof u);  // only the identity prefix: the last explicit Analysis value behind it is kept
  return true;
}
struct SequenceData {
  UiIdentity ui;
  std::int32_t lastExplicit = 0;  // Analysis popup value (kAnalysisGeneral..kAnalysisCustomMask) last chosen; 0 = none
};
// The last explicit Analysis popup value, or 0 (none) for a handle that is too short or holds no valid value.
std::int32_t readLastExplicit(const PF_HandleSuite1* hs, PF_Handle h) {
  if (!h || static_cast<std::size_t>(hs->host_get_handle_size(h)) < sizeof(SequenceData)) return 0;
  const void* p = *h;
  if (!p) return 0;
  std::int32_t v = 0;
  std::memcpy(&v, static_cast<const char*>(p) + offsetof(SequenceData, lastExplicit), sizeof v);
  return v >= ma2::kAnalysisGeneral && v <= ma2::kAnalysisCustomMask ? v : 0;
}
bool writeLastExplicit(const PF_HandleSuite1* hs, PF_Handle h, std::int32_t choice) {
  if (choice < ma2::kAnalysisGeneral || choice > ma2::kAnalysisCustomMask) return false;
  if (!h || static_cast<std::size_t>(hs->host_get_handle_size(h)) < sizeof(SequenceData)) return false;
  void* p = *h;
  if (!p) return false;
  std::memcpy(static_cast<char*>(p) + offsetof(SequenceData, lastExplicit), &choice, sizeof choice);
  return true;
}

// The hidden manifest callbacks (frozen pattern): text payload, copy/flatten/unflatten, never typed or keyframed.
PF_Err arbCallback(PF_InData* in, PF_OutData* out, void* extra) {
  (void)out;
  PF_ArbParamsExtra* x = static_cast<PF_ArbParamsExtra*>(extra);
  if (!x) return PF_Err_BAD_CALLBACK_PARAM;
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  try {
    switch (x->which_function) {
      case PF_Arbitrary_NEW_FUNC: {
        PF_Handle h = newHandleText(hs.get(), std::string());
        if (!h) return PF_Err_OUT_OF_MEMORY;
        *x->u.new_func_params.arbPH = h;
        return PF_Err_NONE;
      }
      case PF_Arbitrary_DISPOSE_FUNC:
        if (x->u.dispose_func_params.arbH) hs->host_dispose_handle(x->u.dispose_func_params.arbH);
        return PF_Err_NONE;
      case PF_Arbitrary_COPY_FUNC: {
        const std::string t = x->u.copy_func_params.src_arbH ? readHandleText(hs.get(), x->u.copy_func_params.src_arbH) : std::string();
        PF_Handle h = newHandleText(hs.get(), t);
        if (!h) return PF_Err_OUT_OF_MEMORY;
        *x->u.copy_func_params.dst_arbPH = h;
        return PF_Err_NONE;
      }
      case PF_Arbitrary_FLAT_SIZE_FUNC:
        *x->u.flat_size_func_params.flat_data_sizePLu = static_cast<A_u_long>(readHandleText(hs.get(), x->u.flat_size_func_params.arbH).size());
        return PF_Err_NONE;
      case PF_Arbitrary_FLATTEN_FUNC: {
        const std::string t = readHandleText(hs.get(), x->u.flatten_func_params.arbH);
        if (x->u.flatten_func_params.buf_sizeLu < t.size()) return PF_Err_BAD_CALLBACK_PARAM;
        if (!t.empty()) std::memcpy(x->u.flatten_func_params.flat_dataPV, t.data(), t.size());
        return PF_Err_NONE;
      }
      case PF_Arbitrary_UNFLATTEN_FUNC: {
        const std::string t = x->u.unflatten_func_params.buf_sizeLu == 0
                                  ? std::string()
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
        *x->u.compare_func_params.compareP = readHandleText(hs.get(), x->u.compare_func_params.a_arbH) ==
                                                     readHandleText(hs.get(), x->u.compare_func_params.b_arbH)
                                                 ? PF_ArbCompare_EQUAL
                                                 : PF_ArbCompare_NOT_EQUAL;
        return PF_Err_NONE;
      case PF_Arbitrary_PRINT_SIZE_FUNC:
        *x->u.print_size_func_params.print_sizePLu = 1;
        return PF_Err_NONE;
      case PF_Arbitrary_PRINT_FUNC:
        if (x->u.print_func_params.print_sizeLu == 0) return PF_Err_BAD_CALLBACK_PARAM;
        x->u.print_func_params.print_bufferPC[0] = '\0';
        return PF_Err_NONE;
      case PF_Arbitrary_SCAN_FUNC:
        return PF_Err_CANNOT_PARSE_KEYFRAME_TEXT;
      default:
        return PF_Err_BAD_CALLBACK_PARAM;
    }
  } catch (const Refusal&) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (const std::bad_alloc&) {
    return PF_Err_OUT_OF_MEMORY;
  }
}

// ======================================================================================================================
// C. Parameters, visibility and supervised callbacks
// ======================================================================================================================
std::string g_resultsChoice;  // the per-user results root, shown read-only (the popup's single choice)

// Worker tools resolve beside the installed ShiftloomMotionAlign2AE.aex: packaging stages tools/ next to it
// (rife_worker.py, motion_align_face.py, motion-align-face-lock.txt; cmake/AfterEffectsMotionAlign2.cmake).
// No environment, cwd, host-executable or build-tree fallback. When the module cannot be located, the result is
// empty and the dependent routes fail with their own named missing-worker errors (Face.cpp, framerepair/Rife.cpp).
// UTF-8 text of a wide string, so a Unicode path reaches the workers unchanged. Empty on conversion failure.
std::string utf8FromWide(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<std::size_t>(n), '\0');
  if (WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr) <= 0)
    return std::string();
  return out;
}

// Address probe: any address inside this module resolves the installed .aex (FrameRepairPlugin.cpp precedent).
void* moduleProbe() { return nullptr; }

std::string toolsDirectory() {
  HMODULE handle = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&moduleProbe), &handle) == 0)
    return std::string();
  constexpr DWORD kCapacity = 32768;
  std::wstring buffer(kCapacity, L'\0');
  const DWORD length = GetModuleFileNameW(handle, buffer.data(), kCapacity);
  // A length of 0 or at capacity means the module path was not located or was truncated: treat the tools as absent.
  if (length == 0 || length >= kCapacity) return std::string();
  const std::filesystem::path tools = std::filesystem::path(std::wstring(buffer.data(), length)).parent_path() / "tools";
  return utf8FromWide(tools.wstring());
}
std::string tempDirectory() {
  std::error_code ec;
  const auto dir = std::filesystem::temp_directory_path(ec);
  if (ec || !dir.is_absolute()) refuse("Cannot locate a temporary directory for face analysis.");
  return dir.u8string();
}

PF_Err paramsSetup(PF_InData* in, PF_OutData* out) {
  // Added in the fixed order of ma2::ParamIndex. Stable disk ids: kDiskIdBase + index.
  auto add = [&](PF_ParamDef& def, int index) {
    def.uu.id = static_cast<A_u_long>(ma2::kDiskIdBase + index);
    const PF_Err e = PF_ADD_PARAM(in, -1, &def);
    if (e != PF_Err_NONE) refuse("PF_ADD_PARAM failed for parameter " + std::to_string(index) + " (" + std::to_string(static_cast<int>(e)) + ")");
  };
  auto checkbox = [&](const std::string& name, int index, bool hidden = false) {
    PF_ParamDef def;
    std::memset(&def, 0, sizeof def);
    def.param_type = PF_Param_CHECKBOX;
    std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "%s", name.c_str());
    def.u.bd.value = 0;
    def.u.bd.dephault = 0;
    def.u.bd.u.nameptr = "";
    def.flags = PF_ParamFlag_SUPERVISE | PF_ParamFlag_CANNOT_TIME_VARY;
    if (hidden) def.ui_flags = PF_PUI_INVISIBLE;  // always-hidden data row: the stored value remains
    add(def, index);
  };
  auto popup = [&](const char* name, const char* choices, int index, A_long dephault, bool readOnly, bool supervised, bool drawnRow = false, bool hidden = false) {
    PF_ParamDef def;
    std::memset(&def, 0, sizeof def);
    def.param_type = PF_Param_POPUP;
    std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "%s", name);
    def.u.pd.value = dephault;
    def.u.pd.dephault = dephault;
    def.u.pd.u.namesptr = choices;
    A_long count = 1;
    for (const char* c = choices; *c; ++c)
      if (*c == '|') ++count;
    def.u.pd.num_choices = count;
    def.flags = PF_ParamFlag_CANNOT_TIME_VARY | (supervised ? PF_ParamFlag_SUPERVISE : 0);
    if (drawnRow) {
      // Effect Controls custom UI row, drawn in PF_Cmd_EVENT / PF_Event_DRAW (the value stays the popup's state).
      def.ui_flags = PF_PUI_CONTROL;
      def.ui_width = 300;  // pixels; the text is truncated to fit the row
      def.ui_height = index == ma2::kParamStatus ? 78 : 22;
    } else if (readOnly) {
      def.ui_flags = PF_PUI_DISABLED;
    }
    if (hidden) def.ui_flags = PF_PUI_INVISIBLE;  // always-hidden data row: the stored value remains
    add(def, index);
  };
  auto slider = [&](const char* name, int index) {
    PF_ParamDef def;
    std::memset(&def, 0, sizeof def);
    def.param_type = PF_Param_SLIDER;
    std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "%s", name);
    def.u.sd.value = 0;
    def.u.sd.dephault = 0;
    def.u.sd.valid_min = 0;
    def.u.sd.valid_max = 1000000;
    def.u.sd.slider_min = 0;
    def.u.sd.slider_max = 1000000;
    def.flags = PF_ParamFlag_CANNOT_TIME_VARY;
    add(def, index);
  };

  PF_ParamDef def;
  // 1: Target layer picker (native, the original Target at the current time).
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_LAYER;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Target");
  def.u.ld.dephault = PF_LayerDefault_NONE;
  def.flags = PF_ParamFlag_SUPERVISE | PF_ParamFlag_CANNOT_TIME_VARY;
  add(def, ma2::kParamTarget);

  // 2: Analyse button (supervised; progress and Cancel on the UI thread).
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Analyse");
  def.u.button_d.u.namesptr = "Analyse";
  def.flags = PF_ParamFlag_SUPERVISE;
  add(def, ma2::kParamAnalyze);

  // 3: Status (read-only): legal states only; the row is drawn as text in PF_Event_DRAW (section C2). The detailed
  //    refusal text is returned through return_msg.
  popup("Status",
        "Not analysed|Analysed|Refused|Analysis cancelled|Changed since Analyse: Analyse again|Analysed: some frames uncertain",
        ma2::kParamStatus, ma2::kStNotAnalysed, true, false, true);

  // 4: Results folder (read-only): the per-user results root as the popup's single choice; the row is drawn as text
  //    in PF_Event_DRAW (section C2), showing the real saved results path.
  g_resultsChoice = store::defaultResultsRoot();
  popup("Results folder", g_resultsChoice.c_str(), ma2::kParamResults, 1, true, false, true);

  checkbox("Detect cuts", ma2::kParamDetectCuts);
  checkbox("Whole frames", ma2::kParamKeepWhole);
  checkbox("Follow Performance", ma2::kParamFollow, true);
  popup("Priority", "Face|Lips", ma2::kParamPriority, ma2::kPriorityFace, false, false, false, true);
  popup("Engine", "Automatic|RIFE CPU|RIFE CUDA|Whole Frames|FFmpeg|GIMM-VFI|BiM-VFI", ma2::kParamSampling, ma2::kSamplingRifeCuda, false, true);
  checkbox("Hold after frame", ma2::kParamHoldEnable);
  slider("Hold Target frame", ma2::kParamHoldFrame);

  // 12: the hidden, persistent, undoable manifest of the active snapshot. An empty value means "no result yet".
  {
    SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (!hs) refuse("the PF Handle Suite is unavailable");
    PF_Handle dflt = newHandleText(hs.get(), std::string());
    if (!dflt) refuse("out of memory creating the Motion Align 2 state parameter");
    std::memset(&def, 0, sizeof def);
    def.param_type = PF_Param_ARBITRARY_DATA;
    def.flags = PF_ParamFlag_CANNOT_TIME_VARY;
    std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Shiftloom result");
    def.ui_width = 0;
    def.ui_height = 0;
    def.ui_flags = PF_PUI_NO_ECW_UI | PF_PUI_INVISIBLE;
    def.u.arb_d.value = nullptr;
    def.u.arb_d.pad = 0;
    def.u.arb_d.dephault = dflt;
    def.u.arb_d.id = static_cast<A_long>(ma2::kDiskIdBase + ma2::kParamState);
    def.u.arb_d.refconPV = nullptr;
    add(def, ma2::kParamState);
  }
  std::memset(&def,0,sizeof def);
  def.param_type=PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME,sizeof def.PF_DEF_NAME,"Retime");
  def.u.button_d.u.namesptr="Create Retimer";
  def.flags=PF_ParamFlag_SUPERVISE;
  add(def,ma2::kParamExport);
  // 14: Reset to analysis (supervised button, same form as Create Retimer; its behaviour is wired separately).
  std::memset(&def,0,sizeof def);
  def.param_type=PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME,sizeof def.PF_DEF_NAME,"Reset to analysis");
  def.u.button_d.u.namesptr="Reset to analysis";
  def.flags=PF_ParamFlag_SUPERVISE;
  add(def,ma2::kParamReset);
  std::memset(&def,0,sizeof def);
  def.param_type=PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME,sizeof def.PF_DEF_NAME,"Storage");
  def.u.button_d.u.namesptr="Storage...";
  def.flags=PF_ParamFlag_SUPERVISE;
  add(def,ma2::kParamStorage);

  // 16: Analysis. An older project has no saved flag, so it loads as "Use saved settings" (value 1) through
  // PF_ParamFlag_USE_VALUE_FOR_OLD_PROJECTS; a new or reset effect starts at General (dephault). Nothing writes it on load.
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_POPUP;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Analysis");
  def.u.pd.value = ma2::kAnalysisSaved;
  def.u.pd.dephault = ma2::kAnalysisGeneral;
  def.u.pd.u.namesptr = "Use saved settings|General|People|Face|Lips|Custom Mask";
  def.u.pd.num_choices = 6;
  def.flags = PF_ParamFlag_CANNOT_TIME_VARY | PF_ParamFlag_SUPERVISE | PF_ParamFlag_USE_VALUE_FOR_OLD_PROJECTS;
  add(def, ma2::kParamAnalysis);
  // 17: the Custom Mask layer, the same picker form as Target (no PF_ParamFlag_USE_VALUE_FOR_OLD_PROJECTS on a layer).
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_LAYER;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Mask layer");
  def.u.ld.dephault = PF_LayerDefault_NONE;
  def.flags = PF_ParamFlag_SUPERVISE | PF_ParamFlag_CANNOT_TIME_VARY;
  add(def, ma2::kParamMaskLayer);
  // 18: Alpha or Luma of the mask layer, used in Custom Mask only.
  popup("Mask channel", "Alpha|Luma", ma2::kParamMaskChannel, ma2::kMaskAlpha, false, true);
  // 19: hidden. Its value is false on an older project and its dephault is true for a new or reset effect.
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_CHECKBOX;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Analysis mode chosen");
  def.u.bd.value = 0;
  def.u.bd.dephault = 1;
  def.u.bd.u.nameptr = "";
  def.flags = PF_ParamFlag_CANNOT_TIME_VARY | PF_ParamFlag_USE_VALUE_FOR_OLD_PROJECTS;
  def.ui_flags = PF_PUI_INVISIBLE;
  add(def, ma2::kParamAnalysisSet);

  // 20..45: the Pairs in one topic group that starts collapsed (PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG in
  // out_flags2). The group start and end markers each occupy a parameter index.
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_GROUP_START;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Manual matches (Pairs)");
  def.flags = PF_ParamFlag_START_COLLAPSED;
  add(def, ma2::kParamPairGroupStart);
  for (int i = 0; i < ma2::kPairCount; ++i) {
    const std::string n = std::to_string(i + 1);
    checkbox("Pair " + n + " enabled", ma2::pairEnableIndex(i));
    slider(("Pair " + n + " Target frame").c_str(), ma2::pairTargetIndex(i));
    slider(("Pair " + n + " Source frame").c_str(), ma2::pairSourceIndex(i));
  }
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_GROUP_END;
  add(def, ma2::kParamPairGroupEnd);
  // 46: Line up by body tracking, default off. Read by Analyse for General and Custom Mask only.
  checkbox("Line up by body tracking", ma2::kParamLineUp);

  // Custom UI for the drawn Status and Results rows (PF_PUI_CONTROL): Effect Controls window only. The PF_Cmd_EVENT /
  // PF_Event_DRAW handler captures the applied instance identity from the draw, which supervised Analyse uses to identify the effect.
  PF_CustomUIInfo ui;
  std::memset(&ui, 0, sizeof ui);
  ui.events = PF_CustomEFlag_EFFECT;
  if (PF_REGISTER_UI(in, &ui) != PF_Err_NONE) refuse("PF_REGISTER_UI failed");

  out->num_params = ma2::kParamCount;
  return PF_Err_NONE;
}

// The section B capture, called from every drawn row's PF_Event_DRAW: stores identifiers only.
// Effect and stream handles are disposed here; nothing is retained. Silent on failure: the row is still
// drawn, and supervised Analyse can resolve the instance on demand. The previous transient identity
// is invalidated before the capture is attempted, so a failed acquisition can never leave it reusable.
void captureIdentity(PF_InData* in) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs || !writeUi(hs.get(), static_cast<PF_Handle>(in->sequence_data), UiIdentity())) {
    ++uiGeneration;
    return;
  }
  const auto generation = uiGeneration.load();
  SuiteRef<AEGP_PFInterfaceSuite1> pfi(in->pica_basicP, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
  SuiteRef<AEGP_LayerSuite9> layer(in->pica_basicP, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  SuiteRef<AEGP_CompSuite13> comp(in->pica_basicP, kAEGPCompSuite, kAEGPCompSuiteVersion13);
  SuiteRef<AEGP_ItemSuite9> item(in->pica_basicP, kAEGPItemSuite, kAEGPItemSuiteVersion9);
  SuiteRef<AEGP_StreamSuite6> stream(in->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
  SuiteRef<AEGP_EffectSuite5> effect(in->pica_basicP, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
  if (!pfi || !layer || !comp || !item || !stream || !effect) return;

  AEGP_LayerH effLayer = nullptr;
  if (pfi->AEGP_GetEffectLayer(in->effect_ref, &effLayer) != A_Err_NONE || !effLayer) return;
  AEGP_LayerIDVal lid = 0;
  if (layer->AEGP_GetLayerID(effLayer, &lid) != A_Err_NONE) return;
  AEGP_CompH parent = nullptr;
  if (layer->AEGP_GetLayerParentComp(effLayer, &parent) != A_Err_NONE || !parent) return;
  AEGP_ItemH compItem = nullptr;
  A_long cid = 0;
  if (comp->AEGP_GetItemFromComp(parent, &compItem) != A_Err_NONE || item->AEGP_GetItemID(compItem, &cid) != A_Err_NONE) return;

  AEGP_EffectRefH eff = nullptr;
  if (pfi->AEGP_GetNewEffectForEffect(g_pluginId, in->effect_ref, &eff) != A_Err_NONE || !eff) return;
  AEGP_StreamRefH detect = nullptr;
  int32_t uniqueId = 0;
  const bool ok = stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, eff, ma2::kParamDetectCuts, &detect) == A_Err_NONE && detect &&
                  stream->AEGP_GetUniqueStreamID(detect, &uniqueId) == A_Err_NONE;
  if (detect) stream->AEGP_DisposeStream(detect);
  if (ok) {
    UiIdentity u;
    u.valid = generation;
    u.compItemId = cid;
    u.layerId = lid;
    u.detectCutsStreamId = uniqueId;
    if (!writeUi(hs.get(), static_cast<PF_Handle>(in->sequence_data), u)) ++uiGeneration;
  }
  effect->AEGP_DisposeEffect(eff);
}

PF_Err sequenceSetup(PF_InData* in, PF_OutData* out) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  PF_Handle h = hs->host_new_handle(static_cast<A_HandleSize>(sizeof(SequenceData)));
  if (!h) return PF_Err_OUT_OF_MEMORY;
  void* data = hs->host_lock_handle(h);
  if (!data) {
    hs->host_dispose_handle(h);
    return PF_Err_OUT_OF_MEMORY;
  }
  const SequenceData empty{};
  std::memcpy(data, &empty, sizeof empty);
  hs->host_unlock_handle(h);
  out->sequence_data = h;
  return PF_Err_NONE;
}
PF_Err sequenceResetup(PF_InData* in, PF_OutData* out) {
  // Duplication and reload land here: the captured identity belongs to the original instance, so it is invalidated.
  if (!in->sequence_data) return sequenceSetup(in, out);
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  PF_Handle h = static_cast<PF_Handle>(in->sequence_data);
  // An older handle holds only the identity: grow it to the current layout with no explicit mode remembered.
  if (static_cast<std::size_t>(hs->host_get_handle_size(h)) < sizeof(SequenceData)) {
    const A_HandleSize old = hs->host_get_handle_size(h);
    if (hs->host_resize_handle(static_cast<A_HandleSize>(sizeof(SequenceData)), &h) != PF_Err_NONE || !h) {
      ++uiGeneration;
      return PF_Err_OUT_OF_MEMORY;
    }
    if (void* p = *h) std::memset(static_cast<char*>(p) + old, 0, sizeof(SequenceData) - static_cast<std::size_t>(old));
  }
  if (!writeUi(hs.get(), h, UiIdentity())) {
    ++uiGeneration;
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  out->sequence_data = h;
  return PF_Err_NONE;
}
PF_Err sequenceSetdown(PF_InData* in) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (hs && in->sequence_data) hs->host_dispose_handle(static_cast<PF_Handle>(in->sequence_data));
  return PF_Err_NONE;
}

// Values read on the UI thread from the current parameter values.
struct Options {
  bool followPerformance = false, detectCuts = false, keepWhole = false;
  A_long priority = ma2::kPriorityFace, sampling = ma2::kSamplingAuto;
  bool holdEnabled = false;
  std::int64_t holdFrame = 0;
  std::vector<std::pair<std::int64_t, std::int64_t>> pairs;  // enabled (target, source)
  // Analysis (params 16 and 18; the mask layer id is read by fillMaskLayer). Not explicit only for "Use saved settings".
  A_long analysisChoice = ma2::kAnalysisGeneral, maskChannel = ma2::kMaskAlpha;
  bool analysisExplicit = true;
  AEGP_LayerIDVal maskLayerId = AEGP_LayerIDVal_NONE;
  bool lineUp = false;  // Line up by body tracking (parameter 46); in effect for General and Custom Mask only (lineUpActive)
};

Options readOptions(PF_ParamDef* params[]) {
  Options o;
  o.lineUp = params[ma2::kParamLineUp]->u.bd.value != 0;
  o.detectCuts = params[ma2::kParamDetectCuts]->u.bd.value != 0;
  o.keepWhole = params[ma2::kParamKeepWhole]->u.bd.value != 0;
  o.followPerformance = params[ma2::kParamFollow]->u.bd.value != 0;
  o.priority = params[ma2::kParamPriority]->u.pd.value;
  o.sampling = params[ma2::kParamSampling]->u.pd.value;
  if (o.keepWhole) o.sampling = ma2::kSamplingWhole;
  o.holdEnabled = params[ma2::kParamHoldEnable]->u.bd.value != 0;
  o.holdFrame = params[ma2::kParamHoldFrame]->u.sd.value;
  o.analysisChoice = params[ma2::kParamAnalysis]->u.pd.value;
  o.analysisExplicit = o.analysisChoice != ma2::kAnalysisSaved;
  o.maskChannel = params[ma2::kParamMaskChannel]->u.pd.value;
  for (int i = 0; i < ma2::kPairCount; ++i) {
    if (params[ma2::pairEnableIndex(i)]->u.bd.value == 0) continue;
    o.pairs.emplace_back(params[ma2::pairTargetIndex(i)]->u.sd.value, params[ma2::pairSourceIndex(i)]->u.sd.value);
  }
  return o;
}

void setStatus(PF_ParamDef* params[], A_long v) {
  params[ma2::kParamStatus]->u.pd.value = v;
  params[ma2::kParamStatus]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
}

// Analysis modes. AE has no legacy mask, so the legacy derivation gives only General, Face or Lips (deriveAnalysis).
perf::AnalysisMode legacyMode(bool follow, A_long priority) {
  perf::Settings s;
  s.followPerformance = follow;
  s.performance.priority = priority == ma2::kPriorityLips ? perf::Priority::Lips : perf::Priority::Face;
  return perf::deriveAnalysis(s, false);
}
// The mode in effect: the explicit choice, or the legacy derivation while the choice is "Use saved settings".
perf::AnalysisMode effectiveMode(const Options& o) {
  if (!o.analysisExplicit) return legacyMode(o.followPerformance, o.priority);
  const A_long m = o.analysisChoice - ma2::kAnalysisGeneral;
  return m < 0 || m > 4 ? perf::AnalysisMode::General : static_cast<perf::AnalysisMode>(m);
}
// Line up by body tracking is in effect only for General and Custom Mask (the engine's lineUp setting).
bool lineUpActive(const Options& o) {
  const perf::AnalysisMode mode = effectiveMode(o);
  return o.lineUp && (mode == perf::AnalysisMode::General || mode == perf::AnalysisMode::CustomMask);
}
const char* analysisLabel(perf::AnalysisMode m) {
  switch (m) {
    case perf::AnalysisMode::People: return "People";
    case perf::AnalysisMode::Face: return "Face";
    case perf::AnalysisMode::Lips: return "Lips";
    case perf::AnalysisMode::CustomMask: return "Custom Mask";
    default: return "General";
  }
}
// The engine settings for the analysis. The legacy (older project) instance keeps its derived mode and stays non-explicit.
// The channel counts only in Custom Mask.
void applyAnalysisMode(perf::Settings& s, const Options& o) {
  s.analysisExplicit = o.analysisExplicit;
  s.analysis = effectiveMode(o);
  const bool luma = s.analysis == perf::AnalysisMode::CustomMask && o.maskChannel == ma2::kMaskLuma;
  s.maskChannel = luma ? perf::MaskChannel::Luma : perf::MaskChannel::Alpha;
}
// Custom Mask only: the stable id of the mask layer picker, read from its AEGP stream (a layer checkout carries no id).
// Silent on failure: the id stays absent and the settings text records that.
void fillMaskLayer(PF_InData* in, Options& o) {
  o.maskLayerId = AEGP_LayerIDVal_NONE;
  if (!o.analysisExplicit || o.analysisChoice != ma2::kAnalysisCustomMask) return;
  if (dock::active) {  // the dock action reads the picker stream of its own matched effect instance
    try {
      o.maskLayerId = dock::read(ma2::kParamMaskLayer, [](auto& v) { return static_cast<AEGP_LayerIDVal>(v.layer_id); });
    } catch (const std::exception&) {
      o.maskLayerId = AEGP_LayerIDVal_NONE;
    }
    return;
  }
  SuiteRef<AEGP_PFInterfaceSuite1> pfi(in->pica_basicP, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
  SuiteRef<AEGP_EffectSuite5> effect(in->pica_basicP, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
  SuiteRef<AEGP_StreamSuite6> stream(in->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
  if (!pfi || !effect || !stream) return;
  AEGP_EffectRefH eff = nullptr;
  if (pfi->AEGP_GetNewEffectForEffect(g_pluginId, in->effect_ref, &eff) != A_Err_NONE || !eff) return;
  AEGP_StreamRefH st = nullptr;
  if (stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, eff, ma2::kParamMaskLayer, &st) == A_Err_NONE && st) {
    AEGP_StreamValue2 value{};
    A_Time time{0, 1};
    if (stream->AEGP_GetNewStreamValue(g_pluginId, st, AEGP_LTimeMode_LayerTime, &time, FALSE, &value) == A_Err_NONE) {
      o.maskLayerId = value.val.layer_id;
      stream->AEGP_DisposeStreamValue(&value);
    }
    stream->AEGP_DisposeStream(st);
  }
  effect->AEGP_DisposeEffect(eff);
}

// Writes a value only when it differs, so a same-value selection leaves no undo entry.
void setBoolValue(PF_ParamDef* params[], int index, bool v) {
  if ((params[index]->u.bd.value != 0) == v) return;
  params[index]->u.bd.value = v ? 1 : 0;
  params[index]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
}
void setPopupValue(PF_ParamDef* params[], int index, A_long v) {
  if (params[index]->u.pd.value == v) return;
  params[index]->u.pd.value = v;
  params[index]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
}

// A deliberate Analysis edit (PF_Cmd_USER_CHANGED_PARAM on parameter 16). An explicit choice sets the saved flag (19) and
// mirrors the legacy fields: Face and Lips turn Follow on with that priority; General, People and Custom Mask turn Follow
// off and leave priority alone. "Use saved settings" after an explicit choice reverts to the legacy mode (the previous
// explicit value is not kept); on an older project it is a no-op.
void applyAnalysisChoice(PF_InData* in, PF_ParamDef* params[]) {
  const A_long choice = params[ma2::kParamAnalysis]->u.pd.value;
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (choice == ma2::kAnalysisSaved) {
    if (params[ma2::kParamAnalysisSet]->u.bd.value != 0) {
      // Back to "Use saved settings": the mode last chosen explicitly (People and Custom Mask have Follow off, so the
      // legacy derivation cannot tell them from General); the legacy derivation only when none is remembered.
      const A_long remembered = hs ? readLastExplicit(hs.get(), static_cast<PF_Handle>(in->sequence_data)) : 0;
      if (remembered != 0) {
        setPopupValue(params, ma2::kParamAnalysis, remembered);
      } else {
        const perf::AnalysisMode legacy = legacyMode(params[ma2::kParamFollow]->u.bd.value != 0, params[ma2::kParamPriority]->u.pd.value);
        setPopupValue(params, ma2::kParamAnalysis, ma2::kAnalysisGeneral + static_cast<A_long>(legacy));
      }
    }
    return;
  }
  if (choice < ma2::kAnalysisGeneral || choice > ma2::kAnalysisCustomMask) return;
  if (hs) writeLastExplicit(hs.get(), static_cast<PF_Handle>(in->sequence_data), static_cast<std::int32_t>(choice));
  const perf::AnalysisMode mode = static_cast<perf::AnalysisMode>(choice - ma2::kAnalysisGeneral);
  setBoolValue(params, ma2::kParamAnalysisSet, true);
  setBoolValue(params, ma2::kParamFollow, mode == perf::AnalysisMode::Face || mode == perf::AnalysisMode::Lips);
  if (mode == perf::AnalysisMode::Face) setPopupValue(params, ma2::kParamPriority, ma2::kPriorityFace);
  if (mode == perf::AnalysisMode::Lips) setPopupValue(params, ma2::kParamPriority, ma2::kPriorityLips);
}

// The settings and edits the store compares (deterministic text, fixed order).
store::Settings settingsOf(const Options& o) {
  store::Settings s;
  s.emplace_back("follow", o.followPerformance ? "1" : "0");
  s.emplace_back("detectCuts", o.detectCuts ? "1" : "0");
  s.emplace_back("keepWhole", o.keepWhole ? "1" : "0");
  s.emplace_back("priority", std::to_string(o.priority));
  s.emplace_back("sampling", std::to_string(o.sampling));
  s.emplace_back("holdEnabled", o.holdEnabled ? "1" : "0");
  s.emplace_back("holdFrame", std::to_string(o.holdFrame));
  // Analysis names exist only once a mode was chosen; an untouched older instance keeps exactly the list above.
  if (o.analysisExplicit) {
    const perf::AnalysisMode mode = effectiveMode(o);
    s.emplace_back("analysis", std::to_string(static_cast<int>(mode)));
    if (mode == perf::AnalysisMode::CustomMask) {
      s.emplace_back("mask_channel", std::to_string(o.maskChannel));
      s.emplace_back("mask_layer", std::to_string(o.maskLayerId));
    }
  }
  // Only when on: an off box adds nothing, so results saved before this option stay current.
  if (lineUpActive(o)) s.emplace_back("lineUp", "1");
  return s;
}

// Effect Controls visibility from the effective mode, through the AEGP stream hidden flag (PF_UpdateParamUI cannot change
// visibility in After Effects). Follow, Priority and Analysis-set are always-hidden data rows (PF_PUI_INVISIBLE in paramsSetup; their AEGP flag is never written); Hold shows for Face and Lips; the mask layer and
// channel show for Custom Mask. Only flags that differ are written.
void applyAnalysisVisibility(SPBasicSuite* basic, AEGP_EffectRefH eff, const Options& o) {
  SuiteRef<AEGP_StreamSuite6> stream(basic, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
  SuiteRef<AEGP_DynamicStreamSuite4> dyn(basic, kAEGPDynamicStreamSuite, kAEGPDynamicStreamSuiteVersion4);
  if (!stream || !dyn) return;
  const perf::AnalysisMode mode = effectiveMode(o);
  const bool faceOrLips = mode == perf::AnalysisMode::Face || mode == perf::AnalysisMode::Lips;
  const bool customMask = mode == perf::AnalysisMode::CustomMask;
  const struct {
    int index;
    bool hidden;
  } rows[] = {
      {ma2::kParamHoldEnable, !faceOrLips}, {ma2::kParamHoldFrame, !faceOrLips},
      {ma2::kParamMaskLayer, !customMask},  {ma2::kParamMaskChannel, !customMask},
      {ma2::kParamLineUp, !(mode == perf::AnalysisMode::General || customMask)},
  };
  for (const auto& row : rows) {
    AEGP_StreamRefH st = nullptr;
    const A_Err getErr = stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, eff, row.index, &st);
    if (getErr != A_Err_NONE || !st) {
      diag("Analysis visibility: stream lookup failed for parameter " + std::to_string(row.index) + " (error " + std::to_string(static_cast<int>(getErr)) + ")");
      continue;
    }
    AEGP_DynStreamFlags flags{};
    A_Err setErr = dyn->AEGP_GetDynamicStreamFlags(st, &flags);
    if (!setErr && ((flags & AEGP_DynStreamFlag_HIDDEN) != 0) != row.hidden)
      setErr = dyn->AEGP_SetDynamicStreamFlag(st, AEGP_DynStreamFlag_HIDDEN, FALSE, row.hidden ? TRUE : FALSE);
    stream->AEGP_DisposeStream(st);
    if (setErr != A_Err_NONE)  // best effort: log and carry on with the remaining rows
      diag("Analysis visibility: hidden flag failed for parameter " + std::to_string(row.index) + " (error " + std::to_string(static_cast<int>(setErr)) + ")");
  }
}
void refreshAnalysisVisibility(PF_InData* in, const Options& o) {
  SuiteRef<AEGP_PFInterfaceSuite1> pfi(in->pica_basicP, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
  SuiteRef<AEGP_EffectSuite5> effect(in->pica_basicP, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
  if (!pfi || !effect) return;
  AEGP_EffectRefH eff = nullptr;
  if (pfi->AEGP_GetNewEffectForEffect(g_pluginId, in->effect_ref, &eff) != A_Err_NONE || !eff) return;
  applyAnalysisVisibility(in->pica_basicP, eff, o);
  effect->AEGP_DisposeEffect(eff);
}

store::Edits editsOf(const Options& o) {
  store::Edits e;
  e.pairs = o.pairs;
  e.holdEnabled = o.holdEnabled;
  e.holdFrame = o.holdFrame;
  return e;
}

bool engineOnly(const store::Manifest& m, const Options& o) {
  if (m.kind != store::Kind::MotionAlign || o.keepWhole) return false;
  // Only Face and Lips keep a reusable timing; the other modes always analyse again.
  const perf::AnalysisMode mode = effectiveMode(o);
  if (mode != perf::AnalysisMode::Face && mode != perf::AnalysisMode::Lips) return false;
  const auto fractional = [](A_long id) {
    return id == ma2::kSamplingRifeCpu || id == ma2::kSamplingRifeCuda || id == ma2::kSamplingFfmpeg || id == ma2::kSamplingGimm || id == ma2::kSamplingBim;
  };
  if (!fractional(o.sampling)) return false;
  for (const auto& setting : m.snapshot.settings) {
    if (setting.first != "sampling" || setting.second.size() != 1) continue;
    Options prior = o;
    prior.sampling = setting.second[0] - '0';
    if (!fractional(prior.sampling) || prior.sampling == o.sampling) return false;
    const auto pending = store::pendingChanges(m, settingsOf(prior), editsOf(o));
    return !pending.settings && !pending.edits;
  }
  return false;
}

// ======================================================================================================================
// C2. Drawn Status and Results folder rows (read-only custom UI, Effect Controls window). Drawn only in
//     PF_Cmd_EVENT / PF_Event_DRAW, following the FrameRepairAE.cpp M2 pattern (SDK 27, Windows compile-passing).
//     Read-only parameter checkout in DRAW is balanced even on refusal; nothing is ever written, no engine runs, and
//     every DRAWBOT object is released before the draw returns.
// ======================================================================================================================
struct MappingPoint {
  double source;
  bool between, manual, uncertain;
};
struct SurfaceText {
  std::vector<MappingPoint> mapping;
  std::string status;
  std::string results;
};

// Balanced read-only parameter checkout in DRAW (FrameRepair M2 pattern): the guard checks every checked-out parameter
// back in, even when a refusal unwinds the stack.
struct DrawCheckout {
  PF_InData* in;
  PF_ParamDef* defs;
  int n = 0;
  DrawCheckout(PF_InData* i, PF_ParamDef* d) : in(i), defs(d) {}
  ~DrawCheckout() {
    for (int i = 0; i < n; ++i) PF_CHECKIN_PARAM(in, &defs[i]);
  }
  DrawCheckout(const DrawCheckout&) = delete;
};

// The saved Status popup value as row text. The popup itself is not drawn; its value stays the authoritative state.
std::string statusLabel(A_long v) {
  switch (v) {
    case ma2::kStAnalysed: return "Analysed";
    case ma2::kStRefused: return "Refused";
    case ma2::kStCancelled: return "Analysis cancelled";
    case ma2::kStPending: return "Changed since Analyse: Analyse again";
    case ma2::kStUncertain: return "Analysed: some frames uncertain";
    default: return "Not analysed. Pick a Target layer, then press Analyse.";
  }
}

A_long statusValueForDraw(PF_InData* in) {
  PF_ParamDef def;
  std::memset(&def, 0, sizeof def);
  DrawCheckout g(in, &def);
  const PF_Err e = PF_CHECKOUT_PARAM(in, ma2::kParamStatus, in->current_time, in->time_step, in->time_scale, &def);
  if (e != PF_Err_NONE) refuse("the Status value could not be read (host error " + std::to_string(static_cast<int>(e)) + ")");
  g.n = 1;
  return def.u.pd.value;
}

std::string stateTextForDraw(PF_InData* in) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) refuse("the PF Handle Suite is unavailable");
  if (dock::active) return dock::read(ma2::kParamState, [&](auto& v) {
    return readHandleText(hs.get(), reinterpret_cast<PF_Handle>(v.arbH));
  });
  PF_ParamDef def;
  std::memset(&def, 0, sizeof def);
  DrawCheckout g(in, &def);
  const PF_Err e = PF_CHECKOUT_PARAM(in, ma2::kParamState, in->current_time, in->time_step, in->time_scale, &def);
  if (e != PF_Err_NONE) refuse("the saved result could not be read (host error " + std::to_string(static_cast<int>(e)) + ")");
  g.n = 1;
  return readHandleText(hs.get(), def.u.arb_d.value);
}

// The current settings and edits for the pending comparison, read read-only from two contiguous parameter runs:
// Detect cuts..Hold frame and the 24 Pair parameters. Also the fresh balanced read behind the publication's final
// settings/edits comparison.
Options drawOptions(PF_InData* in) {
  constexpr int kCount = ma2::kParamHoldFrame - ma2::kParamDetectCuts + 1;
  constexpr int kPairParams = 3 * ma2::kPairCount;
  PF_ParamDef defs[kCount];
  std::memset(defs, 0, sizeof defs);
  DrawCheckout g(in, defs);
  for (int i = 0; i < kCount; ++i) {
    if (dock::active) {
      const int index = ma2::kParamDetectCuts + i;
      const int value = dock::number(index);
      if (index == ma2::kParamPriority || index == ma2::kParamSampling) defs[i].u.pd.value = value;
      else if (index <= ma2::kParamFollow || index == ma2::kParamHoldEnable) defs[i].u.bd.value = value != 0;
      else defs[i].u.sd.value = value;
      continue;
    }
    const PF_Err e = PF_CHECKOUT_PARAM(in, ma2::kParamDetectCuts + i, in->current_time, in->time_step, in->time_scale, &defs[i]);
    if (e != PF_Err_NONE)
      refuse("the current settings could not be read (host error " + std::to_string(static_cast<int>(e)) + ")");
    g.n = i + 1;
  }
  PF_ParamDef pdefs[kPairParams];
  std::memset(pdefs, 0, sizeof pdefs);
  DrawCheckout gp(in, pdefs);
  for (int i = 0; i < kPairParams; ++i) {
    if (dock::active) {
      const int value = dock::number(ma2::kParamPairFirst + i);
      if (i % 3 == 0) pdefs[i].u.bd.value = value != 0;
      else pdefs[i].u.sd.value = value;
      continue;
    }
    const PF_Err e = PF_CHECKOUT_PARAM(in, ma2::kParamPairFirst + i, in->current_time, in->time_step, in->time_scale, &pdefs[i]);
    if (e != PF_Err_NONE)
      refuse("the current settings could not be read (host error " + std::to_string(static_cast<int>(e)) + ")");
    gp.n = i + 1;
  }
  // The Analysis popup, channel and Line up checkbox are read the same way; the mask layer id comes from its stream in fillMaskLayer.
  constexpr int kAnalysisCount = 3;
  const int analysisIndex[kAnalysisCount] = {ma2::kParamAnalysis, ma2::kParamMaskChannel, ma2::kParamLineUp};
  PF_ParamDef adefs[kAnalysisCount];
  std::memset(adefs, 0, sizeof adefs);
  DrawCheckout ga(in, adefs);
  for (int i = 0; i < kAnalysisCount; ++i) {
    if (dock::active) {
      if (analysisIndex[i] == ma2::kParamLineUp) adefs[i].u.bd.value = dock::number(analysisIndex[i]) != 0;
      else adefs[i].u.pd.value = dock::number(analysisIndex[i]);
      continue;
    }
    const PF_Err e = PF_CHECKOUT_PARAM(in, analysisIndex[i], in->current_time, in->time_step, in->time_scale, &adefs[i]);
    if (e != PF_Err_NONE)
      refuse("the current settings could not be read (host error " + std::to_string(static_cast<int>(e)) + ")");
    ga.n = i + 1;
  }
  PF_ParamDef* ptrs[ma2::kParamCount] = {};
  for (int i = 0; i < kCount; ++i) ptrs[ma2::kParamDetectCuts + i] = &defs[i];
  for (int i = 0; i < kPairParams; ++i) ptrs[ma2::kParamPairFirst + i] = &pdefs[i];
  ptrs[ma2::kParamAnalysis] = &adefs[0];
  ptrs[ma2::kParamMaskChannel] = &adefs[1];
  ptrs[ma2::kParamLineUp] = &adefs[2];
  Options o = readOptions(ptrs);
  fillMaskLayer(in, o);
  return o;
}

// The text of the two read-only rows: the saved status with its recorded uncertain decisions and named errors, pending
// edits through store::pendingChanges, and the real results path.
SurfaceText surfaceText(PF_InData* in) {
  SurfaceText r;
  r.results = "No saved result. Open Storage for the next job folder.";
  r.status = statusLabel(statusValueForDraw(in));
  const std::string text = stateTextForDraw(in);
  if (text.empty()) return r;  // no saved result: the state label alone is the whole story
  try {
    const store::Manifest m = store::parseManifest(text);
    std::int64_t solved = 0;
    std::vector<std::int64_t> uncertain;
    for (const store::OutputRecord& o : m.snapshot.outputs) {
      if (o.required.size()>=2) {
        const auto first=o.required[1].frame;
        const bool between=o.required.size()>2 && o.required[2].role==store::Role::Source;
        double source=static_cast<double>(first);
        if (between) {
          const std::string recipe(o.recipe.begin(),o.recipe.end());
          auto at=recipe.find("\nfraction=");
          if(at!=std::string::npos) {
            double fraction=std::stod(recipe.substr(at+10));
            if(fraction>=0 && fraction<=1) source+=(double(o.required[2].frame)-source)*fraction;
          }
        }
        bool manual=std::any_of(m.snapshot.edits.pairs.begin(),m.snapshot.edits.pairs.end(),
          [&](const auto& pair){return pair.first==o.frame;});
        r.mapping.push_back({source,between,manual,o.state!=store::OutputState::Resolved});
      }
      if (o.state == store::OutputState::Resolved)
        ++solved;
      else
        uncertain.push_back(o.frame);
    }
    if (!m.root.empty()) r.results = m.root + "/" + m.relativeGeneration();
    std::string detail = std::to_string(solved) + (solved == 1 ? " Target frame solved" : " Target frames solved");
    if (!uncertain.empty()) {
      detail += ". Uncertain frames:";
      for (std::size_t i = 0; i < uncertain.size(); ++i) detail += (i ? " " : "") + std::to_string(uncertain[i]);
    }
    const Options o = drawOptions(in);
    const store::Pending p = store::pendingChanges(m, settingsOf(o), editsOf(o));
    if (statusValueForDraw(in) != ma2::kStCancelled && engineOnly(m, o)) r.status = "Engine changed. Analyse here to reuse timing";
    else if (p.edits || p.settings) detail += ". Changed since Analyse: Analyse again";
    r.status += ". " + detail;
  } catch (const store::StoreError& e) {
    r.status = e.what();  // a named store error (damaged or newer manifest) replaces the state label
  }
  return r;
}

std::wstring utf8ToWide(const std::string& s) {
  if (s.empty()) return std::wstring(1, L'\0');
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) refuse("the text could not be converted for drawing");
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
  w.push_back(L'\0');  // DRAWBOT expects a terminated string
  return w;
}

// Draws one line of text into the row (window coordinates from PF_EffectWindowInfo). Every DRAWBOT object is released.
void drawSurfaceText(PF_InData* in, const PF_EventExtra* ev, const std::string& text, const std::vector<MappingPoint>* mapping=nullptr) {
  SuiteRef<PF_EffectCustomUISuite2> cui(in->pica_basicP, kPFEffectCustomUISuite, kPFEffectCustomUISuiteVersion2);
  SuiteRef<DRAWBOT_DrawbotSuite1> db(in->pica_basicP, kDRAWBOT_DrawSuite, kDRAWBOT_DrawSuite_Version1);
  SuiteRef<DRAWBOT_SupplierSuite1> sup(in->pica_basicP, kDRAWBOT_SupplierSuite, kDRAWBOT_SupplierSuite_Version1);
  SuiteRef<DRAWBOT_SurfaceSuite2> surf(in->pica_basicP, kDRAWBOT_SurfaceSuite, kDRAWBOT_SurfaceSuite_Version2);
  if (!cui || !db || !sup || !surf) refuse("the custom UI drawing suites are unavailable in this After Effects build");

  DRAWBOT_DrawRef dr = nullptr;
  if (cui->PF_GetDrawingReference(ev->contextH, &dr) != PF_Err_NONE || !dr) refuse("no drawing reference for the Motion Align 2 row");
  DRAWBOT_SupplierRef supRef = nullptr;
  DRAWBOT_SurfaceRef surfRef = nullptr;
  if (db->GetSupplier(dr, &supRef) != 0 || db->GetSurface(dr, &surfRef) != 0) refuse("DRAWBOT supplier or surface is unavailable");

  float fontSize = 12.0f;
  if (sup->GetDefaultFontSize(supRef, &fontSize) != 0) refuse("DRAWBOT default font size is unavailable");
  DRAWBOT_ColorRGBA color{0.92f, 0.92f, 0.92f, 1.0f};
  DRAWBOT_BrushRef brush = nullptr;
  if (sup->NewBrush(supRef, &color, &brush) != 0 || !brush) refuse("DRAWBOT brush is unavailable");
  Defer dBrush([&] { sup->ReleaseObject(reinterpret_cast<DRAWBOT_ObjectRef>(brush)); });
  DRAWBOT_FontRef font = nullptr;
  if (sup->NewDefaultFont(supRef, fontSize, &font) != 0 || !font) refuse("DRAWBOT font is unavailable");
  Defer dFont([&] { sup->ReleaseObject(reinterpret_cast<DRAWBOT_ObjectRef>(font)); });

  const PF_UnionableRect& r = ev->effect_win.current_frame;
  const float width = static_cast<float>(r.right - r.left) - 12.0f;
  if (width <= 0.0f) return;
  DRAWBOT_PointF32 origin{static_cast<float>(r.left) + 6.0f, static_cast<float>(r.top) + fontSize + 4.0f};
  const std::wstring w = utf8ToWide(text);
  if (surf->DrawString(surfRef, brush, font, reinterpret_cast<const A_UTF16Char*>(w.c_str()), &origin, kDRAWBOT_TextAlignment_Left,
                       kDRAWBOT_TextTruncation_PathEllipsis, width) != 0)
    refuse("DRAWBOT could not draw the Motion Align 2 row");
  if(!mapping || mapping->empty() || r.bottom-r.top<60) return;
  const auto& points=*mapping;
  const auto range=std::minmax_element(points.begin(),points.end(),[](auto& a,auto& b){return a.source<b.source;});
  const double low=range.first->source, span=std::max(1.0,range.second->source-low);
  const float dx=width/points.size(), y=float(r.bottom)-15.f;
  const DRAWBOT_ColorRGBA direct{.23f,.84f,.77f,1}, synth{.4f,.68f,1,1}, pin{1,.72f,.24f,1}, warn{1,.4f,.48f,1};
  for(std::size_t i=0;i<points.size();++i) {
    auto& p=points[i];
    const auto& color=p.manual?pin:p.uncertain?warn:p.between?synth:direct;
    float x=origin.x+i*dx;
    DRAWBOT_RectF32 dot{x,y-6-float((p.source-low)/span)*30,std::max(1.f,dx),2};
    DRAWBOT_RectF32 bar{x,y,std::max(1.f,dx-1),9};
    surf->PaintRect(surfRef,&color,&dot);
    surf->PaintRect(surfRef,&color,&bar);
  }
}

// PF_Cmd_EVENT. Only PF_Event_DRAW on the Status and Results rows is handled; errors are shown in the row, never thrown
// to the host.
PF_Err handleEvent(PF_InData* in, PF_OutData* out, void* extra) {
  (void)out;
  PF_EventExtra* e = static_cast<PF_EventExtra*>(extra);
  if (!e || e->e_type != PF_Event_DRAW) return PF_Err_NONE;
  const A_long index = e->effect_win.index;
  if (index != ma2::kParamStatus && index != ma2::kParamResults) return PF_Err_NONE;
  captureIdentity(in);  // section B: identifiers, disposed before the draw
  try {
    const Options drawn = drawOptions(in);
    if (drawn.analysisExplicit) {
      SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
      if (hs) writeLastExplicit(hs.get(), static_cast<PF_Handle>(in->sequence_data), static_cast<std::int32_t>(drawn.analysisChoice));
    }
    refreshAnalysisVisibility(in, drawn);  // the Analysis rows follow the effective mode
  } catch (const std::exception&) {
    // Visibility keeps its last state; the row is still drawn.
  }
  try {
    const SurfaceText t = surfaceText(in);
    drawSurfaceText(in, e, index == ma2::kParamStatus ? t.status : t.results, index==ma2::kParamStatus ? &t.mapping : nullptr);
    e->evt_out_flags |= PF_EO_HANDLED_EVENT;
  } catch (const std::exception& ex) {
    try {
      drawSurfaceText(in, e, std::string("Motion Align 2: ") + ex.what());
      e->evt_out_flags |= PF_EO_HANDLED_EVENT;
    } catch (...) {
    }
  } catch (...) {
  }
  return PF_Err_NONE;
}

// ======================================================================================================================
// D. Analyse (UI thread)
// ======================================================================================================================
// Progress dialog with Cancel (PFAppSuite6). Created, pumped and disposed on the UI thread only.
class AnalyzeProgress {
 public:
  explicit AnalyzeProgress(PF_InData* in) : in_(in), app_(in->pica_basicP, kPFAppSuite, kPFAppSuiteVersion6) {
    last_ = std::chrono::steady_clock::now();
    if (!dock::active && !create("Motion Align 2: preparing Analyse")) diag("progress dialog unavailable; falling back to PF_PROGRESS / PF_ABORT");
    update(true);
  }
  ~AnalyzeProgress() {
    if (dlg_) app_->PF_DisposeAppProgressDialog(dlg_);
  }
  AnalyzeProgress(const AnalyzeProgress&) = delete;
  AnalyzeProgress& operator=(const AnalyzeProgress&) = delete;

  // Completed work units out of `total`. Returns true once the user has asked to cancel (sticky).
  bool pump(std::uint64_t done, std::uint64_t total, bool force = false) {
    total_ = std::max<std::uint64_t>(total, 1);
    done_ = std::max(done_, std::min(done, total_));
    update(force);
    return cancelled_;
  }
  bool cancelled() const { return cancelled_; }
  void finish() {
    done_ = total_;
    update(true);
  }
  // Force a dialog update on this thread with the latest progress and return the raw suite result.
  // PF_Interrupt_CANCEL is the user's Cancel (also latched into cancelled()); any other non-NONE result is a
  // genuine dialog failure the caller must report by name. Only the analyse entry thread calls this (the
  // engine callerCheckpoint and the publication callbacks); solver threads never pump the dialog.
  PF_Err poll(std::uint64_t done, std::uint64_t total) {
    total_ = std::max<std::uint64_t>(total, 1);
    done_ = std::max(done_, std::min(done, total_));
    last_ = std::chrono::steady_clock::now();  // checkpoints run at stage boundaries: never throttled
    const A_long tl = static_cast<A_long>(std::min<std::uint64_t>(total_, 1000000000u));
    const A_long dl = static_cast<A_long>(std::min<std::uint64_t>(done_, static_cast<std::uint64_t>(tl)));
    if (dock::active) {
      cancelled_=cancelled_ || dock::progress(done_,total_);
      return cancelled_?PF_Interrupt_CANCEL:PF_Err_NONE;
    }
    if (dlg_) {
      const PF_Err r = app_->PF_AppProgressDialogUpdate(dlg_, dl, tl);
      if (r == PF_Interrupt_CANCEL) cancelled_ = true;
      return r;
    }
    // No dialog suite: keep the frozen PF_PROGRESS / PF_ABORT fallback (either refusal is a cancellation).
    if (PF_PROGRESS(in_, dl, tl) != PF_Err_NONE || PF_ABORT(in_) != PF_Err_NONE) {
      cancelled_ = true;
      return PF_Interrupt_CANCEL;
    }
    return PF_Err_NONE;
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
  void update(bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (!force && now - last_ < std::chrono::milliseconds(100)) return;
    last_ = now;
    const A_long tl = static_cast<A_long>(std::min<std::uint64_t>(total_, 1000000000u));
    const A_long dl = static_cast<A_long>(std::min<std::uint64_t>(done_, static_cast<std::uint64_t>(tl)));
    if (dock::active) { cancelled_=cancelled_ || dock::progress(done_,total_); return; }
    if (dlg_) {
      if (app_->PF_AppProgressDialogUpdate(dlg_, dl, tl) == PF_Interrupt_CANCEL) cancelled_ = true;
    } else {
      if (PF_PROGRESS(in_, dl, tl) != PF_Err_NONE || PF_ABORT(in_) != PF_Err_NONE) cancelled_ = true;
    }
  }

  PF_InData* in_;
  SuiteRef<PFAppSuite6> app_;
  PF_AppProgressDialogP dlg_ = nullptr;
  std::chrono::steady_clock::time_point last_;
  std::uint64_t total_ = 1, done_ = 0;
  bool cancelled_ = false;
};

// The resolved frame model of one role. "target" is the picker layer; "source" is this effect's own layer.
// Only fractional Follow needs unmodified, directly addressable movie samples.
std::filesystem::path directMovie(SPBasicSuite* basic, AEGP_LayerH layer,
                                  const AEGP_FootageSuite5* fot, AEGP_FootageH fh) {
  SuiteRef<AEGP_MemorySuite1> memory(basic,kAEGPMemorySuite,kAEGPMemorySuiteVersion1);
  SuiteRef<AEGP_MaskSuite6> masks(basic,kAEGPMaskSuite,kAEGPMaskSuiteVersion6);
  SuiteRef<AEGP_EffectSuite5> effects(basic,kAEGPEffectSuite,kAEGPEffectSuiteVersion5);
  if (!memory || !masks || !effects) refuse("Follow RIFE cannot verify direct Source footage.");
  A_long count=0, perFrame=0, maskCount=0, effectCount=0;
  ck(fot->AEGP_GetFootageNumFiles(fh,&count,&perFrame),"AEGP_GetFootageNumFiles");
  ck(masks->AEGP_GetLayerNumMasks(layer,&maskCount),"AEGP_GetLayerNumMasks");
  ck(effects->AEGP_GetLayerNumEffects(layer,&effectCount),"AEGP_GetLayerNumEffects");
  // The only other effect allowed is the paired Retimer directly above Motion Align 2 while it is disabled
  // (Analyse disables it for the capture).
  bool pairedRetimer=false;
  if (effectCount==2) {
    const auto probe=[&](A_long i, std::string& name, bool& active) {
      AEGP_EffectRefH eh=nullptr;
      ck(effects->AEGP_GetLayerEffectByIndex(g_pluginId,layer,i,&eh),"AEGP_GetLayerEffectByIndex");
      if (!eh) refuse("an applied effect could not be identified");
      AEGP_InstalledEffectKey key=AEGP_InstalledEffectKey_NONE;
      AEGP_EffectFlags flags=AEGP_EffectFlags_NONE;
      A_char n[AEGP_MAX_EFFECT_MATCH_NAME_SIZE]={};
      const A_Err e1=effects->AEGP_GetInstalledKeyFromLayerEffect(eh,&key);
      const A_Err e2=e1==A_Err_NONE?effects->AEGP_GetEffectMatchName(key,n):e1;
      const A_Err e3=e2==A_Err_NONE?effects->AEGP_GetEffectFlags(eh,&flags):e2;
      effects->AEGP_DisposeEffect(eh);
      ck(e3,"Read applied effect");
      name=n;
      active=(flags&AEGP_EffectFlags_ACTIVE)!=0;
    };
    std::string n0,n1;
    bool a0=false,a1=false;
    probe(0,n0,a0);
    probe(1,n1,a1);
    pairedRetimer=n0=="Shiftloom RIFE Retimer" && !a0 && n1==ma2::kMatchName;
  }
  if (count!=1 || perFrame!=1 || maskCount!=0 || (effectCount!=1 && !pairedRetimer))
    refuse("Follow RIFE needs one movie on Source with no masks or other effects.");
  AEGP_MemHandle handle=nullptr;
  ck(fot->AEGP_GetFootagePath(fh,0,AEGP_FOOTAGE_MAIN_FILE_INDEX,&handle),"AEGP_GetFootagePath");
  if (!handle) refuse("Follow RIFE cannot identify the Source movie.");
  struct PathGuard {
    const AEGP_MemorySuite1* memory;
    AEGP_MemHandle handle;
    bool locked=false;
    ~PathGuard(){
      if(locked) memory->AEGP_UnlockMemHandle(handle);
      memory->AEGP_FreeMemHandle(handle);
    }
  } guard{memory.get(),handle};
  AEGP_MemSize size=0;
  ck(memory->AEGP_GetMemHandleSize(handle,&size),"AEGP_GetMemHandleSize");
  if (!size || size>65536 || size%sizeof(A_UTF16Char)) refuse("Invalid Source movie path length.");
  void* data=nullptr;
  ck(memory->AEGP_LockMemHandle(handle,&data),"AEGP_LockMemHandle");
  guard.locked=true;
  if (!data) refuse("Missing Source movie path.");
  auto* start=static_cast<const A_UTF16Char*>(data);
  auto* end=start+size/sizeof(A_UTF16Char);
  auto* z=std::find(start,end,A_UTF16Char{});
  if (z==start || z==end) refuse("Invalid Source movie path.");
  const std::filesystem::path path(std::wstring(start,z));
  std::error_code ec;
  if (!path.is_absolute() || !std::filesystem::is_regular_file(path,ec) || ec)
    refuse("Source movie unavailable.");
  const auto canonicalPath = std::filesystem::canonical(path,ec);
  if (ec) refuse("Cannot resolve the Source movie path.");
  return canonicalPath;
}

struct RoleTime {
  std::filesystem::path movie;
  A_long footageId=0;
  bool precomp=false;
  std::string name;
  AEGP_LayerH layer = nullptr;
  AEGP_CompH comp = nullptr;
  std::int64_t layerId = 0, compItemId = 0;
  std::int64_t width = 0, height = 0;
  Q fd, par, inPt, dur, rate;
  std::int64_t k0 = 0, n = 0;
  std::vector<Q> te;             // layer-local time of each native frame k0..k0+n-1
  std::vector<A_Time> compTime;  // composition placement for mapping and export
};

Q captureTime(const RoleTime& r, std::int64_t i) {
  const Q nominal = qMul(qFromInt(r.k0 + i), r.fd);
  return qLess(nominal, r.inPt) ? r.inPt : nominal;
}

// Resolves one role's layer into its exact native frame model. Anything ambiguous or unsupported is refused with the reason.
RoleTime resolveRole(SPBasicSuite* basic, AEGP_LayerH layer, const std::string& name, bool direct=false) {
  SuiteRef<AEGP_LayerSuite9> lay(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  SuiteRef<AEGP_CompSuite13> cmp(basic, kAEGPCompSuite, kAEGPCompSuiteVersion13);
  SuiteRef<AEGP_ItemSuite9> itm(basic, kAEGPItemSuite, kAEGPItemSuiteVersion9);
  SuiteRef<AEGP_FootageSuite5> fot(basic, kAEGPFootageSuite, kAEGPFootageSuiteVersion5);
  if (!lay || !cmp || !itm || !fot) refuse("the AEGP layer, comp, item or footage suites are unavailable");
  const std::string L = name == "target" ? "Target" : "Source";
  RoleTime g;
  g.name = name;
  g.layer = layer;
  AEGP_LayerIDVal lid = 0;
  ck(lay->AEGP_GetLayerID(layer, &lid), "AEGP_GetLayerID");
  g.layerId = lid;
  ck(lay->AEGP_GetLayerParentComp(layer, &g.comp), "AEGP_GetLayerParentComp");
  {
    AEGP_ItemH ci = nullptr;
    A_long cidv = 0;
    ck(cmp->AEGP_GetItemFromComp(g.comp, &ci), "AEGP_GetItemFromComp");
    ck(itm->AEGP_GetItemID(ci, &cidv), "AEGP_GetItemID(comp)");
    g.compItemId = cidv;
  }
  AEGP_LayerFlags flags = 0;
  ck(lay->AEGP_GetLayerFlags(layer, &flags), "AEGP_GetLayerFlags");
  if (flags & AEGP_LayerFlag_TIME_REMAPPING) refuse(L + " layer uses time remapping; the frame mapping would be ambiguous (unsupported)");
  if (flags & (AEGP_LayerFlag_FRAME_BLENDING | AEGP_LayerFlag_ADVANCED_FRAME_BLENDING)) refuse(L + " layer uses frame blending (unsupported)");
  if (flags & AEGP_LayerFlag_COLLAPSE) refuse(L + " layer is collapsed / continuously rasterized (unsupported)");
  if (flags & (AEGP_LayerFlag_ADJUSTMENT_LAYER | AEGP_LayerFlag_NULL_LAYER)) refuse(L + " layer is an adjustment or null layer and has no source frames");

  A_Ratio stretch;
  ck(lay->AEGP_GetLayerStretch(layer, &stretch), "AEGP_GetLayerStretch");
  if (stretch.num != stretch.den) refuse(L + " layer is time-stretched; only 100% stretch is supported");

  AEGP_ItemH item = nullptr;
  ck(lay->AEGP_GetLayerSourceItem(layer, &item), "AEGP_GetLayerSourceItem");
  if (!item) refuse(L + " layer has no source item (solid, text, shape or camera layers are unsupported)");
  AEGP_ItemType it = AEGP_ItemType_NONE;
  ck(itm->AEGP_GetItemType(item, &it), "AEGP_GetItemType");
  if (it != AEGP_ItemType_FOOTAGE && it != AEGP_ItemType_COMP) refuse(L + " layer source is neither footage nor a composition");
  A_long iw = 0, ih = 0;
  ck(itm->AEGP_GetItemDimensions(item, &iw, &ih), "AEGP_GetItemDimensions");
  if (iw < 8 || ih < 8) refuse(L + " source is too small to analyse");
  g.width = iw;
  g.height = ih;
  A_Ratio par;
  ck(itm->AEGP_GetItemPixelAspectRatio(item, &par), "AEGP_GetItemPixelAspectRatio");
  if (par.num <= 0 || par.den == 0) refuse(L + " source reports an invalid pixel aspect ratio");
  g.par = qMake(par.num, static_cast<std::int64_t>(par.den));
  A_Time dur;
  ck(itm->AEGP_GetItemDuration(item, &dur), "AEGP_GetItemDuration");
  const Q itemDur = qFromTime(dur);

  Q contentEnd = itemDur;
  if (it == AEGP_ItemType_FOOTAGE) {
    AEGP_ItemFlags iflags = 0;
    ck(itm->AEGP_GetItemFlags(item, &iflags), "AEGP_GetItemFlags");
    if (iflags & (AEGP_ItemFlag_MISSING | AEGP_ItemFlag_MISSING_PROXY)) refuse(L + " footage is missing");
    if (iflags & AEGP_ItemFlag_USING_PROXY) refuse(L + " footage is displaying its proxy (unsupported)");
    if (!(iflags & AEGP_ItemFlag_HAS_VIDEO)) refuse(L + " footage has no video");
    if (iflags & AEGP_ItemFlag_STILL) refuse(L + " footage is a still image; a frame sequence is required");
    AEGP_FootageH fh = nullptr;
    ck(fot->AEGP_GetMainFootageFromItem(item, &fh), "AEGP_GetMainFootageFromItem");
    AEGP_FootageSignature sig = AEGP_FootageSignature_NONE;
    ck(fot->AEGP_GetFootageSignature(fh, &sig), "AEGP_GetFootageSignature");
    if (sig == AEGP_FootageSignature_SOLID || sig == AEGP_FootageSignature_MISSING) refuse(L + " footage is a solid or placeholder");
    AEGP_FootageInterp fi;
    std::memset(&fi, 0, sizeof fi);
    ck(fot->AEGP_GetFootageInterpretation(item, FALSE, &fi), "AEGP_GetFootageInterpretation");
    if (direct) {
      if (fi.il.type!=FIEL_Type_FRAME_RENDERED || (fi.conform_fpsF!=0 && fi.conform_fpsF!=fi.native_fpsF))
        refuse("Follow RIFE needs progressive footage at its native rate.");
      g.movie=directMovie(basic,layer,fot.get(),fh);
      ck(itm->AEGP_GetItemID(item,&g.footageId),"AEGP_GetItemID(Source)");
    }
    if (fi.pd != AEGP_PulldownPhase_NO_PULLDOWN) refuse(L + " footage has a pulldown interpretation (unsupported)");
    if (fi.loop.loops != 1) refuse(L + " footage is looped in its interpretation (unsupported)");
    Q fps;
    const double selRate = (fi.conform_fpsF == 0.0) ? fi.native_fpsF : fi.conform_fpsF;
    if (!exactRate(selRate, fps)) refuse(L + " footage frame rate is not an exact rational (ambiguous frame times)");
    g.rate = fps;
    g.fd = qDiv(qFromInt(1), fps);
  } else {
    AEGP_CompH ch = nullptr;
    ck(cmp->AEGP_GetCompFromItem(item, &ch), "AEGP_GetCompFromItem");
    A_Time fdur;
    ck(cmp->AEGP_GetCompFrameDuration(ch, &fdur), "AEGP_GetCompFrameDuration");
    g.fd = qFromTime(fdur);
    if (g.fd.n <= 0) refuse(L + " composition reports an invalid frame duration");
    g.rate = qDiv(qFromInt(1), g.fd);
    g.precomp = true;
    ck(itm->AEGP_GetItemID(item,&g.footageId),"AEGP_GetItemID(precomp)");
    // A longer, native-rate container gives AE room to render the full Target.
    // Exclude the transparent tail of a single source layer from the donor grid.
    // Read nested remaps at the precomp's evaluated times, never raw file times.
    if (name == "source") {
      A_long count = 0;
      ck(lay->AEGP_GetCompNumLayers(ch, &count), "AEGP_GetCompNumLayers");
      if (count == 1) {
        AEGP_LayerH inner = nullptr;
        ck(lay->AEGP_GetCompLayerByIndex(ch, 0, &inner), "AEGP_GetCompLayerByIndex");
        A_Time begin{}, length{};
        ck(lay->AEGP_GetLayerInPoint(inner, AEGP_LTimeMode_CompTime, &begin), "Source precomp in-point");
        ck(lay->AEGP_GetLayerDuration(inner, AEGP_LTimeMode_CompTime, &length), "Source precomp duration");
        const auto end = qAdd(qFromTime(begin), qFromTime(length));
        if (qLess(end, contentEnd)) contentEnd = end;
      }
    }
  }

  A_Time t;
  ck(lay->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_LayerTime, &t), "AEGP_GetLayerInPoint");
  g.inPt = qFromTime(t);
  ck(lay->AEGP_GetLayerDuration(layer, AEGP_LTimeMode_LayerTime, &t), "AEGP_GetLayerDuration");
  g.dur = qFromTime(t);
  if (g.inPt.n < 0) refuse(L + " layer starts before its source begins (negative source time)");
  if (qSub(qAdd(g.inPt, g.dur), itemDur).n > 0) refuse(L + " layer extends past the end of its source (frames would be held or looped)");
  auto donorEnd = qAdd(g.inPt, g.dur);
  if (qLess(contentEnd, donorEnd)) donorEnd = contentEnd;
  const std::int64_t k0 = qFloor(qDiv(g.inPt, g.fd)), kEnd = qCeil(qDiv(donorEnd, g.fd));
  if (kEnd - k0 < 2) refuse(L + " layer has fewer than two frames");
  if (direct && !g.precomp && (g.movie.empty() || qSub(g.inPt,qMul(qFromInt(k0),g.fd)).n!=0))
    refuse("Follow RIFE requires a direct movie starting on a native frame.");
  g.k0 = k0;
  g.n = kEnd - k0;
  for (std::int64_t i = 0; i < g.n; ++i) {
    const Q te = captureTime(g, i);
    g.te.push_back(te);
    A_Time layerT = qToTime(te), compT;
    ck(lay->AEGP_ConvertLayerToCompTime(layer, &layerT, &compT), "AEGP_ConvertLayerToCompTime");
    g.compTime.push_back(compT);
  }
  return g;
}

// Maps a native frame ordinal of a role to its index, refusing anything outside the analysed range.
std::int64_t frameIndex(const RoleTime& r, std::int64_t ordinal) {
  const std::int64_t i = ordinal - r.k0;
  if (i < 0 || i >= r.n) refuse(r.name + " frame " + std::to_string(ordinal) + " is outside the analysed range");
  return i;
}

// Full capture identity of one role: every field the published manifest, the recipes and the frame reads depend on,
// except the host handles (a re-resolved layer may carry a different handle object for the same layer). Two
// resolutions of the same live layer that differ in any field describe different inputs, even when every pixel is
// identical: layer IDs, comp item, dimensions, rates, in point, duration, frame count and every frame time are all
// part of the identity.
bool sameCapture(const RoleTime& a, const RoleTime& b) {
  if (a.precomp!=b.precomp || a.movie!=b.movie || a.footageId!=b.footageId) return false;
  if (a.layerId != b.layerId || a.compItemId != b.compItemId || a.width != b.width || a.height != b.height) return false;
  if (a.k0 != b.k0 || a.n != b.n) return false;
  const auto qSame = [](const Q& x, const Q& y) { return x.n == y.n && x.d == y.d; };
  if (!qSame(a.fd, b.fd) || !qSame(a.par, b.par) || !qSame(a.inPt, b.inPt) || !qSame(a.dur, b.dur) || !qSame(a.rate, b.rate))
    return false;
  if (a.te.size() != b.te.size() || a.compTime.size() != b.compTime.size()) return false;
  for (std::size_t i = 0; i < a.te.size(); ++i)
    if (!qSame(a.te[i], b.te[i])) return false;
  for (std::size_t i = 0; i < a.compTime.size(); ++i)
    if (a.compTime[i].value != b.compTime[i].value || a.compTime[i].scale != b.compTime[i].scale) return false;
  return true;
}

// The store's edit identity compared field by field (Edits carries no operator==).
bool sameEdits(const store::Edits& a, const store::Edits& b) {
  if (a.frames != b.frames || a.holdEnabled != b.holdEnabled || a.holdFrame != b.holdFrame) return false;
  if (a.markerStarts.size() != b.markerStarts.size() || a.pairs.size() != b.pairs.size()) return false;
  for (std::size_t i = 0; i < a.markerStarts.size(); ++i)
    if (a.markerStarts[i].num != b.markerStarts[i].num || a.markerStarts[i].den != b.markerStarts[i].den) return false;
  for (std::size_t i = 0; i < a.pairs.size(); ++i)
    if (a.pairs[i] != b.pairs[i]) return false;
  return true;
}

// The cycle-safe limit of the Target picker stream (SDK: re-query before each use) must positively evidence that the
// supported ALL_EFFECTS stage is cycle-free. The host returns the highest stage value that will not introduce a
// render cycle as one of the named sentinels or a 1-based effect index, and the sentinels carry no numeric ordering,
// so only a limit that names ALL_EFFECTS itself is positive evidence; the limit is never compared numerically.
// Any other result - a SOURCE or ONLY_MASKS sentinel, a bare effect index - is ambiguous or insufficient and
// refuses with the reason.
void requireCycleSafeAllEffects(const AEGP_StreamSuite7* streams, AEGP_StreamRefH targetStream, const char* when,
                                const char* role = "Target") {
  AEGP_LayerParamStage limit = AEGP_LayerParamStage_SOURCE;
  ck(streams->AEGP_GetStreamInputStageCycleSafeLimit(g_pluginId, targetStream, &limit),
     (std::string("AEGP_GetStreamInputStageCycleSafeLimit(") + role + ")").c_str());
  // This runs on every store cancellation check (about every 100 ms during Analyse), so log only when the value
  // changes for this call-site label. Runs on AE's main thread only, so a function-local map needs no lock.
  {
    static std::map<std::string, long> lastLoggedLimit;
    const std::string label = std::string(role) + " (" + when + ")";
    const long value = static_cast<long>(limit);
    const auto last = lastLoggedLimit.find(label);
    if (last == lastLoggedLimit.end() || last->second != value) {
      lastLoggedLimit[label] = value;
      diag(std::string(role) + " picker cycle-safe stage limit (" + when + "): " + std::to_string(value));
    }
  }
  if (limit != AEGP_LayerParamStage_ALL_EFFECTS)
    refuse(std::string("the ") + role + " layer's cycle-safe stage limit is " + std::to_string(static_cast<long>(limit)) +
           ", which does not name the \"All Effects\" stage as cycle-free; the stage sentinels carry no ordering, so no other "
           "limit is positive evidence that the " + role + "'s effect chain is render-cycle-free at \"All Effects\"");
}

// Suite 6 cannot inspect the Target render stage. Only use it when the
// source, masks and effects stages necessarily give the same pixels.
void requirePlainTarget(SPBasicSuite* basic, AEGP_LayerH target, const char* role = "Target") {
  SuiteRef<AEGP_MaskSuite6> masks(basic, kAEGPMaskSuite, kAEGPMaskSuiteVersion6);
  SuiteRef<AEGP_EffectSuite5> effects(basic, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
  SuiteRef<AEGP_LayerSuite9> layers(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  if (!masks || !effects || !layers) refuse("After Effects could not inspect the Target layer.");
  A_long maskCount = 0, effectCount = 0;
  A_Boolean matte = FALSE;
  ck(masks->AEGP_GetLayerNumMasks(target, &maskCount), "Count Target masks");
  ck(effects->AEGP_GetLayerNumEffects(target, &effectCount), "Count Target effects");
  ck(layers->AEGP_DoesLayerHaveTrackMatte(target, &matte), "Check Target track matte");
  if (maskCount || effectCount || matte)
    refuse(std::string("This After Effects version cannot verify the ") + role + " render stage. Choose a " + role +
           " without effects, masks or a track matte, or update After Effects.");
}

// ARGB worlds (top row first): 8/16 bpc are integer, 32 bpc is float. Output Picture is top-down, premultiplied.
std::size_t pixelBytes(AEGP_WorldType type) {
  if (type == AEGP_WorldType_8) return sizeof(PF_Pixel8);
  if (type == AEGP_WorldType_16) return sizeof(PF_Pixel16);
  if (type == AEGP_WorldType_32) return sizeof(PF_PixelFloat);
  refuse("unsupported pixel format");
}

void worldToPicture(AEGP_WorldType type, const void* base, std::int64_t rowbytes, std::uint32_t w, std::uint32_t h, perf::Picture& out) {
  if (!shiftloom::ae::validWorld(base, w, h, rowbytes, pixelBytes(type)))
    refuse("invalid input pixel buffer or row stride");
  out.width = w;
  out.height = h;
  out.formatWidth = w;
  out.formatHeight = h;
  out.originX = 0;
  out.originY = 0;
  out.alpha = perf::Alpha::Premultiplied;
  out.rgba.resize(static_cast<std::size_t>(w) * h * 4);  // every float is written below
  // One pixel is four lanes: ARGB in the host, RGBA here (SSE2, part of every x64 processor).
  const __m128i zero = _mm_setzero_si128();
  const __m128 white8 = _mm_set1_ps(255.0f), white16 = _mm_set1_ps(32768.0f);
  for (std::uint32_t y = 0; y < h; ++y) {
    const std::uint8_t* row = static_cast<const std::uint8_t*>(base) + static_cast<std::ptrdiff_t>(y) * rowbytes;
    float* o = out.rgba.data() + static_cast<std::size_t>(y) * w * 4;
    if (type == AEGP_WorldType_8) {
      for (std::uint32_t x = 0; x < w; ++x, o += 4) {
        int argb;
        std::memcpy(&argb, row + static_cast<std::size_t>(x) * 4, 4);
        const __m128i v = _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(argb), zero), zero);
        _mm_storeu_ps(o, _mm_div_ps(_mm_cvtepi32_ps(_mm_shuffle_epi32(v, _MM_SHUFFLE(0, 3, 2, 1))), white8));
      }
    } else if (type == AEGP_WorldType_16) {
      for (std::uint32_t x = 0; x < w; ++x, o += 4) {
        const __m128i v = _mm_unpacklo_epi16(
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(row + static_cast<std::size_t>(x) * 8)), zero);
        _mm_storeu_ps(o, _mm_div_ps(_mm_cvtepi32_ps(_mm_shuffle_epi32(v, _MM_SHUFFLE(0, 3, 2, 1))), white16));
      }
    } else {
      for (std::uint32_t x = 0; x < w; ++x, o += 4) {
        const __m128 v = _mm_loadu_ps(reinterpret_cast<const float*>(row + static_cast<std::size_t>(x) * 16));
        _mm_storeu_ps(o, _mm_shuffle_ps(v, v, _MM_SHUFFLE(0, 3, 2, 1)));
      }
    }
  }
}

// Store digest of one picture under its metadata: the store's own digest function is the single source of truth.
void feedPicture(store::FrameConsumer& consumer, const perf::Picture& picture) {
  if (!picture.wellFormed()) refuse("Incomplete frame for identity verification.");
  // Windows x64 RGBA floats are already little endian. Supply rows in
  // store order without allocating a second full-size picture.
  for (std::size_t y = picture.height; y-- > 0;) {
    const auto* row = picture.rgba.data() + y * picture.width * 4;
    consumer.pixels(reinterpret_cast<const std::uint8_t*>(row), picture.width);
  }
}

ma::FrameMeta frameMeta(const RoleTime& r, std::int64_t ordinal) {
  ma::FrameMeta m;
  m.role = r.name;
  m.frame = ordinal;
  m.rangeFirst = r.k0;
  m.rangeLast = r.k0 + r.n - 1;
  const Q t = r.te[static_cast<std::size_t>(frameIndex(r, ordinal))];
  m.time = ma::Rational{t.n, t.d};
  m.timeOrigin = ma::Rational{0, 1};
  m.fps = ma::Rational{r.rate.n, r.rate.d};
  m.par = ma::Rational{r.par.n, r.par.d};
  m.view = "main";
  m.proxy[0] = ma::Rational{1, 1};
  m.proxy[1] = ma::Rational{1, 1};
  m.format[0] = 0;
  m.format[1] = 0;
  m.format[2] = r.width;
  m.format[3] = r.height;
  m.bbox[0] = 0;
  m.bbox[1] = 0;
  m.bbox[2] = r.width;
  m.bbox[3] = r.height;
  m.channels = "RGBA";
  return m;
}

store::Role storeRole(perf::Role r) {
  return r == perf::Role::Target ? store::Role::Target : r == perf::Role::Mask ? store::Role::Mask : store::Role::Source;
}

// Custom Mask (R4 C7/C8, corrections D6). The mask layer is an ANALYSIS input only: it is checked out per Target comp tick
// through the same NewFromLayer receipt as the Target (stage Effects & Masks), placed on the canvas by its own layer
// transform, and never named in any output's required keys, so a mask edit can never break playback. One mask row per
// Target row (frame = tick ordinal). A tick outside the mask layer's comp span is a transparent frame: no checkout.
struct MaskRole {
  AEGP_LayerIDVal layerId = AEGP_LayerIDVal_NONE;
  std::int32_t stage = 0;     // the picker stage the binding was read at (always Effects & Masks when analysing)
  RoleTime native;            // name "mask": layer, width, height, par; te = mask layer time of every Target tick
  std::vector<char> visible;  // per tick: inside the mask layer's comp span
};

// The identity digest of one native mask receipt. The store's digestInput cannot carry an AE mask (its Mask role is the
// Nuke float alpha plane), so the AE mask has its own receipt digest and never enters the store's input keys.
ma::Digest digestMaskPicture(const MaskRole& mask, std::int64_t frame, const perf::Picture& picture) {
  ma::Sha256 hash;
  std::ostringstream head;
  head << "shiftloom.ae.mask-receipt v1\nlayer=" << mask.layerId << "\nstage=" << mask.stage << "\nframe=" << frame
       << "\nsize=" << picture.width << "x" << picture.height << "\nformat=" << picture.formatWidth << "x"
       << picture.formatHeight << "\nalpha=" << static_cast<int>(picture.alpha) << "\n";
  const std::string text = head.str();
  hash.update(text.data(), text.size());
  if (!picture.rgba.empty()) hash.update(picture.rgba.data(), picture.rgba.size() * sizeof(float));
  return hash.finish();
}

ma::Digest digestPicture(const store::InputKey& key, const ma::FrameMeta& meta, const perf::Picture& picture) {
  store::InputReader reader = [&](const store::InputKey&, store::FrameConsumer& c) {
    c.image(meta);
    feedPicture(c, picture);
  };
  return store::digestInput(key, reader);
}

// Ordering for the digest maps.
struct KeyLess {
  bool operator()(const store::InputKey& a, const store::InputKey& b) const {
    if (a.role != b.role) return a.role < b.role;
    if (a.frame != b.frame) return a.frame < b.frame;
    return a.view < b.view;
  }
};

// The engine's identity: at Analyse it records every full frame; at render it verifies against the saved digests and metadata.
class AeIdentity : public perf::InputIdentity {
 public:
  AeIdentity(const RoleTime& target, const RoleTime& source, const MaskRole* mask = nullptr)
      : target_(target), source_(source), mask_(mask) {}
  bool recordsAside() const override { return true; }  // digests only, no host call
  // Role::Mask receipts live in their own per-tick map: never in the store's keys, never in the Source key space.
  std::map<std::int64_t, ma::Digest> maskExpected;
  // RIFE checks its donors against the first analysis read. Smart Render
  // initializes the same tables from the published record instead.
  std::map<store::InputKey, ma::Digest, KeyLess> expected;
  std::map<store::InputKey, ma::FrameMeta, KeyLess> metas;
  bool record(perf::Role role, std::int64_t frame, const perf::Picture& picture, std::string& error) override {
    try {
      if (role == perf::Role::Mask) {
        if (!mask_) {
          error = "internal: the mask layer is not bound";
          return false;
        }
        const ma::Digest digest = digestMaskPicture(*mask_, frame, picture);
        const auto it = maskExpected.find(frame);
        if (it != maskExpected.end() && it->second != digest) {
          error = "mask frame " + std::to_string(frame) + " evaluated differently on a repeated read";
          return false;
        }
        maskExpected.emplace(frame, digest);
        return true;
      }
      store::InputKey key;
      key.role = storeRole(role);
      key.frame = frame;
      key.view = "main";
      const RoleTime& r = role == perf::Role::Target ? target_ : source_;
      const auto meta = frameMeta(r, frame);
      const ma::Digest digest = digestPicture(key, meta, picture);
      // The first digest of a key stands. A repeated read of the same key that evaluates different pixels refuses
      // the analysis instead of silently replacing the recorded input, so the publication certifies the pixels the
      // analysis actually used; an identical repeat changes nothing.
      const auto it = expected.find(key);
      if (it != expected.end()) {
        if (it->second != digest) {
          error = r.name + " frame " + std::to_string(frame) + " evaluated differently on a repeated read";
          return false;
        }
        return true;
      }
      expected.emplace(key, digest);
      metas.emplace(key, meta);
      return true;
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }
  bool verify(perf::Role role, std::int64_t frame, const perf::Picture& picture) override {
    if (role == perf::Role::Mask) {
      const auto it = maskExpected.find(frame);
      return mask_ && it != maskExpected.end() && digestMaskPicture(*mask_, frame, picture) == it->second;
    }
    store::InputKey key;
    key.role = storeRole(role);
    key.frame = frame;
    key.view = "main";
    const auto ex = expected.find(key);
    if (ex == expected.end()) return false;
    const auto mt = metas.find(key);
    if (mt == metas.end()) return false;
    return digestPicture(key, mt->second, picture) == ex->second;
  }

 private:
  const RoleTime& target_;
  const RoleTime& source_;
  const MaskRole* mask_;
};

// Analysis writes samples straight to this job's private staging directory.
// Render receives only the verified payloads referenced by its own row.
class SampleSlots : public perf::SlotStore {
 public:
  explicit SampleSlots(store::PublishJob* job = nullptr) : job_(job) {}
  bool reserve(std::uint64_t bytes, std::string& error) override {
    std::uintmax_t available = 0;
    if (!job_ || !job_->availablePayloadBytes(available)) {
      error = "unavailable";
      return false;
    }
    if (available >= bytes) return true;
    error = "insufficient";
    return false;
  }
  bool put(std::uint32_t slot, const std::uint8_t* bytes, std::size_t size, std::string& error) override {
    if (!job_) {
      error = "read-only render";
      return false;
    }
    try {
      job_->addPayload("slot-" + std::to_string(slot) + ".rgba", bytes, size);
      return true;
    } catch (const store::StoreError& e) {
      error = e.what();
      return false;
    }
  }
  void load(std::uint32_t slot, std::vector<std::uint8_t>&& data) {
    if (!slots_.emplace(slot, std::move(data)).second) refuse("duplicate saved sample");
  }
  bool get(std::uint32_t slot, std::vector<std::uint8_t>& bytes, std::string& error) override {
    const auto it = slots_.find(slot);
    if (it == slots_.end()) {
      error = "missing";
      return false;
    }
    bytes = it->second;
    return true;
  }
 private:
  store::PublishJob* job_;
  std::map<std::uint32_t, std::vector<std::uint8_t>> slots_;
};

// Reads one native frame of a role through the AEGP render chain. Receipts are checked in on every path. UI thread only.
// Request project precision for both roles. Hash the same precision
// during analysis and the independent publication pass, without rounding it.
struct ProjectPrecision {
  AEGP_ProjectH project;
  AEGP_WorldType world;
};

ProjectPrecision projectPrecision(SPBasicSuite* basic) {
  SuiteRef<AEGP_ProjSuite6> suite(basic, kAEGPProjSuite, kAEGPProjSuiteVersion6);
  if (!suite) refuse("the project suite is unavailable");
  A_long count = 0;
  ck(suite->AEGP_GetNumProjects(&count), "AEGP_GetNumProjects");
  if (count != 1) refuse("Analyse requires one open project");
  AEGP_ProjectH project = nullptr;
  ck(suite->AEGP_GetProjectByIndex(0, &project), "AEGP_GetProjectByIndex");
  if (!project) refuse("the current project is unavailable");
  AEGP_ProjBitDepth depth = AEGP_ProjBitDepth_NUM_VALID_DEPTHS;
  ck(suite->AEGP_GetProjectBitDepth(project, &depth), "AEGP_GetProjectBitDepth");
  switch (depth) {
    case AEGP_ProjBitDepth_8: return {project, AEGP_WorldType_8};
    case AEGP_ProjBitDepth_16: return {project, AEGP_WorldType_16};
    case AEGP_ProjBitDepth_32: return {project, AEGP_WorldType_32};
    default: refuse("unsupported project bit depth");
  }
}

class AeFrameReader : public perf::FrameReader {
 public:
  std::uint64_t followLimit=0;
  const MaskRole* mask = nullptr;  // Custom Mask only: Role::Mask reads go through this layer
  AeFrameReader(SPBasicSuite* basic, const RoleTime& target, const RoleTime& source, AEGP_EffectRefH effect, AEGP_WorldType precision, AnalyzeProgress& progress,
                std::atomic<bool>& cancelFlag, std::atomic<std::uint64_t>& done, std::uint64_t total)
      : basic_(basic), target_(target), source_(source), effect_(effect), precision_(precision), progress_(progress), cancelFlag_(cancelFlag), done_(done), total_(total) {}

  bool read(perf::Role role, std::int64_t frame, perf::Picture& out, std::string& error) override {
    try {
      const bool isMask = role == perf::Role::Mask;
      if (isMask && !mask) refuse("internal: the mask layer is not bound");
      const RoleTime& r = isMask ? mask->native : role == perf::Role::Target ? target_ : source_;
      // The mask rows are the Target comp ticks: the engine addresses them by tick ordinal like the Target rows.
      const std::int64_t i = isMask ? frame - target_.k0 : frameIndex(r, frame);
      if (isMask && (i < 0 || i >= target_.n || static_cast<std::size_t>(i) >= mask->native.te.size()))
        refuse("mask frame " + std::to_string(frame) + " is outside the analysed range");
      if (progress_.pump(done_.load(), total_)) {
        cancelFlag_.store(true);
        error = "cancelled";
        return false;
      }
      if (isMask && !mask->visible[static_cast<std::size_t>(i)]) {
        // Outside the mask layer's span: a transparent frame, exactly what the comp shows there.
        out = perf::Picture{};
        out.width = out.formatWidth = static_cast<std::uint32_t>(r.width);
        out.height = out.formatHeight = static_cast<std::uint32_t>(r.height);
        out.alpha = perf::Alpha::Premultiplied;
        out.rgba.assign(static_cast<std::size_t>(r.width) * static_cast<std::size_t>(r.height) * 4, 0.0f);
        return true;
      }
      SuiteRef<AEGP_RenderSuite5> render(basic_, kAEGPRenderSuite, kAEGPRenderSuiteVersion5);
      SuiteRef<AEGP_LayerRenderOptionsSuite2> opts(basic_, kAEGPLayerRenderOptionsSuite, kAEGPLayerRenderOptionsSuiteVersion2);
      SuiteRef<AEGP_WorldSuite3> world(basic_, kAEGPWorldSuite, kAEGPWorldSuiteVersion3);
      if (!render || !opts || !world) refuse("the AEGP render suites are unavailable in this After Effects build");

      AEGP_LayerRenderOptionsH options = nullptr;
      if (isMask) {
        ck(opts->AEGP_NewFromLayer(g_pluginId, mask->native.layer, &options), "AEGP_NewFromLayer(mask)");
      } else if (role == perf::Role::Target) {
        ck(opts->AEGP_NewFromLayer(g_pluginId, target_.layer, &options), "AEGP_NewFromLayer(Target)");
      } else {
        ck(opts->AEGP_NewFromUpstreamOfEffect(g_pluginId, effect_, &options), "AEGP_NewFromUpstreamOfEffect(Source)");
      }
      struct OptsGuard {
        const AEGP_LayerRenderOptionsSuite2* s;
        AEGP_LayerRenderOptionsH h;
        ~OptsGuard() {
          if (h) s->AEGP_Dispose(h);
        }
      } optsGuard{opts.get(), options};

      // Both layer render options use layer time. For a trimmed Target the
      // composition tick can precede the actual sample by many frames.
      ck(opts->AEGP_SetTime(options, qToTime(r.te[static_cast<std::size_t>(i)])), "AEGP_SetTime");
      ck(opts->AEGP_SetTimeStep(options, qToTime(isMask ? target_.fd : r.fd)), "AEGP_SetTimeStep");
      ck(opts->AEGP_SetWorldType(options, precision_), "AEGP_SetWorldType");
      ck(opts->AEGP_SetDownsampleFactor(options, 1, 1), "AEGP_SetDownsampleFactor");

      AEGP_FrameReceiptH receipt = nullptr;
      const bool traceRead = role == perf::Role::Source && !isMask;
      if (traceRead) diag("Source checkout begin: frame " + std::to_string(frame) + (firstSourceRead_ ? " (first)" : ""));
      ck(render->AEGP_RenderAndCheckoutLayerFrame(options, nullptr, nullptr, &receipt), "AEGP_RenderAndCheckoutLayerFrame");
      if (traceRead) { diag("Source checkout end: frame " + std::to_string(frame)); firstSourceRead_ = false; }
      struct ReceiptGuard {
        const AEGP_RenderSuite5* s;
        AEGP_FrameReceiptH h;
        ~ReceiptGuard() {
          if (h) s->AEGP_CheckinFrame(h);
        }
      } receiptGuard{render.get(), receipt};
      AEGP_WorldH worldH = nullptr;
      ck(render->AEGP_GetReceiptWorld(receipt, &worldH), "AEGP_GetReceiptWorld");
      AEGP_WorldType type = AEGP_WorldType_8;
      ck(world->AEGP_GetType(worldH, &type), "AEGP_GetType(world)");
      if (type != precision_)
        refuse(r.name + " frame " + std::to_string(frame) + " returned a different pixel depth from the project");
      A_long wl = 0, hl = 0;
      ck(world->AEGP_GetSize(worldH, &wl, &hl), "AEGP_GetSize(world)");
      if (static_cast<std::int64_t>(wl) != r.width || static_cast<std::int64_t>(hl) != r.height)
        refuse(r.name + " frame " + std::to_string(frame) + " is " + std::to_string(wl) + "x" + std::to_string(hl) +
               " but the analysed native layer is " + std::to_string(r.width) + "x" + std::to_string(r.height) +
               "; reduced resolution or cropped regions are unsupported");
      A_u_long rowbytes = 0;
      ck(world->AEGP_GetRowBytes(worldH, &rowbytes), "AEGP_GetRowBytes");
      void* base = nullptr;
      if (type == AEGP_WorldType_8) {
        PF_Pixel8* p = nullptr;
        ck(world->AEGP_GetBaseAddr8(worldH, &p), "AEGP_GetBaseAddr8");
        base = p;
      } else if (type == AEGP_WorldType_16) {
        PF_Pixel16* p = nullptr;
        ck(world->AEGP_GetBaseAddr16(worldH, &p), "AEGP_GetBaseAddr16");
        base = p;
      } else {
        PF_PixelFloat* p = nullptr;
        ck(world->AEGP_GetBaseAddr32(worldH, &p), "AEGP_GetBaseAddr32");
        base = p;
      }
      if (!base) refuse(r.name + " frame " + std::to_string(frame) + " has no pixels from the host");
      if (followLimit) {
        const auto pixels=std::uint64_t(wl)*hl;
        const auto padded=std::uint64_t(rowbytes)*hl;
        const auto overhead=(64ull<<20)+65536ull*(target_.n+source_.n);
        if (pixels>16777216 || padded>followLimit || overhead+80*pixels>followLimit-padded)
          refuse("The Follow Performance frame exceeds the memory budget.");
      }
      worldToPicture(type, base, static_cast<std::uint32_t>(rowbytes), static_cast<std::uint32_t>(wl), static_cast<std::uint32_t>(hl), out);
      return true;
    } catch (const Refusal& r) {
      error = r.what();
      return false;
    }
  }

 private:
  SPBasicSuite* basic_;
  const RoleTime& target_;
  const RoleTime& source_;
  AEGP_EffectRefH effect_;
  const AEGP_WorldType precision_;
  AnalyzeProgress& progress_;
  bool firstSourceRead_ = true;
  std::atomic<bool>& cancelFlag_;
  std::atomic<std::uint64_t>& done_;
  std::uint64_t total_;
};

// The effect instance found again from the captured identity (project -> comp -> layer -> effect with this Detect cuts stream).
struct Reacquired {
  A_long index = 0;
  AEGP_LayerH layer = nullptr;
  AEGP_CompH comp = nullptr;
  AEGP_EffectRefH effect = nullptr;
};

Reacquired reacquire(SPBasicSuite* basic, const UiIdentity& u) {
  SuiteRef<AEGP_ProjSuite6> proj(basic, kAEGPProjSuite, kAEGPProjSuiteVersion6);
  SuiteRef<AEGP_ItemSuite9> item(basic, kAEGPItemSuite, kAEGPItemSuiteVersion9);
  SuiteRef<AEGP_CompSuite13> cmp(basic, kAEGPCompSuite, kAEGPCompSuiteVersion13);
  SuiteRef<AEGP_LayerSuite9> lay(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  SuiteRef<AEGP_EffectSuite5> effectS(basic, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
  SuiteRef<AEGP_StreamSuite6> stream(basic, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
  if (!proj || !item || !cmp || !lay || !effectS || !stream) refuse("the AEGP project suites are unavailable in this After Effects build");

  A_long numProjects = 0;
  ck(proj->AEGP_GetNumProjects(&numProjects), "AEGP_GetNumProjects");
  Reacquired found;
  int compMatches = 0;
  for (A_long p = 0; p < numProjects; ++p) {
    AEGP_ProjectH projH = nullptr;
    ck(proj->AEGP_GetProjectByIndex(p, &projH), "AEGP_GetProjectByIndex");
    // Documented ItemSuite9 enumeration (AE_GeneralPlug.h): start with AEGP_GetFirstProjItem, process each
    // item, then advance with AEGP_GetNextProjItem (NULL after the last item). Item handles belong to the project.
    AEGP_ItemH projItem = nullptr;
    ck(item->AEGP_GetFirstProjItem(projH, &projItem), "AEGP_GetFirstProjItem");
    while (projItem) {
      AEGP_ItemType type = AEGP_ItemType_NONE;
      ck(item->AEGP_GetItemType(projItem, &type), "AEGP_GetItemType");
      A_long id = 0;
      ck(item->AEGP_GetItemID(projItem, &id), "AEGP_GetItemID");
      if (type == AEGP_ItemType_COMP && id == u.compItemId) {
        AEGP_CompH c = nullptr;
        ck(cmp->AEGP_GetCompFromItem(projItem, &c), "AEGP_GetCompFromItem");
        found.comp = c;
        ++compMatches;
      }
      AEGP_ItemH next = nullptr;
      ck(item->AEGP_GetNextProjItem(projH, projItem, &next), "AEGP_GetNextProjItem");
      projItem = next;
    }
  }
  if (compMatches != 1 || !found.comp) refuse("the Motion Align 2 composition is missing or ambiguous");
  const auto layerId = static_cast<AEGP_LayerIDVal>(u.layerId);
  if (static_cast<std::int64_t>(layerId) != u.layerId) refuse("invalid captured layer identity");
  ck(lay->AEGP_GetLayerFromLayerID(found.comp, layerId, &found.layer), "AEGP_GetLayerFromLayerID");
  if (!found.layer) refuse("the Motion Align 2 layer is missing");

  A_long effects = 0;
  ck(effectS->AEGP_GetLayerNumEffects(found.layer, &effects), "AEGP_GetLayerNumEffects");
  bool keep = false;
  Defer releaseMatch([&] { if (!keep && found.effect) effectS->AEGP_DisposeEffect(found.effect); });
  for (A_long ei = 0; ei < effects; ++ei) {
    AEGP_EffectRefH eh = nullptr;
    Defer releaseCandidate([&] { if (eh) effectS->AEGP_DisposeEffect(eh); });
    ck(effectS->AEGP_GetLayerEffectByIndex(g_pluginId, found.layer, ei, &eh), "AEGP_GetLayerEffectByIndex");
    if (!eh) refuse("an applied effect could not be identified");
    AEGP_InstalledEffectKey key = AEGP_InstalledEffectKey_NONE;
    ck(effectS->AEGP_GetInstalledKeyFromLayerEffect(eh, &key), "AEGP_GetInstalledKeyFromLayerEffect");
    A_char name[AEGP_MAX_EFFECT_MATCH_NAME_SIZE] = {};
    ck(effectS->AEGP_GetEffectMatchName(key, name), "AEGP_GetEffectMatchName");
    if (std::strcmp(name, ma2::kMatchName) != 0) continue;

    A_long count = 0;
    ck(stream->AEGP_GetEffectNumParamStreams(eh, &count), "AEGP_GetEffectNumParamStreams");
    if (count <= ma2::kParamDetectCuts) refuse("a Motion Align 2 instance is missing its Detect cuts stream");
    AEGP_StreamRefH st = nullptr;
    Defer releaseStream([&] { if (st) stream->AEGP_DisposeStream(st); });
    ck(stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, eh, ma2::kParamDetectCuts, &st), "AEGP_GetNewEffectStreamByIndex");
    if (!st) refuse("the Detect cuts stream is unavailable");
    int32_t sid = 0;
    ck(stream->AEGP_GetUniqueStreamID(st, &sid), "AEGP_GetUniqueStreamID");
    if (sid != u.detectCutsStreamId) continue;
    if (found.effect) refuse("more than one Motion Align 2 effect matches this instance; Analyse refused as ambiguous");
    found.index = ei;
    found.effect = eh;
    eh = nullptr;
  }
  if (!found.effect) refuse("the Motion Align 2 effect could not be found again; select its Source layer and press Analyse again");
  keep = true;
  return found;
}

// Layer-time checkout times share one exact scale (frozen makeCoTime, roles unchanged).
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

// The recipe is text: "start=<q>\nend=<q>\ntarget=<meta>\ndonor=<ordinal>;<layer time>;<frame duration>;<meta>\n..."
std::string encodeMeta(const ma::FrameMeta& m) {
  std::ostringstream s;
  s << m.role << "," << m.frame << "," << m.rangeFirst << "," << m.rangeLast << "," << m.time.num << "/" << m.time.den << ","
    << m.timeOrigin.num << "/" << m.timeOrigin.den << "," << m.fps.num << "/" << m.fps.den << "," << m.par.num << "/" << m.par.den << ","
    << m.view << "," << m.proxy[0].num << "/" << m.proxy[0].den << "," << m.proxy[1].num << "/" << m.proxy[1].den << ","
    << m.format[0] << "," << m.format[1] << "," << m.format[2] << "," << m.format[3] << "," << m.bbox[0] << "," << m.bbox[1] << ","
    << m.bbox[2] << "," << m.bbox[3] << "," << m.channels;
  return s.str();
}
std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (c == sep) {
      out.push_back(cur);
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  out.push_back(cur);
  return out;
}
ma::Rational parseRat(const std::string& s) {
  const Q q = qParse(s);
  return ma::Rational{q.n, q.d};
}
ma::FrameMeta decodeMeta(const std::string& line) {
  const std::vector<std::string> f = split(line, ',');
  if (f.size() != 20) refuse("the saved result has a damaged frame record");
  ma::FrameMeta m;
  m.role = f[0];
  m.frame = std::stoll(f[1]);
  m.rangeFirst = std::stoll(f[2]);
  m.rangeLast = std::stoll(f[3]);
  m.time = parseRat(f[4]);
  m.timeOrigin = parseRat(f[5]);
  m.fps = parseRat(f[6]);
  m.par = parseRat(f[7]);
  m.view = f[8];
  m.proxy[0] = parseRat(f[9]);
  m.proxy[1] = parseRat(f[10]);
  for (int i = 0; i < 4; ++i) m.format[i] = std::stoll(f[11 + i]);
  for (int i = 0; i < 4; ++i) m.bbox[i] = std::stoll(f[15 + i]);
  m.channels = f[19];
  return m;
}

#include "CompCanvas.inl"

// The colour identity of the timing key (R4 C4): the project bit depth and the working colour space (digest of its ICC
// profile). Read on the UI thread at every Analyse alike; an unreadable profile is recorded as "unknown" every time.
std::string colourIdentity(SPBasicSuite* basic, AEGP_WorldType world, AEGP_CompH comp) {
  const std::string depth = world == AEGP_WorldType_8 ? "8" : world == AEGP_WorldType_16 ? "16" : "32";
  std::string space = "unknown";
  SuiteRef<AEGP_ColorSettingsSuite6> colour(basic, kAEGPColorSettingsSuite, kAEGPColorSettingsSuiteVersion6);
  SuiteRef<AEGP_MemorySuite1> memory(basic, kAEGPMemorySuite, kAEGPMemorySuiteVersion1);
  if (colour && memory) {
    AEGP_ColorProfileP profile = nullptr;
    if (colour->AEGP_GetNewWorkingSpaceColorProfile(g_pluginId, comp, &profile) == A_Err_NONE && profile) {
      AEGP_MemHandle icc = nullptr;
      if (colour->AEGP_GetNewICCProfileFromColorProfile(g_pluginId, profile, &icc) == A_Err_NONE && icc) {
        AEGP_MemSize size = 0;
        void* data = nullptr;
        if (memory->AEGP_GetMemHandleSize(icc, &size) == A_Err_NONE && size > 0 &&
            memory->AEGP_LockMemHandle(icc, &data) == A_Err_NONE) {
          if (data) space = perf::sha256Hex(data, static_cast<std::size_t>(size));
          memory->AEGP_UnlockMemHandle(icc);
        }
        memory->AEGP_FreeMemHandle(icc);
      }
      colour->AEGP_DisposeColorProfile(profile);
    }
  }
  return "depth=" + depth + ";space=" + space;
}

// The refusal for any binding, canvas or mask evidence that moved between Analyse and publication (corrections D6).
const char* const kCompositionChanged = "The composition changed during analysis. Press Analyse again.";

struct AnalyseOutcome {
  std::string message;
  bool uncertain = false;
  std::string notice;  // engine notices of a successful analysis (Hooks.notice), shown to the user
  std::string timingKey;  // first 12 hex digits of the timing key; empty when the record has none
  bool keys = false;      // a version 3 (two-pass) record: the message is the kept/filled counts
  std::uint32_t kept = 0, filled = 0;
};

// The AE effect instance name that marks the Retimer the plug-ins made (D1). A Retimer the user adds by hand keeps AE's
// default name and is never read, written, moved or switched by the plug-ins.
constexpr char kOwnRetimerName[] = "Retimer (Shiftloom)";

// Analyse reads the original Source: the enabled plug-in-made "Retimer (Shiftloom)" (found by name, anywhere on the layer) is
// switched off for the capture. Returns true when it changed the Retimer.
bool setPairedRetimerEnabled(PF_InData* in, const UiIdentity& ui, A_long maAeIndex, bool enable) {
  if (maAeIndex < 0) return false;
  SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  SuiteRef<AEGP_MemorySuite1> memory(in->pica_basicP, kAEGPMemorySuite, kAEGPMemorySuiteVersion1);
  if (!util || !memory) refuse("Missing AE scripting services");
  std::ostringstream js;
  js.imbue(std::locale::classic());
  js << "(function(){var l=app.project.layerByID(" << ui.layerId << "),idx=" << maAeIndex + 1 << ",comp=" << ui.compItemId
     << ",on=" << (enable ? "true" : "false") << ",own=\"" << kOwnRetimerName << "\";" << R"JS(
 if(!l||l.containingComp.id!==comp||l.locked)throw Error("Check the Source layer");
 var fx=l.property("ADBE Effect Parade");
 if(fx(idx).matchName!=="Shiftloom Motion Align 2")throw Error("Missing Motion Align 2");
 var r=null;
 for(var i=1;i<=fx.numProperties;i++){var e=fx(i);if(e.matchName==="Shiftloom RIFE Retimer"&&e.name===own){r=e;break;}}
 if(!r||r.enabled===on)return "0";
 r.enabled=on;
 return "1";})()
)JS";
  AEGP_MemHandle result = nullptr, err = nullptr;
  const A_Err code = util->AEGP_ExecuteScript(g_pluginId, js.str().c_str(), FALSE, &result, &err);
  bool failed = code != A_Err_NONE, changed = false;
  AEGP_MemSize size = 0;
  if (err) {
    failed = failed || memory->AEGP_GetMemHandleSize(err, &size) != A_Err_NONE || size > 1;
    memory->AEGP_FreeMemHandle(err);
  }
  if (result) {
    void* p = nullptr;
    if (memory->AEGP_LockMemHandle(result, &p) == A_Err_NONE && p) {
      changed = *static_cast<const char*>(p) == '1';
      memory->AEGP_UnlockMemHandle(result);
    }
    memory->AEGP_FreeMemHandle(result);
  }
  if (failed) refuse("AE could not switch the Retimer. Check the installed effect and unlock Source.");
  return changed;
}

// Sets the plug-in-made Retimer's Interpolator (1 RIFE, 2 GIMM-VFI, 3 BiM-VFI) when an Engine edit maps to one. No plug-in-made
// Retimer on the layer is not an error (a hand-added Retimer is never touched). Only the Interpolator value changes.
bool setPairedRetimerInterpolator(PF_InData* in, const UiIdentity& ui, int model) {
  if (model < 1 || model > 3) return false;
  SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  SuiteRef<AEGP_MemorySuite1> memory(in->pica_basicP, kAEGPMemorySuite, kAEGPMemorySuiteVersion1);
  if (!util || !memory) refuse("Missing AE scripting services");
  std::ostringstream js;
  js.imbue(std::locale::classic());
  js << "(function(){var l=app.project.layerByID(" << ui.layerId << "),comp=" << ui.compItemId << ",model=" << model
     << ",own=\"" << kOwnRetimerName << "\";" << R"JS(
 if(!l||l.containingComp.id!==comp||l.locked)throw Error("Check the Source layer");
 var fx=l.property("ADBE Effect Parade");
 var r=null;
 for(var i=1;i<=fx.numProperties;i++){var e=fx(i);if(e.matchName==="Shiftloom RIFE Retimer"&&e.name===own){r=e;break;}}
 if(!r||r.numProperties<8||r(8).value===model)return "0";
 r(8).setValue(model);
 return "1";})()
)JS";
  AEGP_MemHandle result = nullptr, err = nullptr;
  const A_Err code = util->AEGP_ExecuteScript(g_pluginId, js.str().c_str(), FALSE, &result, &err);
  bool failed = code != A_Err_NONE, changed = false;
  AEGP_MemSize size = 0;
  if (err) {
    failed = failed || memory->AEGP_GetMemHandleSize(err, &size) != A_Err_NONE || size > 1;
    memory->AEGP_FreeMemHandle(err);
  }
  if (result) {
    void* p = nullptr;
    if (memory->AEGP_LockMemHandle(result, &p) == A_Err_NONE && p) {
      changed = *static_cast<const char*>(p) == '1';
      memory->AEGP_UnlockMemHandle(result);
    }
    memory->AEGP_FreeMemHandle(result);
  }
  if (failed) refuse("AE could not set the Retimer's Interpolator. Check the installed effect and unlock Source.");
  return changed;
}

AnalyseOutcome analyseNow(PF_InData* in, PF_ParamDef* params[], const UiIdentity& ui) {
  diag("analyseNow: entry");
  Options opt = params ? readOptions(params) : drawOptions(in);
  if (params) fillMaskLayer(in, opt);
  const perf::AnalysisMode analysisMode = effectiveMode(opt);
  const bool customMask = analysisMode == perf::AnalysisMode::CustomMask;
  if (in->downsample_x.num != in->downsample_x.den || in->downsample_y.num != in->downsample_y.den)
    refuse("the composition is not at Full resolution; set Resolution to Full before Analyse (the analysis needs native pixels)");

  const auto precision = projectPrecision(in->pica_basicP);
  const auto checkProject = [&] {
    const auto now = projectPrecision(in->pica_basicP);
    if (now.project != precision.project || now.world != precision.world)
      throw store::StoreError(store::Code::InputsChanged, "Project or bit depth changed during Analyse.");
  };
  const auto folders = storage::capture(in,opt.followPerformance);
  const Reacquired re = reacquire(in->pica_basicP, ui);
  struct EffGuard {
    SPBasicSuite* basic;
    AEGP_EffectRefH h;
    ~EffGuard() {
      if (h) {
        SuiteRef<AEGP_EffectSuite5> es(basic, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
        if (es) es->AEGP_DisposeEffect(h);
      }
    }
  } effGuard{in->pica_basicP, re.effect};

  SuiteRef<AEGP_StreamSuite6> stream(in->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
  SuiteRef<AEGP_LayerSuite9> lay(in->pica_basicP, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  if (!stream || !lay) refuse("the AEGP stream or layer suite is unavailable in this After Effects build");

  // Target picker: the layer's own stage. Read from this instance's picker stream (no PFInterfaceSuite1 here).
  AEGP_StreamRefH targetStream = nullptr;
  ck(stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, re.effect, ma2::kParamTarget, &targetStream), "AEGP_GetNewEffectStreamByIndex(Target)");
  struct StreamGuard {
    const AEGP_StreamSuite6* s;
    AEGP_StreamRefH h;
    ~StreamGuard() {
      if (h) s->AEGP_DisposeStream(h);
    }
  } streamGuard{stream.get(), targetStream};
  SuiteRef<AEGP_StreamSuite7> stages(in->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion7);
  const auto readTarget = [&](const char* when) {
    AEGP_StreamValue2 value{};
    AEGP_LayerParamStage stage = AEGP_LayerParamStage_SOURCE;
    if (stages) {
      ck(stages->AEGP_GetStreamLayerParamAndStageValue(g_pluginId, targetStream, &value, &stage), "Read Target and stage");
    } else {
      A_Boolean varying = FALSE;
      ck(stream->AEGP_IsStreamTimevarying(targetStream, &varying), "Check Target animation");
      if (varying) refuse("Choose a fixed Target layer without animation or expressions.");
      A_Time time{0, 1};
      ck(stream->AEGP_GetNewStreamValue(g_pluginId, targetStream, AEGP_LTimeMode_LayerTime, &time, FALSE, &value), "Read Target");
    }
    const AEGP_LayerIDVal selected = value.val.layer_id;
    stream->AEGP_DisposeStreamValue(&value);
    if (selected == AEGP_LayerIDVal_NONE) refuse("Choose the original Target layer.");
    if (stages) {
      if (stage != AEGP_LayerParamStage_ALL_EFFECTS) refuse("Set the Target layer picker to Effects & Masks.");
      requireCycleSafeAllEffects(stages.get(), targetStream, when);
    } else {
      AEGP_LayerH target = nullptr;
      ck(lay->AEGP_GetLayerFromLayerID(re.comp, selected, &target), "Find Target");
      if (!target) refuse("The chosen Target is missing.");
      requirePlainTarget(in->pica_basicP, target);
    }
    return selected;
  };
  const AEGP_LayerIDVal targetId = readTarget("analysis");
  AEGP_LayerIDVal sourceId = 0;
  ck(lay->AEGP_GetLayerID(re.layer, &sourceId), "AEGP_GetLayerID(Source)");
  if (targetId == sourceId) refuse("the Target layer is the layer that carries this effect; choose a different layer");
  AEGP_LayerH targetLayer = nullptr;
  if (lay->AEGP_GetLayerFromLayerID(re.comp, targetId, &targetLayer) != A_Err_NONE || !targetLayer)
    refuse("the chosen Target layer is not in this composition");

  // Custom Mask: the mask layer picker is read exactly like the Target (C8): the same Effects & Masks stage rule and
  // cycle-safe evidence, the same composition, never the layer that carries this effect. It is an analysis input only.
  struct MaskPick {
    AEGP_LayerIDVal id = AEGP_LayerIDVal_NONE;
    AEGP_LayerParamStage stage = AEGP_LayerParamStage_ALL_EFFECTS;
    AEGP_LayerH layer = nullptr;
  };
  AEGP_StreamRefH maskStream = nullptr;
  StreamGuard maskGuard{stream.get(), nullptr};
  if (customMask) {
    ck(stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, re.effect, ma2::kParamMaskLayer, &maskStream),
       "AEGP_GetNewEffectStreamByIndex(mask layer)");
    maskGuard.h = maskStream;
  }
  const auto readMask = [&](const char* when) {
    AEGP_StreamValue2 value{};
    AEGP_LayerParamStage stage = AEGP_LayerParamStage_SOURCE;
    if (stages) {
      ck(stages->AEGP_GetStreamLayerParamAndStageValue(g_pluginId, maskStream, &value, &stage), "Read mask layer and stage");
    } else {
      A_Boolean varying = FALSE;
      ck(stream->AEGP_IsStreamTimevarying(maskStream, &varying), "Check mask layer animation");
      if (varying) refuse("Choose a fixed mask layer without animation or expressions.");
      A_Time time{0, 1};
      ck(stream->AEGP_GetNewStreamValue(g_pluginId, maskStream, AEGP_LTimeMode_LayerTime, &time, FALSE, &value), "Read mask layer");
    }
    MaskPick pick;
    pick.id = value.val.layer_id;
    pick.stage = stage;
    stream->AEGP_DisposeStreamValue(&value);
    if (pick.id == AEGP_LayerIDVal_NONE || pick.id == sourceId) refuse("Choose a mask layer in this comp.");
    if (lay->AEGP_GetLayerFromLayerID(re.comp, pick.id, &pick.layer) != A_Err_NONE || !pick.layer)
      refuse("Choose a mask layer in this comp.");
    if (stages) {
      if (stage != AEGP_LayerParamStage_ALL_EFFECTS) refuse("Set the mask layer picker to Effects & Masks.");
      requireCycleSafeAllEffects(stages.get(), maskStream, when, "Mask");
    } else {
      requirePlainTarget(in->pica_basicP, pick.layer, "Mask");
    }
    return pick;
  };
  // The binding is checked here, before any pixel read, at the Analyse entry point.
  MaskPick maskPick;
  if (customMask) maskPick = readMask("analysis");

  SuiteRef<AEGP_RenderSuite5> renderClock(in->pica_basicP, kAEGPRenderSuite, kAEGPRenderSuiteVersion5);
  if (!renderClock) refuse("the render timestamp suite is unavailable");
  // The paired Retimer must not affect the captured Source. A re-enable on every exit but success (T4's exportRetime
  // re-enables it after a successful Analyse).
  struct RetimerGuard {
    PF_InData* in; const UiIdentity* ui; A_long index; bool armed = false;
    ~RetimerGuard() {
      if (!armed) return;
      try { setPairedRetimerEnabled(in, *ui, index, true); } catch (...) {}
    }
  } retimerGuard{in, &ui, re.index};
  retimerGuard.armed = setPairedRetimerEnabled(in, ui, re.index, false);
  AEGP_TimeStamp capturedAt{};
  ck(renderClock->AEGP_GetCurrentTimestamp(&capturedAt), "AEGP_GetCurrentTimestamp(Analyse)");
  AnalyzeProgress progress(in);
  progress.pump(0, 1, true);
  const RoleTime tgNative = resolveRole(in->pica_basicP, targetLayer, "target");
  const bool direct=opt.followPerformance && (opt.sampling==ma2::kSamplingRifeCpu || opt.sampling==ma2::kSamplingRifeCuda || opt.sampling==ma2::kSamplingFfmpeg || opt.sampling==ma2::kSamplingGimm || opt.sampling==ma2::kSamplingBim);
  RoleTime sg = resolveRole(in->pica_basicP, re.layer, "source",direct);
  if (tgNative.compItemId != sg.compItemId) refuse("the Target layer belongs to another composition");

  // T14b: the containing composition is the reference grid (C2). Both layers must be expressible as one flat 2D placement
  // per comp tick; anything else is refused here, before any pixel read. The Target rows are comp ticks (C11); the
  // receipts, donors and donor times stay native and are never touched by the canvas.
  const CompGrid grid = compGridOf(in->pica_basicP, re.comp);
  requireFlatLayer(in->pica_basicP, targetLayer, "Target", grid.motionBlur);
  requireFlatLayer(in->pica_basicP, re.layer, "Source", grid.motionBlur);
  RoleTime tg = tickRole(in->pica_basicP, tgNative, grid);
  const RoleTime tickTg = tg;  // a v1 reuse temporarily swaps `tg` for the native rows; this is the composition row set
  std::optional<MaskRole> maskRole;
  if (customMask) {
    maskRole.emplace(makeMaskRole(in->pica_basicP, maskPick.layer, maskPick.id, static_cast<std::int32_t>(maskPick.stage), grid, tickTg));
  }

  // Engine timelines: one row per native frame of each role.
  perf::Timeline targetT, sourceT;
  targetT.start = tg.k0;
  targetT.fps = perf::Rate{tg.rate.n, tg.rate.d};
  targetT.formatWidth = static_cast<std::uint32_t>(tg.width);
  targetT.formatHeight = static_cast<std::uint32_t>(tg.height);
  for (std::int64_t i = 0; i < tg.n; ++i) {
    perf::RowSample row;
    row.kind = perf::SampleKind::Native;
    row.ordinal = tg.k0 + i;
    row.rate = perf::Rate{tg.rate.n, tg.rate.d};
    row.sourceId = 1;
    targetT.rows.push_back(row);
  }
  sourceT.start = sg.k0;
  sourceT.fps = perf::Rate{sg.rate.n, sg.rate.d};
  sourceT.formatWidth = static_cast<std::uint32_t>(sg.width);
  sourceT.formatHeight = static_cast<std::uint32_t>(sg.height);
  for (std::int64_t i = 0; i < sg.n; ++i) {
    perf::RowSample row;
    row.kind = perf::SampleKind::Native;
    row.ordinal = sg.k0 + i;
    row.rate = perf::Rate{sg.rate.n, sg.rate.d};
    row.sourceId = 2;
    sourceT.rows.push_back(row);
  }

  perf::Request request;
  request.settings.followPerformance = opt.followPerformance;
  {
    MEMORYSTATUSEX available{};
    available.dwLength = sizeof available;
    if (!GlobalMemoryStatusEx(&available)) refuse("Cannot determine available memory for analysis.");
    request.followBudgetBytes = std::min<std::uint64_t>(available.ullAvailPhys / 4, 2ULL << 30);
    // The new modes (not Follow Performance) have no 2 GB cap: the engine's whole-frame budget is half the free memory.
    request.fastBudgetBytes = opt.followPerformance ? std::min<std::uint64_t>(available.ullAvailPhys / 4, 2ULL << 30)
                                                    : available.ullAvailPhys / 2;
  }
  // The new modes read the project's linear-light state for the timing key (";linear=1|0" below). An unreadable state
  // counts as not linear. Read on this UI thread before the engine starts.
  if (!opt.followPerformance) {
    bool linearLight = false;
    SuiteRef<AEGP_ColorSettingsSuite6> colourSuite(in->pica_basicP, kAEGPColorSettingsSuite, kAEGPColorSettingsSuiteVersion6);
    A_Boolean ocio = FALSE;
    if (colourSuite && colourSuite->AEGP_IsOCIOColorManagementUsed(g_pluginId, &ocio) == A_Err_NONE && ocio) linearLight = true;
    if (!linearLight) {
      try {
        linearLight = storage::script(in, "(app.project.linearizeWorkingSpace===true)?'1':'0'") == "1";
      } catch (...) {
        linearLight = false;
      }
    }
    request.linearInput = linearLight;
  }
  request.settings.detectCuts = opt.detectCuts;
  if (opt.sampling < ma2::kSamplingAuto || opt.sampling > ma2::kSamplingBim)
    refuse("Choose a supported sampling method.");
  // The new modes render no filled-in frames in Analyse, so they never take the fractional sampling path.
  request.sampleFast = opt.followPerformance && (opt.sampling == ma2::kSamplingRifeCpu || opt.sampling == ma2::kSamplingRifeCuda || opt.sampling == ma2::kSamplingFfmpeg || opt.sampling == ma2::kSamplingGimm || opt.sampling == ma2::kSamplingBim);
  request.settings.wholeFrames = opt.sampling == ma2::kSamplingWhole ||
                                 (opt.sampling == ma2::kSamplingAuto && opt.keepWhole);
  // The mask is read only in Custom Mask (corrections D3); the engine refuses a Custom Mask without it.
  request.settings.matchMask = customMask;
  if (opt.followPerformance && opt.priority != ma2::kPriorityFace && opt.priority != ma2::kPriorityLips)
    refuse("Choose Face or Lips before analysing performance.");
  request.settings.performance.priority = opt.priority == ma2::kPriorityLips ? perf::Priority::Lips : perf::Priority::Face;
  applyAnalysisMode(request.settings, opt);
  request.settings.lineUp = lineUpActive(opt);
  // C11: the pin Target value is a Target layer native frame; it maps to the FIRST comp tick that shows it. None: the
  // engine's existing refusal text. Hold (param 11) keeps its meaning and maps to the LAST tick showing that frame.
  for (const auto& p : opt.pairs) {
    std::int64_t tick = 0;
    if (!tickOfNativeFrame(tgNative, tg, p.first, false, tick)) refuse("Manual match outside the input ranges");
    request.settings.performance.anchors.push_back(perf::Anchor{tick, p.second});
  }
  if (opt.followPerformance && opt.holdEnabled) {
    std::int64_t tick = 0;
    if (!tickOfNativeFrame(tgNative, tg, opt.holdFrame, true, tick)) refuse("Hold after frame is outside the Target range.");
    request.settings.performance.holdAfter = tick;
  }
  request.settings.performance.sampling = opt.sampling == ma2::kSamplingFfmpeg ? perf::Sampling::Ffmpeg
                                          : opt.sampling == ma2::kSamplingRifeCuda   ? perf::Sampling::RifeCuda
                                          : opt.sampling == ma2::kSamplingRifeCpu ? perf::Sampling::RifeCpu
                                          : opt.sampling == ma2::kSamplingGimm ? perf::Sampling::Gimm
                                          : opt.sampling == ma2::kSamplingBim ? perf::Sampling::Bim
                                                                                  : perf::Sampling::Whole;
  // The new modes render no filled-in frames: Analyse always runs whole. The user's engine stays in opt.sampling (settingsOf).
  if (!opt.followPerformance) request.settings.performance.sampling = perf::Sampling::Whole;
  request.target = targetT;
  request.source = sourceT;
  request.canvas = buildCompCanvas(in->pica_basicP, grid, tgNative, tg, sg, re.layer, perf::legacyDonors(sourceT).frames.size(),
                                   maskRole ? &*maskRole : nullptr);
  request.expectedOpenCvDir = "";
  // toolsDirectory() is empty only when the installed module cannot be located. Leave the provisioning inputs empty
  // instead of composing cwd-relative or drive-root paths: the dependent routes refuse with their own named
  // missing-worker errors (Face.cpp worker/lock checks, framerepair/Rife.cpp worker-script check).
  const std::string tools = toolsDirectory();
  if (opt.followPerformance && !tools.empty())
    request.face = perf::appFaceProvision(shiftloom::fr::defaultDataDir().u8string(), tools, folders.scratch.empty()?tempDirectory():folders.scratch);
  if ((analysisMode == perf::AnalysisMode::People || lineUpActive(opt)) && !tools.empty())
    request.pose = perf::appPoseProvision(shiftloom::fr::defaultDataDir().u8string(), tools, folders.scratch.empty()?tempDirectory():folders.scratch);

  // Reserve the last quarter for independent input verification and the switch. The new modes read no input again
  // in publication, so they reserve only the last 1%.
  constexpr std::uint64_t total = 10000;
  const std::uint64_t solved = opt.followPerformance ? 7500 : 9900;
  std::atomic<bool> cancelFlag{false};
  std::atomic<std::uint64_t> done{0};
  AeFrameReader reader(in->pica_basicP, tg, sg, re.effect, precision.world, progress, cancelFlag, done, total);
  if(opt.followPerformance)reader.followLimit=request.followBudgetBytes;
  if (maskRole) reader.mask = &*maskRole;
  AeIdentity identity(tg, sg, maskRole ? &*maskRole : nullptr);
  // Declared before the job so the log path is cleared after the job is destroyed, on every exit path.
  Defer clearJobLog([] { diagSetJobLog(std::filesystem::path()); });
  store::PublishJob job(store::Kind::MotionAlign, folders.results);
  diagSetJobLog(std::filesystem::u8path(folders.results));
  diag("analyseNow: job staging ready in " + folders.results);
  SampleSlots slots(&job);
  // The dialog is pumped only on the thread that entered analyse() (the UI thread): through the engine's
  // callerCheckpoint at stage boundaries and through the publication callbacks below. PF_Interrupt_CANCEL
  // caches the cancel flag and returns normally, so the pure hooks.cancelled observes it; any other dialog
  // failure throws a named failure and never activates cancel. Solver threads never run this.
  // The engine invokes the checkpoint from inner loops (per scanline). The atomic flag is read on every call; the host
  // (cancel poll, dock script, PF progress) is entered at most once per 100 ms. `force` is for stage boundaries.
  auto lastHostPoll = std::chrono::steady_clock::time_point{};
  bool polledOnce = false;
  bool firstProgressLogged = false;
  auto pollCancelImpl = [&](bool force) {
    if (cancelFlag.load()) return;  // cancellation already cached: nothing left to poll
    const auto now = std::chrono::steady_clock::now();
    if (!force && polledOnce && now - lastHostPoll < std::chrono::milliseconds(100)) return;
    polledOnce = true;
    lastHostPoll = now;
    if (!firstProgressLogged && done.load() > 0) {
      firstProgressLogged = true;
      diag("analyse: first non-zero progress (" + std::to_string(done.load()) + "/" + std::to_string(total) + ")");
    }
    const PF_Err r = progress.poll(done.load(), total);
    if (r == PF_Interrupt_CANCEL) {
      cancelFlag.store(true);
    } else if (r != PF_Err_NONE) {
      refuse("the Analyse progress dialog failed (host error " + std::to_string(static_cast<int>(r)) + ")");
    }
  };
  auto pollCancel = [&]() { pollCancelImpl(false); };
  std::optional<std::pair<std::uint64_t,ma::Digest>> movieIdentity;
  if (direct) request.verifyDirectSource=[&] {
    if (sg.precomp) {
      // A comp has no single underlying file. Verify its render revision here.
      // Publication also re-resolves the layer and rehashes the rendered frames.
      AEGP_TimeStamp now{};
      ck(renderClock->AEGP_GetCurrentTimestamp(&now), "Source precomp revision");
      if (std::memcmp(&capturedAt, &now, sizeof now) != 0)
        throw store::StoreError(store::Code::InputsChanged, "Source precomp changed during Analyse.");
      return;
    }
    std::error_code ec;
    const auto length=std::filesystem::file_size(sg.movie,ec);
    if (ec) refuse("Cannot read the Source movie size.");
    const auto stamp=std::filesystem::last_write_time(sg.movie,ec);
    if (ec) refuse("Cannot read the Source movie modification time.");
    std::ifstream file(sg.movie,std::ios::binary);
    if (!length || !file) refuse("Cannot open the Source movie for identity verification.");
    ma::Sha256 hash;
    std::vector<char> block(1u<<20);
    std::uint64_t read=0;
    while (read<length) {
      pollCancel();
      if(cancelFlag.load()) return; // Both callers check cancellation before proceeding.
      const auto bytes=static_cast<std::streamsize>(std::min<std::uint64_t>(block.size(),length-read));
      if(!file.read(block.data(),bytes)) refuse("Source movie changed during verification.");
      hash.update(block.data(),static_cast<size_t>(bytes));
      read+=bytes;
    }
    const auto actual=std::make_pair(read,hash.finish());
    if (std::filesystem::file_size(sg.movie,ec)!=length || ec ||
        std::filesystem::last_write_time(sg.movie,ec)!=stamp || ec ||
        (movieIdentity && *movieIdentity!=actual)) refuse("The Source movie changed during Analyse.");
    movieIdentity=actual;
  };
  perf::Hooks hooks;
  hooks.reader = &reader;
  hooks.identity = &identity;
  hooks.slots = &slots;
  if (request.sampleFast)
    hooks.rife = perf::makeRifeFactory({}, tools.empty() ? std::string() : tools + "\\rife_worker.py");
  // Cancellation and progress hooks stay pure host-free atomics: solver threads may call them and they never
  // touch the host. Host dialog pumping runs only through callerCheckpoint, invoked synchronously on the
  // thread that entered analyse(); the dispatcher retains any thrown checkpoint exception and surfaces
  // Status::Failed before any result is interpreted.
  hooks.cancelled = [&cancelFlag] { return cancelFlag.load(); };
  hooks.progress = [&](perf::Stage, float fraction) {
    if (!(fraction >= 0 && fraction <= 1)) return;
    const auto units = static_cast<std::uint64_t>(fraction * solved);
    auto previous = done.load();
    while (previous < units && !done.compare_exchange_weak(previous, units)) {}
  };
  hooks.callerCheckpoint = pollCancel;
  std::vector<std::string> notices;
  hooks.notice = [&notices](const std::string& text) { notices.push_back(text); };
  // Live picture for the host panel (the new modes, while the dock is open). The picture file exists only between the
  // engine call and this function's exit. Any failure here means no picture; the analysis never depends on it.
  std::filesystem::path livePath;
  auto lastLook = std::chrono::steady_clock::time_point{};
  bool lookedOnce = false;
  Defer removeLive([&livePath] { perf::removeLiveFile(livePath); });
  if (!opt.followPerformance && dock::active) {
    try {
      const std::string answer = storage::script(in, "$.global.shiftloomDock.picturePath()");
      if (!answer.empty()) livePath = std::filesystem::u8path(answer);
    } catch (...) {
      livePath.clear();
    }
    if (!livePath.empty()) {
      hooks.look = [&livePath, &lastLook, &lookedOnce](const perf::LivePicture& picture) {
        const auto now = std::chrono::steady_clock::now();
        if (lookedOnce && now - lastLook < std::chrono::milliseconds(250)) return;
        lookedOnce = true;
        lastLook = now;
        perf::writeLiveFile(picture, livePath);
      };
    }
  }

  perf::Analysis analysis;
  // T14c. A v1 sampled record keeps TODAY's exact eligibility (engineOnly + the full native reread + the structural
  // checks) on its own native-ordinal rows, so a result saved before the composition canvas existed still switches
  // engines. A v2 record is reused when the C4 timing key recomputed from the fresh reread equals the saved one.
  bool nativeRows = false;  // the reused record is a v1 record: `tg` holds the Target's native frames, not comp ticks
  bool v2Stale = false;     // a saved v2 record exists but its timing key no longer matches (the engine-only restage is then refused)
  const std::string colour = colourIdentity(in->pica_basicP, precision.world, re.comp) +
                             (opt.followPerformance ? std::string() : std::string(request.linearInput ? ";linear=1" : ";linear=0"));
  request.timingKeyInputs.colourIdentity = colour;
  diag("analyseNow: colour identity done");
  perf::AnalysisCanvas liveCanvas = request.canvas;  // the canvas of the analysis; the mask planes use its placements
  const perf::CancelFn maskCancel = [&cancelFlag] { return cancelFlag.load(); };

  // Custom Mask rows, one mask checkout at a time: the engine's own post-channel 640x360 plane digest (same functions)
  // and the present flag. `reference` = the saved rows: a row the saved record holds as present with an equal digest stays
  // present (the engine decided that with the Target coverage, which the canvas key and the receipts already pin); any
  // other row is present unless the engine's Target-coverage-weighted mean falls below 1/1000 (the mask-absent threshold).
  const auto readMaskRows = [&](const std::vector<perf::MaskRow>* reference, std::vector<perf::MaskRow>& rows,
                                std::vector<ma::Digest>& receipts) {
    rows.clear();
    receipts.clear();
    if (!maskRole) return;
    AeFrameReader maskReader(in->pica_basicP, tg, sg, re.effect, precision.world, progress, cancelFlag, done, total);
    maskReader.mask = &*maskRole;
    const std::uint32_t cw = liveCanvas.width, chh = liveCanvas.height;
    for (std::int64_t i = 0; i < tg.n; ++i) {
      pollCancel();
      if (cancelFlag.load()) throw Aborted();
      perf::Picture pic;
      std::string err;
      if (!maskReader.read(perf::Role::Mask, tg.k0 + i, pic, err)) {
        if (cancelFlag.load()) throw Aborted();
        refuse(err);
      }
      receipts.push_back(digestMaskPicture(*maskRole, tg.k0 + i, pic));
      if (static_cast<std::size_t>(i) >= liveCanvas.mask.size()) refuse("internal: the mask placements do not cover the Target rows");
      std::vector<std::uint8_t> q(static_cast<std::size_t>(ma::kProxyWidth) * ma::kProxyHeight);
      try {
        const std::vector<float> plane =
            perf::maskPlaneCanvas(pic, request.settings.maskChannel, liveCanvas.mask[static_cast<std::size_t>(i)], cw, chh, maskCancel);
        bool nonFinite = false;
        ma::buildMaskPlane8(plane.data(), static_cast<int>(cw), static_cast<int>(chh), false, q.data(), nonFinite);
      } catch (const perf::Error& e) {
        if (e.status == perf::Status::Cancelled || cancelFlag.load()) throw Aborted();
        refuse(e.what());
      }
      perf::MaskRow row;
      row.planeSha256 = perf::sha256Hex(q.data(), q.size());
      // The engine's own test (Dispatch.cpp solveFast): mu(t) = sum(mask * covT) / sum(covT) on the proxy grid, with covT the
      // Target coverage on the canvas; a row is absent only when it has Target support (sum > 0) and mu < 1/1000.
      perf::Picture target;
      if (!maskReader.read(perf::Role::Target, tg.k0 + i, target, err)) {
        if (cancelFlag.load()) throw Aborted();
        refuse(err);
      }
      const perf::Placement placement = static_cast<std::size_t>(i) < liveCanvas.target.size()
                                            ? liveCanvas.target[static_cast<std::size_t>(i)]
                                            : perf::identityPlacement();
      std::vector<std::uint8_t> cov(q.size(), 255);
      const bool identityRow = perf::isIdentityPlacement(placement) && placement.m.tx == 0.0 && placement.m.ty == 0.0 &&
                               target.formatWidth == cw && target.formatHeight == chh && target.isFormatGrid() &&
                               target.alpha == perf::Alpha::None;
      if (!identityRow) {
        try {
          cov = perf::coverageQ(perf::project(target, placement, cw, chh, maskCancel));
        } catch (const perf::Error& e) {
          if (e.status == perf::Status::Cancelled || cancelFlag.load()) throw Aborted();
          refuse(e.what());
        }
      }
      double num = 0, den = 0;
      for (std::size_t k = 0; k < q.size(); ++k) {
        num += static_cast<double>(q[k]) * cov[k];
        den += cov[k];
      }
      const bool weighted = !(den > 0 && num / (255.0 * den) < 1.0 / 1000.0);
      const perf::MaskRow* ref = reference && static_cast<std::size_t>(i) < reference->size() ? &(*reference)[static_cast<std::size_t>(i)] : nullptr;
      row.present = (ref && ref->present && ref->planeSha256 == row.planeSha256) ? true : weighted;
      if (!row.present) row.planeSha256.clear();
      rows.push_back(std::move(row));
    }
  };

  // The host-reread inputs of the key: the recorded native digest of every Target row and donor (AE), the colour identity.
  // The view and the legacy mask digests are empty on AE.
  const auto keyInputs = [&](const perf::Analysis& a) {
    perf::TimingKeyInputs k;
    k.colourIdentity = colour;
    const auto digestOf = [&](store::Role role, std::int64_t frame) {
      store::InputKey key;
      key.role = role;
      key.frame = frame;
      key.view = "main";
      const auto it = identity.expected.find(key);
      return it == identity.expected.end() ? std::string() : ma::toHex(it->second);
    };
    for (std::int64_t i = 0; i < tg.n; ++i) k.targetRowDigests.push_back(digestOf(store::Role::Target, tg.k0 + i));
    for (const std::int64_t f : a.donorFrames) k.donorDigests.push_back(digestOf(store::Role::Source, f));
    return k;
  };

  // Load the verified timing payload before writing any new slots. A missing or
  // stale generation must still be recoverable through a fresh Analyse.
  const auto reusableTiming = [&]() -> bool {
    if (!opt.followPerformance) return false;  // the new modes never reuse timing
    if (!request.sampleFast) return false;
    const auto text = stateTextForDraw(in);
    if (text.empty()) return false;
    try {
      const auto m = store::parseManifest(text);
      // Which row set the saved result was made on: the composition ticks (v2) or the Target's native frames (v1).
      const auto targetKeysAre = [&](const RoleTime& role) {
        std::int64_t count = 0;
        for (const auto& ir : m.inputs) {
          if (ir.key.role != store::Role::Target) continue;
          if (ir.key.frame < role.k0 || ir.key.frame >= role.k0 + role.n) return false;
          ++count;
        }
        return count == role.n;
      };
      nativeRows = false;
      tg = tickTg;
      if (!targetKeysAre(tickTg)) {
        if (!targetKeysAre(tgNative)) return false;
        tg = tgNative;
        nativeRows = true;
      }
      // The row-set checks of one candidate row set (the composition ticks or the Target's native frames).
      const auto attempt = [&]() -> bool {
        if (!engineOnly(m, opt) || m.inputs.size() != static_cast<std::size_t>(tg.n + sg.n)) return false;
        for (const auto& ir : m.inputs) {
          const auto& k = ir.key;
          if (k.view != "main" || (k.role != store::Role::Target && k.role != store::Role::Source)) return false;
          const auto& rt = k.role == store::Role::Target ? tg : sg;
          if (k.frame < rt.k0 || k.frame >= rt.k0 + rt.n || !identity.expected.emplace(k, ir.digest).second)
            return false;
          identity.metas.emplace(k, frameMeta(rt, k.frame));
        }
        const auto saved = store::verifyForRender(m, tg.k0, "main", false,
          [&](const store::InputKey& k, store::FrameConsumer& c) {
            perf::Picture pic;
            std::string err;
            const auto role = k.role == store::Role::Target ? perf::Role::Target : perf::Role::Source;
            if (!reader.read(role, k.frame, pic, err)) {
              if (cancelFlag.load()) throw Aborted();
              refuse(err);
            }
            c.image(identity.metas.at(k));
            feedPicture(c, pic);
          });
        std::string err;
        const perf::Rate rowRate{tg.rate.n, tg.rate.d};
        if (saved.files.empty() ||
            !perf::parseAnalysis(std::string(saved.files[0].begin(), saved.files[0].end()), analysis, err) ||
            !analysis.sampled || analysis.targetStart != tg.k0 || analysis.targetFps != rowRate ||
            analysis.sourceRate != sourceT.fps || analysis.targetWidth != targetT.formatWidth ||
            analysis.targetHeight != targetT.formatHeight || analysis.sourceWidth != sourceT.formatWidth ||
            analysis.sourceHeight != sourceT.formatHeight || analysis.recipes.size() != static_cast<std::size_t>(tg.n) ||
            analysis.donorFrames.size() != sourceT.rows.size() ||
            analysis.donorNative.size() != analysis.donorFrames.size() ||
            analysis.samples.veto.size() != analysis.donorFrames.size() ||
            analysis.samples.rows.size() != analysis.recipes.size()) return false;
        for (std::size_t i=0; i<analysis.donorFrames.size(); ++i)
          if (analysis.donorFrames[i] != sourceT.rows[i].ordinal) return false;
        for (std::size_t i=0; i<analysis.recipes.size(); ++i)
          if (analysis.recipes[i].targetFrame != tg.k0 + static_cast<std::int64_t>(i)) return false;
        if (analysis.recordVersion == 2) {
          // C4: the key of the fresh reread (this comp's canvas, mask rows, the recorded native digests, colour) against the
          // saved one; only the sampling engine of the settings differs, and it is not part of the key.
          if (nativeRows) return false;
          perf::Analysis fresh = analysis;
          fresh.settings = request.settings;
          fresh.targetStart = tg.k0;
          fresh.targetFps = rowRate;
          fresh.sourceRate = sourceT.fps;
          fresh.targetWidth = targetT.formatWidth;
          fresh.targetHeight = targetT.formatHeight;
          fresh.sourceWidth = sourceT.formatWidth;
          fresh.sourceHeight = sourceT.formatHeight;
          fresh.canvas = request.canvas;
          fresh.timingRevision = opt.followPerformance ? 0 : 2;
          fresh.poseModelSha256 = analysisMode == perf::AnalysisMode::People ? perf::poseModelSha256() : std::string();
          fresh.maskBinding = perf::MaskBinding{};
          fresh.maskRows.clear();
          if (customMask) {
            fresh.maskBinding.present = true;
            fresh.maskBinding.layerId = maskPick.id;
            fresh.maskBinding.stage = static_cast<std::int32_t>(maskPick.stage);
            std::vector<ma::Digest> receipts;
            readMaskRows(&analysis.maskRows, fresh.maskRows, receipts);
          }
          const std::string key = perf::timingKey(fresh, keyInputs(fresh));
          if (!perf::canReuseTiming(analysis, key, request.settings.performance.sampling, false)) {
            v2Stale = true;
            return false;
          }
        }
        return true;
      };
      bool attempted = false;
      try {
        attempted = attempt();
      } catch (const store::StoreError&) {
        if (cancelFlag.load()) throw Aborted();
      }
      // A legacy v1 save whose Target frames fill the same [k0, k0+n) as the composition ticks matched the ticks first: it
      // fails there on its sub-frame offsets or rate, so try its own native rows once (A10L).
      if (!attempted && !v2Stale && !nativeRows && targetKeysAre(tgNative)) {
        identity.expected.clear();
        identity.metas.clear();
        tg = tgNative;
        nativeRows = true;
        attempted = attempt();
      }
      if (!attempted) return false;
    } catch (const store::StoreError&) {
      if (cancelFlag.load()) throw Aborted();
      return false;
    }
    // Validate every input, including frames that aren't interpolation donors.
    // Publication independently checks the same digests again before activation.
    for (const auto& item : identity.expected) {
      pollCancel();
      if (cancelFlag.load()) throw Aborted();
      const auto& k = item.first;
      const auto role = k.role == store::Role::Target ? perf::Role::Target : perf::Role::Source;
      perf::Picture pic;
      std::string err;
      if (!reader.read(role, k.frame, pic, err)) {
        if (cancelFlag.load()) throw Aborted();
        refuse(err);
      }
      if (!identity.verify(role, k.frame, pic)) return false;
    }
    return true;
  };

  bool reused = false;
  try {
    reused = reusableTiming();
  } catch (...) {
    tg = tickTg;  // the row set of the composition again, whatever follows
    nativeRows = false;
    throw;
  }
  if (!reused) {
    tg = tickTg;
    nativeRows = false;
  }

  if (reused) {
    if (direct) request.verifyDirectSource();
    perf::Inputs inputs;
    inputs.targetCount = analysis.recipes.size();
    inputs.coverage.frames = analysis.donorFrames;
    inputs.coverage.native = analysis.donorNative;
    inputs.coverage.rate = analysis.sourceRate;
    inputs.sourceVeto = analysis.samples.veto;
    const auto mode = request.settings.performance.sampling;
    const auto stageProgress = [&](float f) {
      hooks.progress(perf::Stage::Solving, f);
      pollCancel();
    };
    try {
      if (analysis.recordVersion == 2) {
        // The saved timing restaged with the new engine from the native donors, never solved again (C4).
        perf::SamplesData restaged = perf::restage(inputs, analysis, perf::sampleBackend(mode), hooks.rife, reader, identity,
                                                   slots, hooks.cancelled, stageProgress);
        analysis.settings.performance.sampling = mode;
        analysis.samples = std::move(restaged);
      } else {
        std::vector<perf::ResolvedSample> rows;
        for (const auto& row : analysis.samples.rows) {
          perf::ResolvedSample sample;
          std::memcpy(&sample.phase, &row.phaseBits, sizeof sample.phase);
          sample.reason = row.reason;
          sample.protect = row.protect;
          sample.constrained = row.constrained;
          sample.op.kind = row.op;
          sample.op.a = row.index;
          if (row.op == perf::SampleOpKind::Between) {
            const auto& slot = analysis.samples.slots.at(row.index);
            sample.op.a = slot.lo;
            sample.op.b = slot.hi;
            std::memcpy(&sample.op.fraction, &slot.fractionBits, sizeof sample.op.fraction);
          }
          rows.push_back(sample);
        }
        analysis.settings.performance.sampling = mode;
        analysis.samples = perf::stageSamples(inputs, rows, perf::sampleBackend(mode), hooks.rife,
          reader, identity, slots, hooks.cancelled, stageProgress);
      }
    } catch (const perf::Error& e) {
      if (e.status == perf::Status::Cancelled) throw Aborted();
      refuse(e.what());
    }
    if (direct) request.verifyDirectSource();
  } else {
    identity.expected.clear();
    identity.metas.clear();
    identity.maskExpected.clear();
    analysis = perf::Analysis{};
    perf::Failure failure;
    diag("analyseNow: engine start");
    const perf::Status status = perf::analyse(request, hooks, analysis, failure);
    diag("analyseNow: engine return status=" + std::to_string(static_cast<int>(status)));
    perf::removeLiveFile(livePath);
    if (failure.workerExitUnconfirmed) refuse(failure.message);
    if (cancelFlag.load() || status == perf::Status::Cancelled) throw Aborted();
    if (status != perf::Status::Ok) refuse(failure.message.empty() ? std::string("the analysis failed") : failure.message);
    if (analysis.recordVersion >= 2) {
      // The engine cannot know the AE mask layer id or the recorded native digests; the host completes the binding and
      // recomputes the key from the digests this very analysis recorded (the same values a later reread must reproduce).
      if (analysis.maskBinding.present) {
        analysis.maskBinding.layerId = maskPick.id;
        analysis.maskBinding.stage = static_cast<std::int32_t>(maskPick.stage);
      }
      analysis.timingKeySha256 = perf::timingKey(analysis, keyInputs(analysis));
    }
  }
  // The engine ran synchronously on this thread; refresh cancellation before serialization and any publication
  // work start. A user cancellation caches and returns normally; a genuine dialog failure throws by name.
  pollCancelImpl(true);
  if (cancelFlag.load()) throw Aborted();

  // The engine's notices are complete here. Frames that fell back to General (People, Custom Mask) make the result
  // "uncertain"; "Automatic used whole Source frames" is information only. The native button shows them through
  // setMessage; the dock status below and its line show the same text.
  const bool uncertainNotices = std::any_of(notices.begin(), notices.end(), [](const std::string& n) { return n.rfind("Automatic", 0) != 0; });

  // Publication. The store records, re-reads and re-verifies every input, settings and edit before the switch.
  const std::string text = perf::serializeAnalysis(analysis);
  job.addPayload("analysis.txt", text.data(), text.size());
  store::Snapshot snapshot;
  snapshot.settings = settingsOf(opt);
  snapshot.edits = editsOf(opt);
  snapshot.maskConnected = false;
  if (analysis.sampled && analysis.samples.rows.size() != analysis.recipes.size())
    refuse("internal: the analysis sample rows do not match the Target rows");
  // The AE media frame number of an AI time (a donor-table position): it interpolates between the two donor frames it lies
  // between, and a whole position takes that frame. Shared by the Retimer key (key=) and the filled rows (filled=).
  const auto mediaFrameOf = [&analysis](double p) -> double {
    if (!(p >= 0)) refuse("internal: the key time is not a donor position");
    const double lo = std::floor(p), f = p - lo;
    const std::size_t n = analysis.donorFrames.size();
    if (lo >= double(n)) refuse("internal: the key time is out of the donor range");
    const std::size_t li = static_cast<std::size_t>(lo);
    double media = double(analysis.donorFrames[li]);
    if (f != 0) {
      if (li + 1 >= n) refuse("internal: the key time is out of the donor range");
      media = double(analysis.donorFrames[li]) + f * double(analysis.donorFrames[li + 1] - analysis.donorFrames[li]);
    }
    return media;
  };
  for (std::size_t i = 0; i < analysis.recipes.size(); ++i) {
    const perf::Recipe& r = analysis.recipes[i];
    store::OutputRecord rec;
    rec.frame = r.targetFrame;
    rec.view = "main";
    rec.state = store::OutputState::Resolved;
    store::InputKey tkey;
    tkey.role = store::Role::Target;
    tkey.frame = r.targetFrame;
    tkey.view = "main";
    rec.required.push_back(tkey);
    // The Source frames and saved slots this row's render actually reads (engine/perf/Reconstruction.cpp renderRow):
    // a fractional row resolves its Hold alias to the active row, Direct reads exactly its one donor, Between reads
    // both Source proof frames plus its own slot payload. No unrelated donor or slot is declared for this row.
    double fraction = r.method==2 ? 1-r.weight : 0;
    std::vector<std::int64_t> donorOrdinals;
    std::vector<std::uint32_t> rowSlots;
    if (!analysis.sampled) {
      const int donors = r.method == 2 ? 2 : 1;
      for (int d = 0; d < donors; ++d) {
        if (r.donorIndex[d] >= analysis.donorFrames.size()) refuse("internal: the analysis donor index is out of range");
        donorOrdinals.push_back(analysis.donorFrames[r.donorIndex[d]]);
      }
    } else {
      perf::SampledRow sample = analysis.samples.rows[i];
      if (sample.op == perf::SampleOpKind::Hold) {
        if (sample.index >= analysis.samples.rows.size()) refuse("internal: the analysis hold row is out of range");
        sample = analysis.samples.rows[sample.index];  // a held row renders its active row's sample
      }
      if (sample.op == perf::SampleOpKind::Direct) {
        if (sample.index >= analysis.donorFrames.size()) refuse("internal: the analysis donor index is out of range");
        donorOrdinals.push_back(analysis.donorFrames[sample.index]);
      } else if (sample.op == perf::SampleOpKind::Between) {
        if (sample.index >= analysis.samples.slots.size()) refuse("internal: the analysis sample index is out of range");
        const perf::Slot& sampleSlot = analysis.samples.slots[sample.index];
        donorOrdinals.push_back(sampleSlot.proof[0].graph);
        donorOrdinals.push_back(sampleSlot.proof[1].graph);
        std::memcpy(&fraction,&sampleSlot.fractionBits,sizeof fraction);
        rowSlots.push_back(sample.index);
      } else {
        refuse("internal: the analysis sample operation is not supported");
      }
    }
    // Recipe text: the comp-time interval [start, end) of this Target row, then the Target and donor metadata that
    // the render verifies against. Times are exact "num/den" rationals (comp time).
    const std::int64_t ti = r.targetFrame - tg.k0;
    const A_Time cs = tg.compTime[static_cast<std::size_t>(ti)];
    const Q endQ = qAdd(qFromTime(cs), tg.fd);
    std::ostringstream recipe;
    recipe << "start=" << cs.value << "/" << cs.scale << "\n";
    recipe.imbue(std::locale::classic());
    recipe.precision(17);
    recipe << "fraction=" << fraction << "\n";
    // v2 rows: every Direct row (sampled or not) passes the native donor through at its own raster, so AE applies the
    // Source layer transform once. Warp/blend rows of an identity canvas keep today's recipe (D2).
    if (analysis.sampled || r.method == 0) recipe << "source-format=1\n";
    recipe << "end=" << endQ.n << "/" << endQ.d << "\n";
    // SmartFX current_time is relative to the effect layer. Preserve comp
    // times for the dock and exported keys, even when Source starts elsewhere.
    const Q sourceOffset = qSub(qFromTime(sg.compTime.front()), sg.te.front());
    recipe << "effect-start=" << qStr(qSub(qFromTime(cs), sourceOffset)) << "\n";
    recipe << "target=" << encodeMeta(frameMeta(tg, r.targetFrame)) << "\n";
    for (const std::int64_t ordinal : donorOrdinals) {
      const std::int64_t si = frameIndex(sg, ordinal);
      const Q lt = sg.te[static_cast<std::size_t>(si)];
      recipe << "donor=" << ordinal << ";" << qStr(lt) << ";" << qStr(sg.fd) << ";" << encodeMeta(frameMeta(sg, ordinal)) << "\n";
      store::InputKey skey;
      skey.role = store::Role::Source;
      skey.frame = ordinal;
      skey.view = "main";
      // The store refuses duplicate required inputs; two proof frames may name the same Source frame.
      if (std::find(rec.required.begin(), rec.required.end(), skey) == rec.required.end()) rec.required.push_back(skey);
    }
    // Record v3 keyed row: the AE media frame number of its AI time (the Retimer key). keyTime is a position in the donor
    // table, so the number interpolates between the two donor frames it lies between; a whole position takes that frame.
    if (analysis.recordVersion == 3 && r.keyed) recipe << "key=" << mediaFrameOf(r.keyTime) << "\n";
    // Record v3 filled row (tier 4): the same AI media frame, which the panel maps as an interpolated row.
    if (analysis.recordVersion == 3 && r.tier == 4) recipe << "filled=" << mediaFrameOf(r.keyTime) << "\n";
    // This row's payloads: the analysis first, then only the saved slot(s) this row renders from, each under its
    // original engine slot index. A Direct row (including a held row resolving to one) carries no slot payload.
    rec.files.push_back("analysis.txt");
    for (const std::uint32_t slotIndex : rowSlots) rec.files.push_back("slot-" + std::to_string(slotIndex) + ".rgba");
    const std::string rtext = recipe.str();
    rec.recipe.assign(rtext.begin(), rtext.end());
    snapshot.outputs.push_back(rec);
  }

  // One reader serves both the recording of every input (digests) and the re-verification at publish time.
  std::uint64_t verifiedInputs = 0;
  store::InputReader inputReader = [&](const store::InputKey& key, store::FrameConsumer& c) {
    // A cached cancellation stops the re-verification read immediately and is reported as a cancellation,
    // never as a refused input or a changed-input outcome (the store's cancelled contract, OFX 4429407).
    if (cancelFlag.load()) throw Aborted();
    const perf::Role role = key.role == store::Role::Target ? perf::Role::Target : perf::Role::Source;
    perf::Picture pic;
    std::string err;
    AeFrameReader publishReader(in->pica_basicP, tg, sg, re.effect, precision.world, progress, cancelFlag, done, total);
    publishReader.followLimit=reader.followLimit;
    if (!publishReader.read(role, key.frame, pic, err)) {
      if (cancelFlag.load()) throw Aborted();  // the read was refused by cancellation, not by the host
      refuse(err);
    }
    const RoleTime& rt = role == perf::Role::Target ? tg : sg;
    c.image(frameMeta(rt, key.frame));
    feedPicture(c, pic);
    done.store(solved + (total - solved - 1) * ++verifiedInputs / std::max<std::size_t>(1, identity.expected.size()));
  };
  // Publication identity: before any publication read, the Target picker must still select the same layer at the
  // same supported stage with the same positive cycle-safe evidence (SDK: re-query before each use). The published
  // manifest describes the Target the analysis captured; a picker that moved would publish evidence the render no
  // longer reproduces. Both roles are then resolved again through the same resolution used at analysis time and
  // compared in full - layer IDs, comp item, dimensions, rates, in point, duration, frame count and every frame
  // time - because a layer whose interval or timing changed describes different inputs even when its pixels are
  // identical. The freshly resolved roles serve the publication reads below.
  const auto refreshRoles = [&] {
    checkProject();
    const AEGP_LayerIDVal targetId2 = readTarget("publication");
    if (targetId2 != targetId)
      throw store::StoreError(store::Code::InputsChanged, "Inputs or settings changed during Generate/Analyse; press again");
    AEGP_LayerH targetLayer2 = nullptr;
    if (lay->AEGP_GetLayerFromLayerID(re.comp, targetId2, &targetLayer2) != A_Err_NONE || !targetLayer2)
      refuse("the chosen Target layer is not in this composition");
    AEGP_LayerH sourceLayer2 = nullptr;
    if (lay->AEGP_GetLayerFromLayerID(re.comp, sourceId, &sourceLayer2) != A_Err_NONE || !sourceLayer2)
      throw store::StoreError(store::Code::InputsChanged, "Source layer changed during Analyse.");
    const CompGrid gridNow = compGridOf(in->pica_basicP, re.comp);
    RoleTime tgNativeFresh = resolveRole(in->pica_basicP, targetLayer2, "target");
    RoleTime tgFresh = nativeRows ? tgNativeFresh : tickRole(in->pica_basicP, tgNativeFresh, gridNow);
    RoleTime sgFresh = resolveRole(in->pica_basicP, sourceLayer2, "source",direct);
    if (!sameCapture(tgFresh, tg) || !sameCapture(sgFresh, sg))
      throw store::StoreError(store::Code::InputsChanged, "Inputs or settings changed during Generate/Analyse; press again");
    // D6: the composition evidence the analysis used - the mask layer binding, its tick mapping and every placement of the
    // canvas - is read again (streams only, no pixels) and must be the same; otherwise the active result stays.
    if (analysis.recordVersion >= 2 && !nativeRows) {
      try {
        std::optional<MaskRole> maskFresh;
        if (customMask) {
          const MaskPick pick = readMask("publication");
          if (pick.id != maskPick.id || pick.stage != maskPick.stage) throw store::StoreError(store::Code::InputsChanged, kCompositionChanged);
          maskFresh.emplace(makeMaskRole(in->pica_basicP, pick.layer, pick.id, static_cast<std::int32_t>(pick.stage), gridNow, tgFresh));
          if (!sameMask(*maskFresh, *maskRole)) throw store::StoreError(store::Code::InputsChanged, kCompositionChanged);
        }
        requireFlatLayer(in->pica_basicP, targetLayer2, "Target", gridNow.motionBlur);
        requireFlatLayer(in->pica_basicP, sourceLayer2, "Source", gridNow.motionBlur);
        perf::AnalysisCanvas canvasNow = buildCompCanvas(in->pica_basicP, gridNow, tgNativeFresh, tgFresh, sgFresh, sourceLayer2,
                                                         analysis.canvas.sourceNominal.size(), maskFresh ? &*maskFresh : nullptr);
        if (!sameCanvas(canvasNow, analysis.canvas)) throw store::StoreError(store::Code::InputsChanged, kCompositionChanged);
        liveCanvas = std::move(canvasNow);
      } catch (const Refusal&) {
        // A layer that is no longer flat or placeable is a changed composition.
        throw store::StoreError(store::Code::InputsChanged, kCompositionChanged);
      }
    }
    tg = std::move(tgFresh);
    sg = std::move(sgFresh);
  };

  // D6: the mask content is checked out again, one row at a time, right before the durable switch. The post-channel
  // digest and the present flag of every row must equal the saved maskRows (and, when this very analysis read the rows, the
  // native receipt of every row must be the one it recorded); a mismatch keeps the active result.
  const auto recheckMask = [&] {
    if (!opt.followPerformance) return;  // the new modes read no mask again: the analysis inputs are held
    if (!customMask) return;
    std::vector<perf::MaskRow> rows;
    std::vector<ma::Digest> receipts;
    readMaskRows(&analysis.maskRows, rows, receipts);
    bool same = rows.size() == analysis.maskRows.size();
    for (std::size_t i = 0; same && i < rows.size(); ++i) {
      const perf::MaskRow& saved = analysis.maskRows[i];
      same = rows[i].present == saved.present && (!saved.present || rows[i].planeSha256 == saved.planeSha256);
      if (same && !identity.maskExpected.empty()) {
        const auto it = identity.maskExpected.find(tg.k0 + static_cast<std::int64_t>(i));
        same = it != identity.maskExpected.end() && it->second == receipts[i];
      }
    }
    if (!same) throw store::StoreError(store::Code::InputsChanged, kCompositionChanged);
  };
  refreshRoles();

  // AeIdentity uses store::digestInput on the actual analysis pixels.
  // Keep the independent final re-read in publish(), without a third pass.
  for (const auto& kv : identity.expected) job.recordInputDigest(kv.first, kv.second);

  store::PublishCallbacks callbacks;
  callbacks.reader = inputReader;
  callbacks.beforeRename = [&] {
    if(request.verifyDirectSource) {
      request.verifyDirectSource();
      if(callbacks.cancelled()) throw Aborted();
    }
    refreshRoles();
    recheckMask();
  };
  // Fresh balanced reads for the final settings and edits comparison (the drawOptions precedent: balanced
  // read-only checkout of the contiguous parameters, checked in on every exit), not the parameter array values
  // captured when Analyse was pressed.
  callbacks.settings = [&] { return settingsOf(drawOptions(in)); };
  callbacks.edits = [&] { return editsOf(drawOptions(in)); };
  callbacks.maskConnected = [] { return false; };
  callbacks.inputsHeld = !opt.followPerformance;  // the new modes: the analysis inputs are proven unchanged, not read again
  // Every store cancellation check - before and during re-verification, and the final check before the
  // durable rename and the manifest switch - refreshes the dialog on this thread: PF_Interrupt_CANCEL
  // caches the cancellation and returns normally; a genuine dialog failure throws by name. The dialog pump lets
  // the user change the picker and the controls, and the manifest mutation happens after the store's own settings
  // and edits comparison, so every pump re-verifies the live picker (layer, stage, cycle-safe evidence) and the
  // controls through fresh balanced drawOptions reads against the press-time values. A change throws the named
  // InputsChanged store failure: the cancelled callback's exceptions propagate out of the store unchanged (only the
  // switchManifest callback is remapped), and the previous result stays active.
  callbacks.cancelled = [&]() {
    pollCancel();
    if (cancelFlag.load()) return true;
    checkProject();
    // The host can dispatch pixel edits even after the last digest read.
    // The SDK timestamp covers render-affecting changes across the project.
    AEGP_TimeStamp now{};
    ck(renderClock->AEGP_GetCurrentTimestamp(&now), "AEGP_GetCurrentTimestamp(publication)");
    if (std::memcmp(&capturedAt, &now, sizeof now) != 0)
      throw store::StoreError(store::Code::InputsChanged, "Project changed during Analyse. The previous result stays active.");
    const AEGP_LayerIDVal targetId3 = readTarget("dialog pump");
    if (targetId3 != targetId)
      throw store::StoreError(store::Code::InputsChanged, "Inputs or settings changed during Generate/Analyse; press again");
    if (customMask) {
      const MaskPick pick = readMask("dialog pump");
      if (pick.id != maskPick.id || pick.stage != maskPick.stage)
        throw store::StoreError(store::Code::InputsChanged, kCompositionChanged);
    }
    const Options live = drawOptions(in);
    if (settingsOf(live) != snapshot.settings || !sameEdits(editsOf(live), snapshot.edits))
      throw store::StoreError(store::Code::InputsChanged, "Inputs or settings changed during Generate/Analyse; press again");
    return false;
  };
  callbacks.switchManifest = [&](const std::string& manifestText) {
    // Reached only after a durable publication. The previous manifest is kept if this fails.
    SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (!hs) return false;
    // The final progress update may have dispatched edits after the input
    // verification pass. Recheck timing once here, not once per input row.
    refreshRoles();
    PF_Handle replacement = newHandleText(hs.get(), manifestText);
    if (!replacement) return false;
    // As in Frame Repair, AE owns the previous arbitrary value and disposes
    // it via PF_Arbitrary_DISPOSE_FUNC. Never resize or unlock it here.
    if (dock::active) {
      dock::publish(ma2::kParamState, replacement, ma2::kParamStatus, uncertainNotices ? ma2::kStUncertain : ma2::kStAnalysed);
      return true;
    }
    auto& state = *params[ma2::kParamState];
    state.u.arb_d.value = replacement;
    state.uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
    return true;
  };
  job.publish(snapshot, callbacks);
  diag("analyseNow: publish done");
  progress.pump(total, total, true);
  progress.finish();

  AnalyseOutcome out;
  out.keys = analysis.recordVersion == 3;
  if (out.keys) {
    out.kept = analysis.kept;
    out.filled = analysis.filled;
    out.message = std::to_string(out.kept) + " kept, " + std::to_string(out.filled) + " filled in";
  } else {
    out.message = "Analysed " + std::to_string(analysis.recipes.size()) + " Target frame(s)";
  }
  for (const std::string& n : notices) {
    out.notice += (out.notice.empty() ? "" : " ") + n;
    // "Automatic used whole Source frames ..." is information; the others name frames that fell back to General.
    if (n.rfind("Automatic", 0) != 0) out.uncertain = true;
  }
  if (!out.notice.empty()) out.message += ". " + out.notice;
  if (analysis.timingKeySha256.size() >= 12) {
    out.timingKey = analysis.timingKeySha256.substr(0, 12);
    if (!out.keys) out.message += " (timing key " + out.timingKey + ")";
  }
  for (const std::string& line : perf::formatRefineReports(analysis)) diag(line);
  retimerGuard.armed = false;  // success: the caller's exportRetime updates and re-enables the Retimer
  return out;
}

// ======================================================================================================================
// E. SmartFX render
// ======================================================================================================================
// A checked-out result. Checked in on every exit (PF_CHECKIN_PARAM).
struct ParamCheckout {
  PF_InData* in;
  PF_ParamDef def{};
  bool held = false;
  explicit ParamCheckout(PF_InData* i) : in(i) {}
  ~ParamCheckout() {
    if (held) PF_CHECKIN_PARAM(in, &def);
  }
  ParamCheckout(const ParamCheckout&) = delete;
  ParamCheckout& operator=(const ParamCheckout&) = delete;
  PF_Err get(int index, A_long time, A_long step, A_u_long scale) {
    const PF_Err e = PF_CHECKOUT_PARAM(in, index, time, step, scale, &def);
    held = (e == PF_Err_NONE);
    return e;
  }
};

// The render plan of one frame, immutable and owned by the pre-render data.
struct DonorPlan {
  std::int64_t ordinal = 0;
  Q layerTime, frameDuration;
  ma::FrameMeta meta;
};
struct RenderPlan {
  PF_LRect thumbnail{};  // reduced host icon, never a full-resolution verification input
  bool sourceFormat = false;
  store::Manifest active;                 // the parsed active snapshot (immutable)
  store::OutputRecord row;                // the matched Target row
  ma::FrameMeta targetMeta;               // saved Target metadata for the row
  std::vector<DonorPlan> donors;          // solved donors of the row, in recipe order
  bool passthrough = false;               // no analysed row at this time: the Source is shown unchanged
};

// Parses the recipe text of a row into its comp-time interval, Target metadata and donor records.
void parseRecipe(const store::OutputRecord& rec, Q& start, Q& end, ma::FrameMeta& targetMeta, std::vector<DonorPlan>& donors, Q* effectStart = nullptr) {
  const std::string text(rec.recipe.begin(), rec.recipe.end());
  for (const std::string& line : split(text, '\n')) {
    if (line.empty()) continue;
    if (line.rfind("start=", 0) == 0) start = qParse(line.substr(6));
    else if (line.rfind("end=", 0) == 0) end = qParse(line.substr(4));
    else if (effectStart && line.rfind("effect-start=", 0) == 0) *effectStart = qParse(line.substr(13));
    else if (line.rfind("target=", 0) == 0) targetMeta = decodeMeta(line.substr(7));
    else if (line.rfind("donor=", 0) == 0) {
      const std::vector<std::string> f = split(line.substr(6), ';');
      if (f.size() != 4) refuse("the saved result has a damaged donor record");
      DonorPlan d;
      d.ordinal = std::stoll(f[0]);
      d.layerTime = qParse(f[1]);
      d.frameDuration = qParse(f[2]);
      d.meta = decodeMeta(f[3]);
      donors.push_back(d);
    }
  }
}

// The engine's original slot index from a saved sample payload name ("slot-<index>.rgba"). Refuses anything else.
std::uint32_t slotIndexFromName(const std::string& name) {
  if (name.size() < 11 || name.compare(0, 5, "slot-") != 0 || name.compare(name.size() - 5, 5, ".rgba") != 0)
    refuse("the saved result has a corrupt sample reference");
  std::uint64_t value = 0;
  for (std::size_t i = 5; i < name.size() - 5; ++i) {
    const char c = name[i];
    if (c < '0' || c > '9') refuse("the saved result has a corrupt sample reference");
    value = value * 10 + static_cast<std::uint64_t>(c - '0');
    if (value > 0xFFFFFFFFull) refuse("the saved result has a corrupt sample reference");
  }
  return static_cast<std::uint32_t>(value);
}

// Saved AE frames are native, zero-origin grids. Never size a Target checkout from the Source layer.
PF_LRect nativeRect(const ma::FrameMeta& m) {
  const auto w = m.format[2], h = m.format[3];
  if (m.format[0] || m.format[1] || w <= 0 || h <= 0 || w > std::numeric_limits<A_long>::max() ||
      h > std::numeric_limits<A_long>::max() || w * h > 16777216)
    refuse("the saved result has invalid native frame dimensions");
  return PF_LRect{0, 0, static_cast<A_long>(w), static_cast<A_long>(h)};
}

PF_Err smartPreRender(PF_InData* in, PF_OutData* out, PF_PreRenderExtra* x) {
  (void)out;
  auto plan = std::make_unique<RenderPlan>();
  std::string manifestText;
  {
    ParamCheckout co(in);
    const PF_Err e = co.get(ma2::kParamState, in->current_time, in->time_step, in->time_scale);
    if (e != PF_Err_NONE) refuse("the Motion Align 2 result could not be checked out (host error " + std::to_string(static_cast<int>(e)) + ")");
    SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (!hs) refuse("the handle suite is unavailable");
    manifestText = readHandleText(hs.get(), co.def.u.arb_d.value);
  }
  // Before the first Analyse use the same Source checkout as an unsolved time.
  if (!manifestText.empty()) {
    try {
      plan->active = store::parseManifest(manifestText);
    } catch (const store::StoreError& err) {
      refuse(store::renderFailureText(store::Kind::MotionAlign, in->current_time, err.reason()));
    }
    if (plan->active.kind != store::Kind::MotionAlign || plan->active.snapshot.outputs.empty())
      refuse("Invalid Motion Align 2 result.");
  }
  if (in->time_scale == 0) refuse("the host reported time scale 0");
  const Q now = qMake(in->current_time, in->time_scale);

  // Legacy recipes use the original zero-offset interpretation.
  Q targetStart{}, targetStep{};
  const store::OutputRecord* match = nullptr;
  ma::FrameMeta targetMeta;
  for (const store::OutputRecord& rec : plan->active.snapshot.outputs) {
    Q s = Q{}, e = Q{};
    ma::FrameMeta tm;
    std::vector<DonorPlan> ds;
    Q effectStart{0, 0};
    parseRecipe(rec, s, e, tm, ds, &effectStart);
    if (!effectStart.d) effectStart = s;
    const Q duration = qSub(e, s);
    if (!qLess(now, effectStart) && qLess(now, qAdd(effectStart, duration))) {
      targetStart = effectStart;
      targetStep = duration;
      match = &rec;
      targetMeta = tm;
      plan->donors = ds;
      break;
    }
  }

  const PF_LRect rq = x->input->output_request.rect;
  if (match && !plan->donors.empty())
    plan->sourceFormat = std::string(match->recipe.begin(),match->recipe.end()).find("\nsource-format=1\n")!=std::string::npos;
  PF_LRect full = match ? nativeRect(plan->sourceFormat ? plan->donors.front().meta : targetMeta) : PF_LRect{0, 0, in->width, in->height};
  // AE requests tiny project previews independently of the Viewer resolution.
  // Classify by the scaled whole frame, never by a small tile of a full render.
  const auto iconAxis = [](A_long size, const PF_RationalScale& scale) -> A_long {
    if (scale.num <= 0 || scale.den <= 8LL * scale.num) return 0;
    const auto pixels = (std::int64_t(size) * scale.num + scale.den - 1) / scale.den;
    return pixels > 0 && pixels <= 128 ? static_cast<A_long>(pixels) : 0;
  };
  if (match && !plan->donors.empty()) {
    const auto w = iconAxis(full.right, in->downsample_x);
    const auto h = iconAxis(full.bottom, in->downsample_y);
    if (w && h) full = plan->thumbnail = PF_LRect{0, 0, w, h};
  }
  PF_LRect res;
  res.left = std::max<A_long>(rq.left, full.left);
  res.top = std::max<A_long>(rq.top, full.top);
  res.right = std::min<A_long>(rq.right, full.right);
  res.bottom = std::min<A_long>(rq.bottom, full.bottom);
  if (res.right < res.left) res.right = res.left;
  if (res.bottom < res.top) res.bottom = res.top;

  if (!match) {
    // Outside every analysed row: the Source passes through unchanged (perf render contract).
    plan->passthrough = true;
    PF_RenderRequest req = x->input->output_request;
    req.rect = full;
    PF_CheckoutResult cr;
    std::memset(&cr, 0, sizeof cr);
    const PF_Err e = x->cb->checkout_layer(in->effect_ref, ma2::kParamInput, 4, &req, in->current_time, in->time_step, in->time_scale, &cr);
    if (e != PF_Err_NONE) refuse("the Source frame could not be requested (host error " + std::to_string(static_cast<int>(e)) + ")");
  } else if (plan->thumbnail.right) {
    // Use the mapped live donor for the icon. A downsampled checkout cannot
    // authenticate native pixel digests or authorize reuse of a saved sample.
    const auto& donor = plan->donors.front();
    const CoTime ct = makeCoTime(donor.layerTime, donor.frameDuration);
    PF_RenderRequest req = x->input->output_request;
    req.rect = nativeRect(donor.meta);
    req.channel_mask = PF_ChannelMask_ARGB;
    PF_CheckoutResult cr{};
    const PF_Err e = x->cb->checkout_layer(in->effect_ref, ma2::kParamInput, 2, &req, ct.time, ct.step, ct.scale, &cr);
    if (e != PF_Err_NONE) return e;
  } else {
    plan->row = *match;
    plan->targetMeta = targetMeta;
    // Every solved row declares at least one donor; an empty donor list is a corrupt recipe, refused before checkout.
    if (plan->donors.empty() || plan->donors.size() > 2) refuse("the saved result has a corrupt donor record");
    // Verify the exact analysed tick, including when a subframe request falls inside the row.
    PF_RenderRequest treq = x->input->output_request;
    treq.rect = nativeRect(targetMeta);
    treq.channel_mask = PF_ChannelMask_ARGB;
    PF_CheckoutResult tr;
    std::memset(&tr, 0, sizeof tr);
    const CoTime tick = makeCoTime(targetStart, targetStep);
    const PF_Err te = x->cb->checkout_layer(in->effect_ref, ma2::kParamTarget, 1, &treq, tick.time, tick.step, tick.scale, &tr);
    if (te != PF_Err_NONE) refuse("the Target layer could not be requested (host error " + std::to_string(static_cast<int>(te)) + ")");
    for (std::size_t d = 0; d < plan->donors.size() && d < 2; ++d) {
      const CoTime ct = makeCoTime(plan->donors[d].layerTime, plan->donors[d].frameDuration);
      PF_RenderRequest dreq = x->input->output_request;
      dreq.rect = nativeRect(plan->donors[d].meta);
      dreq.channel_mask = PF_ChannelMask_ARGB;
      PF_CheckoutResult dr;
      std::memset(&dr, 0, sizeof dr);
      const PF_Err de = x->cb->checkout_layer(in->effect_ref, ma2::kParamInput, static_cast<A_long>(2 + d), &dreq, ct.time, ct.step, ct.scale, &dr);
      if (de != PF_Err_NONE) refuse("a Source donor frame could not be requested (host error " + std::to_string(static_cast<int>(de)) + ")");
    }
  }
  x->output->result_rect = res;
  x->output->max_result_rect = full;
  x->output->solid = FALSE;
  x->output->flags = 0;
  x->output->pre_render_data = plan.release();
  x->output->delete_pre_render_data_func = [](void* p) { delete static_cast<RenderPlan*>(p); };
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

// The format of a checked-out world. Only ARGB 8/16/32-bpc is supported.
AEGP_WorldType worldType(SPBasicSuite* basic, const PF_EffectWorld* w) {
  SuiteRef<PF_WorldSuite2> ws(basic, kPFWorldSuite, kPFWorldSuiteVersion2);
  if (!ws) refuse("the PF World Suite v2 is unavailable");
  PF_PixelFormat pf = PF_PixelFormat_INVALID;
  if (ws->PF_GetPixelFormat(const_cast<PF_EffectWorld*>(w), &pf) != PF_Err_NONE) refuse("could not read the pixel format of a checked-out world");
  if (pf == PF_PixelFormat_ARGB32) return AEGP_WorldType_8;
  if (pf == PF_PixelFormat_ARGB64) return AEGP_WorldType_16;
  if (pf == PF_PixelFormat_ARGB128) return AEGP_WorldType_32;
  refuse("the checked-out world has an unsupported pixel format (only ARGB 8/16/32-bpc is supported)");
}

// Reads a checked-out world as a top-down Picture.
perf::Picture pictureOf(SPBasicSuite* basic, const PF_EffectWorld* w) {
  if (!w || !w->data || w->width <= 0 || w->height <= 0) refuse("the host returned no pixels");
  perf::Picture p;
  worldToPicture(worldType(basic, w), w->data, w->rowbytes, static_cast<std::uint32_t>(w->width),
                 static_cast<std::uint32_t>(w->height), p);
  return p;
}

// Engine reader for render: the checked-out inputs of this frame only. No host calls: the worlds are already checked out.
class RenderFrameReader : public perf::FrameReader {
 public:
  RenderFrameReader(SPBasicSuite* basic, const PF_EffectWorld* target, const PF_EffectWorld* d0, const PF_EffectWorld* d1,
                    const std::int64_t d0Ordinal, const std::int64_t d1Ordinal)
      : basic_(basic), target_(target), d0_(d0), d1_(d1), d0Ord_(d0Ordinal), d1Ord_(d1Ordinal) {}
  bool read(perf::Role role, std::int64_t frame, perf::Picture& out, std::string& error) override {
    try {
      if (role == perf::Role::Target) {
        out = pictureOf(basic_, target_);
        return true;
      }
      if (frame == d0Ord_ && d0_) {
        out = pictureOf(basic_, d0_);
        return true;
      }
      if (frame == d1Ord_ && d1_) {
        out = pictureOf(basic_, d1_);
        return true;
      }
      error = "a Source frame that the saved result does not record was requested";
      return false;
    } catch (const Refusal& r) {
      error = r.what();
      return false;
    }
  }

 private:
  SPBasicSuite* basic_;
  const PF_EffectWorld* target_;
  const PF_EffectWorld* d0_;
  const PF_EffectWorld* d1_;
  std::int64_t d0Ord_, d1Ord_;
};

// Verification reader for the store: the same checked-out pixels, identified by key.
void writeOutput(SPBasicSuite* basic, PF_SmartRenderCallbacks* cb, PF_InData* in, const perf::Picture& pic, bool solved = false) {
  PF_EffectWorld* outW = nullptr;
  const PF_Err e = cb->checkout_output(in->effect_ref, &outW);
  if (e != PF_Err_NONE || !outW || !outW->data) refuse("the output buffer could not be checked out");
  const AEGP_WorldType type = worldType(basic, outW);
  if (!shiftloom::ae::validWorld(outW->data, outW->width, outW->height, outW->rowbytes, pixelBytes(type)))
    refuse("invalid output pixel buffer or row stride");
  const std::int64_t ox = solved ? outW->origin_x : 0, oy = solved ? outW->origin_y : 0;
  if (ox < 0 || oy < 0 || (solved && (ox + outW->width > pic.width || oy + outW->height > pic.height)))
    refuse("the output region lies outside the solved Target frame");
  const std::int64_t w = std::min<std::int64_t>(outW->width, pic.width), h = std::min<std::int64_t>(outW->height, pic.height);
  for (std::int64_t y = 0; y < h; ++y) {
    std::uint8_t* row = static_cast<std::uint8_t*>(static_cast<void*>(outW->data)) + y * static_cast<std::ptrdiff_t>(outW->rowbytes);
    for (std::int64_t x = 0; x < w; ++x) {
      const float* s = &pic.rgba[static_cast<std::size_t>((y + oy) * pic.width + x + ox) * 4];
      if (type == AEGP_WorldType_8) {
        PF_Pixel8* o = reinterpret_cast<PF_Pixel8*>(row) + x;
        o->alpha = static_cast<A_u_char>(std::clamp(s[3], 0.0f, 1.0f) * 255.0f + 0.5f);
        o->red = static_cast<A_u_char>(std::clamp(s[0], 0.0f, 1.0f) * 255.0f + 0.5f);
        o->green = static_cast<A_u_char>(std::clamp(s[1], 0.0f, 1.0f) * 255.0f + 0.5f);
        o->blue = static_cast<A_u_char>(std::clamp(s[2], 0.0f, 1.0f) * 255.0f + 0.5f);
      } else if (type == AEGP_WorldType_16) {
        PF_Pixel16* o = reinterpret_cast<PF_Pixel16*>(row) + x;
        o->alpha = static_cast<A_u_short>(std::clamp(s[3], 0.0f, 1.0f) * 32768.0f + 0.5f);
        o->red = static_cast<A_u_short>(std::clamp(s[0], 0.0f, 1.0f) * 32768.0f + 0.5f);
        o->green = static_cast<A_u_short>(std::clamp(s[1], 0.0f, 1.0f) * 32768.0f + 0.5f);
        o->blue = static_cast<A_u_short>(std::clamp(s[2], 0.0f, 1.0f) * 32768.0f + 0.5f);
      } else {
        PF_PixelFloat* o = reinterpret_cast<PF_PixelFloat*>(row) + x;
        o->alpha = s[3];
        o->red = s[0];
        o->green = s[1];
        o->blue = s[2];
      }
    }
  }
}

PF_Err smartRender(PF_InData* in, PF_OutData* out, PF_SmartRenderExtra* x) {
  (void)out;
  const RenderPlan* plan = static_cast<const RenderPlan*>(x->input->pre_render_data);
  if (!plan) refuse("internal: SmartRender ran without PreRender data");
  SuiteRef<PF_WorldSuite2> wsCheck(in->pica_basicP, kPFWorldSuite, kPFWorldSuiteVersion2);
  if (!wsCheck) refuse("the PF World Suite v2 is unavailable");

  if (plan->passthrough) {
    LayerPix src(in, x->cb, 4);
    src.get();
    perf::Picture pic = pictureOf(in->pica_basicP, src.w);
    writeOutput(in->pica_basicP, x->cb, in, pic);
    return PF_Err_NONE;
  }

  if (plan->thumbnail.right) {
    LayerPix donor(in, x->cb, 2);
    donor.get();
    const auto src = pictureOf(in->pica_basicP, donor.w);
    perf::Picture icon;
    icon.width = icon.formatWidth = plan->thumbnail.right;
    icon.height = icon.formatHeight = plan->thumbnail.bottom;
    icon.rgba.resize(icon.width * icon.height * 4);
    for (std::uint32_t y = 0; y < icon.height; ++y) {
      const auto sy = (2 * y + 1) * src.height / (2 * icon.height);
      for (std::uint32_t col = 0; col < icon.width; ++col) {
        const auto sx = (2 * col + 1) * src.width / (2 * icon.width);
        std::copy_n(src.rgba.data() + (sy * src.width + sx) * 4, 4,
                    icon.rgba.data() + (y * icon.width + col) * 4);
      }
    }
    writeOutput(in->pica_basicP, x->cb, in, icon, true);
    return PF_Err_NONE;
  }

  LayerPix tgt(in, x->cb, 1), d0(in, x->cb, 2), d1(in, x->cb, 3);
  tgt.get();
  if (plan->donors.size() > 0) d0.get();
  if (plan->donors.size() > 1) d1.get();
  const std::int64_t d0Ord = plan->donors.size() > 0 ? plan->donors[0].ordinal : -1;
  const std::int64_t d1Ord = plan->donors.size() > 1 ? plan->donors[1].ordinal : -1;

  const auto checkWorld = [&](const char* role, const PF_EffectWorld* w, const ma::FrameMeta& meta) {
    const auto rect = nativeRect(meta);
    if (!w || !w->data) refuse(std::string(role) + " checkout returned no pixels");
    if (w->width != rect.right || w->height != rect.bottom || w->origin_x || w->origin_y) {
      std::ostringstream msg;
      msg << role << " frame " << meta.frame << " expected " << rect.right << "x" << rect.bottom
          << " at 0,0; got " << w->width << "x" << w->height << " at " << w->origin_x << "," << w->origin_y
          << ", " << x->input->bitdepth << " bpc, scale " << in->downsample_x.num << "/" << in->downsample_x.den
          << " x " << in->downsample_y.num << "/" << in->downsample_y.den << ". Use Full resolution.";
      refuse(msg.str());
    }
  };
  checkWorld("Target", tgt.w, plan->targetMeta);
  for (std::size_t i = 0; i < plan->donors.size(); ++i)
    checkWorld("Source", i == 0 ? d0.w : d1.w, plan->donors[i].meta);

  // Verify through the store (the saved files and every recorded input digest). Any mismatch is the named F-4 / M-5 text.
  RenderFrameReader engineReader(in->pica_basicP, tgt.w, plan->donors.size() > 0 ? d0.w : nullptr, plan->donors.size() > 1 ? d1.w : nullptr,
                                 d0Ord, d1Ord);
  store::InputReader storeReader = [&](const store::InputKey& key, store::FrameConsumer& c) {
    const PF_EffectWorld* w = nullptr;
    ma::FrameMeta meta;
    if (key.role == store::Role::Target) {
      w = tgt.w;
      meta = plan->targetMeta;
    } else {
      for (const DonorPlan& dp : plan->donors) {
        if (dp.ordinal != key.frame) continue;
        meta = dp.meta;
        w = dp.ordinal == d0Ord ? d0.w : d1.w;
      }
    }
    if (!w) refuse("a required input is not available for this frame");
    const perf::Picture pic = pictureOf(in->pica_basicP, w);
    c.image(meta);
    feedPicture(c, pic);
  };
  store::RenderResult verified;
  try {
    verified = store::verifyForRender(plan->active, plan->row.frame, "main", false, storeReader);
  } catch (const store::StoreError& err) {
    refuse(err.what());
  }
  if (verified.files.empty()) refuse("the saved result has no analysis record");

  perf::Analysis analysis;
  std::string parseError;
  const std::string analysisText(verified.files[0].begin(), verified.files[0].end());
  if (!perf::parseAnalysis(analysisText, analysis, parseError)) refuse("the saved analysis is damaged: " + parseError);

  SampleSlots slots;
  if (verified.files.size() != plan->row.files.size()) refuse("the saved result has a corrupt record");
  for (std::size_t i = 1; i < verified.files.size(); ++i) {
    // The payload name carries the engine's original slot index, so the sparse per-row list loads each saved sample
    // under exactly the slot the reconstruction asks for. Anything else is a corrupt reference.
    const std::uint32_t slot = slotIndexFromName(plan->row.files[i]);
    slots.load(slot, std::move(verified.files[i]));
  }

  // Reconstruction: the shared engine, with the verified frames only.
  RoleTime dummyT, dummyS;  // identity holds only the saved digests (render mode)
  AeIdentity identity(dummyT, dummyS);
  for (const store::InputRecord& ir : plan->active.inputs) identity.expected[ir.key] = ir.digest;
  for (const DonorPlan& dp : plan->donors) identity.metas[store::InputKey{store::Role::Source, dp.ordinal, "main"}] = dp.meta;
  identity.metas[store::InputKey{store::Role::Target, plan->row.frame, "main"}] = plan->targetMeta;

  perf::RenderSources sources;
  sources.sourceFormat=plan->sourceFormat;
  sources.reader = &engineReader;
  sources.identity = &identity;
  sources.slots = &slots;
  sources.expectedOpenCvDir = "";
  sources.verifyMask = false;  // AE: the mask is analysis-only; render never re-reads it.
  perf::Picture result;
  perf::Failure failure;
  const perf::Status status = perf::render(analysis, plan->row.frame, sources, result, failure);
  if (status != perf::Status::Ok) refuse(failure.message.empty() ? std::string("the reconstruction failed") : failure.message);
  writeOutput(in->pica_basicP, x->cb, in, result, true);
  return PF_Err_NONE;
}

}  // namespace

// ======================================================================================================================
// D2. Command dispatch and plug-in registration
// ======================================================================================================================
namespace {

PF_Err globalSetup(PF_InData* in, PF_OutData* out) {
  out->my_version = ma2::kEffectVersion;
  out->out_flags = ma2::kOutFlags;
  out->out_flags2 = ma2::kOutFlags2;
  SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  if (!util) {
    setMessage(out, "Shiftloom Motion Align 2: the AEGP Utility Suite is unavailable in this After Effects build.");
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  AEGP_PluginID id = 0;
  if (util->AEGP_RegisterWithAEGP(nullptr, ma2::kEffectName, &id) != A_Err_NONE) {
    setMessage(out, "Shiftloom Motion Align 2: could not register with the AEGP layer.");
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  g_pluginId = id;
  return PF_Err_NONE;
}

#include "ExportRetime.inl"
#include "PanelAction.inl"
UiIdentity buttonIdentity(PF_InData* in, const PF_HandleSuite1* hs) {
  auto ui=readUi(hs,in->sequence_data);
  if (!ui.valid) {
    const auto owner=dock::buttonOwner(in,ma2::kMatchName,ma2::kParamDetectCuts);
    ui.valid=uiGeneration.load();
    ui.compItemId=owner.comp;
    ui.layerId=owner.layer;
    ui.detectCutsStreamId=owner.stream;
  }
  return ui;
}
PF_Err userChangedParam(PF_InData* in, PF_OutData* out, PF_ParamDef* params[], void* extra) {
  const PF_UserChangedParamExtra* ux = static_cast<const PF_UserChangedParamExtra*>(extra);
  if (!ux) return PF_Err_NONE;
  if (ux->param_index == ma2::kParamStorage) {
    try { storage::edit(in); } catch (const std::exception& e) { setMessage(out,e.what()); }
    return PF_Err_NONE;
  }
  if (ux->param_index == ma2::kParamExport) {
    try {
      SuiteRef<PF_HandleSuite1> hs(in->pica_basicP,kPFHandleSuite,kPFHandleSuiteVersion1);
      if (!hs) refuse("Missing handle suite");
      exportRetime(in,buttonIdentity(in,hs.get()),stateTextForDraw(in),false);
    } catch (const std::exception& e) { setMessage(out,e.what()); }
    return PF_Err_NONE;
  }
  if (ux->param_index == ma2::kParamReset) {
    try {
      SuiteRef<PF_HandleSuite1> hs(in->pica_basicP,kPFHandleSuite,kPFHandleSuiteVersion1);
      if (!hs) refuse("Missing handle suite");
      exportRetime(in,buttonIdentity(in,hs.get()),readHandleText(hs.get(),params[ma2::kParamState]->u.arb_d.value),true);
    } catch (const std::exception& e) { setMessage(out,e.what()); }
    return PF_Err_NONE;
  }
  if (ux->param_index == ma2::kParamSampling) {
    // Engine edited in Effect Controls (the eye does not matter): the plug-in-made Retimer follows at once and keeps its timing.
    const int model = retimerInterpolatorFor(static_cast<int>(params[ma2::kParamSampling]->u.pd.value));
    if (model) {
      try {
        SuiteRef<PF_HandleSuite1> hs(in->pica_basicP,kPFHandleSuite,kPFHandleSuiteVersion1);
        if (!hs) refuse("Missing handle suite");
        setPairedRetimerInterpolator(in, buttonIdentity(in,hs.get()), model);
      } catch (const std::exception& e) {
        // No dialog: the panel writes this value inside its own action, and Analyse updates the Retimer itself.
        diag(std::string("engine choice not passed to the Retimer: ") + e.what());
      }
    }
  }
  if (ux->param_index == ma2::kParamAnalysis) {
    applyAnalysisChoice(in, params);
    refreshAnalysisVisibility(in, readOptions(params));
  }
  if (ux->param_index == ma2::kParamAnalyze) {
    SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
    try {
      const UiIdentity ui = buttonIdentity(in,hs.get());
      const AnalyseOutcome r = analyseNow(in, params, ui);
      setStatus(params, r.uncertain ? ma2::kStUncertain : ma2::kStAnalysed);
      diag(r.message);
      if (!r.notice.empty()) setMessage(out, std::string("Shiftloom Motion Align 2: ") + r.notice);
      // Like adding RIFE: the paired Retimer is added or updated with the analysed keys. A failure here keeps the saved analysis and Status.
      try {
        exportRetime(in, ui, readHandleText(hs.get(), params[ma2::kParamState]->u.arb_d.value), true);
      } catch (const std::exception& e) {
        setMessage(out, e.what());
      }
    } catch (const Aborted&) {
      diag("analyse: cancelled");
      setStatus(params, ma2::kStCancelled);
    } catch (const Refusal& r) {
      diag(std::string("analyse: error: ") + r.what());
      setStatus(params, ma2::kStRefused);
      setMessage(out, std::string("Shiftloom Motion Align 2: ") + r.what());
    } catch (const std::bad_alloc&) {
      diag("analyse: error: out of memory");
      setStatus(params, ma2::kStRefused);
      setMessage(out, "Shiftloom Motion Align 2: out of memory during Analyse.");
    } catch (const store::StoreError& e) {
      // The store's cancelled contract: a cancellation check observed the user's Cancel, so this is a
      // cancellation, never a generic refusal. Every other named store failure refuses with its own text.
      if (e.code() == store::Code::Cancelled) {
        setStatus(params, ma2::kStCancelled);
      } else {
        setStatus(params, ma2::kStRefused);
        setMessage(out, std::string("Shiftloom Motion Align 2: ") + e.what());
      }
    } catch (const std::exception& e) {
      setStatus(params, ma2::kStRefused);
      setMessage(out, std::string("Shiftloom Motion Align 2: ") + e.what());
    }
    return PF_Err_NONE;
  }
  // Any other edit: a pending line only when the settings or edits differ from the active snapshot (S-2a). Render unaffected.
  const A_long sv = params[ma2::kParamStatus]->u.pd.value;
  if (sv == ma2::kStAnalysed || sv == ma2::kStUncertain || sv == ma2::kStPending) {
    SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (hs) {
      const std::string text = readHandleText(hs.get(), params[ma2::kParamState]->u.arb_d.value);
      if (!text.empty()) {
        try {
          const store::Manifest active = store::parseManifest(text);
          Options o = readOptions(params);
          fillMaskLayer(in, o);
          const store::Pending p = store::pendingChanges(active, settingsOf(o), editsOf(o));
          const bool uncertain = std::any_of(active.snapshot.outputs.begin(), active.snapshot.outputs.end(),
              [](const auto& row) { return row.state != store::OutputState::Resolved; });
          setStatus(params, (p.edits || p.settings) ? ma2::kStPending : (uncertain ? ma2::kStUncertain : ma2::kStAnalysed));
        } catch (const std::exception&) {
          // A damaged or newer manifest is reported at render; Status keeps its value here.
        }
      }
    }
  }
  return PF_Err_NONE;
}

// Cosmetic only (PF_UpdateParamUI allows the name): an older project's Analysis row names the legacy mode it is using.
// The only write is the remembered explicit Analysis mode in the sequence data (finding #11). Sent by After Effects only when the effect declares PF_OutFlag_SEND_UPDATE_PARAMS_UI (see kOutFlags).
PF_Err updateParamsUi(PF_InData* in, PF_ParamDef* params[]) {
  std::string name = "Analysis";
  {
    SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (hs) writeLastExplicit(hs.get(), static_cast<PF_Handle>(in->sequence_data), static_cast<std::int32_t>(params[ma2::kParamAnalysis]->u.pd.value));
  }
  if (params[ma2::kParamAnalysis]->u.pd.value == ma2::kAnalysisSaved) {
    const perf::AnalysisMode legacy = legacyMode(params[ma2::kParamFollow]->u.bd.value != 0, params[ma2::kParamPriority]->u.pd.value);
    name += std::string(" (saved: ") + analysisLabel(legacy) + ")";
  }
  refreshAnalysisVisibility(in, readOptions(params));
  SuiteRef<PF_ParamUtilsSuite3> utils(in->pica_basicP, kPFParamUtilsSuite, kPFParamUtilsSuiteVersion3);
  if (!utils) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  PF_ParamDef def = *params[ma2::kParamAnalysis];
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "%s", name.c_str());
  return utils->PF_UpdateParamUI(in->effect_ref, ma2::kParamAnalysis, &def);
}

PF_Err entryPoint(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], void* extra) {
  switch (cmd) {
    case PF_Cmd_COMPLETELY_GENERAL: return panelAction(in_data,extra);
    case PF_Cmd_GLOBAL_SETUP:
      return globalSetup(in_data, out_data);
    case PF_Cmd_PARAMS_SETUP:
      return paramsSetup(in_data, out_data);
    case PF_Cmd_SEQUENCE_SETUP:
      return sequenceSetup(in_data, out_data);
    case PF_Cmd_SEQUENCE_RESETUP:
      return sequenceResetup(in_data, out_data);
    case PF_Cmd_SEQUENCE_SETDOWN:
      return sequenceSetdown(in_data);
    case PF_Cmd_ARBITRARY_CALLBACK:
      return arbCallback(in_data, out_data, extra);
    case PF_Cmd_USER_CHANGED_PARAM:
      return userChangedParam(in_data, out_data, params, extra);
    case PF_Cmd_UPDATE_PARAMS_UI:
      return updateParamsUi(in_data, params);
    case PF_Cmd_EVENT:
      return handleEvent(in_data, out_data, extra);
    case PF_Cmd_SMART_PRE_RENDER:
      return smartPreRender(in_data, out_data, static_cast<PF_PreRenderExtra*>(extra));
    case PF_Cmd_SMART_RENDER:
      return smartRender(in_data, out_data, static_cast<PF_SmartRenderExtra*>(extra));
    case PF_Cmd_RENDER:
      setMessage(out_data, "Shiftloom Motion Align 2 requires SmartFX rendering (After Effects 26.5 or later).");
      return PF_Err_BAD_CALLBACK_PARAM;
    default:
      return PF_Err_NONE;
  }
}

}  // namespace

SHIFTLOOM_MA2_AE_EXPORT PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
                                                        SPBasicSuite* inSPBasicSuitePtr, const char* inHostName, const char* inHostVersion) {
  (void)inSPBasicSuitePtr;
  (void)inHostName;
  (void)inHostVersion;
  PF_Err result = PF_Err_INVALID_CALLBACK;
  PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, ma2::kEffectName, ma2::kMatchName, ma2::kCategory, AE_RESERVED_INFO, "EffectMain",
                          "https://shiftloom.invalid/motion-align-2");
  return result;
}

SHIFTLOOM_MA2_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output,
                                          void* extra) {
  (void)output;
  try {
    return entryPoint(cmd, in_data, out_data, params, extra);
  } catch (const Aborted&) {
    return PF_Interrupt_CANCEL;
  } catch (const Refusal& r) {
    setMessage(out_data, std::string("Shiftloom Motion Align 2: ") + r.what());
    return PF_Err_BAD_CALLBACK_PARAM;
  } catch (const std::bad_alloc&) {
    return PF_Err_OUT_OF_MEMORY;
  } catch (const std::exception& e) {
    setMessage(out_data, std::string("Shiftloom Motion Align 2: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (...) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
}

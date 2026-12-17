// Shiftloom Frame Repair - After Effects 26.5 adapter (plan R3.1 T16). See FrameRepairAE.h.
//
// IMPLEMENTATION STATUS (source only; not compiled here, not run in an After Effects session yet):
//   Connected: GLOBAL/PARAMS setup (Engine popup, Analyse, Generate, hidden state, and the read-only Status and Results
//   folder custom UI rows registered through PF_REGISTER_UI), the supervised Analyse and Generate transactions (UI thread,
//   progress with cancel, undo group, exact marker-start revalidation, rollback of own insertions), the Generate publication
//   through store::PublishJob (read-time recording of every evaluated input, fresh publication re-read, durable publish,
//   undoable CHANGED_VALUE manifest switch), the transient
//   sequence-data lifecycle (invalid on setup, resetup, duplication and flatten), SmartFX pre-render/render through
//   store::verifyForRender with restoreAlpha, the PF_Cmd_EVENT / PF_Event_DRAW handler for the Status and Results rows
//   (DRAWBOT text via PF_EffectCustomUISuite2::PF_GetDrawingReference), the identity capture during the Status draw
//   (comp item ID, layer ID, Engine stream unique ID; PF interface calls only inside that draw), and the upstream Source read
//   (AEGP_NewFromUpstreamOfEffect, AEGP_RenderAndCheckoutLayerFrame, AEGP_GetReceiptWorld, AEGP_WorldSuite3 accessors).
//   Pending-edit Status lines ("Markers changed since Generate", "Settings changed since Generate") are compared in the Status
//   DRAW only, through store::pendingChanges against the exact ordered Source marker starts. Render uses the active snapshot
//   only. Generate's upstream reads poll cancellation through AEGP_RenderAndCheckoutLayerFrame.
//   Not verified: every name marked UNVERIFIED below, the Windows build and the runtime behaviour.
//
// UNVERIFIED SDK assumptions: every call marked "UNVERIFIED" uses a name or argument order taken from the T4 evidence
// (build/r31-evidence) or from memory and must be confirmed against the SDK 27 headers on the Windows build host.
// Analyse and Generate sample visible parent-comp ticks. The marker stream
// and SmartFX checkouts stay in layer time. Existing v2 repairs keep their
// original source-rate sample times until the user generates a replacement.

#include "AEConfig.h"
#include "AE_EffectVers.h"
#include "AE_PluginData.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_Macros.h"
#include "AE_EffectCBSuites.h"
#include "AE_GeneralPlug.h"
#include "after_effects/Panel.h"
#include "AE_EffectSuites.h"
#include "adobesdk/DrawbotSuite.h"

#include "after_effects/WorldLayout.h"
#include "after_effects_fr/FrameRepairAE.h"
#include "framerepair/FrameRepair.h"
#include "framerepair/Memory.h"
#include "store/ResultStore.h"
#include "store/Internal.h"
#include <fstream>

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fr = shiftloom::fr;
namespace st = shiftloom::store;
namespace ma = shiftloom::ma;
namespace ae = shiftloom::fr::ae;

static_assert(ae::kEffectVersion == 525825, "PiPL version");
static_assert(ae::kOutFlags ==
                  (PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_NON_PARAM_VARY | PF_OutFlag_WIDE_TIME_INPUT |
                   PF_OutFlag_SEQUENCE_DATA_NEEDS_FLATTENING | PF_OutFlag_CUSTOM_UI),
              "out flags");

namespace {

// A user-facing refusal: the operation cannot be done as supported. Never a silent fallback.
struct Refusal : std::runtime_error {
  using std::runtime_error::runtime_error;
};
[[noreturn]] void refuse(const std::string& why) { throw Refusal(why); }

// ======================================================================================================================
// A. Host SDK helpers (same shape as the frozen Motion Align adapter)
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
// PanelHost.inl logs dock action failures through diag(). Frame Repair has no persistent plugin log, so this is a no-op.
inline void diag(const std::string&) {}
#include "after_effects/Storage.inl"
#include "after_effects/PanelHost.inl"


// The single explicit composition-local raster domain of this adapter. Every saved input key, output record, lookup, render
// verification and frame metadata uses it. It is not a host view selector: After Effects gives this effect no view identifier.
constexpr const char* kAeView = "ae-single-raster";
st::InputKey sourceKey(std::int64_t frame) { return st::InputKey{st::Role::Source, frame, std::string(kAeView)}; }

void setMessage(PF_OutData* out, const std::string& msg) {
  std::snprintf(out->return_msg, sizeof(out->return_msg), "%s", msg.c_str());
  out->out_flags |= PF_OutFlag_DISPLAY_ERROR_MESSAGE;
}

struct Suites {
  SuiteRef<AEGP_PFInterfaceSuite1> pfi;
  SuiteRef<AEGP_ProjSuite6> proj;
  SuiteRef<AEGP_ItemSuite9> item;
  SuiteRef<AEGP_CompSuite13> comp;
  SuiteRef<AEGP_LayerSuite9> layer;
  SuiteRef<AEGP_EffectSuite5> effect;
  SuiteRef<AEGP_StreamSuite6> stream;
  SuiteRef<AEGP_KeyframeSuite5> keyframe;  // UNVERIFIED: marker streams are read and written through the keyframe suite
  SuiteRef<AEGP_FootageSuite5> footage;    // source footage interpretation (SDK 27; kAEGPFootageSuiteVersion5 frozen AE 10.0)
  SuiteRef<AEGP_UtilitySuite6> util;
  SuiteRef<AEGP_LayerRenderOptionsSuite2> lro;  // AEGP_NewFromUpstreamOfEffect, SetTime, SetWorldType, Dispose (SDK 27)
  SuiteRef<AEGP_RenderSuite5> render;           // AEGP_RenderAndCheckoutLayerFrame, AEGP_GetReceiptWorld, AEGP_CheckinFrame (SDK 27)
  SuiteRef<AEGP_WorldSuite3> aegpWorld;         // receipt world accessors (SDK 27)
  SuiteRef<PF_WorldSuite2> world;
  SuiteRef<PF_HandleSuite1> handle;
  SuiteRef<PFAppSuite6> app;  // SDK 27 AE_EffectSuites.h PFAppSuite6 (frozen AE 13.1); kPFAppSuite / kPFAppSuiteVersion6

  explicit Suites(SPBasicSuite* b)
      : pfi(b, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1),
        proj(b, kAEGPProjSuite, kAEGPProjSuiteVersion6),
        item(b, kAEGPItemSuite, kAEGPItemSuiteVersion9),
        comp(b, kAEGPCompSuite, kAEGPCompSuiteVersion13),
        layer(b, kAEGPLayerSuite, kAEGPLayerSuiteVersion9),
        effect(b, kAEGPEffectSuite, kAEGPEffectSuiteVersion5),
        stream(b, kAEGPStreamSuite, kAEGPStreamSuiteVersion6),
        keyframe(b, kAEGPKeyframeSuite, kAEGPKeyframeSuiteVersion5),
        footage(b, kAEGPFootageSuite, kAEGPFootageSuiteVersion5),
        util(b, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6),
        lro(b, kAEGPLayerRenderOptionsSuite, kAEGPLayerRenderOptionsSuiteVersion2),
        render(b, kAEGPRenderSuite, kAEGPRenderSuiteVersion5),
        aegpWorld(b, kAEGPWorldSuite, kAEGPWorldSuiteVersion3),
        world(b, kPFWorldSuite, kPFWorldSuiteVersion2),
        handle(b, kPFHandleSuite, kPFHandleSuiteVersion1),
        app(b, kPFAppSuite, kPFAppSuiteVersion6) {}
};

// ======================================================================================================================
// B. Exact rationals (reduced int64, positive denominator). Every overflow refuses; nothing is rounded.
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
const char* kTimeOverflow = "time arithmetic overflowed (times are not exactly representable)";
Q qAdd(const Q& a, const Q& b) {
  const std::int64_t g = gcd64(a.d, b.d), ad = a.d / g, bd = b.d / g;
  std::int64_t t1, t2, num, den;
  if (mulOv(a.n, bd, t1) || mulOv(b.n, ad, t2) || addOv(t1, t2, num) || mulOv(a.d, bd, den)) refuse(kTimeOverflow);
  return qMake(num, den);
}
Q qNeg(const Q& a) { return Q{-a.n, a.d}; }
Q qSub(const Q& a, const Q& b) { return qAdd(a, qNeg(b)); }
Q qMul(const Q& a, const Q& b) {
  std::int64_t n, d;
  if (mulOv(a.n, b.n, n) || mulOv(a.d, b.d, d)) refuse(kTimeOverflow);
  return qMake(n, d);
}
Q qDiv(const Q& a, const Q& b) {
  if (b.n == 0) refuse("internal: division by a zero time");
  std::int64_t n, d;
  if (mulOv(a.n, b.d, n) || mulOv(a.d, b.n, d)) refuse(kTimeOverflow);
  return qMake(n, d);
}
int qCmp(const Q& a, const Q& b) {
  std::int64_t l, r;
  if (mulOv(a.n, b.d, l) || mulOv(b.n, a.d, r)) refuse(kTimeOverflow);
  return l < r ? -1 : (l > r ? 1 : 0);
}
std::int64_t qFloor(const Q& a) {
  std::int64_t q = a.n / a.d;
  if ((a.n % a.d != 0) && (a.n < 0)) --q;
  return q;
}
std::int64_t qCeil(const Q& a) {
  std::int64_t c = a.n / a.d;
  if ((a.n % a.d != 0) && (a.n > 0)) ++c;
  return c;
}
Q qFromTime(const A_Time& t) {
  if (t.scale == 0) refuse("internal: a time has a zero scale");
  return qMake(static_cast<std::int64_t>(t.value), static_cast<std::int64_t>(t.scale));
}
A_Time toATime(const Q& q) {
  if (q.n > std::numeric_limits<A_long>::max() || q.n < std::numeric_limits<A_long>::min() ||
      q.d > static_cast<std::int64_t>(std::numeric_limits<A_u_long>::max()))
    refuse("a frame time is not representable by the host (time out of range)");
  A_Time t;
  t.value = static_cast<A_long>(q.n);
  t.scale = static_cast<A_u_long>(q.d);
  return t;
}

// Exact rational for a double produced by dividing integers (continued fractions, bit-exact round trip, bounded denominator).
// Frozen MotionAlignAE.cpp precedent: a rate that does not round-trip exactly is refused, never approximated.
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

// A host checkout time expressed as one exact scale shared by a layer time and the frame duration (frozen MotionAlign2AE.cpp
// makeCoTime): the scale is the LCM of the two denominators, time/step are signed A_long and the scale a positive A_u_long.
// A time that does not fit is refused; nothing is floored.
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
  if (mulOv(te.n, L / te.d, t) || mulOv(fd.n, L / fd.d, st) || t > std::numeric_limits<A_long>::max() ||
      t < std::numeric_limits<A_long>::min() || st > std::numeric_limits<A_long>::max() || st <= 0)
    refuse("a frame time does not fit the host time range at its exact scale");
  CoTime c;
  c.time = static_cast<A_long>(t);
  c.step = static_cast<A_long>(st);
  c.scale = static_cast<A_u_long>(L);
  return c;
}

// ======================================================================================================================
// C. Manifest parameter (kParamState) and handle text
// ======================================================================================================================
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
  if (!p) refuse("the Frame Repair state parameter could not be locked");
  std::memcpy(text.data(), p, n);
  hs->host_unlock_handle(h);
  if (n == 1 && text[0] == 0) text.clear();
  return text;
}

// Arbitrary-data callbacks: the parameter holds the manifest text verbatim. Non-time-varying, so interpolation keeps the left value.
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
        PF_Handle h = newHandleText(hs.get(), readHandleText(hs.get(), x->u.copy_func_params.src_arbH));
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
        *x->u.compare_func_params.compareP =
            readHandleText(hs.get(), x->u.compare_func_params.a_arbH) == readHandleText(hs.get(), x->u.compare_func_params.b_arbH)
                ? PF_ArbCompare_EQUAL
                : PF_ArbCompare_NOT_EQUAL;
        return PF_Err_NONE;
      case PF_Arbitrary_PRINT_SIZE_FUNC:
        *x->u.print_size_func_params.print_sizePLu = 1;
        return PF_Err_NONE;
      case PF_Arbitrary_PRINT_FUNC: {
        // SDK 27 AE_Effect.h print_func_params: print_bufferPC / print_sizeLu. Empty description,
        // bounded null-terminated write within the declared buffer size.
        auto& pp = x->u.print_func_params;
        if (!pp.print_bufferPC || !pp.print_sizeLu) return PF_Err_BAD_CALLBACK_PARAM;
        pp.print_bufferPC[0] = '\0';
        return PF_Err_NONE;
      }
      case PF_Arbitrary_SCAN_FUNC:
        return PF_Err_CANNOT_PARSE_KEYFRAME_TEXT;
      default:
        return PF_Err_NONE;
    }
  } catch (const std::bad_alloc&) {
    return PF_Err_OUT_OF_MEMORY;
  } catch (...) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
}

// ======================================================================================================================
// D. Transient instance identity (sequence data). Never flattened, never a usable association after setup, resetup or
//    duplication. Captured only from a permitted Status DRAW (not connected in this build; see the status note above).
// ======================================================================================================================
constexpr std::uint32_t kTransientMagic = 0x46524149u;  // "FRAI"
struct Transient {
  char lastAnalysis[256]{};
  std::uint32_t magic = 0;
  std::int32_t valid = 0;
  A_long compItemId = 0;
  A_long layerId = 0;
  std::int32_t streamId = 0;  // AEGP_GetUniqueStreamID of the Engine parameter stream (session-unique)
};

// Returns a handle holding an invalid transient record. Used for setup, resetup and flatten.
PF_Handle newTransientHandle(const PF_HandleSuite1* hs) {
  PF_Handle h = hs->host_new_handle(static_cast<A_HandleSize>(sizeof(Transient)));
  if (!h) return nullptr;
  void* p = hs->host_lock_handle(h);
  if (!p) {
    hs->host_dispose_handle(h);
    return nullptr;
  }
  Transient t;
  std::memcpy(p, &t, sizeof t);
  hs->host_unlock_handle(h);
  return h;
}

// Invalidates a live transient record in place (resetup, after duplication). Records of another size are replaced.
PF_Handle resetupTransient(const PF_HandleSuite1* hs, PF_Handle existing) {
  // AE locks incoming sequence data for the callback, including on re-entry.
  if (!existing || hs->host_get_handle_size(existing) != sizeof(Transient) || !*existing) {
    PF_Handle replacement = newTransientHandle(hs);
    if (replacement && existing) hs->host_dispose_handle(existing);
    return replacement;
  }
  Transient t{};
  std::memcpy(*existing, &t, sizeof t);
  return existing;
}

// Allocates the empty flat replacement first, so an allocation failure leaves the live sequence data untouched.
PF_Err flatSequenceHandle(PF_InData* in, PF_OutData* out, bool disposeLive) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  PF_Handle flat = newTransientHandle(hs.get());  // Initialized invalid identity, never a zero-byte allocation.
  if (!flat) return PF_Err_OUT_OF_MEMORY;  // allocation failure: the live handle stays intact
  if (disposeLive && in->sequence_data) hs->host_dispose_handle(in->sequence_data);
  out->sequence_data = flat;
  return PF_Err_NONE;
}

// Reads the captured identity for an operation. Refuses when none is valid.
Transient readTransient(const PF_HandleSuite1* hs, PF_Handle h) {
  if (!h || hs->host_get_handle_size(h) != sizeof(Transient)) refuse("Frame Repair: this instance has no captured identity.");
  const void* p = *h;
  if (!p) refuse("Frame Repair: the instance identity could not be read.");
  Transient t;
  std::memcpy(&t, p, sizeof t);
  if (t.magic != kTransientMagic || t.valid == 0) {
    refuse(
        "Frame Repair could not identify this instance. Select its layer in the timeline.");
  }
  return t;
}

// ======================================================================================================================
// E. Instance reacquisition by comp item ID, layer ID and unique stream ID. Ambiguity is refused, never guessed.
// ======================================================================================================================
struct Instance {
  AEGP_CompH comp = nullptr;
  AEGP_LayerH layer = nullptr;
  AEGP_EffectRefH effect = nullptr;  // caller disposes
};

// Session-unique ID of this effect's Engine parameter stream (AEGP_GetUniqueStreamID; UNVERIFIED beyond the T4 evidence).
std::int32_t engineStreamId(Suites& s, AEGP_EffectRefH eff) {
  AEGP_StreamRefH st = nullptr;
  ck(s.stream->AEGP_GetNewEffectStreamByIndex(g_pluginId, eff, ae::kParamEngine, &st), "AEGP_GetNewEffectStreamByIndex");
  Defer dSt([&] { s.stream->AEGP_DisposeStream(st); });
  std::int32_t sid = 0;
  ck(s.stream->AEGP_GetUniqueStreamID(st, &sid), "AEGP_GetUniqueStreamID");
  return sid;
}

Instance reacquireInstance(Suites& s, const Transient& t) {
  Instance inst;
  int compMatches = 0;
  A_long numProjects = 0;
  ck(s.proj->AEGP_GetNumProjects(&numProjects), "AEGP_GetNumProjects");
  for (A_long p = 0; p < numProjects; ++p) {
    AEGP_ProjectH proj = nullptr;
    ck(s.proj->AEGP_GetProjectByIndex(p, &proj), "AEGP_GetProjectByIndex");
    AEGP_ItemH item = nullptr;
    ck(s.item->AEGP_GetFirstProjItem(proj, &item), "AEGP_GetFirstProjItem");
    while (item) {
      AEGP_ItemType type = AEGP_ItemType_NONE;
      ck(s.item->AEGP_GetItemType(item, &type), "AEGP_GetItemType");
      A_long id = 0;
      ck(s.item->AEGP_GetItemID(item, &id), "AEGP_GetItemID");
      if (type == AEGP_ItemType_COMP && id == t.compItemId) {
        AEGP_CompH c = nullptr;
        ck(s.comp->AEGP_GetCompFromItem(item, &c), "AEGP_GetCompFromItem");
        inst.comp = c;
        ++compMatches;
      }
      AEGP_ItemH next = nullptr;
      ck(s.item->AEGP_GetNextProjItem(proj, item, &next), "AEGP_GetNextProjItem");
      item = next;
    }
  }
  if (compMatches != 1) refuse("Frame Repair: the composition of this instance is missing or ambiguous; the instance was not used.");

  ck(s.layer->AEGP_GetLayerFromLayerID(inst.comp, t.layerId, &inst.layer), "AEGP_GetLayerFromLayerID");
  if (!inst.layer) refuse("Frame Repair: the layer of this instance is missing; the instance was not used.");

  A_long numEffects = 0;
  ck(s.effect->AEGP_GetLayerNumEffects(inst.layer, &numEffects), "AEGP_GetLayerNumEffects");  // UNVERIFIED call shape
  int matches = 0;
  // The retained first match must not leak when a later candidate throws: this guard disposes it on every failure or
  // exception path. Disarmed on the single success path, where the caller takes ownership of the one reference.
  bool keep = false;
  Defer dKeep([&] {
    if (!keep && inst.effect) {
      s.effect->AEGP_DisposeEffect(inst.effect);
      inst.effect = nullptr;
    }
  });
  for (A_long i = 0; i < numEffects; ++i) {
    AEGP_EffectRefH eff = nullptr;
    ck(s.effect->AEGP_GetLayerEffectByIndex(g_pluginId, inst.layer, i, &eff), "AEGP_GetLayerEffectByIndex");  // UNVERIFIED
    // Every acquired candidate is disposed on every branch and every exception, except the single kept match.
    Defer dEff([&] {
      if (eff && eff != inst.effect) s.effect->AEGP_DisposeEffect(eff);
    });
    // Only a Shiftloom Frame Repair effect may carry the saved stream ID: filter by the registered match name first.
    // Unrelated effects are skipped without ever touching their parameter streams.
    AEGP_InstalledEffectKey key = AEGP_InstalledEffectKey_NONE;
    ck(s.effect->AEGP_GetInstalledKeyFromLayerEffect(eff, &key), "AEGP_GetInstalledKeyFromLayerEffect");
    A_char matchName[AEGP_MAX_EFFECT_MATCH_NAME_SIZE] = {0};
    ck(s.effect->AEGP_GetEffectMatchName(key, matchName), "AEGP_GetEffectMatchName");
    if (std::strcmp(matchName, ae::kEffectName) != 0) continue;
    // The Engine parameter stream must exist before it is requested (SDK: the index is valid in [0, num-1]).
    A_long numParams = 0;
    ck(s.stream->AEGP_GetEffectNumParamStreams(eff, &numParams), "AEGP_GetEffectNumParamStreams");
    if (numParams <= ae::kParamEngine) {
      refuse("Frame Repair: an applied instance is missing its Engine parameter stream; the instance was not used.");
    }
    const std::int32_t sid = engineStreamId(s, eff);
    if (sid != t.streamId) continue;  // same effect, different instance: never the first identical effect
    ++matches;
    if (matches == 1) {
      inst.effect = eff;  // kept for the caller, who disposes it
    }
  }
  if (matches != 1) {
    // Missing or ambiguous: refuse; dKeep disposes any retained reference during unwinding (single disposal, no manual dispose).
    refuse("Frame Repair: the instance is missing or ambiguous on its layer; the instance was not used.");
  }
  keep = true;  // exactly one reference handed back; the caller disposes it
  return inst;
}

// ======================================================================================================================
// F. Evaluate the parent composition grid. SmartFX and layer markers use layer time,
// as do upstream effect render requests. Saved v2 jobs retain source timing.
struct Timing {
  Q inPoint, outPoint, frameDur, par;
  Q offset{0,1}, sourceStep{0,1};
  std::int64_t k0 = 0, count = 0;
  bool compGrid = false;
};

Timing readTiming(Suites& s, AEGP_LayerH layer) {
  AEGP_LayerFlags flags = 0;
  ck(s.layer->AEGP_GetLayerFlags(layer, &flags), "AEGP_GetLayerFlags");
  if (flags & AEGP_LayerFlag_TIME_REMAPPING) refuse("the layer uses time remapping; its native frames are not unambiguous (unsupported)");
  if (flags & (AEGP_LayerFlag_FRAME_BLENDING | AEGP_LayerFlag_ADVANCED_FRAME_BLENDING))
    refuse("the layer uses frame blending; blended frames are not native frames (unsupported)");
  if (flags & AEGP_LayerFlag_COLLAPSE) refuse("the layer is collapsed / continuously rasterized; its native pixels are not defined (unsupported)");
  if (flags & (AEGP_LayerFlag_ADJUSTMENT_LAYER | AEGP_LayerFlag_NULL_LAYER)) refuse("the layer is an adjustment or null layer and has no source frames");

  // T20 finding 3: only 100% stretch has an unambiguous native frame mapping.
  A_Ratio stretch;
  ck(s.layer->AEGP_GetLayerStretch(layer, &stretch), "AEGP_GetLayerStretch");
  if (stretch.num != stretch.den) refuse("the layer is time-stretched; only 100% stretch is supported");

  AEGP_ItemH item = nullptr;
  ck(s.layer->AEGP_GetLayerSourceItem(layer, &item), "AEGP_GetLayerSourceItem");
  if (!item) refuse("the layer has no source item (solid, text, shape or camera layers are unsupported)");
  AEGP_ItemType it = AEGP_ItemType_NONE;
  ck(s.item->AEGP_GetItemType(item, &it), "AEGP_GetItemType");
  if (it != AEGP_ItemType_FOOTAGE && it != AEGP_ItemType_COMP) refuse("the layer source is neither footage nor a composition");

  // Item-level refusals apply to every source, compositions included: missing and proxy state are not native frames.
  AEGP_ItemFlags iflags = 0;
  ck(s.item->AEGP_GetItemFlags(item, &iflags), "AEGP_GetItemFlags");
  if (iflags & (AEGP_ItemFlag_MISSING | AEGP_ItemFlag_MISSING_PROXY)) refuse("the source item is missing");
  if (iflags & AEGP_ItemFlag_USING_PROXY) refuse("the source item is displaying its proxy; the native frames are not in use (unsupported)");

  A_Ratio par;
  ck(s.item->AEGP_GetItemPixelAspectRatio(item, &par), "AEGP_GetItemPixelAspectRatio");
  if (par.num <= 0 || par.den <= 0) refuse("the source reports an invalid pixel aspect ratio");

  A_Time itemDurT{};
  ck(s.item->AEGP_GetItemDuration(item, &itemDurT), "AEGP_GetItemDuration");
  const Q itemDur = qFromTime(itemDurT);

  // The source's own native frame duration, never the parent comp's.
  Q fd;
  if (it == AEGP_ItemType_FOOTAGE) {
    if (!(iflags & AEGP_ItemFlag_HAS_VIDEO)) refuse("the footage has no video");
    if (iflags & AEGP_ItemFlag_STILL) refuse("the footage is a still image; a frame sequence is required");
    if (!s.footage) refuse("the AEGP Footage Suite is unavailable in this After Effects build");
    AEGP_FootageH fh = nullptr;
    ck(s.footage->AEGP_GetMainFootageFromItem(item, &fh), "AEGP_GetMainFootageFromItem");
    AEGP_FootageSignature sig = AEGP_FootageSignature_NONE;
    ck(s.footage->AEGP_GetFootageSignature(fh, &sig), "AEGP_GetFootageSignature");
    if (sig == AEGP_FootageSignature_SOLID || sig == AEGP_FootageSignature_MISSING) refuse("the footage is a solid or placeholder");
    AEGP_FootageInterp fi;
    std::memset(&fi, 0, sizeof fi);
    ck(s.footage->AEGP_GetFootageInterpretation(item, FALSE, &fi), "AEGP_GetFootageInterpretation");
    if (fi.il.type != FIEL_Type_FRAME_RENDERED) refuse("the footage is interpreted as interlaced / field-separated (unsupported)");
    if (fi.pd != AEGP_PulldownPhase_NO_PULLDOWN) refuse("the footage has a pulldown interpretation (unsupported)");
    if (fi.loop.loops != 1) refuse("the footage is looped in its interpretation (unsupported)");
    const double selRate = (fi.conform_fpsF == 0.0) ? fi.native_fpsF : fi.conform_fpsF;
    if (!(selRate > 0.0)) refuse("the footage frame rate is not positive (ambiguous frame times)");
    Q fps;
    if (!exactRate(selRate, fps)) refuse("the footage frame rate is not an exact rational (ambiguous frame times)");
    fd = qDiv(Q{1, 1}, fps);
  } else {
    AEGP_CompH ch = nullptr;
    ck(s.comp->AEGP_GetCompFromItem(item, &ch), "AEGP_GetCompFromItem");
    A_Time fdur{};
    ck(s.comp->AEGP_GetCompFrameDuration(ch, &fdur), "AEGP_GetCompFrameDuration");
    fd = qFromTime(fdur);
    if (fd.n <= 0) refuse("the source composition reports a non-positive frame duration");
  }

  // Exact layer in-point and the exclusive out-point, inside the source duration. Layer time is source time; the comp
  // offset is never applied on top of it (no double offset).
  A_Time in{}, dur{};
  ck(s.layer->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_LayerTime, &in), "AEGP_GetLayerInPoint");
  ck(s.layer->AEGP_GetLayerDuration(layer, AEGP_LTimeMode_LayerTime, &dur), "AEGP_GetLayerDuration");
  Timing tm;
  tm.sourceStep = fd;
  tm.compGrid = true;
  AEGP_CompH parent = nullptr;
  ck(s.layer->AEGP_GetLayerParentComp(layer, &parent), "AEGP_GetLayerParentComp");
  A_Time step{};
  ck(s.comp->AEGP_GetCompFrameDuration(parent, &step), "AEGP_GetCompFrameDuration");
  tm.frameDur = qFromTime(step);
  if (tm.frameDur.n <= 0) refuse("invalid composition frame duration");
  AEGP_ItemH compItem = nullptr;
  ck(s.comp->AEGP_GetItemFromComp(parent, &compItem), "AEGP_GetItemFromComp");
  A_Time duration{};
  ck(s.item->AEGP_GetItemDuration(compItem, &duration), "composition duration");
  tm.par = qMake(par.num, static_cast<std::int64_t>(par.den));
  tm.inPoint = qFromTime(in);
  const Q span = qFromTime(dur);
  if (tm.inPoint.n < 0) refuse("the layer starts before its source begins (negative source time)");
  if (span.n <= 0) refuse("the layer has no duration");
  tm.outPoint = qAdd(tm.inPoint, span);


  // The layer offset is always in comp time. At 100% stretch the layer<->comp conversions must be exact translations
  // by that offset; anything else means the time mapping is not the native one.
  A_Time off{};
  ck(s.layer->AEGP_GetLayerOffset(layer, &off), "AEGP_GetLayerOffset");
  const Q offQ = qFromTime(off);
  A_Time compT{}, backT{};
  ck(s.layer->AEGP_ConvertLayerToCompTime(layer, &in, &compT), "AEGP_ConvertLayerToCompTime");
  ck(s.layer->AEGP_ConvertCompToLayerTime(layer, &compT, &backT), "AEGP_ConvertCompToLayerTime");
  if (qCmp(qAdd(tm.inPoint, offQ), qFromTime(compT)) != 0 || qCmp(tm.inPoint, qFromTime(backT)) != 0)
    refuse("the layer's time mapping is not an exact translation by its offset (unsupported)");

  tm.offset = offQ;
  const auto first = std::max<std::int64_t>(0, qCeil(qDiv(qFromTime(compT), tm.frameDur)));
  tm.inPoint = qSub(qMul(Q{first,1}, tm.frameDur), offQ);
  const Q compEnd = qSub(qFromTime(duration), offQ);
  if (qCmp(compEnd, tm.outPoint) < 0) tm.outPoint = compEnd;
  tm.k0 = qFloor(qDiv(tm.inPoint, tm.frameDur));
  tm.count = qCeil(qDiv(qSub(tm.outPoint, tm.inPoint), tm.frameDur));
  if (tm.count <= 0) refuse("the layer has no visible composition frames");
  if (qCmp(qAdd(tm.inPoint, qMul(Q{tm.count-1,1},tm.frameDur)),itemDur) >= 0)
    refuse("the layer extends past the end of its source (frames would be held or looped)");
  return tm;
}

std::int64_t nativeOf(const Timing& tm, const Q& t) {
  if (tm.compGrid) return tm.k0 + qFloor(qDiv(qSub(t, tm.inPoint), tm.frameDur));
  return qFloor(qDiv(t, tm.frameDur));
}
// True only when layer time t is inside the layer's active range [inPoint, outPoint): the marker eligibility test.
bool inActiveRange(const Timing& tm, const Q& t) { return qCmp(t, tm.inPoint) >= 0 && qCmp(t, tm.outPoint) < 0; }
// v3 starts at the first composition sample. v2 clamps its first partial source frame.
Q captureTime(const Timing& tm, std::int64_t native) {
  if (tm.compGrid) return qAdd(tm.inPoint, qMul(Q{native-tm.k0,1}, tm.frameDur));
  const Q nominal = qMul(Q{native, 1}, tm.frameDur);
  return qCmp(nominal, tm.inPoint) < 0 ? tm.inPoint : nominal;
}

// Exact reduced rational of each marker start, subframes kept, in host order. Generate's snapshot, its publish check and the
// Status comparison all use this one form, so the store compares identical values.
std::vector<ma::Rational> markerRationals(const std::vector<A_Time>& starts) {
  std::vector<ma::Rational> out;
  out.reserve(starts.size());
  for (const A_Time& at : starts) {
    const Q q = qFromTime(at);
    out.push_back(ma::Rational{q.n, q.d});
  }
  return out;
}

// The Engine setting as store settings. The same function feeds Generate's snapshot, its publish check and the Status line.
st::Settings frSettings(fr::Engine engine, bool protect) {
  st::Settings settings{{"engine",fr::engineLabel(engine)},{"analysis width","480"}};
  if (!protect) settings.emplace_back("protect cuts","off");
  return settings;
}

// ======================================================================================================================
// G. Pixels: host worlds <-> fr::Image (top-down straight RGBA float), and the store's input feed (bottom-up LE RGBA32F).
// ======================================================================================================================
struct WorldFmt {
  int depth = 0;  // 8 | 16 | 32
};

WorldFmt worldFormat(const PF_WorldSuite2* ws, const PF_EffectWorld* w) {
  PF_PixelFormat pf = PF_PixelFormat_INVALID;
  if (!ws || !w || ws->PF_GetPixelFormat(w, &pf) != PF_Err_NONE) refuse("could not read the pixel format of a checked-out world");
  WorldFmt f;
  switch (pf) {
    case PF_PixelFormat_ARGB32: f.depth = 8; break;
    case PF_PixelFormat_ARGB64: f.depth = 16; break;
    case PF_PixelFormat_ARGB128: f.depth = 32; break;
    default: refuse("the world has an unsupported pixel format (only ARGB 8/16/32-bpc is supported)");
  }
  if (!shiftloom::ae::validWorld(w->data, w->width, w->height, w->rowbytes, f.depth / 2))
    refuse("Frame Repair: invalid SmartFX pixel buffer or row stride.");
  return f;
}

// Top-down rows. 8-bit /255, 16-bit /32768, float as is. Premultiplied alpha is kept as the host supplies it.
fr::Image worldToImage(const PF_EffectWorld& w, const WorldFmt& f) {
  const std::uint32_t W = static_cast<std::uint32_t>(w.width), H = static_cast<std::uint32_t>(w.height);
  fr::Image img(W, H);
  for (std::uint32_t y = 0; y < H; ++y) {
    const char* base = static_cast<const char*>(static_cast<const void*>(w.data));
    const char* row = base + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(w.rowbytes);
    std::array<float, 4>* o = img.data.data() + static_cast<std::size_t>(y) * W;
    if (f.depth == 8) {
      const PF_Pixel8* p = reinterpret_cast<const PF_Pixel8*>(row);
      for (std::uint32_t x = 0; x < W; ++x)
        o[x] = {p[x].red / 255.0f, p[x].green / 255.0f, p[x].blue / 255.0f, p[x].alpha / 255.0f};
    } else if (f.depth == 16) {
      const PF_Pixel16* p = reinterpret_cast<const PF_Pixel16*>(row);
      for (std::uint32_t x = 0; x < W; ++x)
        o[x] = {p[x].red / 32768.0f, p[x].green / 32768.0f, p[x].blue / 32768.0f, p[x].alpha / 32768.0f};
    } else {
      const PF_PixelFloat* p = reinterpret_cast<const PF_PixelFloat*>(row);
      for (std::uint32_t x = 0; x < W; ++x) o[x] = {p[x].red, p[x].green, p[x].blue, p[x].alpha};
    }
  }
  return img;
}

// Feeds one frame to the store consumer: metadata first, then every pixel bottom-to-top, little-endian RGBA32F.
// Generation and SmartFX must hash exactly the same saved sampling grid.
void feedFrame(const fr::Frame& f, std::int64_t native, const Timing& tm, st::FrameConsumer& c) {
  const std::uint32_t W = f.image.width, H = f.image.height;
  st::FrameMeta meta;
  meta.role = "source";
  meta.frame = native;
  meta.rangeFirst = tm.k0;
  meta.rangeLast = tm.k0 + tm.count - 1;
  const Q t = captureTime(tm, native);
  meta.time = ma::Rational{t.n, t.d};
  meta.timeOrigin = ma::Rational{0, 1};
  meta.fps = ma::Rational{tm.frameDur.d, tm.frameDur.n};  // rate of the evaluated sequence
  meta.par = ma::Rational{tm.par.n, tm.par.d};            // the source item's actual pixel aspect ratio
  meta.view = kAeView;
  meta.proxy[0] = ma::Rational{1, 1};
  meta.proxy[1] = ma::Rational{1, 1};
  meta.format[0] = 0;
  meta.format[1] = 0;
  meta.format[2] = static_cast<std::int64_t>(W);
  meta.format[3] = static_cast<std::int64_t>(H);
  meta.bbox[0] = 0;
  meta.bbox[1] = 0;
  meta.bbox[2] = static_cast<std::int64_t>(W);
  meta.bbox[3] = static_cast<std::int64_t>(H);
  meta.channels = "RGBA";
  c.image(meta);

  static_assert(sizeof(std::array<float, 4>) == 16, "Store requires packed RGBA32F");
  if (f.image.data.size() != static_cast<std::size_t>(W) * H || !W || !H)
    refuse("Frame Repair: incomplete frame during verification.");
  for (std::size_t y = H; y-- > 0;)
    c.pixels(reinterpret_cast<const std::uint8_t*>(f.image.data.data() + y * W), W);
}

// ======================================================================================================================
// H. Source access: the full evaluated upstream of this effect (native frame ordinal -> full-scale RGBA float).
//    UNVERIFIED route: AEGP_NewFromUpstreamOfEffect + AEGP_RenderAndCheckoutLayerFrame (T4 evidence, not confirmed for SDK 27).
// ======================================================================================================================
// Host cancel poll for AEGP_RenderAndCheckoutLayerFrame. The host may call it on its own render thread, so it reads only the
// atomic flag that the UI thread sets from the progress dialog. It never calls the dialog or any other host UI.
A_Err renderCancelPoll(void* refcon, A_Boolean* cancelPB) {
  const std::atomic<bool>* flag = static_cast<const std::atomic<bool>*>(refcon);
  if (cancelPB) *cancelPB = (flag && flag->load()) ? static_cast<A_Boolean>(1) : static_cast<A_Boolean>(0);
  return A_Err_NONE;
}

struct ProjectPrecision {
  AEGP_ProjectH project;
  AEGP_WorldType world;
};

ProjectPrecision projectPrecision(Suites& s) {
  const auto& suite = s.proj;
  if (!suite) refuse("the project suite is unavailable");
  A_long count = 0;
  ck(suite->AEGP_GetNumProjects(&count), "AEGP_GetNumProjects");
  if (count != 1) refuse("Frame Repair requires one open project");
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

void checkProject(Suites& s, const ProjectPrecision& saved) {
  const auto live = projectPrecision(s);
  if (live.project != saved.project || live.world != saved.world)
    refuse("Frame Repair: project or bit depth changed during processing.");
}

class UpstreamSource final : public fr::Source {
 public:
  // `cancel` is the transaction's progress flag. Null disables the poll.
  UpstreamSource(Suites& s, AEGP_EffectRefH effect, const Timing& tm, const std::atomic<bool>* cancel, const AEGP_TimeStamp& stamp,
                 AEGP_WorldType precision)
      : s_(s), effect_(effect), tm_(tm), cancel_(cancel), precision_(precision) {
    static_assert(sizeof(stamp)<=sizeof(revision_));
    std::memcpy(&revision_, &stamp, sizeof(stamp));
  }
  fr::SourceTime time() const override { return {tm_.k0, tm_.frameDur.d, tm_.frameDur.n, revision_}; }
  std::uint64_t revision_ = 0;

  std::size_t count() override { return static_cast<std::size_t>(tm_.count); }

  // Full upstream of this effect at the requested native time, full scale and project depth.
  // Reject substituted precision before conversion. Every handle is disposed on every path, receipt before options.
  fr::Frame read(std::size_t ordinal, const fr::Admit& admit) override {
    AEGP_LayerRenderOptionsH opts = nullptr;
    ck(s_.lro->AEGP_NewFromUpstreamOfEffect(g_pluginId, effect_, &opts), "AEGP_NewFromUpstreamOfEffect");
    Defer dOpts([&] {
      if (opts) s_.lro->AEGP_Dispose(opts);
    });
    const std::int64_t native = tm_.k0 + static_cast<std::int64_t>(ordinal);
    // readTiming already translated the first visible comp tick to layer time.
    // Adding the layer offset here would seek past the clip on later edits.
    ck(s_.lro->AEGP_SetTime(opts, toATime(captureTime(tm_, native))), "AEGP_SetTime");
    ck(s_.lro->AEGP_SetTimeStep(opts, toATime(tm_.frameDur)), "AEGP_SetTimeStep");
    ck(s_.lro->AEGP_SetDownsampleFactor(opts, 1, 1), "AEGP_SetDownsampleFactor");
    ck(s_.lro->AEGP_SetWorldType(opts, precision_), "AEGP_SetWorldType");

    // Explicit supervised action only (Analyse/Generate). The synchronous call is the documented route for a user-requested
    // operation. The host polls renderCancelPoll during the render. A cancel is raised as fr::Error(Cancelled), so no publish
    // happens; no receipt is kept on that path.
    AEGP_FrameReceiptH receipt = nullptr;
    AEGP_RenderSuiteCheckForCancel poll = cancel_ ? renderCancelPoll : nullptr;
    AEGP_CancelRefcon pollRef = cancel_ ? reinterpret_cast<AEGP_CancelRefcon>(const_cast<std::atomic<bool>*>(cancel_)) : nullptr;
    const A_Err renderErr = s_.render->AEGP_RenderAndCheckoutLayerFrame(opts, poll, pollRef, &receipt);
    if (renderErr != A_Err_NONE) {
      if (cancel_ && cancel_->load()) throw fr::Error(fr::ErrorKind::Cancelled, "cancelled");
      ck(renderErr, "AEGP_RenderAndCheckoutLayerFrame");
    }
    Defer dReceipt([&] {
      if (receipt) s_.render->AEGP_CheckinFrame(receipt);
    });
    AEGP_WorldH world = nullptr;
    ck(s_.render->AEGP_GetReceiptWorld(receipt, &world), "AEGP_GetReceiptWorld");
    return frameFromReceipt(world,admit);
  }

  fr::Digest digest(std::size_t ordinal, const fr::Frame& frame) override {
    // The store's shipped digest over exactly the frame just read; no second evaluation. Keys carry the native frame number.
    const std::int64_t native = tm_.k0 + static_cast<std::int64_t>(ordinal);
    const st::InputKey key = sourceKey(native);
    return st::digestInput(key, [&](const st::InputKey&, st::FrameConsumer& c) {
      feedFrame(frame, native, tm_, c);
    });
  }

 private:
  // Reads the read-only receipt world through AEGP_WorldSuite3 (SDK 27 accessors: GetType, GetSize, GetRowBytes, GetBaseAddr8/16/32).
  // Rows are taken top-first using the host rowbytes. Output is straight-or-premultiplied as the host supplies it; the frame is
  // tagged Premultiplied, the same state the SmartFX input uses. Values are not converted to another colour space.
  fr::Frame frameFromReceipt(AEGP_WorldH world, const fr::Admit& admit) {
    if (!world) throw fr::Error(fr::ErrorKind::Input,"Frame Repair: no pixels for a Source frame.");
    if (!s_.aegpWorld) refuse("Frame Repair: the AEGP World Suite is unavailable in this After Effects build.");
    AEGP_WorldType type = AEGP_WorldType_NONE;
    ck(s_.aegpWorld->AEGP_GetType(world, &type), "AEGP_GetType");
    if (type != precision_) refuse("Frame Repair: Source receipt depth differs from project depth.");
    A_long W = 0, H = 0;
    ck(s_.aegpWorld->AEGP_GetSize(world, &W, &H), "AEGP_GetSize");
    A_u_long rowbytes = 0;
    ck(s_.aegpWorld->AEGP_GetRowBytes(world, &rowbytes), "AEGP_GetRowBytes");
    if (W <= 0 || H <= 0) refuse("Frame Repair: a Source frame has no pixels.");
    const std::uint32_t uw = static_cast<std::uint32_t>(W), uh = static_cast<std::uint32_t>(H);
    fr::Frame f;
    auto prepare = [&](const auto* pixels) {
      if (!shiftloom::ae::validWorld(pixels, W, H, rowbytes, sizeof(*pixels)))
        refuse("Frame Repair: invalid Source pixel buffer or row stride.");
      admit(uw,uh,std::uint64_t(rowbytes)*uh);
      f.image = fr::Image(uw, uh);
      return reinterpret_cast<const char*>(pixels);
    };
    if (type == AEGP_WorldType_32) {
      PF_PixelFloat* p0 = nullptr;
      ck(s_.aegpWorld->AEGP_GetBaseAddr32(world, &p0), "AEGP_GetBaseAddr32");
      const char* base = prepare(p0);
      for (std::uint32_t y = 0; y < uh; ++y) {
        const PF_PixelFloat* p = reinterpret_cast<const PF_PixelFloat*>(base + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(rowbytes));
        std::array<float, 4>* o = f.image.data.data() + static_cast<std::size_t>(y) * uw;
        for (std::uint32_t x = 0; x < uw; ++x) o[x] = {p[x].red, p[x].green, p[x].blue, p[x].alpha};
      }
    } else if (type == AEGP_WorldType_16) {
      PF_Pixel16* p0 = nullptr;
      ck(s_.aegpWorld->AEGP_GetBaseAddr16(world, &p0), "AEGP_GetBaseAddr16");
      const char* base = prepare(p0);
      for (std::uint32_t y = 0; y < uh; ++y) {
        const PF_Pixel16* p = reinterpret_cast<const PF_Pixel16*>(base + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(rowbytes));
        std::array<float, 4>* o = f.image.data.data() + static_cast<std::size_t>(y) * uw;
        for (std::uint32_t x = 0; x < uw; ++x)
          o[x] = {p[x].red / 32768.0f, p[x].green / 32768.0f, p[x].blue / 32768.0f, p[x].alpha / 32768.0f};
      }
    } else if (type == AEGP_WorldType_8) {
      PF_Pixel8* p0 = nullptr;
      ck(s_.aegpWorld->AEGP_GetBaseAddr8(world, &p0), "AEGP_GetBaseAddr8");
      const char* base = prepare(p0);
      for (std::uint32_t y = 0; y < uh; ++y) {
        const PF_Pixel8* p = reinterpret_cast<const PF_Pixel8*>(base + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(rowbytes));
        std::array<float, 4>* o = f.image.data.data() + static_cast<std::size_t>(y) * uw;
        for (std::uint32_t x = 0; x < uw; ++x)
          o[x] = {p[x].red / 255.0f, p[x].green / 255.0f, p[x].blue / 255.0f, p[x].alpha / 255.0f};
      }
    } else {
      refuse("Frame Repair: a Source frame has an unsupported pixel format (only 8, 16 and 32-bpc worlds are supported).");
    }
    f.alpha = fr::AlphaState::Premultiplied;
    f.placement.formatWidth = f.image.width;
    f.placement.formatHeight = f.image.height;
    return f;
  }

  Suites& s_;
  AEGP_EffectRefH effect_;
  const Timing& tm_;
  const std::atomic<bool>* cancel_;
  const AEGP_WorldType precision_;
};

// ======================================================================================================================
// I. Timing metadata carried with each output (OutputRecord::recipe). The store digests include time, fps and range, and
//    SmartFX render has no AEGP access to recompute them, so Generate records them and render reads them back. The recipe
//    is adapter-owned. v3 records the first visible sample in layer time and the parent composition step.
// ======================================================================================================================
std::vector<std::uint8_t> metaRecipe(const Timing& tm) {
  char buf[320];
  const int n = std::snprintf(buf, sizeof buf,
                              "shiftloom-fr-meta v%d count=%lld k0=%lld in=%lld/%lld out=%lld/%lld fdur=%lld/%lld par=%lld/%lld",
                              tm.compGrid ? 3 : 2, static_cast<long long>(tm.count), static_cast<long long>(tm.k0), static_cast<long long>(tm.inPoint.n),
                              static_cast<long long>(tm.inPoint.d), static_cast<long long>(tm.outPoint.n), static_cast<long long>(tm.outPoint.d),
                              static_cast<long long>(tm.frameDur.n), static_cast<long long>(tm.frameDur.d), static_cast<long long>(tm.par.n),
                              static_cast<long long>(tm.par.d));
  if (n <= 0 || static_cast<std::size_t>(n) >= sizeof buf) refuse("internal: the frame timing recipe does not fit");
  return std::vector<std::uint8_t>(buf, buf + n);
}

Timing parseMetaRecipe(const std::vector<std::uint8_t>& bytes) {
  const std::string text(bytes.begin(), bytes.end());
  if (text.rfind("shiftloom-fr-meta v1", 0) == 0)
    refuse("Frame Repair: the saved result uses an older timing format; press Generate to repair it again.");
  const char* damaged = "Frame Repair: the saved frame timing is damaged or from an unknown format; press Generate to repair it again.";
  long long count = 0, k0 = 0, inN = 0, inD = 0, outN = 0, outD = 0, fdN = 0, fdD = 0, parN = 0, parD = 0;
  int version = 0;
  if (std::sscanf(text.c_str(), "shiftloom-fr-meta v%d count=%lld k0=%lld in=%lld/%lld out=%lld/%lld fdur=%lld/%lld par=%lld/%lld", &version, &count, &k0,
                  &inN, &inD, &outN, &outD, &fdN, &fdD, &parN, &parD) != 11 || (version != 2 && version != 3))
    refuse(damaged);
  // Denominators, positivity and ranges. The layer in-point and the first native frame number are never negative: a
  // saved negative in or k0 is damage - readTiming refuses layers that start before their source - and it is refused
  // here, before any native grid arithmetic runs on it.
  if (count <= 0 || inN < 0 || k0 < 0 || inD <= 0 || outD <= 0 || fdD <= 0 || parD <= 0 || fdN <= 0 || parN <= 0) refuse(damaged);
  Timing tm;
  tm.compGrid = version == 3;
  tm.count = count;
  tm.k0 = k0;
  tm.inPoint = qMake(inN, inD);
  tm.outPoint = qMake(outN, outD);
  tm.frameDur = qMake(fdN, fdD);
  tm.par = qMake(parN, parD);
  // Check count against the saved version's sample origin and exclusive end.
  if (qCmp(tm.outPoint, tm.inPoint) <= 0) refuse(damaged);
  if (tm.k0 != qFloor(qDiv(tm.inPoint, tm.frameDur))) refuse(damaged);
  const auto expected = tm.compGrid ? qCeil(qDiv(qSub(tm.outPoint,tm.inPoint),tm.frameDur))
                                    : qCeil(qDiv(tm.outPoint, tm.frameDur)) - tm.k0;
  if (tm.count != expected) refuse(damaged);
  // The times the host path converts back must be representable.
  (void)toATime(tm.inPoint);
  (void)toATime(tm.frameDur);
  // Complete parsing: re-serializing the parsed model must reproduce the stored text byte for byte, so no field is
  // missing, extra or unreduced.
  if (metaRecipe(tm) != bytes) refuse(damaged);
  return tm;
}

// Start times of every marker on the layer (the native marker stream). Only start times are read; comments, durations and flags
// are never read or changed. UNVERIFIED: marker keyframes are read through the keyframe suite on AEGP_LayerStream_MARKER.
std::vector<A_Time> readMarkerStarts(Suites& s, AEGP_LayerH layer) {
  AEGP_StreamRefH ms = nullptr;
  ck(s.stream->AEGP_GetNewLayerStream(g_pluginId, layer, AEGP_LayerStream_MARKER, &ms), "AEGP_GetNewLayerStream(MARKER)");
  Defer dMs([&] { s.stream->AEGP_DisposeStream(ms); });
  A_long n = 0;
  ck(s.keyframe->AEGP_GetStreamNumKFs(ms, &n), "AEGP_GetStreamNumKFs");
  if (n<0 || n>500001) refuse("Frame Repair cannot process more than 500001 marker starts.");
  std::vector<A_Time> out;
  out.reserve(n);
  for (A_long i = 0; i < n; ++i) {
    A_Time t{};
    ck(s.keyframe->AEGP_GetKeyframeTime(ms, i, AEGP_LTimeMode_LayerTime, &t), "AEGP_GetKeyframeTime");
    out.push_back(t);
  }
  return out;
}

// ======================================================================================================================
// J. Progress dialog with cancel (PFAppSuite6). T20 finding 4: the dialog is required, never optional. Verified against
//    SDK 27 AE_EffectSuites.h PFAppSuite6 (frozen in AE 13.1): creation allocates a session that MUST be disposed whether
//    or not the dialog is displayed, and PF_AppProgressDialogUpdate returns PF_Interrupt_CANCEL when the user cancels.
// ======================================================================================================================
class ProgressJob final : public fr::Job {
 public:
  explicit ProgressJob(Suites& s, bool generating = false) : s_(s), generating_(generating) {
    if (dock::active) return;
    if (!s_.app) refuse("the PF AE App Suite is unavailable; the supervised progress dialog is required.");
    static const A_UTF16Char kTitle[] = {'S', 'h', 'i', 'f', 't', 'l', 'o', 'o', 'm', ' ', 'F', 'r', 'a', 'm', 'e', ' ', 'R', 'e', 'p', 'a', 'i', 'r', 0};
    dlg_ = nullptr;
    const PF_Err e = s_.app->PF_CreateNewAppProgressDialog(kTitle, nullptr, FALSE, &dlg_);
    if (e != PF_Err_NONE || !dlg_) {
      if (dlg_) s_.app->PF_DisposeAppProgressDialog(dlg_);  // balanced: any allocated session is disposed exactly once
      dlg_ = nullptr;
      refuse(e != PF_Err_NONE
                 ? "the Frame Repair progress dialog could not be created (host error " + std::to_string(static_cast<int>(e)) +
                       "); nothing was changed."
                 : "the Frame Repair progress dialog could not be created; nothing was changed.");
    }
  }
  ~ProgressJob() override {
    if (dlg_) {
      s_.app->PF_DisposeAppProgressDialog(dlg_);  // disposed exactly once on every path, displayed or not
      dlg_ = nullptr;
    }
  }
  ProgressJob(const ProgressJob&) = delete;
  ProgressJob& operator=(const ProgressJob&) = delete;

  bool cancelled() override {
    if (cancelled_.load() || std::this_thread::get_id() != uiThread_) return cancelled_.load();
    // Model load and interpolation waits have no per-frame progress calls.
    const auto now = std::chrono::steady_clock::now();
    if (now < nextPoll_) return false;
    nextPoll_ = now + std::chrono::milliseconds(50);
    return pollCancel();
  }
  // The render poll only reads this flag. Only the UI thread updates it.
  const std::atomic<bool>& cancelFlag() const { return cancelled_; }
  void progress(const char* stage, std::size_t done, std::size_t total) override {
    // T20 finding 4: cancel and other progress errors are handled distinctly. This runs on the UI thread only.
    if (generating_) {
      // Generate scans, interpolates, then re-reads the evaluated inputs.
      // Keep one progress scale until the host accepts the saved result.
      const bool scan = std::strcmp(stage, "analysing") == 0;
      const double fraction = total ? static_cast<double>(std::min(done, total)) / total : 0;
      lastDone_ = static_cast<A_long>((scan ? 0 : 3500) + (scan ? 3500 : 4000) * fraction);
      lastTotal_ = 10000;
    } else {
      lastDone_ = static_cast<A_long>(done);
      lastTotal_ = static_cast<A_long>(total);
    }
    const PF_Err e = dock::active ? (dock::progress(lastDone_,lastTotal_) ? PF_Interrupt_CANCEL : PF_Err_NONE) : s_.app->PF_AppProgressDialogUpdate(dlg_, lastDone_, lastTotal_);
    if (e == PF_Interrupt_CANCEL) {
      cancelled_.store(true);
      return;
    }
    if (e != PF_Err_NONE)
      refuse("the Frame Repair progress dialog reported an error (host error " + std::to_string(static_cast<int>(e)) +
             "); the operation stops.");
  }

  // T20 finding 1: a fresh dialog update for the publication checks (the store's input re-reads, the durable
  // rename and the manifest switch), so a cancel during publication is observed instead of only the cached flag
  // from the last engine progress update. The update keeps the latest progress fraction. Cancel and other
  // dialog errors stay distinct. The SDK requires these calls from the AE main/UI thread only: off that thread
  // (a solver lane) the cached flag is read and the host is never called.
  void verifiedInput(std::size_t count) {
    ++verified_;
    lastDone_ = 7500 + static_cast<A_long>(2499.0 * std::min(count, verified_) / std::max<std::size_t>(1, count));
    lastTotal_ = 10000;
  }
  bool pollCancel() {
    if (std::this_thread::get_id() != uiThread_) return cancelled_.load();
    const PF_Err e = dock::active ? (dock::progress(lastDone_,lastTotal_) ? PF_Interrupt_CANCEL : PF_Err_NONE) : s_.app->PF_AppProgressDialogUpdate(dlg_, lastDone_, lastTotal_);
    if (e == PF_Interrupt_CANCEL) {
      cancelled_.store(true);
      return true;
    }
    if (e != PF_Err_NONE)
      refuse("the Frame Repair progress dialog reported an error while checking for cancellation (host error " +
             std::to_string(static_cast<int>(e)) + "); the operation stops.");
    return cancelled_.load();
  }

 private:
  Suites& s_;
  PF_AppProgressDialogP dlg_ = nullptr;
  std::atomic<bool> cancelled_{false};
  std::thread::id uiThread_ = std::this_thread::get_id();  // the UI thread that created the dialog
  bool generating_ = false;
  std::size_t verified_ = 0;
  A_long lastDone_ = 0;
  A_long lastTotal_ = 10000;  // valid even before the first progress tick
  std::chrono::steady_clock::time_point nextPoll_{};
};

// ======================================================================================================================
// K. Analyse (UI thread, supervised). Adds markers only at detected frames that have none, after the core analysis, a
//    cancellation recheck, a revalidation of the marker starts and the timing, inside one undo group. Every insertion is
//    confirmed by the exact key count and the resulting key time; only confirmed additions are rolled back, on failure
//    or cancellation. Pre-existing markers are never deleted or overwritten.
// ======================================================================================================================
bool sameTime(const A_Time& a, const A_Time& b) { return qCmp(qFromTime(a), qFromTime(b)) == 0; }

bool sameStarts(const std::vector<A_Time>& a, const std::vector<A_Time>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (!sameTime(a[i], b[i])) return false;
  return true;
}

// True when `cur` is exactly `base` plus the confirmed `added` starts (multiset), every match consuming a distinct slot.
bool equalsBasePlusAdded(const std::vector<A_Time>& cur, const std::vector<A_Time>& base, const std::vector<A_Time>& added) {
  if (cur.size() != base.size() + added.size()) return false;
  std::vector<char> used(cur.size(), 0);
  const auto matchAll = [&](const std::vector<A_Time>& needles) {
    for (const A_Time& n : needles) {
      bool found = false;
      for (std::size_t i = 0; i < cur.size(); ++i)
        if (!used[i] && sameTime(cur[i], n)) {
          used[i] = 1;
          found = true;
          break;
        }
      if (!found) return false;
    }
    return true;
  };
  return matchAll(base) && matchAll(added);
}

// True when `live` is exactly `snap` plus one new occurrence of `at` and nothing else, and `at` did not occur in
// `snap`: the only difference this Analyse's pending insertion attempt could have produced (T20 review finding 2).
bool exactlyOneNewStart(const std::vector<A_Time>& live, const std::vector<A_Time>& snap, const A_Time& at) {
  if (live.size() != snap.size() + 1) return false;
  for (const A_Time& n : snap)
    if (sameTime(n, at)) return false;  // the requested start was not absent before
  const std::vector<A_Time> extra{at};
  return equalsBasePlusAdded(live, snap, extra);
}

bool sameTiming(const Timing& a, const Timing& b) {
  return a.compGrid == b.compGrid && qCmp(a.offset,b.offset)==0 && qCmp(a.sourceStep,b.sourceStep)==0 &&
         a.count == b.count && a.k0 == b.k0 && qCmp(a.inPoint, b.inPoint) == 0 && qCmp(a.outPoint, b.outPoint) == 0 &&
         qCmp(a.frameDur, b.frameDur) == 0 && qCmp(a.par, b.par) == 0;
}

// Removes the marker whose start is exactly `at` (the first match). False when none is found.
bool deleteMarkerAt(Suites& s, AEGP_StreamRefH ms, const A_Time& at) {
  A_long n = 0;
  ck(s.keyframe->AEGP_GetStreamNumKFs(ms, &n), "AEGP_GetStreamNumKFs");
  for (A_long i = 0; i < n; ++i) {
    A_Time t{};
    ck(s.keyframe->AEGP_GetKeyframeTime(ms, i, AEGP_LTimeMode_LayerTime, &t), "AEGP_GetKeyframeTime");
    if (sameTime(t, at)) {
      ck(s.keyframe->AEGP_DeleteKeyframe(ms, i), "AEGP_DeleteKeyframe(marker)");
      return true;
    }
  }
  return false;
}

std::string describeTime(const A_Time& t) { return std::to_string(t.value) + "/" + std::to_string(t.scale) + " s"; }

// Reports the marker starts that lie outside the layer's active range, in seconds. Empty when there are none. These
// starts are retained separately and never dropped silently (T20 finding 3).
std::string outsideNote(const std::vector<A_Time>& outside) {
  if (outside.empty()) return {};
  std::string text = " Marker starts outside the layer range are not repaired:";
  for (std::size_t i = 0; i < outside.size(); ++i) {
    if (i) text += ",";
    text += " " + describeTime(outside[i]);
  }
  return text;
}

fr::Engine currentEngine(PF_InData* in);

void setLastAnalysis(PF_InData* in, PF_OutData* out, const std::string& text) {
  if (dock::active) {
    // The analysis summary contains counts and frame numbers only.
    storage::script(in, "$.global.shiftloomDock.summary('" + text + "');'ok'");
  }
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs || !in->sequence_data || hs->host_get_handle_size(in->sequence_data)!=sizeof(Transient)) return;
  auto* t=static_cast<Transient*>(*in->sequence_data);
  if (!t) return;
  const auto n=std::min(sizeof(t->lastAnalysis)-1,text.size());
  std::memcpy(t->lastAnalysis,text.data(),n);
  t->lastAnalysis[n]=0;
  if (out) out->out_flags |= PF_OutFlag_REFRESH_UI;
}

bool transientCaptured(const PF_HandleSuite1* hs, PF_Handle h);
Transient buttonIdentity(PF_InData* in, const PF_HandleSuite1* hs) {
  if (!dock::active && transientCaptured(hs,in->sequence_data)) return readTransient(hs,in->sequence_data);
  const auto owner=dock::active ? *dock::active : dock::buttonOwner(in,ae::kEffectName,ae::kParamEngine);
  Transient t{};
  t.magic=kTransientMagic;
  t.valid=1;
  t.compItemId=owner.comp;
  t.layerId=owner.layer;
  t.streamId=owner.stream;
  return t;
}

void analyseTransaction(PF_InData* in, PF_OutData* out) {
  Suites s(in->pica_basicP);
  if (!s.handle) refuse("the PF Handle Suite is unavailable");
  const auto t=buttonIdentity(in,s.handle.get());
  Instance inst = reacquireInstance(s, t);
  Defer dEff([&] {
    if (inst.effect) s.effect->AEGP_DisposeEffect(inst.effect);
  });

  const Timing tm = readTiming(s, inst.layer);
  const std::vector<A_Time> before = readMarkerStarts(s, inst.layer);

  if (!s.render) refuse("Frame Repair: render timestamps unavailable.");
  const auto precision = projectPrecision(s);
  AEGP_TimeStamp capturedAt{};
  ck(s.render->AEGP_GetCurrentTimestamp(&capturedAt), "AEGP_GetCurrentTimestamp(Analyse)");
  const auto engine=currentEngine(in);
  auto revalidate=[&](bool first) {
    checkProject(s, precision);
    if (first) {
      AEGP_TimeStamp now{};
      ck(s.render->AEGP_GetCurrentTimestamp(&now), "AEGP_GetCurrentTimestamp(Analyse)");
      if (std::memcmp(&now,&capturedAt,sizeof(now))) refuse("Frame Repair: inputs changed during Analyse.");
    }
    if (currentEngine(in)!=engine) refuse("Frame Repair: engine changed during Analyse.");
  };
  ProgressJob job(s);
  UpstreamSource source(s, inst.effect, tm, &job.cancelFlag(), capturedAt, precision.world);
  fr::AnalyseOptions opts;
  opts.engine = engine;
  opts.analysisWidth = 480;
  fr::Analysis result;
  try {
    result = fr::analyse(source, job, opts);
  } catch (const fr::Error& e) {
    if (e.kind() == fr::ErrorKind::Cancelled) refuse("Analyse cancelled; no markers were added.");
    throw;
  }

  // T20 finding 5 / review finding 1: the analysis' final progress update can be the one that cancels, and the core
  // does not recheck after it returns; the cached flag would miss it. A fresh UI-thread dialog update is polled here
  // so a cancelled analysis never reaches any mutation.
  if (job.pollCancel()) refuse("Analyse cancelled; no markers were added.");

  revalidate(true);
  // Revalidate: nothing is inserted if the markers or the layer timing changed while the analysis ran.
  const std::vector<A_Time> now = readMarkerStarts(s, inst.layer);
  const Timing tmNow = readTiming(s, inst.layer);
  if (!sameStarts(before, now) || !sameTiming(tm, tmNow))
    refuse("Frame Repair: markers or layer timing changed during Analyse; nothing was added. Press Analyse again.");

  // Candidates: detected composition frames with no marker on them yet. Pre-existing markers are never touched, and a
  // marker outside the layer's active range never suppresses a detection: it marks no layer frame (T20 finding 3).
  std::set<std::int64_t> have;
  for (const A_Time& at : before) {
    const Q t = qFromTime(at);
    if (inActiveRange(tm, t)) have.insert(nativeOf(tm, t));
  }
  std::vector<std::int64_t> add;
  // A low-rate clip can repeat its first picture on the second comp tick.
  // Keep the first as donor. Only mark an exact pair with a distinct next
  // frame in the same shot, never an inferred repeat based on rates alone.
  if (qCmp(tm.sourceStep,tm.frameDur)>0 && tm.count>2 && !result.duplicates.empty() &&
      result.duplicates.front()==1 && (result.duplicates.size()==1 || result.duplicates[1]!=2) &&
      !std::binary_search(result.cuts.begin(),result.cuts.end(),1) &&
      !std::binary_search(result.cuts.begin(),result.cuts.end(),2) && !have.count(tm.k0))
    result.automatic.insert(result.automatic.begin(),1);
  for (std::size_t ord : result.automatic) {
    const std::int64_t native = tm.k0 + static_cast<std::int64_t>(ord);
    if (have.insert(native).second) add.push_back(native);
  }
  std::size_t reviews=0, withheld=0;
  std::string affected;
  std::set<std::int64_t> skip;
  for (const auto& r:result.runs) {
    const auto lo=tm.k0+static_cast<std::int64_t>(r.anchor);
    const auto hi=tm.k0+static_cast<std::int64_t>(r.end);
    if (r.review) ++reviews;
    bool full=true;
    for (auto k=lo;k<hi;++k) if (!have.count(k)) { full=false; break; }
    if (full) {
      ++withheld;
      for (auto k=lo;k<hi;++k) skip.insert(k);
    }
    if (affected.empty() && (full || r.review || !r.admitted))
      affected=" at "+std::to_string(lo)+"-"+std::to_string(hi-1);
  }
  add.erase(std::remove_if(add.begin(),add.end(),[&](auto k){return skip.count(k)!=0;}),add.end());
  if (add.size()>500001-before.size())
    refuse("Analyse would exceed 500001 marker starts. No markers were added.");
  const auto observed=result.duplicates.size();
  const auto message="Last Analyse: "+std::to_string(tm.count)+" comp frames, "+std::to_string(observed)+" repeats, "+std::to_string(add.size())+
    " added, "+std::to_string(observed-std::min(observed,result.automatic.size()))+" detected only, "+
    std::to_string(reviews)+" to review, "+std::to_string(withheld)+" holds withheld"+affected+". ";
  if (add.empty()) { setLastAnalysis(in,out,message); return; }

  ck(s.util->AEGP_StartUndoGroup("Shiftloom Frame Repair: Analyse"), "AEGP_StartUndoGroup");  // UNVERIFIED: UtilitySuite6 name
  Defer dUndo([&] { s.util->AEGP_EndUndoGroup(); });

  AEGP_StreamRefH ms = nullptr;
  ck(s.stream->AEGP_GetNewLayerStream(g_pluginId, inst.layer, AEGP_LayerStream_MARKER, &ms), "AEGP_GetNewLayerStream(MARKER)");
  Defer dMs([&] { s.stream->AEGP_DisposeStream(ms); });

  // T20 finding 5 / review findings 1-3: reserve every bookkeeping buffer before any mutation and record only
  // insertions the host confirms or that reconciliation proves to be this Analyse's own.
  // AEGP_InsertKeyframe (SDK 27 AE_GeneralPlug.h, KeyframeSuite5) "leaves stream unchanged if a keyframe already exists
  // at specified time" and still succeeds, so success alone is not evidence of an addition, and the confirmation reads
  // can fail AFTER an insertion really happened. Each attempt is therefore tracked while pending: its requested start
  // and the verified pre-insertion multiset. Every insertion is confirmed by the exact before/after key count and the
  // resulting key time; before EVERY insertion (including the first) a fresh UI-thread cancel is polled and the live
  // markers and the layer timing are revalidated; on failure or cancellation the rollback removes only confirmed additions
  // and proven-own pending insertions, and reports anything whose ownership cannot be proved.
  struct PendingAttempt {
    bool active = false;
    bool proved = false;  // ownership already proved by the confirmation-failure reconciliation
    A_Time at{};
    std::vector<A_Time> snapshot;  // verified live starts immediately before the attempt
  };
  PendingAttempt pending;
  std::vector<A_Time> added;
  added.reserve(add.size());           // every request can produce at most one confirmed addition
  std::vector<A_Time> left;            // confirmed additions the rollback could not remove; reserved before any mutation
  std::vector<A_Time> unproven;        // pending requests whose ownership could not be proved (at most one)
  left.reserve(add.size() + 1);  // one extra slot: the pending attempt's proven deletion can also fail here
  unproven.reserve(1);
  pending.snapshot.reserve(before.size() + add.size());  // no fallible growth per attempt
  bool rolledBack = false;             // the rollback runs at most once per transaction

  auto rollbackAdded = [&]() {
    // Re-identify each confirmed addition by its exact start in the live stream and remove it; resolve the pending
    // attempt the same way. Only proven-own markers are ever deleted; pre-existing and uncertain markers are never
    // touched. Individual failures are collected and cleanup continues. No bookkeeping vector grows here: all
    // buffers were reserved before any mutation (T20 review finding 3).
    if (rolledBack) return;  // once-only
    rolledBack = true;
    // Reconcile the pending attempt FIRST, while the live stream still matches the intact pre-attempt multiset:
    // pending.snapshot was verified to equal `before` plus every confirmed addition in `added`, so deleting those
    // additions first would invalidate the comparison and misjudge a proven insertion. A proven deletion that fails
    // is reported as a remaining marker; uncertain ownership is never deleted.
    if (pending.active) {
      bool proved = pending.proved;
      if (!proved) {
        // Ownership can only be proved from the pre-insertion snapshot: exactly one new occurrence of the requested
        // start, absent before, and nothing else new. An exception anywhere here leaves the attempt unproved.
        try {
          proved = exactlyOneNewStart(readMarkerStarts(s, inst.layer), pending.snapshot, pending.at);
        } catch (...) {
          proved = false;
        }
      }
      if (proved) {
        try {
          if (!deleteMarkerAt(s, ms, pending.at)) left.push_back(pending.at);
        } catch (...) {
          left.push_back(pending.at);
        }
      } else {
        unproven.push_back(pending.at);  // never delete an uncertain marker; report the requested time
      }
      pending.active = false;
      pending.proved = false;
    }
    for (const A_Time& at : added) {
      try {
        if (!deleteMarkerAt(s, ms, at)) left.push_back(at);
      } catch (...) {
        left.push_back(at);
      }
    }
    added.clear();
  };
  auto remainingText = [&]() {
    std::string list;
    for (const A_Time& at : left) {
      if (!list.empty()) list += ", ";
      list += describeTime(at);
    }
    for (const A_Time& at : unproven) {
      if (!list.empty()) list += ", ";
      list += describeTime(at) + " (possibly added by this Analyse; ownership could not be proved)";
    }
    return list;
  };
  try {
    for (std::size_t i = 0; i < add.size(); ++i) {
      // T20 review finding 1: a fresh UI-thread dialog update, never the cached flag, immediately before the mutation
      // and between insertions; a cancel stops the mutation where it stands and rolls back the confirmed additions.
      if (job.pollCancel()) {
        rollbackAdded();
        if (!left.empty() || !unproven.empty())
          refuse("Frame Repair: Analyse was cancelled and could not remove every marker it added. Remaining markers at: " +
                 remainingText() + ".");
        refuse("Analyse cancelled; the markers it added were removed.");
      }
      revalidate(added.empty());
      // T20 review finding 1: revalidate before EVERY insertion, including the first: the live markers are still
      // exactly the pre-Analyse starts plus this Analyse's confirmed additions, and the layer timing is unchanged.
      // The verified read doubles as this attempt's pre-insertion snapshot.
      const std::vector<A_Time> live = readMarkerStarts(s, inst.layer);
      if (!equalsBasePlusAdded(live, before, added) || !sameTiming(readTiming(s, inst.layer), tm)) {
        rollbackAdded();
        if (!left.empty() || !unproven.empty())
          refuse("Frame Repair: markers changed during Analyse and the markers it added could not all be removed. Remaining markers at: " +
                 remainingText() + ".");
        refuse("Frame Repair: markers changed during Analyse; the markers it added were removed. Press Analyse again.");
      }
      // The marker starts at the exact composition sample translated to layer time.
      const A_Time at = toATime(captureTime(tm, add[i]));
      A_long numBefore = 0, numAfter = 0;
      ck(s.keyframe->AEGP_GetStreamNumKFs(ms, &numBefore), "AEGP_GetStreamNumKFs");
      // Arm the pending attempt BEFORE the mutation: the requested start and the verified pre-insertion snapshot are
      // recorded so every exit path - including an exception inside the insert or its confirmation - accounts for it.
      pending.active = true;
      pending.proved = false;
      pending.at = at;
      pending.snapshot = live;
      AEGP_KeyframeIndex idx = 0;
      ck(s.keyframe->AEGP_InsertKeyframe(ms, AEGP_LTimeMode_LayerTime, &at, &idx), "AEGP_InsertKeyframe(marker)");
      ck(s.keyframe->AEGP_GetStreamNumKFs(ms, &numAfter), "AEGP_GetStreamNumKFs");
      A_Time got{};
      ck(s.keyframe->AEGP_GetKeyframeTime(ms, idx, AEGP_LTimeMode_LayerTime, &got), "AEGP_GetKeyframeTime");
      if (numAfter != numBefore + 1 || !sameTime(got, at)) {
        // T20 review finding 2: the confirmation did not certify a new key, and the insertion may or may not have
        // happened. Reconcile against the verified pre-insertion snapshot: only exactly one new occurrence of the
        // requested start, absent before, is proved to be this attempt's own insertion and is removed by the
        // rollback; anything else is reported as a possible survivor and never deleted.
        bool proved = false;
        try {
          proved = exactlyOneNewStart(readMarkerStarts(s, inst.layer), pending.snapshot, at);
        } catch (...) {
          proved = false;
        }
        if (proved) {
          // Proven own insertion. The attempt STAYS ACTIVE until the once-only rollback accounts for it: clearing
          // it here would leave the proven marker in the stream while the refusal claims every marker was removed.
          pending.proved = true;
        } else {
          pending.active = false;
          pending.proved = false;
          unproven.push_back(at);  // ownership unproved: report the requested time, never delete an uncertain marker
        }
        rollbackAdded();
        if (!left.empty() || !unproven.empty())
          refuse("Frame Repair: Analyse could not confirm its marker insertions and could not remove every marker it added. Remaining markers at: " +
                 remainingText() + ".");
        refuse("Frame Repair: Analyse could not confirm its marker insertions; the markers it added were removed.");
      }
      // Confirmed addition: transfer the marker to `added` exactly once and resolve the pending attempt here, so
      // ownership is never tracked in both places and the rollback cannot double-remove it.
      pending.active = false;
      pending.proved = false;
      added.push_back(at);
    }
  } catch (...) {
    // An exception from an abort site above already rolled back and composed its exact report: rethrow it unchanged
    // (cancel, changed, unconfirmed and dialog-error refusals stay distinct). Otherwise roll back once and report.
    if (!rolledBack) {
      rollbackAdded();
      if (!left.empty() || !unproven.empty()) {
        refuse("Frame Repair: Analyse could not finish and could not remove every marker it added. Remaining markers at: " +
               remainingText() + ".");
      }
    }
    throw;  // rolled back cleanly, or already reported by the aborting site
  }
  setLastAnalysis(in,out,message);
}

// ======================================================================================================================
// L. Generate (UI thread, supervised). Reads every Source-layer marker start once, repairs one frame per start through the
//    core, publishes an immutable result through store::PublishJob and switches the manifest after durable publication.
// ======================================================================================================================

// T20 finding 1 (OFX RecordingSource precedent, 7ab2c07, adapted to the AE identity; no OFX dependency): records the
// identity digest of every successfully read frame AT READ TIME, through an in-memory reader that feeds the exact frame
// the core received through the same consumer.image/pixels mapping as the publication re-read. The publication therefore
// certifies the pixels actually used (cut analysis, targets, donors and widened donor candidates) instead of discarding
// them and certifying a later re-read that could return different pixels. A repeated conflicting digest fails as
// fr::Error(Sink), which the core rethrows past the donor-read catches that swallow Input errors and non-fr::Error
// exceptions (Generate.cpp widenDonors/readDonor), and it stays distinct from Cancelled.
class RecordingSource final : public fr::Source {
 public:
  fr::SourceTime time() const override { return inner_.time(); }
  RecordingSource(fr::Source& inner, st::PublishJob& pub, const Timing& tm) : inner_(inner), pub_(pub), tm_(tm) {}
  std::size_t count() override { return inner_.count(); }
  fr::Frame read(std::size_t ordinal, const fr::Admit& admit) override {
    fr::Frame frame = inner_.read(ordinal,admit);  // host read failures and cancellation propagate unchanged
    // Only a full picture is an evaluated input; an incomplete frame is left for the core's read to refuse.
    if (frame.image.empty() || frame.image.data.size() != static_cast<std::size_t>(frame.image.width) * frame.image.height)
      return frame;
    const std::int64_t native = tm_.k0 + static_cast<std::int64_t>(ordinal);
    const st::InputKey key = sourceKey(native);
    // The frame stays alive until the synchronous consumer feed inside recordInput completes.
    const st::InputReader reader = [this, &frame](const st::InputKey& k, st::FrameConsumer& c) { feedFrame(frame, k.frame, tm_, c); };
    try {
      pub_.recordInput(key, reader);
    } catch (const std::exception& e) {
      throw fr::Error(fr::ErrorKind::Sink, std::string("Frame Repair could not record the evaluated input: ") + e.what());
    }
    return frame;
  }
  fr::Digest digest(std::size_t ordinal, const fr::Frame& frame) override { return inner_.digest(ordinal, frame); }

 private:
  fr::Source& inner_;
  st::PublishJob& pub_;
  const Timing& tm_;
};

class ResultSink final : public fr::Sink {
 public:
  struct Staged {
    std::int64_t ordinal = 0;
    std::int64_t donorA = 0;
    std::int64_t donorB = 0;
    std::string name;
  };

  ResultSink(st::PublishJob& job, fr::RepairMemory& memory, std::size_t requests) : job_(job), memory_(memory) {
    staged_.reserve(requests);
  }

  // Payload: u32 width, u32 height, f32 blend (little-endian), then width*height RGBA float32 rows top to bottom.
  void stage(const fr::SolvedFrame& f, fr::Job& /*job*/) override {
    const std::uint32_t W = f.image.width, H = f.image.height;
    memory_.publish(W,H,0);
    const auto bytesNeeded = 12ull + std::uint64_t(W)*H*16;
    std::uintmax_t available=0;
    if (!job_.availablePayloadBytes(available)) throw fr::Error(fr::ErrorKind::Sink,"Cannot determine available staging space.");
    if (available < bytesNeeded) throw fr::Error(fr::ErrorKind::Sink,"Insufficient staging space.");
    std::vector<std::uint8_t> bytes(bytesNeeded);
    std::memcpy(bytes.data(), &W, 4);
    std::memcpy(bytes.data() + 4, &H, 4);
    std::memcpy(bytes.data() + 8, &f.blend, 4);
    if (!f.image.data.empty()) std::memcpy(bytes.data() + 12, f.image.data.data(), f.image.data.size() * 16);
    const std::string name = "repair-" + std::to_string(f.ordinal) + ".bin";
    job_.addPayload(name, bytes.data(), bytes.size());
    staged_.push_back(Staged{static_cast<std::int64_t>(f.ordinal), static_cast<std::int64_t>(f.donorA), static_cast<std::int64_t>(f.donorB), name});
  }
  void discard() noexcept override { staged_.clear(); }
  const std::vector<Staged>& staged() const { return staged_; }

 private:
  st::PublishJob& job_;
  fr::RepairMemory& memory_;
  std::vector<Staged> staged_;
};

// UNVERIFIED packaging assumption: the app's pinned RIFE worker ships beside this .aex as rife_worker.py (FR stages flat).
// The path is derived from this module's own location through the wide module API (MotionAlign2AE.cpp toolsDirectory
// precedent), so Unicode install paths are neither truncated at MAX_PATH nor narrowed to ANSI; no environment variable,
// working directory, host probe or bare-name fallback is used. Any failure yields an empty path, which the core refuses
// as a missing worker (framerepair/Rife.cpp RifeSession::open).
std::filesystem::path rifeWorkerPath() {
  HMODULE mod = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&rifeWorkerPath), &mod))
    return {};
  constexpr DWORD kCapacity = 32768;
  std::wstring buffer(kCapacity, L'\0');
  const DWORD length = GetModuleFileNameW(mod, buffer.data(), kCapacity);
  // A length of 0 or at capacity means the module path was not located or was truncated: treat the worker as absent.
  if (length == 0 || length >= kCapacity) return {};
  const std::filesystem::path modulePath(std::wstring(buffer.data(), length));
  if (!modulePath.is_absolute()) return {};
  const std::filesystem::path parent = modulePath.parent_path();
  if (parent.empty()) return {};
  return parent / L"rife_worker.py";
}

fr::Engine engineFromPopup(int value) {
  switch (value) {
    case ae::kEngineRifeCpu: return fr::Engine::RifeCpu;
    case ae::kEngineRifeCuda: return fr::Engine::RifeCuda;
    case ae::kEngineGimmCuda: return fr::Engine::GimmCuda;
    case ae::kEngineBimCuda: return fr::Engine::BimCuda;
    case ae::kEngineFfmpeg: return fr::Engine::Ffmpeg;
    default: refuse("Frame Repair: select a supported engine.");
  }
}

// The parameter array supplied at Generate time can be stale after a dialog update.
fr::Engine currentEngine(PF_InData* in) {
  if (dock::active) return engineFromPopup(dock::number(ae::kParamEngine));
  PF_ParamDef def{};
  ck(PF_CHECKOUT_PARAM(in, ae::kParamEngine, in->current_time, in->time_step, in->time_scale, &def), "Frame Repair engine checkout");
  const int value = def.u.pd.value;
  ck(PF_CHECKIN_PARAM(in, &def), "Frame Repair engine check-in");
  return engineFromPopup(value);
}

bool protectCuts(PF_InData* in) {
  if (dock::active) return dock::number(ae::kParamProtect) != 0;
  PF_ParamDef d{};
  ck(PF_CHECKOUT_PARAM(in, ae::kParamProtect, in->current_time,in->time_step,in->time_scale,&d),"Protect cuts");
  bool value=d.u.bd.value!=0;
  ck(PF_CHECKIN_PARAM(in,&d),"Protect cuts check-in");
  return value;
}
st::Settings currentEngineSettings(PF_InData* in) {
  return frSettings(currentEngine(in),protectCuts(in));
}

// Writes the manifest text into the hidden state parameter (undoable CHANGED_VALUE). Called only after durable publication.
// UNVERIFIED: ownership of the previous ARB handle is left to the host ARB lifecycle (no dispose is issued here).
void switchManifest(PF_InData* in, PF_ParamDef* params[], const std::string& text) {
  Suites s(in->pica_basicP);
  if (!s.handle) refuse("the PF Handle Suite is unavailable");
  PF_Handle nh = newHandleText(s.handle.get(), text);
  if (!nh) refuse("out of memory while switching the Frame Repair result");
  if (dock::active) { dock::publish(ae::kParamState,nh); return; }
  params[ae::kParamState]->u.arb_d.value = nh;
  params[ae::kParamState]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
}

void generateTransaction(PF_InData* in, PF_ParamDef* params[]) {
  const auto folders=storage::capture(in,false);
  Suites s(in->pica_basicP);
  if (!s.handle) refuse("the PF Handle Suite is unavailable");
  const auto t=buttonIdentity(in,s.handle.get());
  Instance inst = reacquireInstance(s, t);
  Defer dEff([&] {
    if (inst.effect) s.effect->AEGP_DisposeEffect(inst.effect);
  });

  if (!s.render) refuse("the render timestamp suite is unavailable");
  const auto precision = projectPrecision(s);
  AEGP_TimeStamp capturedAt{};
  ck(s.render->AEGP_GetCurrentTimestamp(&capturedAt), "AEGP_GetCurrentTimestamp(Generate)");
  const Timing tm = readTiming(s, inst.layer);
  const std::vector<A_Time> starts = readMarkerStarts(s, inst.layer);
  // T20 finding 3: a marker start is eligible only inside the layer's active range [in, out). Eligible starts are
  // mapped to their native frame numbers and deduplicated by normaliseRequests; starts outside the range are kept
  // separately and reported, and never suppress an eligible marker on the same native boundary.
  std::vector<std::int64_t> eligible;
  std::vector<A_Time> outside;
  for (const A_Time& at : starts) {
    const Q t = qFromTime(at);
    if (inActiveRange(tm, t)) eligible.push_back(nativeOf(tm, t));
    else outside.push_back(at);
  }
  const fr::Requests requests = fr::normaliseRequests(eligible, tm.k0, static_cast<std::size_t>(tm.count));
  if (requests.ordinals.empty() && requests.outOfRange.empty())
    refuse("Frame Repair: this layer has no markers inside its layer range to repair. Add or Analyse markers first; the previous result stays active." +
           outsideNote(outside));

  fr::GenerateOptions go;
  go.engine = currentEngine(in);
  go.protectCuts = protectCuts(in);
  go.firstNumber = tm.k0;  // layer-relative frame number of the first sample
  go.analysisWidth = 480;
  go.rife.workerScript = rifeWorkerPath();

  ProgressJob job(s, true);
  UpstreamSource source(s, inst.effect, tm, &job.cancelFlag(), capturedAt, precision.world);
  st::PublishJob pub(st::Kind::FrameRepair, folders.results);
  // Reserve the entire publication before detection, including unresolved rows.
  // The binary manifest, its hex representation and the replacement AE handle
  // can coexist. Each recipe is <320 bytes, generated filenames <32 bytes.
  // Inputs, edits and outputs are bounded independently since several markers
  // can address the same frame and outside markers have no output.
  static_assert(sizeof(st::InputRecord)<=128 && sizeof(st::FileRecord)<=128 &&
                sizeof(st::OutputRecord)<=160 && sizeof(st::InputKey)<=64 &&
                sizeof(ResultSink::Staged)<=80);
  fr::RepairMemory memory(tm.count);
  const auto outputs=requests.ordinals.size();
  const auto serialized=65536ull + 64ull*tm.count + 16ull*starts.size() + 512ull*outputs;
  // Include vector growth, the store's independent manifest copy and live edits.
  memory.retain(8*serialized + 512ull*tm.count + 512ull*starts.size() + 4096ull*outputs);
  ResultSink sink(pub,memory,outputs);
  // T20 finding 1: every frame the core evaluates is recorded at read time, so the publication certifies the
  // exact pixels that were used.
  RecordingSource rec(source, pub, tm);
  const fr::Summary sum = fr::generate(rec, requests, go, sink, job, memory);
  if (!sum.publish)
    refuse(sum.status.empty() ? std::string("Frame Repair: nothing was generated; the previous result stays active.") + outsideNote(outside)
                              : sum.status + outsideNote(outside));

  // Snapshot: every requested frame is an output (Resolved with its saved picture, or Unresolved as passthrough).
  // Record and input keys use the same grid as the marker lookup.
  const std::vector<std::uint8_t> recipe = metaRecipe(tm);
  st::Snapshot snap;
  snap.outputs.reserve(outputs);
  snap.settings = frSettings(go.engine,go.protectCuts);
  snap.edits.markerStarts = markerRationals(starts);
  snap.maskConnected = false;
  for (const ResultSink::Staged& sg : sink.staged()) {
    st::OutputRecord r;
    const std::int64_t frame = tm.k0 + sg.ordinal;
    r.frame = frame;
    r.view = kAeView;
    r.state = st::OutputState::Resolved;
    r.required = {sourceKey(frame), sourceKey(tm.k0 + sg.donorA), sourceKey(tm.k0 + sg.donorB)};
    r.files = {sg.name};
    r.recipe = recipe;
    snap.outputs.push_back(r);
  }
  for (const fr::NotRepairable& nr : sum.blocked) {
    for (std::size_t o = nr.first; o <= nr.last; ++o) {
      st::OutputRecord r;
      r.frame = tm.k0 + static_cast<std::int64_t>(o);
      r.view = kAeView;
      r.state = st::OutputState::Unresolved;
      snap.outputs.push_back(r);
    }
  }
  // Never replace an active result with an incomplete set of decisions.
  std::sort(snap.outputs.begin(),snap.outputs.end(),[](const auto& a,const auto& b){return a.frame<b.frame;});
  if (snap.outputs.size()!=requests.ordinals.size() ||
      !std::equal(snap.outputs.begin(),snap.outputs.end(),requests.ordinals.begin(),
        [&](const auto& row, std::size_t ord){return row.frame==tm.k0+static_cast<std::int64_t>(ord);}))
    refuse("Frame Repair: missing marker decisions. The previous result stays active.");
  // T20 review: an outside marker start is not a repair request and never becomes an output record - not even an
  // Unresolved one, whose native number could be shared with an eligible marker or a blocked group. The exact outside
  // starts remain in the snapshot's edit identity (edits.markerStarts carries every start) and the Status row reports
  // them, classified by the snapshot's own saved timing. The Unresolved rows above are only the core's blocked groups.
  // The separate fresh publication re-read (store S-3): at publish time every captured input is re-evaluated
  // through the same source path and compared with the digest recorded at read time. Inputs are never recorded
  // from this later re-read.
  const st::InputReader reader = [&](const st::InputKey& k, st::FrameConsumer& c) {
    if (k.role != st::Role::Source) refuse("Frame Repair: an unexpected input role was requested");
    if (k.frame < tm.k0 || k.frame >= tm.k0 + tm.count) refuse("Frame Repair: an input frame is outside the layer range");
    const auto f = source.read(static_cast<std::size_t>(k.frame - tm.k0), [&](uint32_t w,uint32_t h,uint64_t storage) {
      memory.publish(w,h,storage);
    });
    feedFrame(f, k.frame, tm, c);
    job.verifiedInput(source.count());
  };

  st::PublishCallbacks cb;
  cb.reader = reader;
  cb.settings = [&]() -> st::Settings { return currentEngineSettings(in); };
  cb.edits = [&]() -> st::Edits {
    st::Edits e;
    // T20 finding 3: the live timing is re-read before the publication switch; a changed frame model refuses the
    // publication instead of certifying stale times.
    const Timing nowTm = readTiming(s, inst.layer);
    if (!sameTiming(nowTm, tm)) refuse("Frame Repair: the layer timing changed during Generate; the previous result stays active. Press Generate again.");
    e.markerStarts = markerRationals(readMarkerStarts(s, inst.layer));
    return e;
  };
  cb.maskConnected = [] { return false; };
  cb.cancelled = [&] {
    if (job.pollCancel()) return true;
    checkProject(s, precision);
    AEGP_TimeStamp now{};
    ck(s.render->AEGP_GetCurrentTimestamp(&now), "AEGP_GetCurrentTimestamp(publication)");
    if (std::memcmp(&capturedAt, &now, sizeof now) != 0)
      throw st::StoreError(st::Code::InputsChanged, "Project changed during Generate. The previous result stays active.");
    return false;
  };
  // Marker edits need not affect rendered pixels. Check them independently
  // after the last dialog pump on each side of the durable rename.
  const auto confirmLive = [&] {
    checkProject(s, precision);
    if (currentEngineSettings(in) != snap.settings || !sameTiming(readTiming(s, inst.layer), tm) ||
        !sameStarts(readMarkerStarts(s, inst.layer), starts))
      throw st::StoreError(st::Code::InputsChanged, "Frame Repair inputs or markers changed. Generate again.");
  };
  cb.beforeRename = confirmLive;
  cb.switchManifest = [&](const std::string& text) -> bool {
    confirmLive();
    switchManifest(in, params, text);
    return true;
  };
  (void)pub.publish(snap, cb);
}

// ======================================================================================================================
// M. SmartFX render. Pre-render declares the own frame at the host's current time, the two donors and - for a resolved
//    record - a distinct full-frame own checkout at the native capture time (distinct checkout IDs); render verifies
//    every input against the active snapshot, restores the original alpha and writes the saved picture. Render never
//    writes a parameter and never runs an engine.
// ======================================================================================================================
constexpr A_long kIdOwn = 1;
constexpr A_long kIdDonorA = 2;
constexpr A_long kIdDonorB = 3;
constexpr A_long kIdOwnNative = 4;  // distinct: the own frame at its exact native capture time, verification only

struct RenderPlan {
  st::Manifest manifest;
  bool requested = false;
  std::int64_t frame = 0;
  Timing tm;
  std::int64_t donorA = 0;
  std::int64_t donorB = 0;
};

void deletePlan(void* p) { delete static_cast<RenderPlan*>(p); }

std::string readStateText(PF_InData* in) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) refuse("the PF Handle Suite is unavailable");
  if (dock::active) return dock::read(ae::kParamState, [&](auto& v) {
    return readHandleText(hs.get(), reinterpret_cast<PF_Handle>(v.arbH));
  });
  PF_ParamDef def;
  std::memset(&def, 0, sizeof def);
  const PF_Err e = PF_CHECKOUT_PARAM(in, ae::kParamState, in->current_time, in->time_step, in->time_scale, &def);
  if (e != PF_Err_NONE) refuse("the Frame Repair state could not be read (host error " + std::to_string(static_cast<int>(e)) + ")");
  const std::string text = readHandleText(hs.get(), def.u.arb_d.value);
  PF_CHECKIN_PARAM(in, &def);
  return text;
}

PF_Err smartPreRender(PF_InData* in, PF_OutData* /*out*/, PF_PreRenderExtra* x) {
  auto plan = std::make_unique<RenderPlan>();
  const std::string text = readStateText(in);
  if (!text.empty()) plan->manifest = st::parseManifest(text);  // throws on newer or damaged text; reported by the guard
  // T20 finding 3: the current host time maps to its native frame number by the stored timing of the active snapshot -
  // the same in-point, out-point and frame duration Generate read for the Source. A time outside the layer's active
  // range never has a saved repair. The own checkout below stays at the host's current time for the passthrough and
  // the restored alpha; a resolved record additionally gets a distinct full-frame own checkout at the frame's exact
  // native capture time, because verification is keyed by the native frame number and the two times can differ within
  // the frame interval. A snapshot with no Resolved record renders passthrough and needs no timing.
  const st::OutputRecord* anyResolved = nullptr;
  for (const st::OutputRecord& o : plan->manifest.snapshot.outputs)
    if (o.state == st::OutputState::Resolved) {
      anyResolved = &o;
      break;
    }
  bool active = false;
  if (anyResolved) {
    plan->tm = parseMetaRecipe(anyResolved->recipe);
    A_Time now;
    now.value = in->current_time;
    now.scale = in->time_scale;
    const Q nowQ = qFromTime(now);
    plan->frame = nativeOf(plan->tm, nowQ);
    active = inActiveRange(plan->tm, nowQ);
  }

  PF_RenderRequest req = x->input->output_request;
  PF_CheckoutResult own;
  std::memset(&own, 0, sizeof own);
  PF_Err e = x->cb->checkout_layer(in->effect_ref, ae::kParamInput, kIdOwn, &req, in->current_time, in->time_step, in->time_scale, &own);
  if (e != PF_Err_NONE) return e;

  const st::OutputRecord* rec = (anyResolved && active) ? plan->manifest.find(plan->frame, std::string(kAeView)) : nullptr;
  if (rec && rec->state == st::OutputState::Resolved) {
    if (rec->required.size() != 3 || rec->required[0].frame != plan->frame || rec->required[0].view != kAeView)
      throw std::runtime_error(st::renderFailureText(st::Kind::FrameRepair, plan->frame, st::Reason::DamagedRecord));
    plan->requested = true;
    plan->tm = parseMetaRecipe(rec->recipe);
    plan->donorA = rec->required[1].frame;
    plan->donorB = rec->required[2].frame;
    // T20 review: the own frame for verification is checked out separately, full frame, at its exact native capture
    // time on the native frame duration step - the same conversion Generate uses (native = k0 + ordinal, captureTime,
    // frameDur) - because the host's current time can sit inside the frame interval at a different time. Only these
    // pixels carry the own frame's digest; a non-representable time refuses instead of being floored.
    PF_RenderRequest nreq = x->input->output_request;
    nreq.rect = own.max_result_rect;  // full own frame: the core verifies full frames
    PF_CheckoutResult nown;
    std::memset(&nown, 0, sizeof nown);
    const Q ownAt = captureTime(plan->tm, plan->frame);
    const CoTime oct = makeCoTime(ownAt, plan->tm.frameDur);
    e = x->cb->checkout_layer(in->effect_ref, ae::kParamInput, kIdOwnNative, &nreq, oct.time, oct.step, oct.scale, &nown);
    if (e != PF_Err_NONE) return e;
    const A_long ids[2] = {kIdDonorA, kIdDonorB};
    const std::int64_t frames[2] = {plan->donorA, plan->donorB};
    for (int d = 0; d < 2; ++d) {
      PF_RenderRequest dreq = x->input->output_request;
      dreq.rect = own.max_result_rect;  // full donor: the core verifies full frames
      PF_CheckoutResult dr;
      std::memset(&dr, 0, sizeof dr);
      // T20 finding 3: the donor is checked out at its exact native capture time and the native frame duration on one
      // common scale (the LCM of the two denominators); a non-representable time refuses instead of being floored.
      const Q donorAt = captureTime(plan->tm, frames[d]);
      const CoTime ct = makeCoTime(donorAt, plan->tm.frameDur);
      e = x->cb->checkout_layer(in->effect_ref, ae::kParamInput, ids[d], &dreq, ct.time, ct.step, ct.scale, &dr);
      if (e != PF_Err_NONE) return e;
    }
  }

  x->output->result_rect = own.result_rect;
  x->output->max_result_rect = own.max_result_rect;
  x->output->solid = FALSE;
  x->output->flags = 0;
  x->output->pre_render_data = plan.release();
  x->output->delete_pre_render_data_func = deletePlan;
  return PF_Err_NONE;
}

// Checked-out layer, checked back in on every exit.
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

// Writes the restored picture into the output world in its own format. Only the common overlap is written.
void writeImage(const PF_EffectWorld* out, const WorldFmt& f, const fr::Image& img, std::uint32_t ox=0, std::uint32_t oy=0) {
  if (ox>img.width || oy>img.height) refuse("Invalid output region");
  const std::uint32_t W = std::min<std::uint32_t>(img.width-ox, static_cast<std::uint32_t>(out->width));
  const std::uint32_t H = std::min<std::uint32_t>(img.height-oy, static_cast<std::uint32_t>(out->height));
  for (std::uint32_t y = 0; y < H; ++y) {
    char* row = static_cast<char*>(static_cast<void*>(out->data)) + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(out->rowbytes);
    for (std::uint32_t x = 0; x < W; ++x) {
      const std::array<float, 4>& p = img.data[static_cast<std::size_t>(y+oy) * img.width + x+ox];
      auto clampv = [](float v, float hi) { return v < 0.f ? 0.f : (v > hi ? hi : v); };
      if (f.depth == 8) {
        PF_Pixel8* o = reinterpret_cast<PF_Pixel8*>(row) + x;
        o->red = static_cast<A_u_char>(std::lround(clampv(p[0], 1.f) * 255.f));
        o->green = static_cast<A_u_char>(std::lround(clampv(p[1], 1.f) * 255.f));
        o->blue = static_cast<A_u_char>(std::lround(clampv(p[2], 1.f) * 255.f));
        o->alpha = static_cast<A_u_char>(std::lround(clampv(p[3], 1.f) * 255.f));
      } else if (f.depth == 16) {
        PF_Pixel16* o = reinterpret_cast<PF_Pixel16*>(row) + x;
        o->red = static_cast<A_u_short>(std::lround(clampv(p[0], 1.f) * 32768.f));
        o->green = static_cast<A_u_short>(std::lround(clampv(p[1], 1.f) * 32768.f));
        o->blue = static_cast<A_u_short>(std::lround(clampv(p[2], 1.f) * 32768.f));
        o->alpha = static_cast<A_u_short>(std::lround(clampv(p[3], 1.f) * 32768.f));
      } else {
        PF_PixelFloat* o = reinterpret_cast<PF_PixelFloat*>(row) + x;
        o->red = p[0];
        o->green = p[1];
        o->blue = p[2];
        o->alpha = p[3];
      }
    }
  }
}

// Decodes a payload written by ResultSink::stage.
fr::Image decodePayload(const std::vector<std::uint8_t>& bytes, float& blend) {
  if (bytes.size() < 12) throw std::runtime_error(st::renderFailureText(st::Kind::FrameRepair, 0, st::Reason::DamagedFile));
  std::uint32_t W = 0, H = 0;
  std::memcpy(&W, bytes.data(), 4);
  std::memcpy(&H, bytes.data() + 4, 4);
  std::memcpy(&blend, bytes.data() + 8, 4);
  if (bytes.size() != 12 + static_cast<std::size_t>(W) * H * 16) throw std::runtime_error(st::renderFailureText(st::Kind::FrameRepair, 0, st::Reason::DamagedFile));
  fr::Image img(W, H);
  if (!img.data.empty()) std::memcpy(img.data.data(), bytes.data() + 12, img.data.size() * 16);
  return img;
}

PF_Err smartRender(PF_InData* in, PF_OutData* /*out*/, PF_SmartRenderExtra* x) {
  const RenderPlan* plan = static_cast<const RenderPlan*>(x->input->pre_render_data);
  if (!plan) refuse("internal: no render plan");
  SuiteRef<PF_WorldSuite2> ws(in->pica_basicP, kPFWorldSuite, kPFWorldSuiteVersion2);
  if (!ws) refuse("the PF World Suite is unavailable");

  LayerPix own(in, x->cb, kIdOwn);
  own.get();
  PF_EffectWorld* outW = nullptr;
  const PF_Err oe = x->cb->checkout_output(in->effect_ref, &outW);
  if (oe != PF_Err_NONE || !outW) refuse("the output could not be checked out");
  const WorldFmt fmt = worldFormat(ws.get(), own.w);

  const WorldFmt outputFmt = worldFormat(ws.get(), outW);
  // Passthrough: the Source is copied unchanged (same format, common overlap).
  auto copyPassthrough = [&]() {
    if (fmt.depth != outputFmt.depth) refuse("Frame Repair: incompatible passthrough pixel formats.");
    const std::uint32_t W = std::min<std::uint32_t>(static_cast<std::uint32_t>(own.w->width), static_cast<std::uint32_t>(outW->width));
    const std::uint32_t H = std::min<std::uint32_t>(static_cast<std::uint32_t>(own.w->height), static_cast<std::uint32_t>(outW->height));
    const std::size_t bytes = static_cast<std::size_t>(W) * static_cast<std::size_t>(fmt.depth == 8 ? 4 : fmt.depth == 16 ? 8 : 16);
    for (std::uint32_t y = 0; y < H; ++y) {
      const char* src = static_cast<const char*>(static_cast<const void*>(own.w->data)) + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(own.w->rowbytes);
      char* dst = static_cast<char*>(static_cast<void*>(outW->data)) + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(outW->rowbytes);
      std::memcpy(dst, src, bytes);
    }
  };
  if (!plan->requested) {
    copyPassthrough();
    return PF_Err_NONE;
  }

  LayerPix ownNative(in, x->cb, kIdOwnNative);
  LayerPix dA(in, x->cb, kIdDonorA);
  LayerPix dB(in, x->cb, kIdDonorB);
  ownNative.get();
  dA.get();
  dB.get();
  const WorldFmt fn = worldFormat(ws.get(), ownNative.w);
  const WorldFmt fa = worldFormat(ws.get(), dA.w);
  const WorldFmt fb = worldFormat(ws.get(), dB.w);
  const fr::Frame ownFrame = [&] {
    fr::Frame f;
    f.image = worldToImage(*own.w, fmt);
    f.alpha = fr::AlphaState::Premultiplied;  // UNVERIFIED: host world alpha state for the pre-render request
    f.placement.formatWidth = f.image.width;
    f.placement.formatHeight = f.image.height;
    return f;
  }();

  // Feeds the verifier the pixels the checkouts delivered, keyed by native frame.
  const st::InputReader reader = [&](const st::InputKey& k, st::FrameConsumer& c) {
    fr::Frame f;
    if (k.frame == plan->frame) {
      f.image = worldToImage(*ownNative.w, fn);  // the distinct native-time checkout: only these pixels carry this frame's digest
      f.alpha = fr::AlphaState::Premultiplied;
    } else if (k.frame == plan->donorA) {
      f.image = worldToImage(*dA.w, fa);
      f.alpha = fr::AlphaState::Premultiplied;
    } else if (k.frame == plan->donorB) {
      f.image = worldToImage(*dB.w, fb);
      f.alpha = fr::AlphaState::Premultiplied;
    } else {
      throw std::runtime_error(st::renderFailureText(st::Kind::FrameRepair, k.frame, st::Reason::SourceChanged));
    }
    f.placement.formatWidth = f.image.width;
    f.placement.formatHeight = f.image.height;
    feedFrame(f, k.frame, plan->tm, c);
  };

  const st::RenderResult rr = st::verifyForRender(plan->manifest, plan->frame, std::string(kAeView), false, reader);
  if (rr.passthrough || !rr.record || rr.files.empty()) {
    // Not repairable: the Source is unchanged. Verification already passed for the frames it needed.
    copyPassthrough();
    return PF_Err_NONE;
  }
  float blend = 1.0f;
  const fr::Image solved = decodePayload(rr.files.front(), blend);
  const fr::Image restored = fr::restoreAlpha(ownFrame, solved, blend);
  writeImage(outW, outputFmt, restored);
  return PF_Err_NONE;
}

// ======================================================================================================================
// M2. Status and Results folder rows (read-only custom UI, Effect Controls window). Drawn only in PF_Cmd_EVENT / PF_Event_DRAW.
//     The first Status draw captures the applied instance (comp item ID, layer ID, Engine stream unique ID) into the sequence
//     data through the PF interface suite. Every handle and suite is released before the draw returns. Nothing is retained, and
//     no PF interface call happens in supervision or SmartFX.
//     UNVERIFIED on the Windows build: the DRAWBOT string type (the adapter passes A_UTF16Char; the SDK headers in this tree
//     do not define DRAWBOT_UTF16Char), and the drawing reference from PF_GetDrawingReference.
// ======================================================================================================================
bool transientCaptured(const PF_HandleSuite1* hs, PF_Handle h) {
  if (!h || hs->host_get_handle_size(h) != sizeof(Transient)) return false;
  const void* p = *h;
  if (!p) return false;
  Transient t;
  std::memcpy(&t, p, sizeof t);
  return t.magic == kTransientMagic && t.valid != 0;
}

// Captures the applied effect's identity. Called from the Status DRAW only.
void captureInstanceIdentity(PF_InData* in) {
  Suites s(in->pica_basicP);
  if (!s.pfi) refuse("the PF Interface Suite is unavailable");
  if (!s.handle) refuse("the PF Handle Suite is unavailable");
  if (!in->sequence_data || s.handle->host_get_handle_size(in->sequence_data) != sizeof(Transient))
    refuse("Frame Repair: the instance state is not ready yet; the Status row will capture it on the next draw.");

  AEGP_LayerH layer = nullptr;
  ck(s.pfi->AEGP_GetEffectLayer(in->effect_ref, &layer), "AEGP_GetEffectLayer");
  AEGP_EffectRefH eff = nullptr;
  ck(s.pfi->AEGP_GetNewEffectForEffect(g_pluginId, in->effect_ref, &eff), "AEGP_GetNewEffectForEffect");
  Defer dEff([&] {
    if (eff) s.effect->AEGP_DisposeEffect(eff);
  });
  AEGP_CompH comp = nullptr;
  ck(s.layer->AEGP_GetLayerParentComp(layer, &comp), "AEGP_GetLayerParentComp");
  AEGP_ItemH item = nullptr;
  ck(s.comp->AEGP_GetItemFromComp(comp, &item), "AEGP_GetItemFromComp");

  Transient t;
  t.magic = kTransientMagic;
  ck(s.item->AEGP_GetItemID(item, &t.compItemId), "AEGP_GetItemID");
  AEGP_LayerIDVal lid = 0;
  ck(s.layer->AEGP_GetLayerID(layer, &lid), "AEGP_GetLayerID");
  t.layerId = lid;
  t.streamId = engineStreamId(s, eff);
  t.valid = 1;

  // Written in place into the existing sequence data; AE owns the incoming lock.
  void* p = *in->sequence_data;
  if (!p) refuse("Frame Repair: the instance state could not be locked.");
  std::memcpy(p, &t, sizeof t);
}

// Pending-edit comparison (store::pendingChanges): the exact ordered Source marker starts against the published identity.
// Read-only, from this DRAW's own effect reference. Nothing is retained, inserted, deleted or written.
st::Pending currentPending(PF_InData* in, const st::Manifest& m) {
  Suites s(in->pica_basicP);
  if (!s.pfi) refuse("the PF Interface Suite is unavailable");
  AEGP_LayerH layer = nullptr;
  ck(s.pfi->AEGP_GetEffectLayer(in->effect_ref, &layer), "AEGP_GetEffectLayer");
  st::Edits edits;
  edits.markerStarts = markerRationals(readMarkerStarts(s, layer));
  return st::pendingChanges(m, currentEngineSettings(in), edits);
}

// Text of the two read-only rows, from the active snapshot in the state parameter. Reads nothing else except, for the
// Status row, the pending-edit comparison above.
struct SurfaceText {
  std::string status;
  std::string results;
};

SurfaceText savedSurfaceText(PF_InData* in, bool withPending) {
  SurfaceText r;
  r.results = "No saved result. Open Storage for the next job folder.";
  std::string text;
  try {
    text = readStateText(in);
  } catch (const std::exception& e) {
    r.status = e.what();
    return r;
  }
  if (text.empty()) {
    r.status = "No saved result yet. Analyse, then press Generate.";
    return r;
  }
  try {
    const st::Manifest m = st::parseManifest(text);
    std::int64_t repaired = 0;
    std::vector<std::int64_t> refused;
    for (const st::OutputRecord& o : m.snapshot.outputs) {
      if (o.state == st::OutputState::Resolved)
        ++repaired;
      else
        refused.push_back(o.frame);
    }
    r.status = std::to_string(repaired) + (repaired == 1 ? " frame repaired" : " frames repaired");
    if (!refused.empty()) {
      r.status += ". Not repairable: ";
      for (std::size_t i = 0; i < refused.size(); ++i) r.status += (i ? ", " : "") + std::to_string(refused[i]);
    }
    // T20 review: outside marker starts are not output records; this row reports them exactly, from the snapshot's own
    // edit identity and saved timing. Every outside start shows its exact time and its native frame number, including
    // when an eligible marker or a blocked group shares that native number.
    const st::OutputRecord* firstResolved = nullptr;
    for (const st::OutputRecord& o : m.snapshot.outputs)
      if (o.state == st::OutputState::Resolved) {
        firstResolved = &o;
        break;
      }
    if (firstResolved) {
      const Timing tmStatus = parseMetaRecipe(firstResolved->recipe);
      std::string note;
      for (const ma::Rational& mr : m.snapshot.edits.markerStarts) {
        const Q t{mr.num, mr.den};
        if (inActiveRange(tmStatus, t)) continue;
        if (!note.empty()) note += ",";
        note += " " + std::to_string(t.n) + "/" + std::to_string(t.d) + " s (frame " + std::to_string(nativeOf(tmStatus, t)) + ")";
      }
      if (!note.empty()) r.status += ". Marker starts outside the layer range are not repaired:" + note;
    }
    if (!m.root.empty()) r.results = m.root + "/" + m.instanceUid;
    if (withPending) {
      const st::Pending p = currentPending(in, m);
      if (p.edits) r.status += ". Markers changed since Generate";
      if (p.settings) r.status += ". Settings changed since Generate";
    }
  } catch (const st::StoreError& e) {
    r.status = e.what();
  }
  return r;
}

SurfaceText surfaceText(PF_InData* in, bool withPending) {
  auto r=savedSurfaceText(in,withPending);
  if (withPending) {
    Suites s(in->pica_basicP);
    if (s.handle && transientCaptured(s.handle.get(),in->sequence_data)) {
      auto t=readTransient(s.handle.get(),in->sequence_data);
      t.lastAnalysis[sizeof(t.lastAnalysis)-1]=0;
      r.status=t.lastAnalysis+r.status;
    }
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
void drawSurfaceText(PF_InData* in, const PF_EventExtra* ev, const std::string& text) {
  SuiteRef<PF_EffectCustomUISuite2> cui(in->pica_basicP, kPFEffectCustomUISuite, kPFEffectCustomUISuiteVersion2);
  SuiteRef<DRAWBOT_DrawbotSuite1> db(in->pica_basicP, kDRAWBOT_DrawSuite, kDRAWBOT_DrawSuite_Version1);
  SuiteRef<DRAWBOT_SupplierSuite1> sup(in->pica_basicP, kDRAWBOT_SupplierSuite, kDRAWBOT_SupplierSuite_Version1);
  SuiteRef<DRAWBOT_SurfaceSuite2> surf(in->pica_basicP, kDRAWBOT_SurfaceSuite, kDRAWBOT_SurfaceSuite_Version2);
  if (!cui || !db || !sup || !surf) refuse("the custom UI drawing suites are unavailable in this After Effects build");

  DRAWBOT_DrawRef dr = nullptr;
  if (cui->PF_GetDrawingReference(ev->contextH, &dr) != PF_Err_NONE || !dr) refuse("no drawing reference for the Frame Repair row");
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
  // UNVERIFIED: the string parameter type. The SDK copy in this tree names DRAWBOT_UTF16Char but does not define it.
  if (surf->DrawString(surfRef, brush, font, reinterpret_cast<const A_UTF16Char*>(w.c_str()), &origin, kDRAWBOT_TextAlignment_Left,
                       kDRAWBOT_TextTruncation_PathEllipsis, width) != 0)
    refuse("DRAWBOT could not draw the Frame Repair row");
}

// PF_Cmd_EVENT. Only PF_Event_DRAW on the Status and Results rows is handled. Errors are shown in the row, never thrown to the host.
PF_Err eventHandler(PF_InData* in, PF_OutData* out, PF_EventExtra* ev) {
  (void)out;
  if (!ev || ev->e_type != PF_Event_DRAW) return PF_Err_NONE;
  const A_long index = ev->effect_win.index;
  if (index != ae::kParamStatus && index != ae::kParamResults) return PF_Err_NONE;
  try {
    SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
    if (index == ae::kParamStatus && hs && in->sequence_data && !transientCaptured(hs.get(), in->sequence_data))
      captureInstanceIdentity(in);
    const SurfaceText txt = surfaceText(in, index == ae::kParamStatus);
    drawSurfaceText(in, ev, index == ae::kParamStatus ? txt.status : txt.results);
    ev->evt_out_flags |= PF_EO_HANDLED_EVENT;
  } catch (const std::exception& e) {
    try {
      drawSurfaceText(in, ev, e.what());
      ev->evt_out_flags |= PF_EO_HANDLED_EVENT;
    } catch (...) {
    }
  } catch (...) {
  }
  return PF_Err_NONE;
}

// ======================================================================================================================
// N. Setup, sequence lifecycle, dispatch
// ======================================================================================================================
PF_Err globalSetup(PF_InData* in, PF_OutData* out) {
  out->my_version = ae::kEffectVersion;
  out->out_flags = ae::kOutFlags;  // includes SEQUENCE_DATA_NEEDS_FLATTENING and CUSTOM_UI; matches FrameRepairPiPL.r
  out->out_flags2 = ae::kOutFlags2;
  SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  if (!util) {
    setMessage(out, "Shiftloom Frame Repair: the AEGP Utility Suite is unavailable in this After Effects build.");
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  AEGP_PluginID id = 0;
  if (util->AEGP_RegisterWithAEGP(nullptr, ae::kEffectName, &id) != A_Err_NONE) {
    setMessage(out, "Shiftloom Frame Repair: could not register with the AEGP layer.");
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  g_pluginId = id;
  return PF_Err_NONE;
}

void addParamOrThrow(PF_InData* in, PF_ParamDef& def) {
  const PF_Err e = PF_ADD_PARAM(in, -1, &def);
  if (e != PF_Err_NONE) throw std::runtime_error("PF_ADD_PARAM failed (" + std::to_string(static_cast<int>(e)) + ")");
}

PF_Err paramsSetup(PF_InData* in, PF_OutData* out) {
  PF_ParamDef def;
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_POPUP;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Engine");
  def.u.pd.num_choices = 5;
  def.u.pd.dephault = ae::kEngineRifeCuda;
  def.u.pd.value = ae::kEngineRifeCuda;
  def.u.pd.u.namesptr = "FFmpeg|RIFE CPU|RIFE CUDA|GIMM-VFI|BiM-VFI";
  def.flags = PF_ParamFlag_CANNOT_TIME_VARY | PF_ParamFlag_SUPERVISE;
  def.uu.id = ae::kIdEngine;
  addParamOrThrow(in, def);

  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Analyse");
  def.u.button_d.u.namesptr = "Analyse";
  def.flags = PF_ParamFlag_SUPERVISE;
  def.uu.id = ae::kIdAnalyse;
  addParamOrThrow(in, def);

  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Generate");
  def.u.button_d.u.namesptr = "Generate";
  def.flags = PF_ParamFlag_SUPERVISE;
  def.uu.id = ae::kIdGenerate;
  addParamOrThrow(in, def);

  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) throw std::runtime_error("the PF Handle Suite is unavailable");
  PF_Handle dflt = newHandleText(hs.get(), std::string());
  if (!dflt) throw std::bad_alloc();
  std::memset(&def, 0, sizeof def);
  def.param_type = PF_Param_ARBITRARY_DATA;
  def.flags = PF_ParamFlag_CANNOT_TIME_VARY;
  std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "Frame Repair state");
  def.ui_flags = PF_PUI_NO_ECW_UI | PF_PUI_INVISIBLE;  // UNVERIFIED on AE: dynamic hiding is not used; see the report
  def.u.arb_d.value = nullptr;
  def.u.arb_d.pad = 0;
  def.u.arb_d.dephault = dflt;
  def.u.arb_d.id = ae::kIdState;
  def.uu.id = ae::kIdState;
  def.u.arb_d.refconPV = nullptr;
  addParamOrThrow(in, def);

  // Read-only Status and Results folder rows: Effect Controls custom UI, drawn in PF_Cmd_EVENT / PF_Event_DRAW (section M2).
  for (int row = 0; row < 2; ++row) {
    std::memset(&def, 0, sizeof def);
    def.param_type = PF_Param_NO_DATA;
    def.ui_flags = PF_PUI_CONTROL;
    def.ui_width = 300;  // pixels; the text is truncated to fit the row
    def.ui_height = 22;
    std::snprintf(def.PF_DEF_NAME, sizeof def.PF_DEF_NAME, "%s", row == 0 ? "Status" : "Results folder");
    def.uu.id = row == 0 ? ae::kIdStatus : ae::kIdResults;
    addParamOrThrow(in, def);
  }
  PF_CustomUIInfo ui;
  std::memset(&ui, 0, sizeof ui);
  ui.events = PF_CustomEFlag_EFFECT;  // Effect Controls window only
  if (PF_REGISTER_UI(in, &ui) != PF_Err_NONE) throw std::runtime_error("PF_REGISTER_UI failed");

  std::memset(&def,0,sizeof def);
  def.param_type=PF_Param_CHECKBOX;
  std::snprintf(def.PF_DEF_NAME,sizeof def.PF_DEF_NAME,"Protect cuts");
  def.u.bd.value=def.u.bd.dephault=1;
  def.u.bd.u.nameptr="";
  def.flags=PF_ParamFlag_CANNOT_TIME_VARY;
  def.uu.id=ae::kParamProtect;
  addParamOrThrow(in,def);
  std::memset(&def,0,sizeof def);
  def.param_type=PF_Param_BUTTON;
  std::snprintf(def.PF_DEF_NAME,sizeof def.PF_DEF_NAME,"Storage");
  def.u.button_d.u.namesptr="Storage...";
  def.flags=PF_ParamFlag_SUPERVISE;
  def.uu.id=ae::kParamStorage;
  addParamOrThrow(in,def);
  out->num_params = ae::kParamCount;
  return PF_Err_NONE;
}

// Sequence data: a fixed transient record, invalid after setup, resetup and duplication, never flattened to a usable value.
PF_Err sequenceSetup(PF_InData* in, PF_OutData* out) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  PF_Handle h = newTransientHandle(hs.get());
  if (!h) return PF_Err_OUT_OF_MEMORY;
  out->sequence_data = h;
  return PF_Err_NONE;
}

PF_Err sequenceResetup(PF_InData* in, PF_OutData* out) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  PF_Handle h = resetupTransient(hs.get(), in->sequence_data);
  if (!h) return PF_Err_OUT_OF_MEMORY;
  out->sequence_data = h;
  return PF_Err_NONE;
}

// SEQUENCE_FLATTEN: the SDK (AE_Effect.h) requires freeing the un-flat data and setting out_data->sequence_data to the
// new flat data. The flat handle is allocated first; the live handle is disposed only after that allocation succeeds.
PF_Err sequenceFlatten(PF_InData* in, PF_OutData* out) { return flatSequenceHandle(in, out, true); }

// GET_FLATTENED_SEQUENCE_DATA: returns an independent allocation; the original live sequence handle stays intact
// (SDK AE_Effect.h), and SEQUENCE_SETDOWN later disposes it exactly once.
PF_Err sequenceGetFlattened(PF_InData* in, PF_OutData* out) { return flatSequenceHandle(in, out, false); }

PF_Err sequenceSetdown(PF_InData* in, PF_OutData* /*out*/) {
  SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (hs && in->sequence_data) hs->host_dispose_handle(in->sequence_data);
  return PF_Err_NONE;
}

// The AE effect instance name of the Retimer the plug-ins made; a Retimer added by hand keeps AE's default name and is never written.
constexpr char kOwnRetimerName[] = "RIFE Retimer (Shiftloom)";

// Engine edited in Effect Controls: the plug-in-made Retimer's Interpolator follows (RIFE CUDA 1, GIMM-VFI 2, BiM-VFI 3;
// FFmpeg and RIFE CPU leave it unchanged). No plug-in-made Retimer on the layer is not an error. Nothing else is changed.
void syncRetimerInterpolator(PF_InData* in, int engine) {
  const int model = engine == ae::kEngineRifeCuda ? 1 : engine == ae::kEngineGimmCuda ? 2 : engine == ae::kEngineBimCuda ? 3 : 0;
  if (!model || dock::active) return;
  const auto owner = dock::buttonOwner(in, ae::kEffectName, ae::kParamEngine);
  storage::script(in, "(function(){var l=app.project.layerByID(" + std::to_string(owner.layer) + "),comp=" +
                          std::to_string(owner.comp) + ",model=" + std::to_string(model) + ",own=\"" + kOwnRetimerName + "\";" +
                          "if(!l||l.containingComp.id!==comp||l.locked)return '0';"
                          "var fx=l.property('ADBE Effect Parade'),r=null;"
                          "for(var i=1;i<=fx.numProperties;i++){var e=fx(i);if(e.matchName==='Shiftloom RIFE Retimer'&&e.name===own){r=e;break;}}"
                          "if(!r||r.numProperties<8||r(8).value===model)return '0';"
                          "r(8).setValue(model);return '1';})()");
}

PF_Err userChangedParam(PF_InData* in, PF_OutData* out, PF_ParamDef* params[], void* extra) {
  PF_UserChangedParamExtra* x = static_cast<PF_UserChangedParamExtra*>(extra);
  if (!x) return PF_Err_BAD_CALLBACK_PARAM;
  if (x->param_index == ae::kParamStorage) {
    try { storage::edit(in); } catch (const std::exception& e) { setMessage(out,e.what()); }
    return PF_Err_NONE;
  }
  try {
    if (x->param_index == ae::kParamEngine) {
      syncRetimerInterpolator(in, static_cast<int>(params[ae::kParamEngine]->u.pd.value));
    } else if (x->param_index == ae::kParamAnalyse) {
      setLastAnalysis(in,out,{});
      analyseTransaction(in,out);
    } else if (x->param_index == ae::kParamGenerate) {
      setLastAnalysis(in,out,{});
      generateTransaction(in, params);
      out->out_flags |= PF_OutFlag_FORCE_RERENDER | PF_OutFlag_REFRESH_UI;
    }
    return PF_Err_NONE;
  } catch (const Refusal& e) {
    setMessage(out, std::string("Shiftloom Frame Repair: ") + e.what());
    return PF_Err_NONE;
  } catch (const fr::Error& e) {
    const bool cancelled = e.kind() == fr::ErrorKind::Cancelled;
    setMessage(out, std::string("Shiftloom Frame Repair: ") + (cancelled ? "cancelled; the previous result stays active." : e.what()));
    return PF_Err_NONE;
  } catch (const st::StoreError& e) {
    setMessage(out, std::string("Shiftloom Frame Repair: ") + e.what());
    return PF_Err_NONE;
  }
}

PF_Err renderGuard(PF_OutData* out, const std::function<PF_Err()>& body) {
  try {
    return body();
  } catch (const st::StoreError& e) {
    setMessage(out, std::string("Shiftloom Frame Repair: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (const fr::Error& e) {
    setMessage(out, std::string("Shiftloom Frame Repair: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (const Refusal& e) {
    setMessage(out, std::string("Shiftloom Frame Repair: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (const std::bad_alloc&) {
    return PF_Err_OUT_OF_MEMORY;
  } catch (const std::exception& e) {
    setMessage(out, std::string("Shiftloom Frame Repair: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (...) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
}

}  // namespace

// ======================================================================================================================
// Entry points
// ======================================================================================================================
#ifdef SHIFTLOOM_RETIME_AE
#include "RetimeAE.inl"
#else
SHIFTLOOM_FR_AE_EXPORT PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr, SPBasicSuite* inSPBasicSuitePtr,
                                                       const char* inHostName, const char* inHostVersion) {
  (void)inSPBasicSuitePtr;
  (void)inHostName;
  (void)inHostVersion;
  PF_Err result = PF_Err_INVALID_CALLBACK;
  PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, ae::kEffectName, ae::kEffectName, ae::kCategory, AE_RESERVED_INFO, "EffectMain",
                          "https://shiftloom.invalid/frame-repair");
  return result;
}

SHIFTLOOM_FR_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output, void* extra) {
  (void)output;
  try {
    switch (cmd) {
      case PF_Cmd_COMPLETELY_GENERAL:
        return dock::dispatch(in_data,extra,[&](ShiftloomAction& job){
          if(job.action==5)analyseTransaction(in_data,out_data);
          else if(job.action==6)generateTransaction(in_data,nullptr);
          else if(job.action==7){storage::edit(in_data);return;}
          else if(job.action!=8)refuse("Unknown Frame Repair action.");
          auto text=readStateText(in_data);
          std::string js="$.global.shiftloomDock.repairs([";
          if(!text.empty()){
            auto m=st::parseManifest(text);
            bool first=true;
            Timing saved{};
            for(const auto& row:m.snapshot.outputs) if(row.state==st::OutputState::Resolved){
              saved=parseMetaRecipe(row.recipe);
              break;
            }
            for(auto& row:m.snapshot.outputs){
              if(!first)js+=",";
              first=false;
              js+="["+std::to_string(row.frame)+","+(row.state==st::OutputState::Resolved?"1":"0");
              if(saved.count){
                const Q at=captureTime(saved,row.frame);
                js+=","+std::to_string(double(at.n)/at.d);
              }
              js+="]";
            }
          }
          storage::script(in_data,js+"]);'ok'");
        });
      case PF_Cmd_ABOUT:
        std::snprintf(out_data->return_msg, sizeof(out_data->return_msg),
                      "Shiftloom Frame Repair 1.0\rRepairs marked repeated frames of the generated Source layer. Analyse adds markers. Generate scans every frame before repair. Missing input stops the job even with cut protection off.");
        return PF_Err_NONE;
      case PF_Cmd_GLOBAL_SETUP:
        return globalSetup(in_data, out_data);
      case PF_Cmd_PARAMS_SETUP:
        return paramsSetup(in_data, out_data);
      case PF_Cmd_SEQUENCE_SETUP:
        return sequenceSetup(in_data, out_data);
      case PF_Cmd_SEQUENCE_RESETUP:
        return sequenceResetup(in_data, out_data);
      case PF_Cmd_SEQUENCE_FLATTEN:
        return sequenceFlatten(in_data, out_data);
      case PF_Cmd_GET_FLATTENED_SEQUENCE_DATA:
        return sequenceGetFlattened(in_data, out_data);
      case PF_Cmd_SEQUENCE_SETDOWN:
        return sequenceSetdown(in_data, out_data);
      case PF_Cmd_ARBITRARY_CALLBACK:
        return arbCallback(in_data, out_data, extra);
      case PF_Cmd_USER_CHANGED_PARAM:
        return userChangedParam(in_data, out_data, params, extra);
      case PF_Cmd_EVENT:
        return eventHandler(in_data, out_data, static_cast<PF_EventExtra*>(extra));
      case PF_Cmd_SMART_PRE_RENDER:
        return renderGuard(out_data, [&] { return smartPreRender(in_data, out_data, static_cast<PF_PreRenderExtra*>(extra)); });
      case PF_Cmd_SMART_RENDER:
        return renderGuard(out_data, [&] { return smartRender(in_data, out_data, static_cast<PF_SmartRenderExtra*>(extra)); });
      case PF_Cmd_RENDER:
        setMessage(out_data, "Shiftloom Frame Repair requires SmartFX rendering (After Effects 26.5).");
        return PF_Err_BAD_CALLBACK_PARAM;
      default:
        return PF_Err_NONE;
    }
  } catch (const std::bad_alloc&) {
    return PF_Err_OUT_OF_MEMORY;
  } catch (const std::exception& e) {
    setMessage(out_data, std::string("Shiftloom Frame Repair: ") + e.what());
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  } catch (...) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
}

#endif

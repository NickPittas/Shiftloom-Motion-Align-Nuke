// ShiftloomMotionAlign: Nuke 17.1 operator registration, knobs, the Executable Analyze lifecycle and the native render
// path (fast-host-r3 T3; plan R6 sec. 7 binding SDK contract; NDK addendum r2 sec. 2).
//
// Node inputs: 0 = Target (originals), 1 = Source (generated). split_input(0)=1, split_input(1)=2 so the op inputs are
// Target 0, Source donor A 1, Source donor B 2 (temporal copies of the SAME Source). inputContext resolves the donors to
// the frames the saved recipe selected (independent Source start).
//
// Analyze (Executable): per Target frame, one native traversal of the generateOp-returned Iop feeds both the MA1E content
// identity and the private 640x360 analysis plane (MotionAlignNuke.cpp). After the last Target frame the shared fastSolve runs;
// before publication the graph hashes/range/geometry/policy/attempt token are rechecked (no second pixel read) and the
// immutable record is published together with the saved automatic record knob. Abort, errors or an edit keep the previous
// record untouched.
//
// Render: the recipe selects direct / single-warp / blend donors; selected fields are regenerated from the same Q conversion,
// digest-verified, shared across rows of the active frame and sampled by the engine's native renderDecision. Output
// channels follow the Source. There is no Target pass-through: without a usable record, engine() raises a clear error.

static const char* const CLASS = "ShiftloomMotionAlign";
static const char* const HELP =
    "Motion Alignment: matches generated Source frames to the Target's motion and repairs flagged frames from native Source pixels.";

#include <DDImage/Executable.h>
#include <DDImage/Iop.h>
#include <DDImage/Knobs.h>
#include <DDImage/Op.h>
#include <DDImage/OutputContext.h>
#include <DDImage/Row.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <string>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "engine/NativeInput.h"
#include "nuke/MotionAlignNuke.h"

using namespace DD::Image;
namespace ma = shiftloom::ma;
namespace mn = shiftloom::ma::nuke;

#ifdef FN_OS_WINDOWS
#pragma warning(disable : 4355)  // Executable ctor only copies the pointer
#endif

namespace {

constexpr std::size_t kQBytes = static_cast<std::size_t>(ma::kProxyWidth) * ma::kProxyHeight;

struct ViewJob {
  int view = 1;
  std::string viewName;
  mn::HostRange targetRange, sourceRange;
  std::int64_t targetFormat[2] = {0, 0}, sourceFormat[2] = {0, 0};
  std::vector<ma::FrameMeta> targetMeta, sourceMeta;
  std::vector<std::uint8_t> targetQ, sourceQ;
  mn::HostRoleCapture target, source;
  bool sourceDone = false;
  bool solved = false;
  ma::FastSolveResult result;
};

std::uint64_t physicalMemoryBytes() {
#if !defined(_WIN32) && defined(_SC_PHYS_PAGES) && defined(_SC_PAGE_SIZE)
  const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
  if (pages > 0 && size > 0) return static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(size);
#endif
  return 0;  // unknown: arithmetic is still overflow-checked and allocation failure is a clean error
}

class MotionAlignNuke : public Iop, Executable {
public:
  explicit MotionAlignNuke(Node* node) : Iop(node), Executable(this) {}

  int minimum_inputs() const override { return 2; }
  int maximum_inputs() const override { return 2; }
  int split_input(int n) const override { return n == 1 ? 2 : 1; }
  const char* input_label(int n, char*) const override { return n == 0 ? "Target" : "Source"; }
  const char* Class() const override { return CLASS; }
  const char* node_help() const override { return HELP; }

  // Donor A/B -> the Source frames the saved recipe selected (independent Source start). Target and every non-donor
  // context stay at the node's own context; during Analyze the context is never altered.
  const OutputContext& inputContext(int n, int m, OutputContext& scratch) const override {
    scratch = outputContext();
    if (n == 1 && !_analyzing.load()) {
      std::string why;
      mn::RenderJob job;
      std::shared_ptr<const mn::RecordState> st = recordNow(why);
      if (st && locate(*st, outputContext(), job)) {
        const unsigned k = (m > 0 && job.recipe->method == ma::FastMethod::DoubleWarp) ? 1u : 0u;
        scratch.setFrame(static_cast<double>(job.recipe->donorFrame[k]));
      }
    }
    return scratch;
  }

  // Output follows the Target's geometry/timing; channels follow the Source.
  void _validate(bool for_real) override {
    copy_info();  // Target geometry, format, PAR, frame range (validates input 0)
    _state.reset();
    _stateWhy.clear();
    Op* so = input(1);
    Iop* src = so ? so->iop() : nullptr;
    // Both split Source donors are validated at their actual requested contexts before any of their state is read.
    if (Op* bo = input(2))
      if (Iop* donorB = bo->iop()) donorB->validate(for_real);
    if (src) {
      src->validate(for_real);
      ChannelSet ch(src->channels());
      ChannelSet out;
      if (ch & Chan_Red) out += Chan_Red;
      if (ch & Chan_Green) out += Chan_Green;
      if (ch & Chan_Blue) out += Chan_Blue;
      if (ch & Chan_Alpha) out += Chan_Alpha;
      info_.channels(out);
    }
    set_out_channels(info_.channels());
    if (!for_real) return;
    _state = recordNow(_stateWhy);
    if (_state) {
      mn::RenderJob job;
      std::string stale;
      if (locate(*_state, outputContext(), job)) {
        if (!currentInputsMatch(*job.view)) _stateWhy = "the connected inputs changed since the last analysis; run Analyze again";
        else {
          try {
            mn::verifyLiveBindings(job);
          } catch (const std::exception& e) {
            _stateWhy = e.what();
          }
        }
      }
      if (!_stateWhy.empty()) _state.reset();
    }
  }

  void _request(int, int, int, int, ChannelMask, int count) override {
    if (!_state) return;
    mn::RenderJob job;
    if (!locate(*_state, outputContext(), job)) return;
    try {
      mn::requestRenderInputs(job, count);
    } catch (const std::exception& e) {
      error("Motion Align: %s", e.what());
    }
  }

  void engine(int y, int x, int r, ChannelMask channels, Row& out) override {
    if (!_state) {
      out.erase(channels);
      error("Motion Align: %s", _stateWhy.empty() ? "analysis required" : _stateWhy.c_str());
      return;
    }
    mn::RenderJob job;
    std::string why;
    if (!locate(*_state, outputContext(), job, &why)) {
      out.erase(channels);
      error("Motion Align: %s", why.c_str());
      return;
    }
    try {
      mn::renderNativeRow(job, y, x, r, channels, out, [this]() { return aborted(); });
    } catch (const ma::Cancelled&) {
      return;  // aborted render: nothing is cached as a result
    } catch (const std::exception& e) {
      out.erase(channels);
      error("Motion Align: %s", e.what());
    }
  }

  void knobs(Knob_Callback f) override {
    Tab_knob(f, "Motion Align");
    String_knob(f, &_status, "status", "Status");
    SetFlags(f, Knob::READ_ONLY | Knob::OUTPUT_ONLY);
    PyScript_knob(f, "nukescripts.render_panel([nuke.thisNode()], False)\n", "analyze", "Analyze");
    Button(f, "abort", "Abort");
    String_knob(f, &_recipe, "recipe");  // saved automatic record (base64 text); written only by a complete Analyze
    SetFlags(f, Knob::INVISIBLE);
  }

  int knob_changed(Knob* k) override {
    if (k && std::string(k->name()) == "abort") {
      _cancel.store(true);
      abort();  // cooperative: aborted() is polled on every acquired row and by the solver
      return 1;
    }
    return Iop::knob_changed(k);
  }

  // ---- Executable lifecycle ----------------------------------------------------------------------------------------
  Executable* executable() override { return this; }
  bool isExecuteThreadSafe() const override { return false; }

  void beginExecuting() override {
    Executable::beginExecuting();
    _cancel.store(false);
    _views.clear();
    _fpsReady = false;
    _colorReady = false;
    _attempt = ++g_attemptCounter;
    mn::releaseRenderCaches();
    _acq.reset();
    _acq.reset(new mn::HostFrameAcquirer(this, [this]() { return _cancel.load(); }));
    _timers = mn::HostTimers();
    _acq->setTimers(&_timers);
    _solveSeconds = _witnessSeconds = _encodeSeconds = 0;
    _repFrames[0] = _repFrames[1] = 0;
    _summaryDone = false;
    _analyzing.store(true);
  }

  void endExecuting() override {
    _acq.reset();
    _views.clear();
    _frameBuffer = std::vector<float>();
    _analyzing.store(false);
    Executable::endExecuting();
  }

  void execute() override {
    std::string failure;
    try {
      step();
      return;
    } catch (const ma::Cancelled&) {
      emitSummary("cancelled");
      cleanup();
      setStatus("analysis cancelled; the previous result is unchanged");
      return;
    } catch (const std::exception& e) {
      failure = e.what();
    }
    emitSummary("failed");
    cleanup();
    setStatus("analysis failed: " + failure + " (previous result unchanged)");
    error("Motion Align analysis failed: %s", failure.c_str());
  }

private:
  using StatePtr = std::shared_ptr<const mn::RecordState>;

  StatePtr recordNow(std::string& why) const {
    const Knob* k = knob("recipe");
    const char* t = k ? k->get_text(&outputContext()) : nullptr;
    return mn::loadRecord(t ? t : "", why);
  }

  // Resolves the recipe for an output context; fills the render inputs from the op inputs (Target 0, donors 1/2).
  bool locate(const mn::RecordState& st, const OutputContext& oc, mn::RenderJob& job, std::string* whyOut = nullptr) const {
    auto fail = [&](const std::string& m) {
      if (whyOut) *whyOut = m;
      return false;
    };
    const double fd = oc.frame();
    if (fd != std::floor(fd)) return fail("only whole frames can be rendered");
    const std::int64_t frame = static_cast<std::int64_t>(fd);
    const auto it = st.views.find(oc.view());
    if (it == st.views.end()) return fail("this view was not analysed; run Analyze");
    const mn::ViewRecord& vr = it->second;
    if (frame < vr.targetFirst || frame > vr.targetLast) return fail("frame " + std::to_string(frame) + " is outside the analysed Target range");
    const std::size_t ord = static_cast<std::size_t>(frame - vr.targetFirst);
    if (ord >= vr.result.recipes.size() || vr.result.recipes[ord].targetFrame != frame) return fail("the saved record does not cover this frame; run Analyze");
    job.record = &st;
    job.view = &vr;
    job.recipe = &vr.result.recipes[ord];
    job.outFrame = frame;
    job.outView = oc.view();
    job.nodeKey = node_name();
    Op* t = input(0);
    job.target = t ? t->iop() : nullptr;
    for (int k = 0; k < 2; ++k) {
      Op* d = input(1 + k);
      job.donor[k] = d ? d->iop() : nullptr;
    }
    return true;
  }

  bool currentInputsMatch(const mn::ViewRecord& vr) const {
    Op* to = input(0);
    Op* so = input(1);
    Iop* t = to ? to->iop() : nullptr;
    Iop* s = so ? so->iop() : nullptr;
    if (!t || !s) return false;
    return t->first_frame() == vr.targetFirst && t->last_frame() == vr.targetLast && s->first_frame() == vr.sourceFirst && s->last_frame() == vr.sourceLast &&
           t->format().width() == vr.targetFormat[0] && t->format().height() == vr.targetFormat[1] && s->format().width() == vr.sourceFormat[0] &&
           s->format().height() == vr.sourceFormat[1];
  }

  void setStatus(const std::string& text) {
    if (Knob* k = knob("status")) k->set_text(text.c_str());
  }

  // One summary per analysis (completion, failure or cancel): per-role phase seconds, counts and bytes. The accumulators are
  // written only on the Analyze thread; the line goes to stderr (no knob write, no host call). Identity backend counts are per role.
  void emitSummary(const char* outcome) {
    if (_summaryDone) return;
    _summaryDone = true;
    for (int r = 0; r < 2; ++r) {
      const mn::HostRoleTimes& t = _timers.role[r];
      std::fprintf(stderr,
                   "ShiftloomMotionAlign analysis %s %s: frames %llu bytes %llu generate %.3fs validate %.3fs request %.3fs rowpull %.3fs pack %.3fs identity %.3fs qbuild %.3fs "
                   "identityBackend af_alg %llu scalar %llu mixed %llu representativeFrameDifferences %u\n",
                   outcome, r == 0 ? "target" : "source", static_cast<unsigned long long>(t.frames), static_cast<unsigned long long>(t.bytes), t.generate, t.validate, t.request,
                   t.rowPull, t.pack, t.identity, t.qBuild, static_cast<unsigned long long>(t.accelFrames), static_cast<unsigned long long>(t.scalarFrames),
                   static_cast<unsigned long long>(t.mixedFrames), _repFrames[r]);
    }
    std::fprintf(stderr, "ShiftloomMotionAlign analysis %s: solve %.3fs witness %.3fs encode+knob %.3fs\n", outcome, _solveSeconds, _witnessSeconds, _encodeSeconds);
  }

  void cleanup() {
    _acq.reset();
    _views.clear();
    _frameBuffer = std::vector<float>();
  }

  bool cancelled() const { return _cancel.load() || aborted(); }

  void step() {
    if (!_acq) throw mn::HostAcquireError("analysis was not started");
    const OutputContext& oc = outputContext();
    const int view = oc.view();
    const double fd = oc.frame();
    if (fd != std::floor(fd)) throw mn::HostAcquireError("analysis frames must be integral");
    const std::int64_t frame = static_cast<std::int64_t>(fd);

    if (!_colorReady) {
      std::string why;
      if (!mn::readRootColorBinding(this, _color, why)) throw mn::HostAcquireError("colour interpretation: " + why);
      if (!mn::ensureFastPolicy(why)) throw mn::HostAcquireError(why);
      _colorReady = true;
    }
    if (!_fpsReady) {
      if (!DD::Image::root_real_fps) throw mn::HostAcquireError("host root frame rate is unavailable");
      _fps = mn::hostFpsRational(static_cast<double>(DD::Image::root_real_fps()));
      _fpsReady = true;
    }
    ViewJob& vj = _views[view];
    if (vj.targetRange.count() == 0) {
      vj.view = view;
      vj.viewName = OutputContext::viewname(view);
      vj.targetRange = _acq->rangeOf(0, frame, view);
      vj.sourceRange = _acq->rangeOf(1, frame, view);
      if (frame != vj.targetRange.first) throw mn::HostAcquireError("analysis must run over the whole Target range starting at its first frame");
      const mn::HostFrameAcquirer::Probe tp = _acq->probe(0, frame, view);
      const mn::HostFrameAcquirer::Probe sp = _acq->probe(1, frame, view);
      vj.targetFormat[0] = tp.width; vj.targetFormat[1] = tp.height;
      vj.sourceFormat[0] = sp.width; vj.sourceFormat[1] = sp.height;
      // Admission before any allocation: both roles' Q planes plus one native frame buffer.
      const std::uint64_t frames = static_cast<std::uint64_t>(vj.targetRange.count()) + static_cast<std::uint64_t>(vj.sourceRange.count());
      const std::uint64_t qBytes = ma::checkedMul(frames, kQBytes);
      const std::uint64_t frameBytes = ma::checkedMul(ma::checkedMul(static_cast<std::uint64_t>(std::max(tp.width, sp.width)), static_cast<std::uint64_t>(std::max(tp.height, sp.height))), 16);
      const std::uint64_t need = ma::checkedAdd(qBytes, frameBytes);
      const std::uint64_t phys = physicalMemoryBytes();
      if (phys != 0 && need > phys / 2)
        throw mn::HostAcquireError("not enough memory for this analysis (" + std::to_string(need) + " bytes of analysis planes and frame buffer)");
      try {
        vj.targetQ.resize(static_cast<std::size_t>(ma::checkedMul(static_cast<std::uint64_t>(vj.targetRange.count()), kQBytes)));
        vj.sourceQ.resize(static_cast<std::size_t>(ma::checkedMul(static_cast<std::uint64_t>(vj.sourceRange.count()), kQBytes)));
      } catch (const std::bad_alloc&) {
        throw mn::HostAcquireError("not enough memory for the analysis planes (" + std::to_string(qBytes) + " bytes)");
      }
      vj.target.role = "target";
      vj.source.role = "source";
    }
    const std::int64_t tcount = vj.targetRange.count();
    const std::int64_t scount = vj.sourceRange.count();
    const double total = static_cast<double>(tcount + scount);

    if (!vj.sourceDone) {
      progressMessage("Reading Source frames");
      for (std::int64_t f = vj.sourceRange.first; f <= vj.sourceRange.last; ++f) {
        const std::int64_t idx = f - vj.sourceRange.first;
        mn::HostFrameRequest req;
        req.isTarget = false;
        req.opInput = 1;
        req.frame = f;
        req.view = view;
        req.timing = mn::makeTiming(vj.sourceRange, f, _fps);
        req.q.q8 = vj.sourceQ.data() + static_cast<std::size_t>(idx) * kQBytes;
        req.q.color = _color.color;
        req.q.frameBuffer = &_frameBuffer;
        const mn::AcquiredFrame af = _acq->acquire(req);
        vj.source.add(af);
        vj.sourceMeta.push_back(af.meta);
        progressFraction(0.4 * static_cast<double>(idx + 1) / total);
      }
      vj.sourceDone = true;
    }
    if (frame != vj.targetRange.first + static_cast<std::int64_t>(vj.target.frames.size()))
      throw mn::HostAcquireError("Target frames must be analysed once each in ascending order");
    progressMessage("Reading Target frame %d", static_cast<int>(frame));
    {
      const std::int64_t idx = frame - vj.targetRange.first;
      mn::HostFrameRequest req;
      req.isTarget = true;
      req.opInput = 0;
      req.frame = frame;
      req.view = view;
      req.timing = mn::makeTiming(vj.targetRange, frame, _fps);
      req.q.q8 = vj.targetQ.data() + static_cast<std::size_t>(idx) * kQBytes;
      req.q.color = _color.color;
      req.q.frameBuffer = &_frameBuffer;
      const mn::AcquiredFrame af = _acq->acquire(req);
      vj.target.add(af);
      vj.targetMeta.push_back(af.meta);
      progressFraction(0.4 * static_cast<double>(scount + idx + 1) / total);
    }
    if (static_cast<std::int64_t>(vj.target.frames.size()) < tcount) return;

    // ---- whole range captured for this view: solve --------------------------------------------------------------
    progressMessage("Matching and repairing flagged frames");
    ma::FastRoleInput ti, si;
    ti.frames = vj.targetMeta;
    si.frames = vj.sourceMeta;
    ti.q = vj.targetQ.data();
    si.q = vj.sourceQ.data();
    ti.analysisIdentity = _color.identity;
    si.analysisIdentity = _color.identity;
    ma::FastSolveOptions opt;
    opt.cancelRequested = [this]() { return cancelled(); };  // atomics + aborted(): no host or knob mutation on solver workers
    const auto tSolve0 = std::chrono::steady_clock::now();
    ma::FastSolveResult r = ma::fastSolve(ti, si, opt);
    _solveSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - tSolve0).count();
    switch (r.status) {
      case ma::FastSolveResult::Status::Ok: break;
      case ma::FastSolveResult::Status::Cancelled: throw ma::Cancelled{};
      case ma::FastSolveResult::Status::Refused: throw mn::HostAcquireError("refused: " + r.message);
      default: throw mn::HostAcquireError(r.message.empty() ? std::string("the solver failed") : r.message);
    }
    vj.result = std::move(r);
    vj.solved = true;
    vj.targetQ = std::vector<std::uint8_t>();
    vj.sourceQ = std::vector<std::uint8_t>();
    progressFraction(0.9);

    const std::set<int>& expected = views();
    bool all = !expected.empty() ? true : (_views.size() == 1);
    for (int v : expected) {
      auto it = _views.find(v);
      if (it == _views.end() || !it->second.solved) all = false;
    }
    if (!all) return;
    publish();
  }

  // Immediately before publication: connected role/frame/view range, geometry, graph hashes and the attempt token are
  // rechecked from the graph alone (no pixel read), then one atomic knob write publishes the saved record.
  void publish() {
    progressMessage("Checking inputs before publishing");
    if (_attempt != g_attemptCounter.load()) throw mn::HostAcquireError("a newer Analyze started; this result was discarded");
    mn::HostFrameAcquirer fresh(this, [this]() { return cancelled(); });
    std::vector<mn::ViewRecord> records;
    for (auto& kv : _views) {
      ViewJob& vj = kv.second;
      const auto tW0 = std::chrono::steady_clock::now();
      auto check = [&](bool isTarget, int opInput, const mn::HostRange& range, const mn::HostRoleCapture& cap, const std::vector<ma::FrameMeta>& metas) {
        if (cap.local.size() != cap.frames.size() || metas.size() != cap.frames.size())
          throw mn::HostAcquireError(std::string("the ") + (isTarget ? "Target" : "Source") + " capture is incomplete; nothing was published");
        for (std::size_t i = 0; i < cap.frames.size(); ++i) {
          const mn::HostFrameAcquirer::Witness w = fresh.publicationWitness(opInput, cap.frames[i], vj.view, metas[i], range, cap.local[i].haveHash, cap.local[i].hash);
          if (w.representativeFrame) ++_repFrames[isTarget ? 0 : 1];  // counted once per frame in the report
        }
      };
      check(true, 0, vj.targetRange, vj.target, vj.targetMeta);
      check(false, 1, vj.sourceRange, vj.source, vj.sourceMeta);
      _witnessSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - tW0).count();
      mn::ViewRecord vr;
      vr.view = vj.view;
      vr.viewName = vj.viewName;
      vr.targetFirst = vj.targetRange.first;
      vr.targetLast = vj.targetRange.last;
      vr.sourceFirst = vj.sourceRange.first;
      vr.sourceLast = vj.sourceRange.last;
      vr.targetFormat[0] = vj.targetFormat[0]; vr.targetFormat[1] = vj.targetFormat[1];
      vr.sourceFormat[0] = vj.sourceFormat[0]; vr.sourceFormat[1] = vj.sourceFormat[1];
      for (const mn::HostLocalIdentity& l : vj.target.local) vr.targetHash.push_back(l.hash);
      for (const mn::HostLocalIdentity& l : vj.source.local) vr.sourceHash.push_back(l.hash);
      vr.result = std::move(vj.result);
      records.push_back(std::move(vr));
    }
    if (cancelled()) throw ma::Cancelled{};
    {
      // The colour interpretation the analysis assumed must still be the script's.
      mn::AnalysisColorBinding now;
      std::string cwhy;
      if (!mn::readRootColorBinding(this, now, cwhy) || now.identity != _color.identity)
        throw mn::HostAcquireError("the script colour management changed during analysis; nothing was published");
    }
    const auto tE0 = std::chrono::steady_clock::now();
    const std::string text = mn::encodeRecord(_color.color, _color.identity, records);
    // Round trip before writing: the text must parse and match the live policy, otherwise nothing is published.
    std::string why;
    if (!mn::loadRecord(text, why)) throw mn::HostAcquireError("the new record failed its own check: " + why);

    const ma::FastCounters& c = records.front().result.counters;
    std::string msg = "analysed " + std::to_string(c.targetFrames) + " Target / " + std::to_string(c.sourceFrames) + " Source frames: " + std::to_string(c.methodDirect) +
                      " direct, " + std::to_string(c.methodSingleWarp) + " single warp, " + std::to_string(c.methodDoubleWarp) + " blend (" + std::to_string(c.flagged) + " flagged)";
    Knob* rk = knob("recipe");
    if (!rk) throw mn::HostAcquireError("the record knob is unavailable");
    rk->set_text(text.c_str());
    mn::releaseRenderCaches();
    _encodeSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - tE0).count();
    if (_repFrames[0] + _repFrames[1] != 0)
      msg += "; " + std::to_string(_repFrames[0] + _repFrames[1]) + " frame(s) returned a representative frame (graph checks passed)";
    emitSummary("completed");
    setStatus(msg + "; colour: Nuke linear only");
    progressFraction(1.0);
  }

  std::string _status = "analysis required";
  std::string _recipe;
  std::atomic<bool> _cancel{false};
  mutable std::atomic<bool> _analyzing{false};
  std::unique_ptr<mn::HostFrameAcquirer> _acq;
  mn::HostTimers _timers;
  double _solveSeconds = 0, _witnessSeconds = 0, _encodeSeconds = 0;
  unsigned _repFrames[2] = {0, 0};
  bool _summaryDone = true;
  std::map<int, ViewJob> _views;
  std::vector<float> _frameBuffer;
  mn::AnalysisColorBinding _color;
  bool _colorReady = false;
  ma::Rational _fps{0, 1};
  bool _fpsReady = false;
  unsigned _attempt = 0;
  StatePtr _state;
  std::string _stateWhy;
  static std::atomic<unsigned> g_attemptCounter;
};

std::atomic<unsigned> MotionAlignNuke::g_attemptCounter{0};

}  // namespace

static Op* MotionAlignCreate(Node* node) { return new MotionAlignNuke(node); }
const Op::Description MotionAlignDescription(CLASS, MotionAlignCreate);

#include <iomanip>
// ShiftloomMotionAlign: Nuke 17.1 operator registration, knobs, the Executable Analyze lifecycle and the native render
// path (fast-host-r3 T3; plan R6 sec. 7 binding SDK contract; NDK addendum r2 sec. 2).
//
// Node inputs: 0 = Target (originals), 1 = Source (generated), 2 = Match mask (optional: animated Roto alpha on the Target
// timeline, timing only). split_input(0)=1, split_input(1)=2, split_input(2)=0 so the op inputs are Target 0, Source donor A 1,
// Source donor B 2 (temporal copies of the SAME Source); the mask has no op input and is reached only by Analyze through
// Execute::generateOpGraphForInput(this, 2, ...). inputContext resolves the donors to the frames the saved recipe selected
// (independent Source start). _validate/_request/engine never touch the mask.
//
// Analyze (Executable): per Target frame, one native traversal of the generateOp-returned Iop feeds both the MA1E content
// identity and the private 640x360 analysis plane (MotionAlignNuke.cpp). After the last Target frame the shared fastSolve runs;
// before publication the evaluated pixels, mask, graph hashes, range, geometry and settings are checked again and the
// immutable record is published together with the saved automatic record knob. Abort, errors or an edit keep the previous
// record untouched.
//
// Render: the recipe selects direct / single-warp / blend donors; selected fields are regenerated from the same Q conversion,
// digest-verified, shared across rows of the active frame and sampled by the engine's native renderDecision. Output
// channels follow the Source. Before the first solve no output channels are produced. Corrupt records are errors.

static const char* const CLASS = "ShiftloomMotionAlign";
static const char* const HELP =
    "Motion Alignment: matches generated Source frames to the Target's motion and repairs flagged frames from native Source pixels.";

#include <DDImage/Executable.h>
#include <DDImage/Iop.h>
#include <DDImage/Knobs.h>
#include <DDImage/Op.h>
#include <DDImage/Memory.h>
#include <mutex>
#include <DDImage/OutputContext.h>
#include <DDImage/Row.h>

#include <atomic>
#include <chrono>
#include <exception>
#include <thread>
#include <cstdio>
#include <cmath>
#include <iomanip>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "engine/NativeInput.h"
#include "nuke/MotionAlignNuke.h"
#include "nuke/NativeJob.h"
#include "nuke/Storage.h"
#ifdef SHIFTLOOM_NUKE_FOLLOW
#include "engine/perf/Canvas.h"
#include "nuke/FollowNuke.h"
#include "engine/perf/People.h"
#include "engine/perf/Reuse.h"
#include "engine/perf/Worker.h"
#endif

using namespace DD::Image;
namespace ma = shiftloom::ma;
namespace mn = shiftloom::ma::nuke;

#ifdef FN_OS_WINDOWS
#pragma warning(disable : 4355)  // Executable ctor only copies the pointer
#endif

namespace {

constexpr std::size_t kQBytes = static_cast<std::size_t>(ma::kProxyWidth) * ma::kProxyHeight;

using mn::analysisAllowance;

#ifdef SHIFTLOOM_NUKE_FOLLOW
std::string rangeText(const mn::HostRange& range) {
  return std::to_string(range.first) + ".." + std::to_string(range.last);
}

std::string followProbeText(const char* phase, std::int64_t frame, int view) {
  return std::string("Follow ") + phase + ", requested frame " + std::to_string(frame) + " view " + std::to_string(view);
}

std::string observedProbeText(const char* phase, std::int64_t frame, int view, const mn::HostRange& range) {
  return followProbeText(phase, frame, view) + ", observed extent " + rangeText(range);
}
#endif

struct ViewJob {
  int view = 1;
  std::string viewName;
  mn::HostRange targetRange, sourceRange;
  std::int64_t targetFormat[2] = {0, 0}, sourceFormat[2] = {0, 0};
  std::vector<ma::FrameMeta> targetMeta, sourceMeta;
  std::vector<std::uint8_t> targetQ, sourceQ;
  mn::HostRoleCapture target, source;
  std::uint64_t scratchFloats = 0, maskFloats = 0;
  // Match mask (optional): wiring snapshot at the first frame of this view, one 640x360 top-down uint8 plane per Target ordinal
  // (borrowed by fastSolve, freed right after), and the per-ordinal graph hash rechecked before publication.
  bool maskWired = false;
  bool maskUsed = false;  // the mask guides this analysis (wired and the effective mode is Custom Mask)
  std::vector<std::uint8_t> targetMask;
  std::vector<mn::HostFrameAcquirer::MaskFrame> maskFrames;
  std::vector<std::uint8_t> maskAbsentRows;  // N, explicit Custom Mask: one 0/1 flag per Target row
  ma::FastSolveResult result;
#ifdef SHIFTLOOM_NUKE_FOLLOW
  // Evaluated (E) route: the perf analysis, the reader evidence rechecked before publication, and the staged samples.
  bool evaluated = false;
  ma::perf::Analysis eResult;
  ma::perf::MaskChannel maskChannel = ma::perf::MaskChannel::Alpha;
  std::vector<std::int64_t> maskFrameIds;  // Target frames of maskFrames (E)
  std::unique_ptr<mn::SampleFiles> eSamples;
  bool eReused = false;  // the saved timing was restaged instead of solved
#endif
};

// Solver -> Analyze-thread hand-off (attempt-local). The solver lanes only store into these atomics (no host or NDK call).
struct SolveProgress {
  std::atomic<std::uint64_t> done{0};
  std::atomic<const char*> stage{""};  // static literal supplied by the engine
};

const char* solveStageLabel(const char* stage) {
  const std::string s = stage ? stage : "";
  if (s == "waiting") return "Waiting for another Motion Align computation";
  if (s == "shots") return "Finding shots";
  if (s == "descriptors") return "Describing frames";
  if (s == "correlation") return "Comparing Target and Source frames";
  if (s == "matching") return "Matching frames";
  if (s == "exposure") return "Fitting Source timing";
  if (s == "timing") return "Timing frames";
  if (s == "repair") return "Repairing uncertain frames";
  return nullptr;
}

// Same pattern as the After Effects caller (runOnHelper): `work` runs on a helper thread while the calling (Analyze) thread calls
// `pump()` about every 20 ms; pump() returns true to cancel, which sets the attempt-local cancel flag. The helper is always joined,
// also when pump() throws.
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

class MotionAlignNuke : public Iop, Executable {
public:
  explicit MotionAlignNuke(Node* node) : Iop(node), Executable(this) {}

  // The execution clone snapshots the first Op's generation at job start.
  // Undo may reattach the node, but cannot revive an earlier attempt.
  void detach() override {
    _lifetime->fetch_add(1);
    Iop::detach();
  }

  // Three visible node inputs; the third (Match mask) is optional (inputs from optional_input() up to minimum_inputs() are drawn optional).
  int minimum_inputs() const override { return 3; }
  int maximum_inputs() const override { return 3; }
  int optional_input() const override { return 2; }
  // Node input -> number of op inputs: Target 1 (flat 0), Source 2 (flat 1,2), Match mask 0 (no op input; flat indices are unchanged).
  int split_input(int n) const override { return n == 1 ? 2 : (n == 2 ? 0 : 1); }
  const char* input_label(int n, char*) const override { return n == 0 ? "Target" : (n == 1 ? "Source" : "Match mask"); }
  const char* Class() const override { return CLASS; }
  const char* node_help() const override { return HELP; }

  void append(Hash& h) override {
    Iop::append(h);
    if (!_recipe.empty()) {
      h.append(outputContext().frame());
#ifdef SHIFTLOOM_NUKE_FOLLOW
      // An interior frame can have identical pixels after a Read limit changes.
      if (_recipe.compare(0, 5, "SLF1:") == 0) {
        for (int role = 0; role < 2; ++role)
          if (auto* upstream = input(role)) h.append(upstream->editVersionHash());
      }
#endif
      enableVaryingOutputHash();
    }
  }

  // Delivery addresses a solved Target row and its corresponding Source donors.
  const OutputContext& inputContext(int n, int m, OutputContext& scratch) const override {
    scratch = outputContext();
    if ((n == 0 || n == 1) && !_analyzing.load()) {
      std::string why;
      mn::RenderJob job;
      // recipe is EARLY_STORE. Read the immutable render context here,
      // never query the live UI knob while building a split input.
      const auto st = mn::loadRecord(_recipe, why);
      if (st && lookup(*st, outputContext(), job)) {
        const unsigned k = (m > 0 && job.recipe->method == ma::FastMethod::DoubleWarp) ? 1u : 0u;
        scratch.setFrame(static_cast<double>(n == 0 ? job.recipe->targetFrame : job.recipe->donorFrame[k]));
      }
    }
    return scratch;
  }

  const OutputContext* inputUIContext(int, OutputContext&) const override {
    return &outputContext();  // Fetching a donor must not change the artist's playhead.
  }

  // New results keep Source framing. Legacy results use Target geometry.
  void _validate(bool for_real) override {
    copy_info();  // Target geometry, format, PAR, frame range (validates input 0)
    _state.reset();
    _stateWhy.clear();
    _errorReported.store(false);
    _directRows = false;
    if (_recipe.empty()) {
      // Only before the first publication. A damaged record must never look
      // like a successful result.
      set_out_channels(Mask_None);
      return;
    }
    if (!_analyzing.load()) {
      _state = mn::loadRecord(_recipe, _stateWhy);
      if (_state) {
        const auto view = _state->views.find(outputContext().view());
        if (view != _state->views.end() && view->second.sourceFraming && input(1))
          copy_info(1);
      }
    }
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
    // Analysis uses unmapped input contexts. Never validate the old playback
    // recipe against them, even during real validation on the execution Op.
    if (_analyzing.load()) {
      set_out_channels(Mask_None);
      return;
    }
    if (_state) {
      const auto view = _state->views.find(outputContext().view());
      if (view != _state->views.end()) {
        const auto range = delivery(view->second);
        if (!range.count()) {
          _stateWhy = "Output range ends before it starts";
          _state.reset();
          return;
        }
        info_.setFrameRange(static_cast<int>(range.first), static_cast<int>(range.last));
      }
    }
    if (!for_real) return;
    if (_state) {
      mn::RenderJob job;
      std::string stale;
      if (locate(*_state, outputContext(), job)) {
        if (!currentInputsMatch(*job.view, _stateWhy)) {
          if (_stateWhy.empty()) _stateWhy = "the connected inputs changed since the last analysis; run Analyze again";
        } else {
          try {
#ifdef SHIFTLOOM_NUKE_FOLLOW
            if (job.view->movie()) mn::verifyFollowMovies(job);
#endif
            _directRows = mn::verifyLiveBindings(job) == 0 && mn::canReadDirectRows(job);
          } catch (const std::exception& e) {
            _stateWhy = e.what();
          }
        }
      }
      if (!_stateWhy.empty()) _state.reset();
    }
  }

  void reportRenderError(const char* reason) {
    if (!aborted() && !_errorReported.exchange(true)) error("Motion Align: %s", reason);
  }

  void _request(int x, int y, int r, int t, ChannelMask channels, int count) override {
    if (!_state) return;
    mn::RenderJob job;
    if (!locate(*_state, outputContext(), job)) return;
    try {
      if (_directRows) {
        if (!job.donor[0]) throw mn::HostAcquireError("Source disconnected during request.");
        job.donor[0]->request(x, y, r, t, channels, count);
      }
      else mn::requestRenderInputs(job, count);
    } catch (const std::exception& e) {
      reportRenderError(e.what());
    }
  }

  void engine(int y, int x, int r, ChannelMask channels, Row& out) override {
    if (!_state) {
      out.erase(channels);
      reportRenderError(_stateWhy.empty() ? "analysis required" : _stateWhy.c_str());
      return;
    }
    if (_directRows) {
      // The exact donor context and geometry were checked in _validate.
      // Avoid parsing, string allocations and graph lookups per scanline.
      try {
        Op* source = input(1);
        Iop* donor = source ? source->iop() : nullptr;
        if (!donor) throw mn::HostAcquireError("Source disconnected during render.");
        donor->get(y, x, r, channels, out);
      } catch (const std::exception& e) {
        out.erase(channels);
        reportRenderError(e.what());
      }
      return;
    }
    mn::RenderJob job;
    std::string why;
    if (!locate(*_state, outputContext(), job, &why)) {
      out.erase(channels);
      reportRenderError(why.c_str());
      return;
    }
    try {
      mn::renderNativeRow(job, y, x, r, channels, out, [this]() { return aborted(); });
    } catch (const ma::Cancelled&) {
      return;  // aborted render: nothing is cached as a result
    } catch (const std::exception& e) {
      out.erase(channels);
      reportRenderError(e.what());
    }
  }

  void knobs(Knob_Callback f) override {
    Tab_knob(f, "Motion Align");
    mn::openPanelButton(f);
    String_knob(f, &_status, "status", "Status");
    SetFlags(f, Knob::READ_ONLY | Knob::OUTPUT_ONLY);
    PyScript_knob(f, "node = nuke.thisNode()\n"
                     "target = node.input(0)\n"
                     "if target is not None and node.input(1) is not None:\n"
                     "    start = target.firstFrame()\n"
#ifdef SHIFTLOOM_NUKE_FOLLOW
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
                     "    if node['follow_performance'].value() or (node['engine'].value() != 'Warp / blend' and not node['whole_frames'].value()):\n"
#else
                     "    if node['follow_performance'].value():\n"
#endif
                     "        read = target.input(0) if target.Class() == 'Reformat' else target\n"
                     "        if read is not None and read.Class() == 'Read':\n"
                     "            start = int(read['first'].value())\n"
#endif
                     "    nuke.execute(node, start, start, 1)\n"
                     "else:\n"
                     "    node['status'].setValue('Connect Target and Source before analysing.')\n",
                  "analyze", "Analyze");
    SetFlags(f, Knob::STARTLINE);
    Tooltip(f, "Connect the original clip to Target and the clip to retime to Source. New results keep the Source format and pixel aspect. Use Reformat to change framing and Output range to change timing. Use Cancel in Nuke's Progress panel to stop and keep the previous mapping.");
    Bool_knob(f, &_detectCuts, "detect_cuts", "Detect cuts");
    SetFlags(f, Knob::STARTLINE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Off (default): each of Target and Source is analysed as one single shot. On: shot cuts are detected automatically in both. Used by the next Analyze; an existing result is not changed.");
    Bool_knob(f, &_wholeFrames, "whole_frames", "Keep whole Source frames");
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Overrides interpolation when enabled: every Target frame is one unaltered whole Source frame (no warp, no blend); uncertain frames are still listed in Status. Used by the next Analyze; an existing result is not changed.");
#ifdef SHIFTLOOM_NUKE_FOLLOW
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
    static const char* const engines[] = {"RIFE CUDA", "FFmpeg", "Warp / blend", "GIMM-VFI", "BiM-VFI", nullptr};
    Enumeration_knob(f, &_engine, engines, "engine", "Engine");
    SetFlags(f, Knob::STARTLINE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "RIFE CUDA for GPU interpolation, FFmpeg for draft previews, legacy Fast warp / blend, or GIMM-VFI / BiM-VFI for GPU interpolation with those models. Keep whole Source frames overrides interpolation.");
    Obsolete_knob(f, "rife_cuda", "knob engine [expr {$value ? 0 : 2}]");
#endif
    // Analysis mode (plan T13a). "Use saved settings" is a UI-only sentinel for scripts saved before this knob existed:
    // the mode is derived from the legacy follow/priority/mask fields and nothing is written back. Follow Performance
    // and Priority stay in the script but are hidden; the analysis choice mirrors them on each deliberate edit.
    Enumeration_knob(f, &_analysisChoice, analysisItems(), "analysis", "Analysis");
    SetFlags(f, Knob::STARTLINE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Use saved settings keeps an older script's analysis as it was. Choose General, People, Face, Lips or Custom Mask for this instance. Face and Lips turn on Follow Performance with that priority; Custom Mask uses the Match mask input. Analyze again to apply.");
    String_knob(f, "analysis_active", "");
    SetFlags(f, Knob::READ_ONLY | Knob::OUTPUT_ONLY | Knob::DO_NOT_WRITE | Knob::NO_UNDO | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "The mode that Use saved settings currently resolves to.");
    static const char* const maskChannels[] = {"Alpha", "Luma", nullptr};
    Enumeration_knob(f, &_maskChannel, maskChannels, "mask_channel", "Mask channel");
    SetFlags(f, Knob::STARTLINE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Custom Mask only: read the mask's alpha or its luma as the matte.");
    Bool_knob(f, &_analysisSet, "analysis_set", "Analysis set");
    SetFlags(f, Knob::INVISIBLE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Int_knob(f, &_lastExplicit, "analysis_last", "Last explicit analysis");  // saved: the last explicit mode (1..5), 0 = none yet
    SetFlags(f, Knob::INVISIBLE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Bool_knob(f, &_follow, "follow_performance", "Follow Performance");
    SetFlags(f, Knob::INVISIBLE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Use RIFE CUDA, FFmpeg, GIMM-VFI, BiM-VFI or Keep whole Source frames to match facial performance. Use a direct Source movie Read for interpolation. Target can use one Reformat. Each displayed range is a new clip, so trimming can change matches. New results keep the Source format and pixel aspect. Use Reformat to change framing. Playback keeps the original Nuke frame numbers. Turn off to use Fast.");
    static const char* const priorities[] = {"Face", "Lips", nullptr};
    Enumeration_knob(f, &_priority, priorities, "priority", "Priority");
    SetFlags(f, Knob::INVISIBLE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "For Follow Performance, choose Face for overall expression or Lips for mouth movement. Analyze again to apply.");
    Bool_knob(f, &_hold, "hold_enabled", "Hold after");
    SetFlags(f, Knob::STARTLINE | Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "With Follow Performance enabled, repeat the match at the chosen Target frame through the rest of the clip. Manual matches affect only their pinned frames.");
    Int_knob(f, &_holdFrame, "hold_frame", "Target frame");
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Last Target frame included in the Follow solve. Enable Hold after and Analyze to apply. Use the actual Nuke frame number.");
#endif
    static const char* const ranges[] = {"Source", "Target", "User Defined", nullptr};
    Enumeration_knob(f, &_rangeMode, ranges, "shiftloomRange", "Output range");
    SetFlags(f, Knob::NO_ANIMATION | Knob::EARLY_STORE);
    Tooltip(f, "Fit the saved alignment to Source, Target or a custom interval. The first and last output frames use the first and last solved rows. A single-frame interval uses the first row. No new solve is required.");
    Int_knob(f, &_rangeStart, "rangeStart", "Start");
    SetFlags(f, Knob::NO_ANIMATION | Knob::EARLY_STORE);
    Tooltip(f, "First delivered frame for User Defined. Manual matches remain in Target time.");
    Int_knob(f, &_rangeEnd, "rangeEnd", "End");
    SetFlags(f, Knob::NO_ANIMATION | Knob::EARLY_STORE);
    Tooltip(f, "Last delivered frame, inclusive. For 100 frames starting at 1001 use 1100.");
    mn::storageButton(f);
    Button(f, "clearMotionCache", "Clear memory cache");
    SetFlags(f, Knob::NO_RERENDER);
    Tooltip(f, "Clear Motion Align's cached frames and parsed matches in this Nuke process. Saved matches, files and running renders are preserved.");
    BeginClosedGroup(f, "manualMatches", "Manual matches");
    String_knob(f, &_pairs, "pairs", "Manual matches");
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Enter Target:Source frame numbers separated by spaces, for example 1001:1012 1015:1020. Analyse applies each match only to that Target frame. Clear the matches and analyse again to restore automatic timing.");
    EndGroup(f);
    String_knob(f, &_panelRows, "shiftloomRows");
    SetFlags(f, Knob::INVISIBLE | Knob::OUTPUT_ONLY | Knob::DO_NOT_WRITE | Knob::NO_UNDO | Knob::NO_RERENDER);
    Button(f, "shiftloomReadMapping", "Read saved mapping");
    SetFlags(f, Knob::INVISIBLE | Knob::NO_RERENDER | Knob::NO_UNDO);
    String_knob(f, &_recipe, "recipe");  // saved automatic record (base64 text); written only by a complete Analyze
    SetFlags(f, Knob::INVISIBLE | Knob::EARLY_STORE);
  }

  int knob_changed(Knob* k) override {
#ifdef SHIFTLOOM_NUKE_FOLLOW
    if (k && k->is("analysis")) {
      analysisChosen();
      return 1;
    }
    if (k == &Knob::showPanel || k == &Knob::inputChange) refreshAnalysisControls();
#endif
    if (k && k->is("shiftloomReadMapping") && Thread::OnMainThread()) {
      // Use the playback parser, including manual pins. Keep this derived
      // display data out of both the saved script and render hash.
      std::ostringstream rows;
      std::string why;
      if (auto state = recordNow(why)) {
        for (const auto& entry : state->views) {
          const auto& view = entry.second;
          rows << "@ " << view.sourceFirst << ' ' << view.sourceLast << ' ' << view.viewName << '\n';
          for (const auto& row : view.result.recipes) {
            const auto pin = view.pins.find(row.targetFrame);
            const auto& r = pin == view.pins.end() ? row : pin->second;
            const char* method = pin != view.pins.end() ? "Manual" :
                r.method == ma::FastMethod::Direct ? "Direct" :
                view.sampled ? (view.ffmpeg ? "FFmpeg" : view.backend == ma::perf::RifeBackend::Gimm ? "GIMM-VFI" : view.backend == ma::perf::RifeBackend::Bim ? "BiM-VFI" : "RIFE") : "Warp";
            rows << entry.first << ' ' << r.targetFrame << ' ' << r.donorFrame[0] << ' '
                 << (r.method == ma::FastMethod::DoubleWarp ? r.donorFrame[1] : r.donorFrame[0])
                 << ' ' << method << ' ' << r.flagged << ' ' << std::setprecision(17)
                 << (r.method == ma::FastMethod::DoubleWarp ? 1.0 - r.blendWeight : 0.0) << '\n';
          }
        }
      }
      knob("shiftloomRows")->set_text(rows.str().c_str());
      return 1;
    }
    if (k && k->is("clearMotionCache") && Thread::OnMainThread()) {
      const auto count = mn::releaseRenderCaches();
      setStatus("Motion Align memory cache cleared. Entries removed: " + std::to_string(count));
      return 1;
    }
    if (k == &Knob::showPanel && !_analyzing.load() && refreshStatusFromRecord()) return 1;  // Status rebuilt from the saved record
    return Iop::knob_changed(k);
  }

#ifdef SHIFTLOOM_NUKE_FOLLOW
  // ---- Analysis mode controls (plan T13a) -----------------------------------------------------------------------------
  // Knob index 0 is the UI-only "Use saved settings" sentinel; indices 1..5 are the engine modes (AnalysisMode + 1).
  static const char* const* analysisItems() {
    static const char* const items[] = {"Use saved settings", "General", "People", "Face", "Lips", "Custom Mask", nullptr};
    return items;
  }
  static ma::perf::AnalysisMode modeOf(int index) { return static_cast<ma::perf::AnalysisMode>(index - 1); }

  // Legacy mode from the saved follow/priority fields and the optional mask input (ma::perf::deriveAnalysis).
  ma::perf::AnalysisMode derivedFromLegacy() const {
    ma::perf::Settings s;
    s.followPerformance = knob("follow_performance")->get<bool>();
    s.performance.priority = knob("priority")->get<int>() == 1 ? ma::perf::Priority::Lips : ma::perf::Priority::Face;
    constexpr int kMatchMaskInput = 2;  // the optional Match mask input (see the node input comment at the top)
    return ma::perf::deriveAnalysis(s, node_input(kMatchMaskInput, Op::OUTPUT_OP) != nullptr);
  }

  // Mirrors the legacy fields on a deliberate choice (Face/Lips: follow on and that priority; others: follow off).
  void mirrorLegacy(int choice) {
    if (choice == 3 || choice == 4) {
      knob("follow_performance")->set_text("true");
      knob("priority")->set_text(choice == 3 ? "Face" : "Lips");
    } else if (choice >= 1) {
      knob("follow_performance")->set_text("false");
    }
  }

  // Stores the last explicit mode in the saved analysis_last knob (skipped when unchanged).
  void rememberExplicit(int choice) {
    if (_lastExplicit == choice) return;
    knob("analysis_last")->set_text(std::to_string(choice).c_str());
    _lastExplicit = choice;
  }

  // A deliberate edit of the analysis knob. The first real mode sets analysis_set; once set, Use saved settings cannot be
  // chosen again, so it is refused by restoring the last explicit mode (or the legacy mode when none was seen this session).
  void analysisChosen() {
    int choice = knob("analysis")->get<int>();
    if (choice == 0) {
      if (knob("analysis_set")->get<bool>()) {
        choice = _lastExplicit >= 1 && _lastExplicit <= 5 ? _lastExplicit : static_cast<int>(derivedFromLegacy()) + 1;
        knob("analysis")->set_text(analysisItems()[choice]);
        mirrorLegacy(choice);
      }
    } else {
      rememberExplicit(choice);
      if (!knob("analysis_set")->get<bool>()) knob("analysis_set")->set_text("true");
      mirrorLegacy(choice);
    }
    refreshAnalysisControls();
  }

  // Visibility and the saved-settings readout. Read-only text; writes no data knob.
  void refreshAnalysisControls() {
    const int choice = knob("analysis")->get<int>();
    if (choice > 0) rememberExplicit(choice);
    const auto legacy = derivedFromLegacy();
    const auto mode = choice == 0 ? legacy : modeOf(choice);
    static const char* const names[] = {"General", "People", "Face", "Lips", "Custom Mask"};
    knob("analysis_active")->set_text((std::string("active: ") + names[static_cast<int>(legacy)]).c_str());
    knob("analysis_active")->visible(choice == 0);
    const bool faceOrLips = mode == ma::perf::AnalysisMode::Face || mode == ma::perf::AnalysisMode::Lips;
    knob("hold_enabled")->visible(faceOrLips);
    knob("hold_frame")->visible(faceOrLips);
    knob("mask_channel")->visible(mode == ma::perf::AnalysisMode::CustomMask);
  }

  // Maps the beginExecuting snapshot onto the engine settings. Call after matchMask is known. A legacy instance keeps the
  // mode derived from its legacy fields and analysisExplicit stays false, so nothing about it is written back.
  void applyAnalysisMode(ma::perf::Settings& s) const {
    s.analysisExplicit = _runAnalysis > 0;
    s.analysis = _runAnalysis > 0 ? modeOf(_runAnalysis) : ma::perf::deriveAnalysis(s, s.matchMask);
    s.maskChannel = _runMaskChannel == 1 ? ma::perf::MaskChannel::Luma : ma::perf::MaskChannel::Alpha;
  }
#endif

  // ---- Executable lifecycle ----------------------------------------------------------------------------------------
  Executable* executable() override { return this; }
  // Nuke owns execute() scheduling. No knob writes or Qt access there.
  bool isExecuteThreadSafe() const override { return true; }
  // Exactly one capture per execution. The trigger time never selects a
  // subset of the solve, even if the host requests extra frames or views.
  ExecMode execFrameMode() override { return WriteMany; }
  // Nuke rejects WriteMany when the requested view set differs from a
  // writer's declared views. This is a non-writer using Nuke's requested views.
  ExecMode execViewMode() override { return WriteAny; }
  unsigned getFrameProgress() const override { return _percent.load(); }
  bool isWrite() const override { return false; }

  void beginExecuting() override {
    Executable::beginExecuting();
    _started.store(false);
    _percent.store(0);
    _ended = false;  // a new execution: the cancel/failure terminal state of a previous one no longer applies
    _views.clear();
    _readyText.clear();
    _outcome.clear();
    _notices.clear();
    _runRecipe.clear();
    _runLifetime.reset();
    _revision = {};
    _startError.clear();
    _workerUnsettled=false;
    if (!Thread::OnMainThread()) _startError = "Analysis setup requires the Nuke main thread.";
    else if (auto* nodeOwner = static_cast<MotionAlignNuke*>(firstOp())) {
      _runLifetime = nodeOwner->_lifetime;
      _runGeneration = _runLifetime->load();
      if (!mn::readRootColorBinding(this, _color, _startError) && _startError.empty())
        _startError = "cannot read the script colour settings";
    } else _startError = "Analysis setup has no attached node.";
    if (_startError.empty()) {
      try {
        if (!DD::Image::root_real_fps) _startError = "host root frame rate is unavailable";
        else _fps = mn::hostFpsRational(static_cast<double>(DD::Image::root_real_fps()));
      } catch (const std::exception& e) { _startError = e.what(); }
    }
    _timers = mn::HostTimers();
    _solveSeconds = _witnessSeconds = _encodeSeconds = 0;
    _repFrames[0] = _repFrames[1] = 0;
    _summaryDone = false;
    _lastFraction = 0.0;
    if (_startError.empty()) {
      try {
        _script = mn::JobScript::capture(owner());
        _revision = analysisRevision();
        _runDetectCuts = live<bool>("detect_cuts");
        _runWholeFrames = live<bool>("whole_frames");
        _runPairs = live<std::string>("pairs");
#ifdef SHIFTLOOM_NUKE_FOLLOW
        const bool follow = live<bool>("follow_performance");
        _runAnalysis = live<int>("analysis");
        _runMaskChannel = live<int>("mask_channel");
        bool sampled = false;
        int engine = 2;  // no engine knob: Warp / blend
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
        engine = live<int>("engine");
        if (engine < 0 || engine > 4) throw mn::HostAcquireError("Invalid Motion Align engine.");
        sampled = !_runWholeFrames && engine != 2;
#endif
        const int priority = live<int>("priority");
        // The effective mode: an explicit choice, else derived from the saved follow/priority fields and the mask input (plan T13c, C3).
        ma::perf::Settings legacy;
        legacy.followPerformance = follow;
        legacy.performance.priority = priority == 1 ? ma::perf::Priority::Lips : ma::perf::Priority::Face;
        const auto mode = _runAnalysis > 0 ? modeOf(_runAnalysis)
                                           : ma::perf::deriveAnalysis(legacy, owner().node_input(2, Op::OUTPUT_OP) != nullptr);
        const bool faceLips = mode == ma::perf::AnalysisMode::Face || mode == ma::perf::AnalysisMode::Lips;
        // Face/Lips keep the movie capture; General/People/Custom Mask with any non-Warp engine (or Keep whole Source frames) read the
        // evaluated inputs (E); Warp / blend stays on the direct ma::fastSolve path (N).
        _movieCapture = faceLips;
        _evaluated = !faceLips && (_runWholeFrames || engine != 2);
        _settings = {};
        _settings.detectCuts = _runDetectCuts;
        if (_movieCapture) {
          if (!_runWholeFrames && !sampled) throw mn::HostAcquireError("Choose RIFE CUDA, FFmpeg, GIMM-VFI, BiM-VFI or Keep whole Source frames for Follow.");
          _clip = {};
          _clip.scratch = mn::storageFolder(owner(), false);
          if (sampled) _clip.results = mn::storageFolder(owner(), true);
          for (int i=0;i<2;++i) _clip.clips[i]=mn::snapshotClip(owner(),i);
          _settings.followPerformance = true;
          if (sampled) _settings.performance.sampling = engine == 0 ? ma::perf::Sampling::RifeCuda : engine == 1 ? ma::perf::Sampling::Ffmpeg : engine == 3 ? ma::perf::Sampling::Gimm : ma::perf::Sampling::Bim;
          _settings.wholeFrames = true;
          if (priority<0 || priority>1) throw mn::HostAcquireError("Choose Face or Lips.");
          _settings.performance.priority = _runAnalysis > 0 ? (mode == ma::perf::AnalysisMode::Lips ? ma::perf::Priority::Lips : ma::perf::Priority::Face)
                                                            : static_cast<ma::perf::Priority>(priority);
          if (live<bool>("hold_enabled")) _settings.performance.holdAfter=live<int>("hold_frame");
        } else if (_evaluated) {
          _settings.wholeFrames = _runWholeFrames;
          if (sampled) _settings.performance.sampling = engine == 0 ? ma::perf::Sampling::RifeCuda : engine == 1 ? ma::perf::Sampling::Ffmpeg : engine == 3 ? ma::perf::Sampling::Gimm : ma::perf::Sampling::Bim;
          // The node's saved record, read once here on the main thread, for timing reuse (R4 C4).
          const Knob* saved = owner().knob("recipe");
          const char* savedText = saved ? saved->get_text(&outputContext()) : nullptr;
          _runRecipe = savedText ? savedText : "";
        } else if (mode == ma::perf::AnalysisMode::People) {
          throw mn::HostAcquireError("People is not available with Warp / blend.");
        }
#endif
      } catch (const std::exception& e) { _startError = e.what(); }
    }
    _analyzing.store(true);
  }

  void endExecuting() override {
    // All pixel work, verification and serialization have finished. Only
    // this lifecycle callback can publish. Never retain a host pointer.
    if (!_analyzing.exchange(false)) return;
    if (detached()) {
      // No live owner was established, or it detached. Even status is a knob write.
      _readyText.clear();
    } else if (Thread::OnMainThread()) {
      try {
        if (_workerUnsettled) { _readyText.clear(); }
        else if (analysisStopped()) {
          if (!_readyText.empty() || _outcome.empty())
            _outcome = _startError.empty() ? interruption() : _startError;
          _readyText.clear();
        }
        else if (!_readyText.empty() && !_ended) {
          mn::AnalysisColorBinding now;
          std::string why;
          if (!mn::readRootColorBinding(this, now, why) || now.identity != _color.identity)
            throw mn::HostAcquireError("Working colour settings changed. Analyse again.");
          if (!DD::Image::root_real_fps) throw mn::HostAcquireError("Script frame rate unavailable.");
          const auto current = analysisRevision();
          if (current.topology != _revision.topology)
            throw mn::HostAcquireError(_movieCapture ? "Follow publication: input topology changed." : "Input connections changed. Analyse again.");
          for (int n = 0; n < 3; ++n)
            if (current.inputs[n] != _revision.inputs[n])
              throw mn::HostAcquireError(_movieCapture
                  ? std::string("Follow publication: ") + input_label(n, nullptr) + " input graph revision changed."
                  : std::string(input_label(n, nullptr)) + " input changed. Analyse again.");
          if (current.settings != _revision.settings || live<std::string>("pairs") != _runPairs ||
              live<bool>("whole_frames") != _runWholeFrames || live<bool>("detect_cuts") != _runDetectCuts)
            throw mn::HostAcquireError("Analysis settings or saved mapping changed. Analyse again.");
          const auto fps = mn::hostFpsRational(static_cast<double>(DD::Image::root_real_fps()));
          if (fps.num != _fps.num || fps.den != _fps.den) throw mn::HostAcquireError("Frame rate changed. Analyse again.");
#ifdef SHIFTLOOM_NUKE_FOLLOW
          if (_movieCapture) for (int i=0;i<2;++i) {
            const std::string phase = std::string("Follow publication ") + (i == 0 ? "Target" : "Source") + " Read snapshot";
            const std::string noEvaluation = " Evaluated input context and extent unavailable.";
            mn::Clip now;
            try {
              now = mn::snapshotClip(owner(), i);
            } catch (const mn::HostAcquireError& e) {
              throw mn::HostAcquireError(phase + " failed: " + e.what() + noEvaluation);
            }
            const auto& was = _clip.clips[i];
            if (now.display.first != was.display.first || now.display.last != was.display.last ||
                now.original.first != was.original.first || now.original.last != was.original.last)
              throw mn::HostAcquireError(phase + ": Read knob bounds changed (captured first/last " +
                  rangeText(was.display) + ", current " + rangeText(now.display) + "; captured origfirst/origlast " +
                  rangeText(was.original) + ", current " + rangeText(now.original) + ")." + noEvaluation);
            if (now.reformatted != was.reformatted)
              throw mn::HostAcquireError(phase + ": Read/Reformat topology changed." + noEvaluation);
            if (now.nodeEdit != was.nodeEdit)
              throw mn::HostAcquireError(phase + ": Read edit revision changed." + noEvaluation);
          }
#endif
          Knob* rk = knob("recipe");
          if (!rk) throw mn::HostAcquireError("The record knob is unavailable.");
          _script.requireCurrent(owner());
          rk->set_text(_readyText.c_str());
          emitSummary("completed");
          {
            // Add or update this node's RIFE Retimer from the new analysis (lazy import; errors are caught in Python).
            std::string name = node_name(), escaped;
            for (char c : name) { if (c == '\\' || c == '\'') escaped += '\\'; escaped += c; }
            const std::string py = "__import__('shiftloom_native', fromlist=['native']).native.auto_retimer('" + escaped + "')";
            script_command(py.c_str(), true, false);
            script_unlock();
          }
        } else if (_outcome.empty()) _outcome = "Incomplete Target range. Previous result unchanged.";
      } catch (const std::exception& e) {
        _outcome = e.what();
      }
      setStatus(_outcome);
    } else {
      std::fprintf(stderr, "Motion Align: no main-thread completion. Previous result unchanged.\n");
    }
    std::string().swap(_readyText);
    cleanup();
    Executable::endExecuting();
  }

  void execute() override {
    // A render clone without beginExecuting has no validated settings.
    // Never capture through it or acquire the process-wide solve permit.
    if (!_analyzing.load() || _started.exchange(true)) return;
    try {
      if (Thread::OnMainThread()) throw mn::HostAcquireError("Nuke scheduled analysis on the UI thread. Choose a background-capable render.");
      if (!_startError.empty()) throw mn::HostAcquireError(_startError);
      mn::CapturePermit permit;
      if (!permit) throw mn::HostAcquireError("Another Shiftloom analysis is running.");
      // Keep the permit and all large buffers local to this callback. The
      // host may discard the Op without calling endExecuting after a cancel.
      struct ReleaseCapture {
        MotionAlignNuke& op;
        ~ReleaseCapture() {
          op.releaseInputs();
        }
      } release{*this};
      std::string why;
      if (!_movieCapture && !mn::ensureFastPolicy(why)) throw mn::HostAcquireError(why);
      auto selected = viewsToExecute();
      if (selected.empty()) selected = views();
      if (selected.empty()) selected.insert(outputContext().view());
      if (_movieCapture && selected.size()!=1) throw mn::HostAcquireError("Select exactly one view for movie analysis.");
      _viewCount = selected.size();
      _viewIndex = 0;
      for (int view : selected) {
        if (analysisStopped()) throw ma::Cancelled{};
        solveView(view);
        ++_viewIndex;
      }
      stageRecord();
      return;
    } catch (const ma::Cancelled&) {
      _outcome = interruption();
    } catch (const std::exception& e) {
      _outcome = std::string("Analysis failed. ") + e.what() + " Previous result unchanged.";
    }
    emitSummary("incomplete");
    cleanup();
  }

private:
  using StatePtr = std::shared_ptr<const mn::RecordState>;

  StatePtr recordNow(std::string& why) const {
    const Knob* k = knob("recipe");
    const char* t = k ? k->get_text(&outputContext()) : nullptr;
    return mn::loadRecord(t ? t : "", why);
  }

  mn::HostRange delivery(const mn::ViewRecord& v) const {
    if (_analyzing.load() || _rangeMode == 1) return {v.targetFirst, v.targetLast};
    if (_rangeMode == 0) return {v.sourceFirst, v.sourceLast};
    return {_rangeStart, _rangeEnd};
  }

  // Called during inputContext, before Nuke has constructed the input Ops.
  bool lookup(const mn::RecordState& st, const OutputContext& oc, mn::RenderJob& job, std::string* whyOut = nullptr) const {
    auto fail = [&](const std::string& m) {
      if (whyOut) *whyOut = m;
      return false;
    };
    const double fd = oc.frame();
    if (!std::isfinite(fd) || fd != std::floor(fd)) return fail("only whole frames can be rendered");
    const auto it = st.views.find(oc.view());
    if (it == st.views.end()) return fail("this view was not analysed; run Analyze");
    const mn::ViewRecord& vr = it->second;
    const auto range = delivery(vr);
    if (!range.count() || fd < range.first || fd > range.last) return fail("frame outside the selected output range");
    // Discrete nearest-row delivery. Both extents are signed 32-bit endpoints,
    // so the unsigned product plus half a denominator fits in 64 bits.
    const auto offset = static_cast<std::uint64_t>(static_cast<std::int64_t>(fd) - range.first);
    const auto extent = static_cast<std::uint64_t>(range.last - range.first);
    const auto targetExtent = static_cast<std::uint64_t>(vr.targetLast - vr.targetFirst);
    const std::size_t ord = extent ? (offset * targetExtent + extent / 2) / extent : 0;
    const auto frame = vr.targetFirst + static_cast<std::int64_t>(ord);
    if (ord >= vr.result.recipes.size() || vr.result.recipes[ord].targetFrame != frame) return fail("the saved record does not cover this frame; run Analyze");
    job.record = &st;
    job.view = &vr;
    const auto pin = vr.pins.find(frame);
    job.recipe = pin == vr.pins.end() ? &vr.result.recipes[ord] : &pin->second;
    job.outFrame = frame;
    job.outView = oc.view();
    return true;
  }

  bool locate(const mn::RecordState& st, const OutputContext& oc, mn::RenderJob& job, std::string* whyOut = nullptr) const {
    if (!lookup(st, oc, job, whyOut)) return false;
    job.nodeKey = node_name();
    Op* t = input(0);
    job.target = t ? t->iop() : nullptr;
    for (int k = 0; k < 2; ++k) {
      Op* d = input(1 + k);
      job.donor[k] = d ? d->iop() : nullptr;
    }
    return true;
  }

  bool currentInputsMatch(const mn::ViewRecord& vr, [[maybe_unused]] std::string& why) const {
    Op* to = input(0);
    Op* so = input(1);
    Iop* t = to ? to->iop() : nullptr;
    Iop* s = so ? so->iop() : nullptr;
#ifdef SHIFTLOOM_NUKE_FOLLOW
    if (vr.movie()) {
      const auto roleText = [](bool target) {
        return std::string("Follow playback ") + (target ? "Target" : "Source donor");
      };
      const auto contextText = [&](bool target, const Op& op) {
        const auto& ctx = op.outputContext();
        std::ostringstream message;
        message << roleText(target) << " returned frame " << std::setprecision(17) << ctx.frame()
                << " view " << ctx.view();
        return message.str();
      };
      if (!t || !s) {
        const bool target = !t;
        const Op* op = target ? to : so;
        why = op ? contextText(target, *op) + ": the returned Op is not an image."
                 : roleText(target) + ": Nuke returned no Op.";
        return false;
      }
      const auto matchExtent = [&](bool target, Iop& image, const mn::HostRange& saved, mn::HostRange& observed) {
        const auto first = image.first_frame();
        if (first <= saved.first) {
          const auto last = image.last_frame();
          if (last >= saved.last) {
            observed = {first, last};
            return true;
          }
        }
        why = contextText(target, image) + ": observed extent " + rangeText({first, image.last_frame()}) +
              " does not cover saved selected bounds " + rangeText(saved) + ". Run Analyze again.";
        return false;
      };
      const auto matchFormat = [&](bool target, Iop& image, const std::int64_t* saved,
                                   const mn::HostRange& observed, const mn::HostRange& savedBounds) {
        const auto width = image.format().width();
        if (width == saved[0] && image.format().height() == saved[1]) return true;
        why = contextText(target, image) + ": observed format " + std::to_string(width) + " x " +
              std::to_string(image.format().height()) + " differs from saved format " + std::to_string(saved[0]) +
              " x " + std::to_string(saved[1]) + " (observed extent " + rangeText(observed) +
              ", saved selected bounds " + rangeText(savedBounds) + "). Run Analyze again.";
        return false;
      };
      const mn::HostRange targetBounds{vr.targetFirst, vr.targetLast};
      const mn::HostRange sourceBounds{vr.sourceFirst, vr.sourceLast};
      mn::HostRange targetExtent{};
      mn::HostRange sourceExtent{};
      return matchExtent(true, *t, targetBounds, targetExtent) &&
             matchExtent(false, *s, sourceBounds, sourceExtent) &&
             matchFormat(true, *t, vr.targetFormat, targetExtent, targetBounds) &&
             matchFormat(false, *s, vr.sourceFormat, sourceExtent, sourceBounds);
    }
#endif
    if (!t || !s) return false;
    return t->first_frame() == vr.targetFirst && t->last_frame() == vr.targetLast && s->first_frame() == vr.sourceFirst && s->last_frame() == vr.sourceLast &&
           t->format().width() == vr.targetFormat[0] && t->format().height() == vr.targetFormat[1] && s->format().width() == vr.sourceFormat[0] &&
           s->format().height() == vr.sourceFormat[1];
  }

  // Status after save/reopen: derived from the saved record (UI thread, panel open). Leaves "analysis required" when there is none.
  bool refreshStatusFromRecord() {
    std::string why;
    const StatePtr st = recordNow(why);
    if (!st) return false;
    setStatus(mn::describeRecord(*st) + wholeFramesNote(*st) + "; colour: Nuke linear only");
    return true;
  }

  // Describes the SAVED pixels only (the record does not store the checkbox): non-empty when every recipe of every view is a Direct copy.
  static std::string wholeFramesNote(const mn::RecordState& st) {
    if (st.views.empty()) return std::string();
    for (const auto& kv : st.views) {
      const std::vector<ma::FastRecipe>& rc = kv.second.result.recipes;
      if (rc.empty()) return std::string();
      for (const ma::FastRecipe& r : rc)
        if (r.method != ma::FastMethod::Direct) return std::string();
    }
    return "; saved result: every frame is one whole Source frame (no warp or blend)";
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
    _ended = true;  // terminal for this execution (cancel or diagnosed failure); cleared only by the next beginExecuting()
    releaseInputs();
  }

  void releaseInputs() noexcept {
#ifdef SHIFTLOOM_NUKE_FOLLOW
    _clip.samples.reset();
#endif
    _views.clear();
    _frameBuffer = std::vector<float>();
  }

  MotionAlignNuke& owner() const {
    // The NDK routes knob_changed to the first Op, even when Execute
    // uses another Op for this node.
    return *static_cast<MotionAlignNuke*>(firstOp());
  }

  template<class T> T live(const char* name) const {
    const Knob* k = owner().knob(name);
    if (!k) throw mn::HostAcquireError(std::string("Missing setting: ") + name);
    return k->get<T>(&outputContext());
  }

  // Main thread only. Watch all upstream edits, including the unsplit mask,
  // but exclude local panel state, selection, status and delivery controls.
  // Never retain an input Op or sample it at the UI playhead.
  struct AnalysisRevision {
    std::uint64_t topology = 0, inputs[3]{}, settings = 0;
  };

  AnalysisRevision analysisRevision() const {
    AnalysisRevision revision;
    auto& node = owner();
    revision.topology = node.nodeTopologyHash().value();
    for (int n = 0; n < 3; ++n) {
      if (!node.node_input(n, Op::OUTPUT_OP)) {
        if (n != 2) throw mn::HostAcquireError("Connect Target and Source before analysing.");
        continue;
      }
      // Ask Nuke for the current upstream tree, not the execution clone.
      // Its edit state is independent of the frame sampled by ANY_CONTEXT.
      auto* upstream = node.node_input(n, Op::ANY_CONTEXT);
      if (!upstream) throw mn::HostAcquireError("Cannot verify the input graph.");
      revision.inputs[n] = upstream->editVersionHash().value();
    }
    Hash settings;
    for (const char* name : {"detect_cuts", "whole_frames", "pairs", "recipe"}) {
      const auto* control = node.knob(name);
      if (!control) throw mn::HostAcquireError(std::string("Missing setting: ") + name);
      settings.append(control->editVersionHash());
    }
#ifdef SHIFTLOOM_NUKE_FOLLOW
    for (const char* name : {
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
                             "engine",
#endif
                             "follow_performance","priority","hold_enabled","hold_frame",
                             "analysis","mask_channel","analysis_set"}) {
      const auto* control=node.knob(name);
      if (!control) throw mn::HostAcquireError("Missing Follow controls.");
      settings.append(control->editVersionHash());
    }
#endif
    revision.settings = settings.value();
    return revision;
  }

  bool detached() const { return !_runLifetime || _runLifetime->load() != _runGeneration; }
  bool analysisStopped() const { return detached() || aborted() || Op::cancelled(); }

  const char* interruption() const {
    return Op::cancelled() ? "Cancelled. Previous result unchanged."
                           : "Nuke interrupted analysis. Previous result unchanged.";
  }

  // Monotonic: the bar never moves backwards (also across views).
  void emitFraction(double f) {
    if (f > _lastFraction) {
      _lastFraction = f;
      _percent.store(static_cast<unsigned>(f * 100));
      progressFraction(f);
    }
  }

  void viewProgress(double fraction) {
    emitFraction(0.65 * (_viewIndex + fraction / 0.9) / _viewCount);
  }

  ma::perf::MaskChannel runChannel() const {
#ifdef SHIFTLOOM_NUKE_FOLLOW
    return _runMaskChannel == 1 ? ma::perf::MaskChannel::Luma : ma::perf::MaskChannel::Alpha;
#else
    return ma::perf::MaskChannel::Alpha;
#endif
  }

  mn::HostFrameAcquirer::Layout captureLayout() const {
    using Layout = mn::HostFrameAcquirer::Layout;
    return _movieCapture ? Layout::Follow : Layout::MotionAlign;
  }

  void solveView(int view) {
    // Execute owns graph locks. Construct, use and destroy it inside
    // this execution callback, including on cancellation and exceptions.
    mn::HostFrameAcquirer acq(this, [this]() { return analysisStopped(); }, captureLayout());
    acq.setTimers(&_timers);
    ViewJob& vj = _views[view];
    vj.view = view;
    vj.viewName = OutputContext::viewname(view);
    const auto geometry = [](const mn::HostFrameAcquirer::Probe& p) {
      ma::FrameMeta m{};
      m.format[2] = p.width;
      m.format[3] = p.height;
      m.par = p.par;
      return m;
    };
    ma::FrameMeta targetGeometry, sourceGeometry;
    const auto checkFormat = [](const ma::FrameMeta& actual, const ma::FrameMeta& expected) {
      if (actual.format[2] != expected.format[2] || actual.format[3] != expected.format[3] ||
          actual.par.num != expected.par.num || actual.par.den != expected.par.den)
        throw mn::HostAcquireError("Input format changed. Use Reformat to keep the format fixed throughout the shot.");
    };
    {
      const auto trigger = outputContext().frame();
      if (!std::isfinite(trigger) || trigger < INT_MIN || trigger > INT_MAX || trigger != std::floor(trigger)) {
#ifdef SHIFTLOOM_NUKE_FOLLOW
        if (_movieCapture) {
          std::ostringstream message;
          message << "Follow received an invalid execution trigger at frame " << std::setprecision(17) << trigger
                  << " view " << view << ". Analyse requires an integral Target frame within the supported range.";
          throw mn::HostAcquireError(message.str());
        }
#endif
        throw mn::HostAcquireError("Analyse requires an integral Target frame.");
      }
      // Nuke can retain the previous execution frame after a Read trim.
      // Follow is bound to the displayed range of each captured clip.
      std::int64_t frame = static_cast<int>(trigger);
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (_movieCapture) frame = _clip.clips[0].display.first;
#endif
#ifdef SHIFTLOOM_NUKE_FOLLOW
      const auto followProbe = [&](const char* phase, std::int64_t requested, const auto& probe) {
        try {
          return probe();
        } catch (const mn::HostAcquireError& e) {
          throw mn::HostAcquireError(followProbeText(phase, requested, view) + ": " + e.what());
        }
      };
      const auto tp = _movieCapture ? followProbe("initial Target probe", frame, [&] { return acq.probe(0, frame, view); })
                                 : acq.probe(0, frame, view);
#else
      const auto tp = acq.probe(0, frame, view);
#endif
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (_movieCapture) {
        vj.targetRange = _clip.clips[0].display;
        if (!tp.range.count() || tp.range.first > vj.targetRange.first || tp.range.last < vj.targetRange.last)
          throw mn::HostAcquireError(observedProbeText("initial Target probe", frame, view, tp.range) +
              " does not cover selected Target bounds " + rangeText(vj.targetRange) + ".");
      } else
#endif
      {
        vj.targetRange = tp.range;
        if (frame != vj.targetRange.first || !vj.targetRange.count())
          throw mn::HostAcquireError("Start Analyse at the first Target frame using the node button.");
      }
      std::int64_t sourceProbe = frame;
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (_movieCapture) sourceProbe = _clip.clips[1].display.first;
      mn::HostRange source;
      if (_movieCapture) {
        try {
          source = followProbe("first Source probe", sourceProbe, [&] { return acq.rangeOf(1, sourceProbe, view); });
        } catch (const mn::HostAcquireError& e) {
          throw mn::HostAcquireError(std::string(e.what()) + " " +
              observedProbeText("initial Target probe", frame, view, tp.range) + ".");
        }
      } else {
        source = acq.rangeOf(1, sourceProbe, view);
      }
#else
      const auto source = acq.rangeOf(1, sourceProbe, view);
#endif
      if (!source.count()) {
#ifdef SHIFTLOOM_NUKE_FOLLOW
        if (_movieCapture)
          throw mn::HostAcquireError(observedProbeText("first Source probe", sourceProbe, view, source) +
              " is empty. Selected Source bounds " + rangeText(_clip.clips[1].display) + ". " +
              observedProbeText("initial Target probe", frame, view, tp.range) + ".");
#endif
        throw mn::HostAcquireError("The Source range is empty.");
      }
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (_movieCapture) {
        vj.sourceRange = _clip.clips[1].display;
        if (source.first > vj.sourceRange.first || source.last < vj.sourceRange.last)
          throw mn::HostAcquireError(observedProbeText("first Source probe", sourceProbe, view, source) +
              " does not cover selected Source bounds " + rangeText(vj.sourceRange) + ". " +
              observedProbeText("initial Target probe", frame, view, tp.range) + ".");
      }
      mn::HostFrameAcquirer::Probe sp;
      if (_movieCapture) {
        try {
          sp = followProbe("repeat Source probe", sourceProbe, [&] { return acq.probe(1, sourceProbe, view); });
        } catch (const mn::HostAcquireError& e) {
          throw mn::HostAcquireError(std::string(e.what()) + " " +
              observedProbeText("first Source probe", sourceProbe, view, source) + ". " +
              observedProbeText("initial Target probe", frame, view, tp.range) + ".");
        }
      } else {
        sp = acq.probe(1, source.first, view);
      }
#else
      const auto sp = acq.probe(1, source.first, view);
#endif
      if (source.first != sp.range.first || source.last != sp.range.last) {
#ifdef SHIFTLOOM_NUKE_FOLLOW
        if (_movieCapture)
          throw mn::HostAcquireError(observedProbeText("repeat Source probe", sourceProbe, view, sp.range) +
              " differs from the first observation. " + observedProbeText("first Source probe", sourceProbe, view, source) +
              ". " + observedProbeText("initial Target probe", frame, view, tp.range) + ".");
#endif
        throw mn::HostAcquireError("The Source frame range changed during analysis.");
      }
      // Matching uses normalized analysis planes. Output uses the Source raster.
      targetGeometry = geometry(tp);
      sourceGeometry = geometry(sp);
      (void)ma::makeGeometry(targetGeometry, targetGeometry);
      (void)ma::makeGeometry(sourceGeometry, sourceGeometry);
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (!_movieCapture)
#endif
        vj.sourceRange = source;
      vj.targetFormat[0] = tp.width; vj.targetFormat[1] = tp.height;
      vj.sourceFormat[0] = sp.width; vj.sourceFormat[1] = sp.height;
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (_movieCapture) {
        vj.maskWired=acq.maskConnected();
        const bool legacyMask=vj.maskWired && _runAnalysis==0;  // only a legacy Face/Lips instance keeps its input 2 mask
        _settings.matchMask=legacyMask;
        vj.maskUsed=legacyMask;
        applyAnalysisMode(_settings);
        _clip.geometry[0]=tp;
        _clip.geometry[1]=sp;
        vj.maskFloats=ma::checkedMul(tp.width,tp.height);
        progressMessage(_settings.followPerformance ? "Following facial performance" : "Fast timing and interpolation");
        const auto start=std::chrono::steady_clock::now();
        try {
          mn::solveFollow(_clip,acq,{vj.target,vj.source,vj.targetMeta,vj.sourceMeta,vj.maskFrames},
                          view,_fps,_settings,[this]{return analysisStopped();},[this](double fraction){viewProgress(0.9*fraction);});
        } catch (const mn::UnsettledWorker&) {
          _workerUnsettled=true;
          throw;
        }
        _solveSeconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        return;
      }
      if (_evaluated) {
        solveEvaluated(view, acq, vj, tp, sp);
        return;
      }
      // N (Warp / blend): the direct path compares Target and Source on equal formats only (plan C3; unequal canvases are unproven).
      if (tp.width != sp.width || tp.height != sp.height || tp.par.num * sp.par.den != tp.par.den * sp.par.num)
        throw mn::HostAcquireError("Source: a format different from the Target is not supported for analysis with Warp / blend.");
#endif
      // Admission before any allocation, counted once each: plane storage still retained by other views of this Analyze (Q planes, mask
      // planes), this view's Q planes, the one native frame buffer (RGBA32F, 16 bytes/pixel), and for a Match mask its planes plus two
      // live one-channel float rasters (the reused buffer growing while the old one is alive, and the resampler's full-size copy).
      const std::uint64_t frames = static_cast<std::uint64_t>(vj.targetRange.count()) + static_cast<std::uint64_t>(vj.sourceRange.count());
      const std::uint64_t qBytes = ma::checkedMul(frames, kQBytes);
      std::uint64_t frameBytes = ma::checkedMul(ma::checkedMul(static_cast<std::uint64_t>(std::max(tp.width, sp.width)), static_cast<std::uint64_t>(std::max(tp.height, sp.height))), 16);
      // Optional Match mask: wiring snapshot, then its planes (nTarget x 230,400 bytes) and its one-channel raster join the admission.
      std::uint64_t maskBytes = 0, maskRasters = 0;
      std::uint64_t retained = 0;
      for (const auto& kv : _views) {
        if (&kv.second == &vj) continue;
        retained = ma::checkedAdd(retained, ma::checkedAdd(static_cast<std::uint64_t>(kv.second.targetQ.size()),
                                                           ma::checkedAdd(static_cast<std::uint64_t>(kv.second.sourceQ.size()), static_cast<std::uint64_t>(kv.second.targetMask.size()))));
      }
      vj.maskWired = acq.maskConnected();
      vj.maskUsed = vj.maskWired;
#ifdef SHIFTLOOM_NUKE_FOLLOW
      // Only a Custom Mask analysis reads the mask (an explicit General with a connected mask ignores it).
      _settings.matchMask = vj.maskWired;
      applyAnalysisMode(_settings);
      vj.maskUsed = vj.maskWired && _settings.analysis == ma::perf::AnalysisMode::CustomMask;
      if (_settings.analysisExplicit && _settings.analysis == ma::perf::AnalysisMode::CustomMask && !vj.maskWired)
        throw mn::HostAcquireError("Custom Mask: connect a mask.");
#endif
      if (vj.maskUsed) {
        const mn::HostFrameAcquirer::MaskFrame mp = acq.probeMask(frame, view);
        if (!mp.haveHash) throw mn::HostAcquireError("the Match mask has no meaningful hash; nothing was analysed");
        maskBytes = ma::checkedMul(static_cast<std::uint64_t>(vj.targetRange.count()), ma::kFastTimingMaskBytes);
        maskRasters = ma::checkedMul(ma::checkedMul(ma::checkedMul(static_cast<std::uint64_t>(mp.width), static_cast<std::uint64_t>(mp.height)), 4), 2);
      }
      vj.maskFloats = maskRasters / (2 * sizeof(float));
      vj.scratchFloats = std::max(frameBytes / sizeof(float), vj.maskFloats);
      const std::uint64_t need = ma::checkedAdd(ma::checkedAdd(ma::checkedAdd(retained, qBytes), ma::checkedAdd(maskBytes, maskRasters)), frameBytes);
      if (need > analysisAllowance())
        throw mn::HostAcquireError("not enough memory for this analysis (" + std::to_string(need) + " bytes of analysis planes and frame buffer)");
      try {
        vj.targetQ.resize(static_cast<std::size_t>(ma::checkedMul(static_cast<std::uint64_t>(vj.targetRange.count()), kQBytes)));
        vj.sourceQ.resize(static_cast<std::size_t>(ma::checkedMul(static_cast<std::uint64_t>(vj.sourceRange.count()), kQBytes)));
        if (vj.maskUsed) vj.targetMask.assign(static_cast<std::size_t>(maskBytes), 0);
      } catch (const std::bad_alloc&) {
        throw mn::HostAcquireError("not enough memory for the analysis planes (" + std::to_string(qBytes) + " bytes)");
      }
      vj.target.role = "target";
      vj.source.role = "source";
    }
    const std::int64_t tcount = vj.targetRange.count();
    const std::int64_t scount = vj.sourceRange.count();
    const double total = static_cast<double>(tcount + scount);

    // Bound the conversion buffer for this view.
    // Release before growing, and check every real frame against admission.
    if (_frameBuffer.capacity() != vj.scratchFloats) {
      std::vector<float>().swap(_frameBuffer);
      _frameBuffer.reserve(vj.scratchFloats);
    }
    {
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
        const mn::AcquiredFrame af = acq.acquire(req);
        checkFormat(af.meta, sourceGeometry);
        vj.source.add(af);
        vj.sourceMeta.push_back(af.meta);
        viewProgress(0.4 * static_cast<double>(idx + 1) / total);
      }
    }
    for (std::int64_t frame = vj.targetRange.first; frame <= vj.targetRange.last; ++frame) {
      if (analysisStopped()) throw ma::Cancelled{};
      progressMessage("Reading Target frame %d", static_cast<int>(frame));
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
      const mn::AcquiredFrame af = acq.acquire(req);
      checkFormat(af.meta, targetGeometry);
      vj.target.add(af);
      vj.targetMeta.push_back(af.meta);
      if (vj.maskUsed) {
        // Same native Target frame/view; the channel plane and its graph hash are captured for the timing stage and the publication recheck.
        std::uint8_t* plane = vj.targetMask.data() + static_cast<std::size_t>(idx) * ma::kFastTimingMaskBytes;
        const mn::HostFrameAcquirer::MaskFrame mf =
            acq.acquireMask(af.meta, frame, view, _frameBuffer, vj.maskFloats, plane, false, runChannel());
        vj.maskFrames.push_back(mf);
#ifdef SHIFTLOOM_NUKE_FOLLOW
        if (_settings.analysisExplicit) {  // a derived (legacy) Custom Mask keeps today's guidance, planes and silence (D3)
          if (runChannel() == ma::perf::MaskChannel::Alpha && !mf.hasAlpha)
            throw mn::HostAcquireError("Custom Mask: the mask has no alpha. Choose Luma.");
          std::uint64_t sum = 0;
          for (std::size_t k = 0; k < ma::kFastTimingMaskBytes; ++k) sum += plane[k];
          const bool absent = sum * 1000 < 255ull * ma::kFastTimingMaskBytes;  // mean coverage below 1/1000
          vj.maskAbsentRows.push_back(absent ? 1 : 0);
          if (absent) std::fill(plane, plane + ma::kFastTimingMaskBytes, static_cast<std::uint8_t>(255));  // General weights (D6)
        }
#endif
      }
      viewProgress(0.4 * static_cast<double>(scount + idx + 1) / total);
    }

    // ---- whole range captured for this view: solve --------------------------------------------------------------
    progressMessage("Preparing the solve");
    ma::FastRoleInput ti, si;
    ti.frames = vj.targetMeta;
    si.frames = vj.sourceMeta;
    ti.q = vj.targetQ.data();
    si.q = vj.sourceQ.data();
    ti.analysisIdentity = _color.identity;
    si.analysisIdentity = _color.identity;
    std::vector<float>().swap(_frameBuffer);  // all input planes for this view have been captured
    ma::FastSolveOptions opt;
    // FastSolve checks its scratch peak separately from the input planes.
    std::uint64_t planes = 0;
    for (const auto& entry : _views) {
      const auto& job = entry.second;
      for (auto bytes : {job.targetQ.capacity(), job.sourceQ.capacity(), job.targetMask.capacity()})
        planes = ma::checkedAdd(planes, bytes);
    }
    const auto budget = analysisAllowance();
    opt.maxResidentBytes = planes < budget ? budget - planes : 0;
    opt.detectCuts = _runDetectCuts;
    opt.bestEffortTiming = true;  // Nuke always opts in: the timing stage runs for a single shot, for Keep whole Source frames, or (with cuts) when a guided mask frame exists
    opt.wholeSourceFrames = _runWholeFrames;  // before fastTimingStageActive / fastSolveWorkUnits below, so the progress total matches
    opt.targetMask = vj.maskUsed ? vj.targetMask.data() : nullptr;  // borrowed for this call only
    // Solver lanes touch only these attempt-local atomics; the Analyze thread (below) owns every host call and polls analysisStopped().
    std::atomic<bool> solveCancel{false};
    SolveProgress prog;
    opt.cancelRequested = [&solveCancel]() { return solveCancel.load(std::memory_order_relaxed); };
    opt.progress = [&prog](const char* stage, std::uint64_t d, std::uint64_t) {
      prog.stage.store(stage, std::memory_order_relaxed);
      std::uint64_t cur = prog.done.load(std::memory_order_relaxed);
      while (d > cur && !prog.done.compare_exchange_weak(cur, d, std::memory_order_relaxed)) {}
    };
    const std::uint64_t solveUnits =
        std::max<std::uint64_t>(1, ma::fastSolveWorkUnits(static_cast<std::size_t>(tcount), static_cast<std::size_t>(scount), ma::fastTimingStageActive(opt, static_cast<std::size_t>(tcount))));
    const char* shownStage = nullptr;
    const auto tSolve0 = std::chrono::steady_clock::now();
    ma::FastSolveResult r;
    runOnHelper(solveCancel, [&]() {
      const char* st = prog.stage.load(std::memory_order_relaxed);
      if (st != shownStage) {
        shownStage = st;
        if (const char* label = solveStageLabel(st)) progressMessage("%s", label);
      }
      const std::uint64_t d = std::min(prog.done.load(std::memory_order_relaxed), solveUnits);
      viewProgress(0.4 + 0.5 * static_cast<double>(d) / static_cast<double>(solveUnits));  // real cumulative units, ends at 0.9, never 100%
      return analysisStopped();
    }, [&]() { r = ma::fastSolve(ti, si, opt); });
    _solveSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - tSolve0).count();
    switch (r.status) {
      case ma::FastSolveResult::Status::Ok: break;
      case ma::FastSolveResult::Status::Cancelled: throw ma::Cancelled{};
      case ma::FastSolveResult::Status::Refused: throw mn::HostAcquireError("refused: " + r.message);
      default: throw mn::HostAcquireError(r.message.empty() ? std::string("the solver failed") : r.message);
    }
    if (!r.timing.empty() && static_cast<std::int64_t>(r.timing.size()) != tcount) throw mn::HostAcquireError("the solver returned incomplete timing data");
#ifdef SHIFTLOOM_NUKE_FOLLOW
    if (vj.maskUsed && _settings.analysisExplicit) {  // per-shot mask absence: the one helper shared with the E route (texts identical)
      std::vector<ma::perf::Shot> shots;
      for (std::size_t j = 0; j < r.targetShots.size(); ++j) {
        const auto& t = r.targetShots[j];
        const auto& sh = r.sourceShots.at(j);
        shots.push_back({t.begin, t.end, sh.begin, sh.end});
      }
      if (shots.empty()) shots.push_back({0, static_cast<std::uint32_t>(tcount), 0, static_cast<std::uint32_t>(scount)});
      const ma::perf::MaskAbsence absence = ma::perf::decideMaskAbsence(shots, vj.maskAbsentRows);
      if (!absence.refusal.empty()) throw mn::HostAcquireError(absence.refusal);
      if (!absence.warning.empty()) _notices.push_back(absence.warning);
    }
#endif
    vj.result = std::move(r);
    vj.targetMask = std::vector<std::uint8_t>();
    vj.targetQ = std::vector<std::uint8_t>();
    vj.sourceQ = std::vector<std::uint8_t>();
    viewProgress(0.9);
  }

#ifdef SHIFTLOOM_NUKE_FOLLOW
  // Manual matches (Target:Source tokens) as engine anchors, parsed before the solve. Same wording as the post-solve parse.
  std::vector<ma::perf::Anchor> parsePairs() const {
    std::vector<ma::perf::Anchor> anchors;
    std::istringstream matches(_runPairs);
    std::string token;
    while (matches >> token) {
      std::istringstream pair(token);
      std::int64_t target, source;
      char separator;
      if (!(pair >> target >> separator >> source) || separator != ':' || !pair.eof())
        throw mn::HostAcquireError("Use Target:Source for each manual match");
      anchors.push_back({target, source});
    }
    return anchors;
  }

  // E route (plan C3): General / People / Custom Mask on the evaluated Target, Source and mask inputs through perf::analyse.
  // The canvas is the Target format; Source and mask sit at the shared Nuke origin (top-down offset Ht - H). The reader's
  // pictures are already cropped to each row's data window, so the per-row clip is carried by the picture itself.
  void solveEvaluated(int view, mn::HostFrameAcquirer& acq, ViewJob& vj, const mn::HostFrameAcquirer::Probe& tp,
                      const mn::HostFrameAcquirer::Probe& sp) {
    vj.evaluated = true;
    vj.maskWired = acq.maskConnected();
    ma::perf::Settings settings = _settings;
    settings.matchMask = vj.maskWired;
    applyAnalysisMode(settings);
    // Legacy exception D3(b): a derived Custom Mask whose mask has no alpha stays unguided, with no refusal.
    if (vj.maskWired && !settings.analysisExplicit && settings.analysis == ma::perf::AnalysisMode::CustomMask &&
        settings.maskChannel == ma::perf::MaskChannel::Alpha && !acq.probeMask(vj.targetRange.first, view).hasAlpha) {
      settings.matchMask = false;
      applyAnalysisMode(settings);
    }
    const bool customMask = settings.analysis == ma::perf::AnalysisMode::CustomMask && settings.matchMask;
    vj.maskUsed = customMask;
    vj.maskChannel = settings.maskChannel;
    if (customMask && !acq.probeMask(vj.targetRange.first, view).haveHash)
      throw mn::HostAcquireError("the Match mask has no meaningful hash; nothing was analysed");
    settings.performance.anchors = parsePairs();

    ma::perf::Request req;
    req.settings = settings;
    const ma::perf::Rate rate{_fps.num, _fps.den};
    const auto fill = [&](ma::perf::Timeline& t, const mn::HostRange& range, const mn::HostFrameAcquirer::Probe& p, std::uint64_t id) {
      t.start = range.first;
      t.formatWidth = static_cast<std::uint32_t>(p.width);
      t.formatHeight = static_cast<std::uint32_t>(p.height);
      t.fps = rate;
      t.rows.reserve(static_cast<std::size_t>(range.count()));
      for (std::int64_t i = 0; i < range.count(); ++i)
        t.rows.push_back({ma::perf::SampleKind::Native, i, rate, id, {}});
    };
    fill(req.target, vj.targetRange, tp, 1);
    fill(req.source, vj.sourceRange, sp, 2);

    ma::perf::AnalysisCanvas& canvas = req.canvas;
    canvas.width = static_cast<std::uint32_t>(tp.width);
    canvas.height = static_cast<std::uint32_t>(tp.height);
    canvas.par = {tp.par.num, tp.par.den};
    canvas.tick = {_fps.den, _fps.num};  // one script frame
    canvas.origin = ma::perf::kCanvasOriginNuke;
    const std::size_t rows = req.target.rows.size();
    const ma::perf::Placement identity = ma::perf::identityPlacement();
    ma::perf::Placement source = identity;
    source.m.ty = static_cast<double>(tp.height - sp.height);  // shared bottom-left origin: top-down offset Ht - H
    canvas.target.assign(rows, identity);
    canvas.source.assign(rows, source);
    canvas.sourceNominal.assign(ma::perf::legacyDonors(req.source).frames.size(), source);
    if (customMask) {
      for (std::int64_t f = vj.targetRange.first; f <= vj.targetRange.last; ++f) {
        if (analysisStopped()) throw ma::Cancelled{};
        const auto mp = acq.probeMask(f, view);  // graph only: the mask keeps its own format
        if (!mp.haveHash) throw mn::HostAcquireError("the Match mask has no meaningful hash; nothing was analysed");
        ma::perf::Placement m = identity;
        m.m.ty = static_cast<double>(tp.height - mp.height);
        canvas.mask.push_back(m);
      }
    }
    if (settings.analysis == ma::perf::AnalysisMode::People)
      req.pose = mn::poseProvision(mn::storageFolder(owner(), false));
    req.expectedOpenCvDir = mn::loadedModuleDirectory();
    req.fastBudgetBytes = analysisAllowance();

    mn::EvaluatedReader reader(acq, view, _fps, vj.targetRange, vj.sourceRange, settings.maskChannel);
    ma::perf::Hooks hooks;
    hooks.reader = &reader;
    hooks.identity = &reader;
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
    if (settings.performance.sampling != ma::perf::Sampling::Whole) {
      req.sampleFast = true;
      vj.eSamples = mn::makeSampleFiles(mn::storageFolder(owner(), true));
      hooks.slots = vj.eSamples.get();
      hooks.rife = mn::siblingRifeFactory();
    }
#endif
    std::atomic<bool> stop{false};
    std::atomic<float> fraction{0};
    std::atomic<int> stage{-1};
    hooks.cancelled = [&] { return stop.load(); };
    hooks.progress = [&](ma::perf::Stage s, float f) {
      fraction.store(f);
      stage.store(static_cast<int>(s));
    };
    int shown = -1;
    hooks.callerCheckpoint = [&] {
      if (analysisStopped()) stop.store(true);
      const int now = stage.load();
      if (now != shown) {
        shown = now;
        progressMessage(now == static_cast<int>(ma::perf::Stage::Solving) ? "Fast timing and interpolation" : "Reading frames");
      }
      viewProgress(0.9 * fraction.load());
    };
    hooks.notice = [this](const std::string& text) { _notices.push_back(text); };

    // ---- timing key and reuse (R4 C4, corrections D5) ----------------------------------------------------------------------
    // The key inputs are the per-row Target and donor evidence (graph hash + frame digest, from the reader) and, for a used mask,
    // its per-row post-channel digest. A saved v2 E record of the same view whose key matches and whose engine alone changed
    // (inside a reuse group) is restaged; nothing else is reused. Nuke Face/Lips never reaches this route (D5).
    const auto idText = [](std::uint64_t hash, const ma::Digest& digest) {
      char h[17];
      std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(hash));
      return std::string(h) + ":" + ma::toHex(digest);
    };
    const auto gatherKeyInputs = [&](ma::perf::TimingKeyInputs& in) {
      in = ma::perf::TimingKeyInputs();
      for (const auto& entry : reader.frames(true)) in.targetRowDigests.push_back(idText(entry.second.local.hash, entry.second.digest));
      for (const auto& entry : reader.frames(false)) in.donorDigests.push_back(idText(entry.second.local.hash, entry.second.digest));
      if (vj.maskUsed)
        for (const auto& entry : reader.masks())
          in.legacyMaskDigests.push_back(idText(entry.second.hash, entry.second.alphaDigest) + ":" + std::to_string(entry.second.width) + "x" +
                                         std::to_string(entry.second.height));
      in.colourIdentity = _color.identity;
      in.view = std::to_string(view);
      return in.targetRowDigests.size() == req.target.rows.size() && in.donorDigests.size() == req.source.rows.size() &&
             (!vj.maskUsed || in.legacyMaskDigests.size() == req.target.rows.size());
    };
    bool keyed = false;  // req.timingKeyInputs is filled (analyse then stores the right key)
    bool reused = false;
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
    const auto asked = settings.performance.sampling;
    if (asked != ma::perf::Sampling::Whole && vj.eSamples && !_runRecipe.empty() &&
        settings.analysis != ma::perf::AnalysisMode::Face && settings.analysis != ma::perf::AnalysisMode::Lips) {
      std::string why;
      ma::perf::Analysis saved;
      const auto state = mn::loadRecord(_runRecipe, why);
      const auto found = state ? state->views.find(view) : std::map<int, mn::ViewRecord>::const_iterator();
      const auto sameAnchors = [&](const std::vector<ma::perf::Anchor>& x, std::vector<ma::perf::Anchor> y) {
        std::vector<ma::perf::Anchor> z = x;
        const auto order = [](const ma::perf::Anchor& l, const ma::perf::Anchor& r) {
          return l.target != r.target ? l.target < r.target : l.source < r.source;
        };
        const auto same = [](const ma::perf::Anchor& l, const ma::perf::Anchor& r) { return l.target == r.target && l.source == r.source; };
        std::sort(z.begin(), z.end(), order);
        z.erase(std::unique(z.begin(), z.end(), same), z.end());
        std::sort(y.begin(), y.end(), order);
        y.erase(std::unique(y.begin(), y.end(), same), y.end());
        return z.size() == y.size() && std::equal(z.begin(), z.end(), y.begin(), same);
      };
      // Pins steer Fast timing here (settings.performance.anchors apply before refine) but are not part of the Fast key, so a
      // changed or removed manual match is a fresh solve.
      if (state && found != state->views.end() && mn::savedFastAnalysis(found->second, saved) && saved.sampled && saved.recordVersion == 2 &&
          !saved.timingKeySha256.empty() && saved.recipes.size() == req.target.rows.size() &&
          sameAnchors(saved.settings.performance.anchors, settings.performance.anchors)) {
        progressMessage("Checking the saved timing");
        ma::perf::Picture picture;
        std::string readError;
        const std::int64_t reads = vj.targetRange.count() + vj.sourceRange.count() + (vj.maskUsed ? vj.targetRange.count() : 0);
        std::int64_t done = 0;
        const auto touch = [&](ma::perf::Role role, std::int64_t frame) {
          if (analysisStopped()) throw ma::Cancelled{};
          if (!reader.read(role, frame, picture, readError) || !reader.record(role, frame, picture, readError))
            throw mn::HostAcquireError(readError.empty() ? std::string("an input could not be read") : readError);
          viewProgress(0.4 * static_cast<double>(++done) / static_cast<double>(reads));
        };
        for (std::int64_t f = vj.sourceRange.first; f <= vj.sourceRange.last; ++f) touch(ma::perf::Role::Source, f);
        for (std::int64_t f = vj.targetRange.first; f <= vj.targetRange.last; ++f) touch(ma::perf::Role::Target, f);
        if (vj.maskUsed)
          for (std::int64_t f = vj.targetRange.first; f <= vj.targetRange.last; ++f) touch(ma::perf::Role::Mask, f);
        picture = ma::perf::Picture();
        ma::perf::DonorTable coverage;
        bool haveCoverage = true;
        try {
          coverage = ma::perf::performanceTable(req.source);
        } catch (const ma::perf::Error&) {
          haveCoverage = false;
        }
        if (haveCoverage && gatherKeyInputs(req.timingKeyInputs)) {
          keyed = true;
          // The current key: the saved record with every key-relevant field replaced by this run's reread values. The mask rows and
          // mask binding come from the saved record; a changed mask shows in legacyMaskDigests.
          ma::perf::Analysis current = saved;
          current.settings = settings;
          current.canvas = req.canvas;
          current.targetStart = req.target.start;
          current.targetFps = req.target.fps;
          current.sourceRate = coverage.rate;
          current.targetWidth = req.target.formatWidth;
          current.targetHeight = req.target.formatHeight;
          current.sourceWidth = req.source.formatWidth;
          current.sourceHeight = req.source.formatHeight;
          current.donorFrames = coverage.frames;
          current.donorNative = coverage.native;
          current.timingRevision = 1;
          if (settings.analysis == ma::perf::AnalysisMode::People) current.poseModelSha256 = ma::perf::poseModelSha256();
          else current.poseModelSha256.clear();
          const std::string key = ma::perf::timingKey(current, req.timingKeyInputs);
          if (ma::perf::canReuseTiming(saved, key, asked, true)) {
            progressMessage("Reusing the saved timing");
            std::atomic<bool> restageStop{false};
            std::atomic<float> restageFraction{0};
            const auto caller = std::this_thread::get_id();
            const ma::perf::CancelFn cancelRestage = [&] {  // polls the host on this thread only, as analyse does
              if (std::this_thread::get_id() == caller && !restageStop.load() && analysisStopped()) restageStop.store(true);
              return restageStop.load();
            };
            ma::perf::Inputs staged;
            staged.coverage = std::move(coverage);
            const auto t1 = std::chrono::steady_clock::now();
            try {
              ma::perf::SamplesData samples =
                  ma::perf::restage(staged, saved, ma::perf::sampleBackend(asked), hooks.rife, reader, reader, *hooks.slots, cancelRestage,
                                    [&](float f) {
                                      restageFraction.store(f);
                                      if (std::this_thread::get_id() == caller) viewProgress(0.4 + 0.5 * static_cast<double>(f));
                                    });
              vj.eResult = std::move(saved);
              vj.eResult.settings.performance.sampling = asked;
              vj.eResult.samples = std::move(samples);
              vj.eResult.sampled = true;
              reused = true;
            } catch (const ma::perf::WorkerExitUnconfirmed& e) {
              _workerUnsettled = true;
              throw mn::UnsettledWorker(e.what());
            } catch (const ma::perf::Error& e) {
              if (e.status == ma::perf::Status::Cancelled) throw ma::Cancelled{};
              throw mn::HostAcquireError(e.what());
            }
            _solveSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
            if (analysisStopped()) throw ma::Cancelled{};
            if (reader.receiptPending()) throw mn::HostAcquireError("The analysis did not finish recording an input.");
            vj.eReused = true;
          }
        }
      }
    }
#endif
    if (!reused) {
      ma::perf::Failure failure;
      const auto t0 = std::chrono::steady_clock::now();
      const auto status = ma::perf::analyse(req, hooks, vj.eResult, failure);
      _solveSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      if (failure.workerExitUnconfirmed) {
        _workerUnsettled = true;
        throw mn::UnsettledWorker(failure.message);
      }
      if (status == ma::perf::Status::Cancelled || (status == ma::perf::Status::Ok && analysisStopped())) throw ma::Cancelled{};
      if (status != ma::perf::Status::Ok) throw mn::HostAcquireError(failure.message.empty() ? std::string("the analysis failed") : failure.message);
      if (reader.receiptPending()) throw mn::HostAcquireError("The analysis did not finish recording an input.");
      // Without a reuse candidate no pre-read happened: store the key from the evidence the analysis itself recorded.
      if (!keyed && vj.eResult.recordVersion == 2) {
        ma::perf::TimingKeyInputs inputs;
        if (gatherKeyInputs(inputs)) vj.eResult.timingKeySha256 = ma::perf::timingKey(vj.eResult, inputs);
      }
    }

    // Evidence for the publication recheck (same shape as the N capture).
    vj.target = reader.capture(true);
    vj.source = reader.capture(false);
    for (const auto& entry : reader.frames(true)) vj.targetMeta.push_back(entry.second.meta);
    for (const auto& entry : reader.frames(false)) vj.sourceMeta.push_back(entry.second.meta);
    for (const auto& entry : reader.masks()) {
      vj.maskFrameIds.push_back(entry.first);
      vj.maskFrames.push_back(entry.second);
    }
    viewProgress(0.9);
  }
#endif

  // Stage a verified record for endExecuting. Never mutate the DAG from execute().
  void stageRecord() {
    progressMessage("Checking inputs before publishing");
    if (analysisStopped()) throw ma::Cancelled{};
    mn::HostFrameAcquirer fresh(this, [this]() { return analysisStopped(); }, captureLayout());
#ifdef SHIFTLOOM_NUKE_FOLLOW
    if (_movieCapture) _clip.inspect(fresh);
#endif
    std::vector<mn::ViewRecord> records;
    std::uint64_t total = 0, done = 0;
    for (const auto& entry : _views) {
      const auto& v = entry.second;
      total += v.target.frames.size() + v.source.frames.size() + v.maskFrames.size();
    }
    const auto checkedFrame = [&]() { emitFraction(0.65 + 0.34 * ++done / total); };
    for (auto& kv : _views) {
      ViewJob& vj = kv.second;
      const auto tW0 = std::chrono::steady_clock::now();
      auto check = [&](bool isTarget, int opInput, const mn::HostRange& range, const mn::HostRoleCapture& cap, const std::vector<ma::FrameMeta>& metas) {
        if (cap.local.size() != cap.frames.size() || metas.size() != cap.frames.size() || cap.frameIdentity.size() != cap.frames.size() ||
            static_cast<std::int64_t>(cap.frames.size()) != range.count())
          throw mn::HostAcquireError(std::string("the ") + (isTarget ? "Target" : "Source") + " capture is incomplete; nothing was published");
        for (std::size_t i = 0; i < cap.frames.size(); ++i)
          if (cap.frames[i] != range.first + static_cast<std::int64_t>(i))
            throw mn::HostAcquireError(std::string("the ") + (isTarget ? "Target" : "Source") + " capture is out of order; nothing was published");
        for (std::size_t i = 0; i < cap.frames.size(); ++i) {
          mn::HostFrameRequest req;
          req.isTarget = isTarget;
          req.opInput = opInput;
          req.frame = cap.frames[i];
          req.view = vj.view;
          req.timing = mn::makeTiming(range, req.frame, _fps);
          if (fresh.verifyFrame(req, metas[i], cap.local[i], cap.frameIdentity[i]))
            ++_repFrames[isTarget ? 0 : 1];
          checkedFrame();
        }
      };
      check(true, 0, vj.targetRange, vj.target, vj.targetMeta);
      check(false, 1, vj.sourceRange, vj.source, vj.sourceMeta);
      if (fresh.maskConnected() != vj.maskWired) throw mn::HostAcquireError("The Match mask connection changed during analysis.");
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (vj.evaluated) {
        // E: the mask rows the analysis read, rechecked per Target frame in the post-channel digest, one row of scratch each.
        if (vj.maskUsed) {
          std::vector<float> scratch;
          for (std::size_t i = 0; i < vj.maskFrames.size(); ++i) {
            const auto& saved = vj.maskFrames[i];
            const auto mf = fresh.acquireMaskNative(vj.maskFrameIds[i], vj.view, scratch, vj.maskChannel, true);
            if (!mf.haveHash || mf.hash != saved.hash || mf.hasAlpha != saved.hasAlpha || mf.width != saved.width ||
                mf.height != saved.height || mf.alphaDigest != saved.alphaDigest)
              throw mn::HostAcquireError("The Match mask changed at Target frame " + std::to_string(vj.maskFrameIds[i]) + " during analysis.");
            checkedFrame();
          }
        }
      } else
#endif
      if (vj.maskUsed) {
        if (vj.maskFrames.size() != vj.target.frames.size()) throw mn::HostAcquireError("The Match mask capture is incomplete.");
        std::vector<float> row;
        for (std::size_t i = 0; i < vj.target.frames.size(); ++i) {
          const auto& saved = vj.maskFrames[i];
          if (saved.width <= 0 || ma::checkedMul(saved.width, sizeof(float)) > analysisAllowance())
            throw mn::HostAcquireError("Insufficient memory to recheck the Match mask.");
          if (row.capacity() < static_cast<std::size_t>(saved.width)) {
            std::vector<float>().swap(row);
            row.reserve(saved.width);
          }
#ifdef SHIFTLOOM_NUKE_FOLLOW
          if (_movieCapture) _clip.budget();
#endif
          const auto mf = fresh.acquireMask(vj.targetMeta[i], vj.target.frames[i], vj.view, row, vj.maskFloats, nullptr, false,
                                           _movieCapture ? ma::perf::MaskChannel::Alpha : runChannel());
          if (!mf.haveHash || mf.hash != saved.hash || mf.hasAlpha != saved.hasAlpha ||
              mf.width != saved.width || mf.height != saved.height || mf.alphaDigest != saved.alphaDigest)
            throw mn::HostAcquireError("The Match mask changed at Target frame " + std::to_string(vj.target.frames[i]) + " during analysis.");
          checkedFrame();
        }
      }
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
      vr.targetDigest = vj.target.frameIdentity;
      vr.sourceDigest = vj.source.frameIdentity;
      vr.result = std::move(vj.result);
      bool evaluated = false;
#ifdef SHIFTLOOM_NUKE_FOLLOW
      evaluated = vj.evaluated;
      if (_movieCapture) {
        _clip.budget();
        vr.followRecord=std::move(_clip.record);
        mn::restoreFollow(vr,_fps);
      }
#endif
      std::istringstream matches(_runPairs);
      std::string token;
      while (matches >> token) {
        std::istringstream pair(token);
        std::int64_t target, source;
        char separator;
        if (!(pair >> target >> separator >> source) || separator != ':' || !pair.eof())
          throw mn::HostAcquireError("Use Target:Source for each manual match");
        bool ok = false;
#ifdef SHIFTLOOM_NUKE_FOLLOW
        if (evaluated) {
          // E: the pins were applied before the solve (settings.performance.anchors). Verify the result kept each one: its row
          // is a Direct copy of that donor. N and movie records keep the post-solve vr.pin below.
          const auto& a = vj.eResult;
          const std::int64_t row = target - vj.targetRange.first;
          if (row >= 0 && static_cast<std::size_t>(row) < a.recipes.size()) {
            const auto& r = a.recipes[static_cast<std::size_t>(row)];
            ok = r.targetFrame == target && r.method == 0 && r.donorIndex[0] < a.donorFrames.size() &&
                 a.donorFrames[r.donorIndex[0]] == source;
          }
        } else
#endif
          ok = vr.pin(target, source);
        if (!ok)
          throw mn::HostAcquireError("Check manual match " + token + " for a duplicate Target, out-of-range frame or cut");
      }
#ifdef SHIFTLOOM_NUKE_FOLLOW
      if (evaluated) {
        // E: one record per view. The envelope is written, then restored from its own text, so the published record is exactly what
        // playback will parse (the round trip below checks it again). The proofs are the per-frame hashes and digests of this view.
        vr.followRecord = mn::evaluatedFastRecord(vr, vj.eResult, vj.eSamples ? vj.eSamples->destination() : std::string());
        mn::restoreFast(vr, _fps);
        const std::string prefix = _views.size() > 1 ? vj.viewName + ": " : std::string();
        if (vj.eReused) _notices.push_back(prefix + "Timing reused");
        if (!vj.eResult.timingKeySha256.empty())
          _notices.push_back(prefix + "key " + vj.eResult.timingKeySha256.substr(0, 12));
        for (const std::string& line : ma::perf::formatRefineReports(vj.eResult))
          std::fprintf(stderr, "%s%s key=%s\n", prefix.c_str(), line.c_str(), vj.eResult.timingKeySha256.substr(0, 12).c_str());
        if (vj.sourceFormat[0] != vj.targetFormat[0] || vj.sourceFormat[1] != vj.targetFormat[1])
          _notices.push_back(prefix + "the result keeps the Source format " + std::to_string(vj.sourceFormat[0]) + " x " +
                             std::to_string(vj.sourceFormat[1]));
      }
#endif
      records.push_back(std::move(vr));
    }
    if (analysisStopped()) throw ma::Cancelled{};
    const auto tE0 = std::chrono::steady_clock::now();
    std::string text = mn::encodeRecord(_color.color, _color.identity, _fps, records);
    // Round trip before writing: the text must parse and match the live policy, otherwise nothing is published.
    std::string why;
    const std::shared_ptr<const mn::RecordState> checked = mn::loadRecord(text, why);
    if (!checked) throw mn::HostAcquireError("the new record failed its own check: " + why);

    std::string msg = mn::describeRecord(*checked) + wholeFramesNote(*checked) + "; detect cuts " + (_runDetectCuts ? "on" : "off") +
                      "; Keep whole Source frames " + (_runWholeFrames ? "on" : "off") + " for this Analyze";
    if (analysisStopped()) throw ma::Cancelled{};
#ifdef SHIFTLOOM_NUKE_FOLLOW
    if (_movieCapture && _clip.samples) _clip.samples->publish();
    for (auto& entry : _views)
      if (entry.second.eSamples) entry.second.eSamples->publish();
#endif
    _readyText = std::move(text);
    _encodeSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - tE0).count();
    for (const std::string& notice : _notices) msg += "; " + notice;
    if (_repFrames[0] + _repFrames[1] != 0)
      msg += "; " + std::to_string(_repFrames[0] + _repFrames[1]) + " representative frame(s) verified by pixels";
    _outcome = msg + "; colour: Nuke linear only";
    emitFraction(1.0);
  }

  bool _movieCapture=false, _evaluated=false, _workerUnsettled=false;
  std::string _runRecipe;  // E only: the saved record text at beginExecuting (timing reuse)
  std::vector<std::string> _notices;  // user-visible warnings of a successful analysis, appended to the status line
#ifdef SHIFTLOOM_NUKE_FOLLOW
  int _engine=0;
  bool _follow=false, _hold=false;
  int _priority=0, _holdFrame=1;
  int _analysisChoice=0, _maskChannel=0;  // knob indices: 0 Use saved settings, 1 General .. 5 Custom Mask; 0 Alpha, 1 Luma
  bool _analysisSet=false;                // saved knob "analysis_set": true after a deliberate analysis choice
  int _lastExplicit=0;                    // saved knob "analysis_last": last explicit analysis index (1..5), restores the mode when Use saved settings is chosen
  int _runAnalysis=0, _runMaskChannel=0;  // snapshot taken at beginExecuting
  mn::FollowCapture _clip;
  ma::perf::Settings _settings;
#endif
  std::string _status = "Connect Target and Source, then click Analyze.";
  std::string _panelRows;
  std::string _recipe, _pairs, _runPairs;
  int _rangeMode = 1, _rangeStart = 1, _rangeEnd = 100;
  bool _detectCuts = false;     // saved knob; Nuke default is one single shot
  bool _runDetectCuts = false;  // snapshot taken at beginExecuting
  bool _wholeFrames = false;     // saved knob "whole_frames": every Target frame becomes one whole Source frame
  bool _runWholeFrames = false;  // snapshot taken at beginExecuting
  const std::shared_ptr<std::atomic<std::uint64_t>> _lifetime = std::make_shared<std::atomic<std::uint64_t>>(0);
  std::shared_ptr<std::atomic<std::uint64_t>> _runLifetime;
  std::uint64_t _runGeneration = 0;
  std::atomic<bool> _started{false};
  std::atomic<unsigned> _percent{0};
  std::size_t _viewCount = 1, _viewIndex = 0;
  mutable std::atomic<bool> _analyzing{false};
  mn::HostTimers _timers;
  double _solveSeconds = 0, _witnessSeconds = 0, _encodeSeconds = 0;
  unsigned _repFrames[2] = {0, 0};
  bool _summaryDone = true;
  bool _ended = false;  // Terminal until the next beginExecuting().
  double _lastFraction = 0.0;
  std::map<int, ViewJob> _views;
  std::vector<float> _frameBuffer;
  mn::AnalysisColorBinding _color;
  mn::JobScript _script;
  AnalysisRevision _revision{};
  std::string _readyText, _outcome, _startError;
  ma::Rational _fps{0, 1};
  std::atomic<bool> _errorReported{false};
  bool _directRows = false;
  StatePtr _state;
  std::string _stateWhy;
};



}  // namespace

static Op* MotionAlignCreate(Node* node) { return new MotionAlignNuke(node); }
const Op::Description MotionAlignDescription(CLASS, MotionAlignCreate);

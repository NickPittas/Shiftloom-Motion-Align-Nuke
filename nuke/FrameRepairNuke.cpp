// Private Analyse node. Nuke owns scheduling and image delivery. Only the
// pending frame list is editable here, and Analyse never renders a repair.
#include "engine/NativeInput.h"
#include "nuke/NativeJob.h"
#include "nuke/RepairSource.h"
#include <DDImage/Enumeration_KnobI.h>
#include <DDImage/Executable.h>
#include <DDImage/Knobs.h>
#include <climits>
#include <cmath>
#include <cstring>

namespace {
using namespace DD::Image;
namespace mn = shiftloom::ma::nuke;
namespace ma = shiftloom::ma;
namespace fr = shiftloom::fr;
constexpr auto kClass = "ShiftloomFrameRepairNDK";
constexpr std::size_t kMaxText = 65536;
constexpr std::size_t kMaxFrames = 4096;

struct Capture {
  std::uint64_t topology{}, upstream{}, framesVersion{}, engineVersion{};
  std::string frames, color;
  ma::Rational fps{};
  fr::Engine engine{};
  int view{};

  bool matches(const Capture &other) const {
    return view == other.view && topology == other.topology && upstream == other.upstream &&
           framesVersion == other.framesVersion && engineVersion == other.engineVersion && frames == other.frames &&
           color == other.color && engine == other.engine && fps.num == other.fps.num && fps.den == other.fps.den;
  }
};

class FrameRepair final : public Iop, public Executable, private fr::Job {
  using Epoch = std::shared_ptr<std::atomic<std::uint64_t>>;
  const Epoch lifetime_ = std::make_shared<std::atomic<std::uint64_t>>(0);
  Epoch attempt_;
  std::uint64_t generation_{};
  Capture capture_;
  std::atomic<bool> active_{false}, started_{false};
  std::atomic<unsigned> percent_{0};
  std::string candidate_, message_;
  bool ready_ = false;
  const char *frames_ = nullptr;
  int engine_ = 0;
  std::string status_ = "Connect Source, choose an engine and click Analyse.";

  bool attached() const { return attempt_ && attempt_->load() == generation_; }
  bool cancelled() override { return !attached() || aborted(); }

  void progress(const char *stage, std::size_t done, std::size_t total) override {
    if (cancelled())
      throw ma::Cancelled{};
    if (!total || done > total)
      throw mn::HostAcquireError("Invalid frame progress.");
    percent_ = static_cast<unsigned>(std::strcmp(stage, "verifying") == 0 ? 65 + 34 * done / total : 65 * done / total);
  }

  Capture snapshot() {
    if (!attached())
      throw mn::HostAcquireError("Source detached.");
    auto *node = firstOp();
    if (!node || !node->node_input(0, Op::OUTPUT_OP))
      throw mn::HostAcquireError("Connect Source before analysing.");
    auto *source = node->node_input(0, Op::ANY_CONTEXT);
    auto *list = node->knob("frames");
    auto *choice = node->knob("engine");
    if (!source || !list || !choice || !choice->enumerationKnob() || !DD::Image::root_real_fps)
      throw mn::HostAcquireError("Cannot read the Source, frame rate or controls.");
    Capture s;
    s.view = requestedView();
    s.topology = node->nodeTopologyHash().value();
    s.upstream = source->editVersionHash().value();
    s.framesVersion = list->editVersionHash().value();
    s.engineVersion = choice->editVersionHash().value();
    const auto *text = list->get_text(&outputContext());
    if (text && std::strlen(text) > kMaxText)
      throw mn::HostAcquireError("Frames exceeds 64 KiB.");
    s.frames = text ? text : "";
    const int selected = choice->enumerationKnob()->getSelectedItemIndex();
    if (selected < 0 || selected > 2)
      throw mn::HostAcquireError("Select a supported detection engine.");
    s.engine = static_cast<fr::Engine>(selected);
    s.fps = mn::hostFpsRational(DD::Image::root_real_fps());
    mn::AnalysisColorBinding binding;
    std::string why;
    if (!mn::readRootColorBinding(this, binding, why))
      throw mn::HostAcquireError(why);
    s.color = binding.identity;
    return s;
  }

  int requestedView() {
    auto viewsRequested = viewsToExecute();
    if (viewsRequested.empty())
      viewsRequested = views();
    if (viewsRequested.empty())
      viewsRequested.insert(outputContext().view());
    if (viewsRequested.size() != 1)
      throw mn::HostAcquireError("Analyse one view at a time.");
    return *viewsRequested.begin();
  }

  void analyse() {
    if (requestedView() != capture_.view)
      throw mn::HostAcquireError("Requested view changed. Analyse again.");
    const auto frame = outputContext().frame();
    if (!std::isfinite(frame) || frame != std::floor(frame) || frame < INT_MIN || frame > INT_MAX)
      throw mn::HostAcquireError("Analyse requires an integral first frame.");
    const auto first = static_cast<int>(frame);
    mn::RepairSource source(this, capture_.view, first, capture_.fps, capture_.upstream, *this);
    const auto old = fr::parseFrames(capture_.frames, first, source.count(), kMaxFrames);
    const auto result = fr::analyse(source, *this, {capture_.engine, 480}, source.budget());
    if (result.count != source.count() || result.automatic.size() > result.duplicates.size())
      throw mn::HostAcquireError("Inconsistent detector result.");
    std::vector<bool> expected(source.count());
    for (auto i : old.ordinals)
      expected.at(i) = true;
    std::size_t added = 0;
    auto merged = capture_.frames;
    for (auto i : result.automatic) {
      if (expected.at(i))
        continue;
      expected[i] = true;
      if (!merged.empty())
        merged += ',';
      merged += std::to_string(static_cast<std::int64_t>(first) + static_cast<std::int64_t>(i));
      if (merged.size() > kMaxText)
        throw mn::HostAcquireError("Merged Frames exceeds 64 KiB.");
      ++added;
    }
    const auto checked = fr::parseFrames(merged, first, source.count(), kMaxFrames);
    if (checked.ordinals.size() != old.ordinals.size() + added || checked.outOfRange.size() != old.outOfRange.size() ||
        !std::equal(old.outOfRange.begin(), old.outOfRange.end(), checked.outOfRange.begin(),
                    [](auto a, auto b) { return a.first == b.first && a.last == b.last; }))
      throw mn::HostAcquireError("Cannot preserve the existing Frames list.");
    for (auto i : checked.ordinals)
      if (!expected.at(i))
        throw mn::HostAcquireError("Unexpected frame in detection result.");
    source.verify();
    if (cancelled())
      throw ma::Cancelled{};
    message_ = std::to_string(result.duplicates.size()) + " detected, " + std::to_string(result.automatic.size()) +
               " automatic, " + std::to_string(added) + " added, " +
               std::to_string(result.duplicates.size() - result.automatic.size()) + " withheld.";
    if (added)
      candidate_ = std::move(merged);
    ready_ = true;
  }

public:
  explicit FrameRepair(Node *node) : Iop(node), Executable(this) {}
  const char *Class() const override { return kClass; }
  const char *node_help() const override {
    return "Find exact repeats on the evaluated Source. This private Analyse build passes Source through unchanged.";
  }
  int minimum_inputs() const override { return 1; }
  int maximum_inputs() const override { return 1; }
  const char *input_label(int, char *) const override { return "Source"; }
  void _validate(bool) override {
    copy_info();
    set_out_channels(Mask_None);
  }
  void engine(int y, int x, int r, ChannelMask channels, Row &out) override { input0().get(y, x, r, channels, out); }
  void detach() override {
    lifetime_->fetch_add(1);
    Iop::detach();
  }
  void knobs(Knob_Callback f) override {
    Tab_knob(f, "Frame Repair");
    String_knob(f, &status_, "status", "Status");
    SetFlags(f, Knob::OUTPUT_ONLY | Knob::READ_ONLY);
    Tooltip(f, "Detected counts exact repeats. Automatic counts frames eligible for this engine. Added excludes "
               "existing requests. Withheld repeats need review.");
    static const char *const engines[] = {"FFmpeg", "RIFE CPU", "RIFE CUDA", nullptr};
    Enumeration_knob(f, &engine_, engines, "engine", "Engine");
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Select the intended repair engine before Analyse. This controls which runs qualify. Analyse does not "
               "start inference or repair images.");
    PyScript_knob(f,
                  "node = nuke.thisNode()\nsrc = node.input(0)\nif src is None:\n    node['status'].setValue('Connect "
                  "Source before analysing.')\nelse:\n    nuke.execute(node, src.firstFrame(), src.firstFrame(), 1)\n",
                  "analyse", "Analyse");
    SetFlags(f, Knob::STARTLINE);
    Tooltip(f, "Scan the complete Source range and add eligible missing frames to Frames in one edit. Use Cancel in "
               "Progress to leave the list unchanged. This private build supports one view and up to 4096 frames.");
    Multiline_String_knob(f, &frames_, "frames", "Frames", 3);
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER | Knob::STARTLINE);
    Tooltip(f, "Use displayed frame numbers or inclusive ranges separated by commas or spaces, for example 1002, "
               "1005-1008. Up to 4096 entries after expansion, counting overlaps. Analyse keeps your entries, "
               "including those outside Source.");
  }
  Executable *executable() override { return this; }
  bool isExecuteThreadSafe() const override { return true; }
  bool isWrite() const override { return false; }
  ExecMode execFrameMode() override { return WriteMany; }
  ExecMode execViewMode() override { return WriteAny; }
  unsigned getFrameProgress() const override { return percent_.load(); }
  std::string getFrameProgressMessage() const override {
    return percent_.load() < 65 ? "Detecting Source repeats" : "Checking Source before updating Frames";
  }

  void beginExecuting() override {
    Executable::beginExecuting();
    attempt_.reset();
    candidate_.clear();
    message_.clear();
    ready_ = false;
    started_ = false;
    percent_ = 0;
    try {
      if (Thread::OnMainThread() && firstOp()) {
        attempt_ = static_cast<FrameRepair *>(firstOp())->lifetime_;
        generation_ = attempt_->load();
        capture_ = snapshot();
      }
    } catch (const std::exception &e) {
      message_ = e.what();
    } catch (...) {
      message_ = "Cannot establish the analysis settings.";
    }
    active_ = true;
  }

  void execute() override {
    if (!active_.load() || started_.exchange(true) || !attached() || !message_.empty())
      return;
    try {
      if (Thread::OnMainThread())
        throw mn::HostAcquireError("Nuke scheduled Analyse on the UI thread. No frames read.");
      mn::CapturePermit permit;
      if (!permit)
        throw mn::HostAcquireError("Another Shiftloom analysis is running.");
      analyse();
    } catch (const ma::Cancelled &) {
      message_ = "Cancelled. Frames unchanged.";
    } catch (const std::exception &e) {
      message_ = e.what();
    } catch (...) {
      message_ = "Analyse failed. Frames unchanged.";
    }
  }

  void endExecuting() override {
    if (!active_.exchange(false))
      return;
    if (Thread::OnMainThread() && attached()) {
      try {
        if (cancelled())
          message_ = "Cancelled. Frames unchanged.";
        else if (!ready_) {
          if (message_.empty())
            message_ = "Incomplete analysis. Frames unchanged.";
        } else if (!capture_.matches(snapshot()))
          message_ = "Source or settings changed. Frames unchanged.";
        else if (attached() && !cancelled()) {
          if (!candidate_.empty()) {
            auto *list = firstOp()->knob("frames");
            if (!list)
              throw mn::HostAcquireError("Frames unavailable.");
            KnobUndoGroup undo(list);
            if (!list->set_text(candidate_.c_str()))
              throw mn::HostAcquireError("Nuke refused the Frames update.");
          }
          percent_ = 100;
        }
      } catch (const std::exception &e) {
        message_ = e.what();
      } catch (...) {
        message_ = "Unable to update Frames.";
      }
      if (attached()) {
        if (auto *status = firstOp()->knob("status"))
          status->set_text(message_.substr(0, 512).c_str());
      }
    }
    candidate_.clear();
    attempt_.reset();
    Executable::endExecuting();
  }
};

Op *createRepair(Node *node) { return new FrameRepair(node); }
const Op::Description repairDescription(kClass, createRepair);
} // namespace

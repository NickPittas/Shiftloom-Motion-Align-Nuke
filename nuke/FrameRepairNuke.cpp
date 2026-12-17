#include "engine/NativeInput.h"
#include "nuke/NativeJob.h"
#include "nuke/Storage.h"
#include "nuke/RepairSource.h"
#include <DDImage/Enumeration_KnobI.h>
#include <DDImage/Executable.h>
#include <DDImage/Knobs.h>
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
#include "nuke/RepairResults.h"
#include <DDImage/PlanarIop.h>
#endif
#include <algorithm>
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
  std::string folder, manifest;
  std::uint64_t folderEdit{}, manifestEdit{}, cutsEdit{};
  bool cuts = true;
  std::uint64_t topology{}, upstream{}, framesVersion{}, engineVersion{};
  std::string frames, color;
  ma::Rational fps{};
  fr::Engine engine{};
  int view{};

  bool matches(const Capture &other) const {
    return folder == other.folder && manifest == other.manifest && cuts == other.cuts &&
           folderEdit == other.folderEdit && manifestEdit == other.manifestEdit && cutsEdit == other.cutsEdit &&
           view == other.view && topology == other.topology && upstream == other.upstream &&
           framesVersion == other.framesVersion && engineVersion == other.engineVersion && frames == other.frames &&
           color == other.color && engine == other.engine && fps.num == other.fps.num && fps.den == other.fps.den;
  }
};

#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
using RepairBase = PlanarIop;
#else
using RepairBase = Iop;
#endif
class FrameRepair final : public RepairBase, public Executable, private fr::Job {
  using Epoch = std::shared_ptr<std::atomic<std::uint64_t>>;
  const Epoch lifetime_ = std::make_shared<std::atomic<std::uint64_t>>(0);
  Epoch attempt_;
  std::uint64_t generation_{};
  Capture capture_;
  struct Owner {
    std::atomic<bool> busy{false};
  };
  const std::shared_ptr<Owner> owner_ = std::make_shared<Owner>();
  struct Lease {
    std::shared_ptr<Owner> owner;
    void release() {
      if (owner) {
        owner->busy = false;
        owner.reset();
      }
    }
    ~Lease() { release(); }
  } lease_;
  mn::JobScript script_;
  std::atomic<bool> generating_{false};
  std::atomic<unsigned> overlap_{0};
  int command_ = 0;
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
  bool protect_ = true;
  std::string folder_, manifest_, jobFolder_;
  std::string fps_ = "[value root.fps]", management_ = "[value root.colorManagement]",
              working_ = "[value root.workingSpaceLUT]";
  ma::Rational linkedFps() const {
    if (management_ != "Nuke" || working_ != "linear")
      throw mn::HostAcquireError("Cannot establish Nuke linear project colour links.");
    size_t end = 0;
    double fps = std::stod(fps_, &end);
    if (end != fps_.size() || !std::isfinite(fps) || fps <= 0)
      throw mn::HostAcquireError("Invalid project fps link.");
    return mn::hostFpsRational(fps);
  }
#endif
  std::atomic<bool> active_{false}, started_{false};
  std::atomic<unsigned> percent_{0};
  std::string candidate_, message_;
  bool ready_ = false;
  const char *frames_ = nullptr;
  int engine_ = 0;
  std::string status_ = "Connect Source, choose an engine and click Analyse.";

  bool attached() const { return attempt_ && attempt_->load() == generation_; }
  bool cancelled() override { return !attached() || aborted() || DD::Image::Op::cancelled(); }

  void progress(const char *stage, std::size_t done, std::size_t total) override {
    if (cancelled())
      throw ma::Cancelled{};
    if (!total || done > total)
      throw mn::HostAcquireError("Invalid frame progress.");
    if (generating_) {
      unsigned start = 0, span = 40;
      if (!std::strcmp(stage, "interpolating")) {
        start = 40;
        span = 35;
      }
      if (!std::strcmp(stage, "verifying")) {
        start = 75;
        span = 24;
      }
      percent_ = static_cast<unsigned>(start + span * done / total);
      return;
    }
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
    if (selected < 0 || selected > 4)
      throw mn::HostAcquireError("Select a supported detection engine.");
    s.engine = static_cast<fr::Engine>(selected);
    s.fps = mn::hostFpsRational(DD::Image::root_real_fps());
    mn::AnalysisColorBinding binding;
    std::string why;
    if (!mn::readRootColorBinding(this, binding, why))
      throw mn::HostAcquireError(why);
    s.color = binding.identity;
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
    auto read = [&](const char *name, size_t limit, std::uint64_t &edit) {
      auto *k = node->knob(name);
      if (!k)
        throw mn::HostAcquireError("Missing repair controls.");
      edit = k->editVersionHash().value();
      const char *v = k->get_text(&outputContext());
      if (v && std::strlen(v) > limit)
        throw mn::HostAcquireError("Repair setting exceeds size limit.");
      return std::string(v ? v : "");
    };
    s.folder = read("resultsFolder", 4096, s.folderEdit);
    s.manifest = read("repairRecord", 8u << 20, s.manifestEdit);
    auto *cuts = node->knob("protectCuts");
    if (!cuts)
      throw mn::HostAcquireError("Missing cut protection.");
    s.cutsEdit = cuts->editVersionHash().value();
    s.cuts = cuts->get_value() != 0;
    if (generating_) {
      const auto linked = linkedFps();
      if (linked.num != s.fps.num || linked.den != s.fps.den)
        throw mn::HostAcquireError("Project frame rate link changed.");
    }
#endif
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
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
    if (generating_) {
      candidate_ = mn::generateRepairs(source, old, capture_.engine, capture_.cuts, jobFolder_, capture_.color,
                                       *this, message_);
      ready_ = !candidate_.empty();
      return;
    }
#endif
    auto result = fr::analyse(source, *this, {capture_.engine, 480}, source.budget());
    if (result.count != source.count() || result.automatic.size() > result.duplicates.size())
      throw mn::HostAcquireError("Inconsistent detector result.");
    std::vector<bool> expected(source.count());
    for (auto i : old.ordinals)
      expected.at(i) = true;
    // A stepped retime can begin A, A, B. The shared motion detector
    // needs a frame before A to choose which copy to keep. At the clip
    // boundary keep the first one and interpolate only an isolated repeat.
    if (source.count() >= 3 && !result.duplicates.empty() && result.duplicates.front() == 1 &&
        (result.duplicates.size() == 1 || result.duplicates[1] != 2) &&
        !expected[0] && !expected[2] &&
        !std::binary_search(result.cuts.begin(), result.cuts.end(), 1) &&
        !std::binary_search(result.cuts.begin(), result.cuts.end(), 2) &&
        std::find(result.automatic.begin(), result.automatic.end(), 1) == result.automatic.end())
      result.automatic.insert(result.automatic.begin(), 1);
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
  explicit FrameRepair(Node *node) : RepairBase(node), Executable(this) {}
  const char *Class() const override { return kClass; }
  const char *node_help() const override {
    return "Find exact repeats on the evaluated Source. Analyse adds eligible "
           "frames. Pending edits leave the saved result active.";
  }
  int minimum_inputs() const override { return 1; }
  int maximum_inputs() const override { return 1; }
  const char *input_label(int, char *) const override { return "Source"; }
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
private:
  mutable std::shared_ptr<const mn::SavedRepairs> saved_;
  std::atomic<bool> reported_{false};
  const shiftloom::store::OutputRecord *lookup() const {
    if (manifest_.empty()) {
      saved_.reset();
      return nullptr;
    }
    if (!saved_ || saved_->text != manifest_)
      saved_ = mn::savedRepairs(manifest_);
    return saved_->lookup(outputContext().frame(), outputContext().view());
  }
  void report(const char *msg) {
    if (!aborted() && !reported_.exchange(true))
      error("%s", msg);
  }

public:
  void append(Hash &h) override {
    RepairBase::append(h);
    if (!manifest_.empty()) {
      h.append(outputContext().frame());
      enableVaryingOutputHash();
    }
  }
  int split_input(int) const override {
    try {
      return lookup() ? 3 : 1;
    } catch (...) {
      return 1;
    }
  }
  const OutputContext &inputContext(int, int offset, OutputContext &ctx) const override {
    ctx = outputContext();
    try {
      if (offset == 1 || offset == 2)
        if (auto *row = lookup())
          ctx.setFrame(static_cast<double>(row->required[offset].frame));
    } catch (...) {
    } // validation reports the damaged record
    return ctx;
  }
  const OutputContext *inputUIContext(int, OutputContext &) const override { return &outputContext(); }
  void _validate(bool real) override {
    copy_info();
    set_out_channels(Mask_None);
    reported_ = false;
    try {
      if (!lookup())
        return;
      linkedFps();
      if (inputs() != 3 || !input(1) || !input(2))
        throw mn::HostAcquireError("Cannot request both repair donors.");
      input(1)->validate(real);
      input(2)->validate(real);
      set_out_channels(Mask_RGB);
    } catch (const std::exception &e) {
      report(e.what());
    } catch (...) {
      report("Cannot validate saved repairs.");
    }
  }
  bool renderFullPlanes() const override { return true; }
  bool useStripes() const override { return false; }
  void getRequests(const Box &box, const ChannelSet &channels, int count, RequestOutput &requests) const override {
    requests.request(&input0(), box, channels, count);
    if (inputs() != 3 || !(channels & Mask_RGB))
      return;
    for (int i = 0; i < 3; ++i) {
      auto *op = input(i);
      if (!op)
        continue;
      auto &b = op->info();
      ChannelSet wanted(Mask_RGB);
      if (op->channels() & Chan_Alpha)
        wanted += Chan_Alpha;
      requests.request(op,
                       Box(std::max(0, b.x()), std::max(0, b.y()), std::min(b.r(), op->format().width()),
                           std::min(b.t(), op->format().height())),
                       wanted, count);
    }
  }
  void renderStripe(ImagePlane &plane) override {
    try {
      if (Thread::OnMainThread())
        throw mn::HostAcquireError("Repair playback needs a Nuke render thread.");
      auto *row = lookup();
      if (!row || inputs() != 3)
        throw mn::HostAcquireError("Missing temporal Source inputs.");
      Iop *ops[] = {input(0), input(1), input(2)};
      if (!ops[0] || !ops[1] || !ops[2])
        throw mn::HostAcquireError("Disconnected repair input.");
      mn::PixelReservation pixels; // Release only after the restored plane has been copied and destroyed.
      auto picture = mn::repairedImage(pixels, *saved_, *row, ops, linkedFps(), [this] { return aborted(); });
      // writableAt indexes existing storage. Nuke may supply an unallocated plane.
      if (!plane.writable())
        throw mn::HostAcquireError("Nuke could not allocate the repair output plane.");
      const auto &b = plane.bounds();
      for (int y = b.y(); y < b.t(); ++y) {
        if (aborted())
          return;
        for (int x = b.x(); x < b.r(); ++x) {
          // Nuke can request the complete layer even with Mask_RGB output.
          // restoreAlpha preserves the original fourth component verbatim.
          const std::array<float, 4> black{};
          const bool inside = x >= 0 && y >= 0 && x < int(picture.width) && y < int(picture.height);
          const auto &pixel = inside ? picture.data[(picture.height - 1 - y) * picture.width + x] : black;
          for (auto c : {Chan_Red, Chan_Green, Chan_Blue, Chan_Alpha})
            if (plane.channels() & c)
              plane.writableAt(x, y, plane.chanNo(c)) = pixel[c - Chan_Red];
        }
      }
    } catch (const std::exception &e) {
      report(e.what());
    } catch (...) {
      report("Cannot render saved repairs.");
    }
  }
#else
  void _validate(bool) override {
    copy_info();
    set_out_channels(Mask_None);
  }
  void engine(int y, int x, int r, ChannelMask channels, Row &out) override { input0().get(y, x, r, channels, out); }
#endif
  void detach() override {
    lifetime_->fetch_add(1);
    Iop::detach();
  }
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
  int knob_changed(Knob *k) override {
    if (k && (k->is("frames") || k->is("engine") || k->is("protectCuts")) && Thread::OnMainThread()) {
      if (auto *status = knob("status"))
        status->set_text("Generate to apply edits. Existing saved repairs stay active.");
    }
    return RepairBase::knob_changed(k);
  }
#endif
  void knobs(Knob_Callback f) override {
    Tab_knob(f, "Frame Repair");
    mn::openPanelButton(f);
    String_knob(f, &status_, "status", "Status");
    SetFlags(f, Knob::OUTPUT_ONLY | Knob::READ_ONLY);
    Tooltip(f, "Detected counts exact repeats. Automatic counts frames "
               "eligible for this engine. Added excludes "
               "existing requests. Withheld repeats need review.");
    static const char *const engines[] = {"FFmpeg", "RIFE CPU", "RIFE CUDA", "GIMM-VFI", "BiM-VFI", nullptr};
    Enumeration_knob(f, &engine_, engines, "engine", "Engine");
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Select the intended repair engine before Analyse. This "
               "controls which runs qualify. Analyse does not "
               "start inference or repair images.");
    Int_knob(f, &command_, "repairCommand");
    SetFlags(f, Knob::INVISIBLE | Knob::DO_NOT_WRITE | Knob::NO_ANIMATION | Knob::NO_UNDO | Knob::NO_RERENDER);
    auto script = [](int action) {
      return "node = nuke.thisNode()\nsrc = node.input(0)\ncmd = "
             "node['repairCommand']\n"
             "if src is None:\n    node['status'].setValue('Connect Source "
             "first.')\n"
             "elif not cmd.value():\n    try:\n        cmd.setValue(" +
             std::to_string(action) +
             ")\n        nuke.execute(node, src.firstFrame(), src.firstFrame(), "
             "1)\n    finally:\n        cmd.setValue(0)\n";
    };
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
    Bool_knob(f, &protect_, "protectCuts", "Protect cuts");
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Avoid interpolating across detected cuts. Changing this "
               "setting takes effect on Generate.");
    String_knob(f, &folder_, "resultsFolder", "Results folder");
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER);
    Tooltip(f, "Absolute path for the next generation. Leave empty for your user "
               "results directory. Existing repairs stay in their original folder.");
    mn::storageButton(f);
    String_knob(f, &manifest_, "repairRecord");
    SetFlags(f, Knob::INVISIBLE | Knob::NO_ANIMATION | Knob::EARLY_STORE);
    auto link = [&](std::string &v, const char *name) {
      String_knob(f, &v, name);
      SetFlags(f, Knob::INVISIBLE | Knob::EARLY_STORE | Knob::DO_NOT_WRITE | Knob::READ_ONLY_IN_SCRIPTS);
    };
    link(fps_, "repairFps");
    link(management_, "repairManagement");
    link(working_, "repairWorking");
#endif
    static const auto analyseAction = script(1);
    PyScript_knob(f, analyseAction.c_str(), "analyse", "Analyse");
    SetFlags(f, Knob::STARTLINE);
    Tooltip(f, "Scan the complete Source range and add eligible missing frames "
               "to Frames in one edit. Use Cancel in "
               "Progress to leave the list unchanged. This private build "
               "supports one view and up to 4096 frames.");
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
    static const auto generateAction = script(2);
    PyScript_knob(f, generateAction.c_str(), "generate", "Generate");
    Tooltip(f, "Apply Frames using the selected engine. FFmpeg uses 8-bit 4:4:4 "
               "interpolation. RIFE, GIMM-VFI and BiM-VFI require a qualified runtime; "
               "GIMM-VFI and BiM-VFI are CUDA only. Cancel or failure "
               "keeps the last saved result. Undo restores the previous generation.");
#endif
    Multiline_String_knob(f, &frames_, "frames", "Frames", 3);
    SetFlags(f, Knob::NO_ANIMATION | Knob::NO_RERENDER | Knob::STARTLINE);
    Tooltip(f, "Use displayed frame numbers or inclusive ranges separated by "
               "commas or spaces, for example 1002, "
               "1005-1008. Up to 4096 entries after expansion, counting "
               "overlaps. Analyse keeps your entries, "
               "including those outside Source.");
  }
  Executable *executable() override { return this; }
  bool isExecuteThreadSafe() const override { return true; }
  bool isWrite() const override { return false; }
  ExecMode execFrameMode() override { return WriteMany; }
  ExecMode execViewMode() override { return WriteAny; }
  unsigned getFrameProgress() const override { return percent_.load(); }
  std::string getFrameProgressMessage() const override {
    if (generating_)
      return percent_ < 40 ? "Analysing Source" : percent_ < 75 ? "Interpolating repairs" : "Verifying saved inputs";
    return percent_.load() < 65 ? "Detecting Source repeats" : "Checking Source before updating Frames";
  }

  void beginExecuting() override {
    if (active_.exchange(true)) {
      ++overlap_;
      return;
    }
    Executable::beginExecuting();
    attempt_.reset();
    candidate_.clear();
    message_.clear();
    ready_ = false;
    started_ = false;
    percent_ = 0;
    try {
      if (Thread::OnMainThread() && firstOp()) {
        auto *owner = static_cast<FrameRepair *>(firstOp());
        if (owner->owner_->busy.exchange(true))
          return;
        lease_.owner = owner->owner_;
        attempt_ = owner->lifetime_;
        generation_ = attempt_->load();
        auto *cmd = owner->knob("repairCommand");
        const auto action = cmd ? cmd->get_value() : 0;
        generating_ = false;
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
        generating_ = action == 2;
#endif
        if (action != 1 && !generating_)
          throw mn::HostAcquireError("Use the Frame Repair action buttons.");
        script_ = mn::JobScript::capture(*owner);
        capture_ = snapshot();
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
        if (generating_) jobFolder_ = mn::storageFolder(*owner, true, capture_.folder);
#endif
      }
    } catch (const std::exception &e) {
      message_ = e.what();
    } catch (...) {
      message_ = "Cannot establish the analysis settings.";
    }
  }

  void execute() override {
    if (overlap_.load() || !active_.load() || started_.exchange(true) || !attached() || !message_.empty())
      return;
    try {
      if (Thread::OnMainThread())
        throw mn::HostAcquireError("Nuke scheduled Analyse on the UI thread. No frames read.");
      mn::CapturePermit permit;
      if (!permit)
        throw mn::HostAcquireError("Another Shiftloom analysis is running.");
      analyse();
    } catch (const ma::Cancelled &) {
      message_ = "Cancelled. No changes applied.";
    } catch (const std::exception &e) {
      message_ = e.what();
    } catch (...) {
      message_ = "Repair job failed. No changes applied.";
    }
  }

  void endExecuting() override {
    if (overlap_.load()) {
      --overlap_;
      return;
    }
    if (!active_.exchange(false))
      return;
    if (Thread::OnMainThread() && attached()) {
      try {
        if (cancelled())
          message_ = "Cancelled. No changes applied.";
        else if (!ready_) {
          if (message_.empty())
            message_ = "Incomplete analysis. No changes applied.";
        } else if (!capture_.matches(snapshot()))
          message_ = "Source or settings changed. No changes applied.";
        else if (attached() && !cancelled()) {
          if (!candidate_.empty()) {
            auto *list = firstOp()->knob(generating_ ? "repairRecord" : "frames");
            if (!list)
              throw mn::HostAcquireError("Frames unavailable.");
            script_.requireCurrent(*firstOp());
            KnobUndoGroup undo(list);
            if (!list->set_text(candidate_.c_str()))
              throw mn::HostAcquireError("Nuke refused the repair update.");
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
    lease_.release();
    Executable::endExecuting();
  }
};

Op *createRepair(Node *node) { return new FrameRepair(node); }
const Op::Description repairDescription(kClass, createRepair);
} // namespace

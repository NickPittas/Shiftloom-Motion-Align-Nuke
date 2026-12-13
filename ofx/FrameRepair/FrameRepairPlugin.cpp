// Shiftloom Frame Repair OFX bundle (R3.1 T18): descriptors, controls, actions and exports.
//
// Standard OpenFX 1.5.1 single-view Filter effect. Analyse and Generate run from user-edited push
// buttons; Render only reads saved results. The effect never runs an engine during render and never
// writes a parameter from render.
#ifndef _WIN32
#include <dlfcn.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "FrameRepairOfx.h"
#include "PanelPreview.h"
#include "InputBounds.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace shiftloom::ofxfr {
namespace {

using ofx::OfxCommon;

// Process-wide host state. setHost stores the pointer only; suites are fetched on Load.
OfxCommon g_common;

// Frees one clip image handle when the scope that obtained it ends.
class ImageGuard {
 public:
  ImageGuard(const OfxCommon& common, OfxPropertySetHandle handle) : common_(common), handle_(handle) {}
  ~ImageGuard() {
    if (handle_ != nullptr) common_.suites().imageEffect->clipReleaseImage(handle_);
  }
  ImageGuard(const ImageGuard&) = delete;
  ImageGuard& operator=(const ImageGuard&) = delete;
  OfxPropertySetHandle get() const { return handle_; }

 private:
  const OfxCommon& common_;
  OfxPropertySetHandle handle_;
};

double propDouble(OfxPropertySetHandle props, const char* name, int index) {
  double value = 0.0;
  check(g_common.suites().property->propGetDouble(props, name, index, &value), name);
  return value;
}

int propInt(OfxPropertySetHandle props, const char* name, int index) {
  int value = 0;
  check(g_common.suites().property->propGetInt(props, name, index, &value), name);
  return value;
}

std::string propString(OfxPropertySetHandle props, const char* name) {
  std::string value;
  check(ofx::getPropString(g_common, props, name, value), name);
  return value;
}

// Multi-valued string property (one value per index).
OfxStatus setStringAt(OfxPropertySetHandle props, const char* name, int index, const char* value) {
  return g_common.suites().property->propSetString(props, name, index, value);
}

// Multi-valued double property (one value per index), used for frame ranges.
OfxStatus setDoubleAt(OfxPropertySetHandle props, const char* name, int index, double value) {
  return g_common.suites().property->propSetDouble(props, name, index, value);
}

bool wholeNumber(double value, std::int64_t* out) {
  if (!std::isfinite(value) || value != std::floor(value) || std::fabs(value) > 9.0e15) return false;
  *out = static_cast<std::int64_t>(value);
  return true;
}

// Reports a failure text as a host message. Writes no parameters.
void reportFailure(void* handle, const std::string& text) {
  if (handle == nullptr || ofx::hostAborted(g_common, handle)) return;
  (void)ofx::reportError(g_common, handle, kErrorMessageId, text.c_str());
}

// Parameter handles of one instance.
struct Params {
  OfxParamSetHandle set = nullptr;
  OfxParamHandle analyse = nullptr;
  OfxParamHandle generate = nullptr;
  OfxParamHandle frames = nullptr;
  OfxParamHandle engine = nullptr;
  OfxParamHandle status = nullptr;
  OfxParamHandle folder = nullptr, protect = nullptr;
  OfxParamHandle manifest = nullptr;
};

Params fetchParams(void* instance) {
  Params p;
  check(ofx::effectParamSet(g_common, instance, &p.set), "parameter set");
  check(ofx::getParamHandle(g_common, p.set, kParamAnalyse, &p.analyse), "Analyse parameter");
  check(ofx::getParamHandle(g_common, p.set, kParamGenerate, &p.generate), "Generate parameter");
  check(ofx::getParamHandle(g_common, p.set, kParamFrames, &p.frames), "Frames parameter");
  check(ofx::getParamHandle(g_common, p.set, kParamEngine, &p.engine), "Engine parameter");
  check(ofx::getParamHandle(g_common, p.set, kParamStatus, &p.status), "Status parameter");
  check(ofx::getParamHandle(g_common, p.set, kParamManifest, &p.manifest), "manifest parameter");
  check(ofx::getParamHandle(g_common, p.set, kParamResultsFolder, &p.folder), "Results folder");
  check(ofx::getParamHandle(g_common, p.set, "protectCuts", &p.protect), "Protect cuts");
  return p;
}

std::string readText(OfxParamHandle param) {
  std::string text;
  check(ofx::getParamString(g_common, param, text), "text parameter");
  return text;
}

fr::Engine engineFromIndex(int index) {
  switch (index) {
    case 0: return fr::Engine::Ffmpeg;
    case 1: return fr::Engine::RifeCpu;
    case 2: return fr::Engine::RifeCuda;
    default: break;
  }
  throw fr::Error(fr::ErrorKind::Input, "Engine choice is not one of FFmpeg, RIFE CPU or RIFE CUDA");
}

fr::Engine readEngine(const Params& p) {
  int index = 0;
  check(ofx::getParamChoice(g_common, p.engine, &index), "Engine value");
  return engineFromIndex(index);
}

// Output-affecting settings (S-2). Values are formatted deterministically.
bool protectCuts(const Params& p) {
  bool enabled = true;
  check(ofx::getParamBool(g_common, p.protect, &enabled), "Protect cuts");
  return enabled;
}

store::Settings settingsFor(fr::Engine engine, bool protect) {
  const fr::GenerateOptions defaults;
  store::Settings settings{{"engine", fr::engineLabel(engine)}, {"analysisWidth", std::to_string(defaults.analysisWidth)}};
  if (!protect) settings.emplace_back("protectCuts", "off");
  return settings;
}

// Frames edit identity: the normalised Frames text for the clip's current range.
store::Edits editsFor(const std::string& framesText, const SourceClip& clip) {
  store::Edits edits;
  edits.frames = fr::parseFrames(framesText, clip.first(), clip.count()).normalised;
  return edits;
}

store::Edits currentEdits(void* instance) {
  const Params p = fetchParams(instance);
  const SourceClip clip(g_common, instance);
  return editsFor(readText(p.frames), clip);
}

store::Settings currentSettings(void* instance) {
  const Params p = fetchParams(instance);
  return settingsFor(readEngine(p), protectCuts(p));
}

void setStatus(const Params& p, const std::string& text) {
  check(ofx::setParamString(g_common, p.status, text.c_str()), "Status write");
}

// Serialised output recipe: width, height, blend (float) and engine, little-endian.
std::vector<std::uint8_t> encodeRecipe(std::uint32_t width, std::uint32_t height, float blend, fr::Engine engine) {
  std::vector<std::uint8_t> out(13);
  std::memcpy(out.data(), &width, 4);
  std::memcpy(out.data() + 4, &height, 4);
  std::memcpy(out.data() + 8, &blend, 4);
  out[12] = static_cast<std::uint8_t>(engine);
  return out;
}

// Progress and cancellation seen by the core. Cancel is a host reply (kOfxStatReplyNo) or host abort.
class HostJob final : public fr::Job {
 public:
  HostJob(void* instance, ofx::ProgressScope& progress, bool generating = false) : instance_(instance), progress_(progress), generating_(generating) {}
  bool cancelled() override { return cancelled_ || ofx::hostAborted(g_common, instance_); }
  void progress(const char* stage, std::size_t done, std::size_t total) override {
    (void)stage;
    if (cancelled_ || !progress_.active()) return;
    const double fraction = total == 0 ? 1.0 : static_cast<double>(done) / static_cast<double>(total);
    double overall = fraction;
    if (generating_) {
      if (std::strcmp(stage, "analysing") == 0) overall *= 0.30;
      else if (std::strcmp(stage, "publishing") == 0) overall = 0.80 + 0.20 * fraction;
      else overall = 0.30 + 0.50 * fraction;
    }
    if (progress_.update(overall) == kOfxStatReplyNo) cancelled_ = true;
  }

 private:
  void* instance_;
  ofx::ProgressScope& progress_;
  bool generating_, cancelled_ = false;
};

// One staged repair picture, recorded when the core stages it.
struct Staged {
  std::size_t ordinal = 0;
  std::size_t donorA = 0;
  std::size_t donorB = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  float blend = 1.0f;
  fr::Engine engine = fr::Engine::Ffmpeg;
  std::string payload;
};

// Writes each repaired picture into the publication as a payload file (raw RGBA float32, top-first).
class RepairSink final : public fr::Sink {
 public:
  explicit RepairSink(store::PublishJob& job) : job_(job) {}
  void stage(const fr::SolvedFrame& frame, fr::Job& job) override {
    (void)job;
    Staged s;
    s.ordinal = frame.ordinal;
    s.donorA = frame.donorA;
    s.donorB = frame.donorB;
    s.width = frame.image.width;
    s.height = frame.image.height;
    s.blend = frame.blend;
    s.engine = frame.engine;
    s.payload = "repair-" + std::to_string(frame.ordinal) + ".rgba32f";
    job_.addPayload(s.payload, frame.image.data.data(), frame.image.data.size() * sizeof(std::array<float, 4>));
    staged_.push_back(std::move(s));
  }
  void discard() noexcept override { staged_.clear(); }
  const std::vector<Staged>& staged() const { return staged_; }

 private:
  store::PublishJob& job_;
  std::vector<Staged> staged_;
};

// fr::Source wrapper (T20 finding 3): records the identity digest of every successfully read frame
// at read time, through an in-memory reader that feeds the exact frame the core received, so the
// publication certifies the pixels actually used instead of a later re-read of the host clip.
// Recording failures surface as Sink errors: the core swallows ordinary Input errors around donor
// reads, which would hide a recording failure as an unreadable frame.
class RecordingSource final : public fr::Source {
 public:
  RecordingSource(SourceAdapter& adapter, const SourceClip& clip, store::PublishJob& publish)
      : adapter_(adapter), clip_(clip), publish_(publish) {}
  std::size_t count() override { return adapter_.count(); }
  fr::Frame read(std::size_t ordinal) override {
    fr::Frame frame = adapter_.read(ordinal);
    store::InputKey key;
    key.role = store::Role::Source;
    key.frame = clip_.first() + static_cast<std::int64_t>(ordinal);
    key.view = kViewId;
    try {
      publish_.recordInput(key, makeInputReader(clip_, &frame, key.frame));
    } catch (const std::exception& e) {
      throw fr::Error(fr::ErrorKind::Sink,
                      std::string("Frame Repair could not record the evaluated input: ") + e.what());
    }
    return frame;
  }
  fr::Digest digest(std::size_t ordinal, const fr::Frame& frame) override {
    return adapter_.digest(ordinal, frame);
  }

 private:
  SourceAdapter& adapter_;
  const SourceClip& clip_;
  store::PublishJob& publish_;
};

// Appends detected frame numbers to the user's Frames text, keeping that text verbatim.
std::string appendNumbers(const std::string& text, const std::vector<std::int64_t>& numbers) {
  std::string joined;
  for (std::int64_t n : numbers) {
    if (!joined.empty()) joined += ", ";
    joined += std::to_string(n);
  }
  if (text.empty()) return joined;
  std::string out = text;
  if (out.back() != '\n') out += '\n';
  return out + joined;
}

// Observed outcome of a manifest switch attempt (T20 finding 5): the store treats a false return or
// a thrown exception as "the previous result is kept", which is only observed truth when
// OldConfirmed. Indeterminate means neither state could be confirmed after the attempt.
enum class SwitchOutcome {
  OldConfirmed,
  NewConfirmed,
  Indeterminate,
};

// Replaces the Status line and the active manifest in one undo group (Status first, manifest last),
// after publication is durable. On any failed write or group end, both previous values are restored
// in one balanced group, then the active manifest is read back: the returned value and the observed
// outcome reflect what is actually in place, not what was attempted.
bool switchManifest(void* instance, const std::string& text, const std::string& statusLine,
                    SwitchOutcome& outcome) {
  const Params p = fetchParams(instance);
  const std::string prevManifest = readText(p.manifest);
  const std::string prevStatus = readText(p.status);

  // Before the first write attempt, assume indeterminate; only observed confirmations narrow it.
  outcome = SwitchOutcome::Indeterminate;

  bool wrote = false;
  try {
    ofx::ParamEditGroup group;
    check(group.begin(g_common, p.set, "Generate frame repairs"), "undo group");
    check(ofx::setParamString(g_common, p.status, statusLine.c_str()), "Status write");
    check(ofx::setParamString(g_common, p.manifest, text.c_str()), "manifest write");
    check(group.end(), "undo group end");
    wrote = true;
  } catch (...) {
  }
  if (wrote) {
    outcome = SwitchOutcome::NewConfirmed;
    return true;
  }

  // Restore both previous values in one balanced group; a failed restore is a secondary error.
  try {
    ofx::ParamEditGroup restore;
    check(restore.begin(g_common, p.set, "Generate frame repairs restore"), "undo group");
    check(ofx::setParamString(g_common, p.manifest, prevManifest.c_str()), "manifest restore");
    check(ofx::setParamString(g_common, p.status, prevStatus.c_str()), "Status restore");
    check(restore.end(), "undo group end");
  } catch (const std::exception& e) {
    reportFailure(instance, std::string("Frame Repair could not restore the previous result: ") + e.what());
  }

  // Read back the active manifest: only observed state decides the outcome.
  std::string active;
  bool readBack = false;
  try {
    active = readText(p.manifest);
    readBack = true;
  } catch (const std::exception& e) {
    reportFailure(instance, std::string("Frame Repair could not read back the manifest: ") + e.what());
  }
  if (readBack) {
    if (active == prevManifest) {
      outcome = SwitchOutcome::OldConfirmed;
      return false;
    }
    if (active == text) {
      outcome = SwitchOutcome::NewConfirmed;
      return true;
    }
  }
  reportFailure(instance,
                "Frame Repair result state is indeterminate: the manifest switch failed and the active "
                "manifest could not be confirmed. Check the manifest before rendering.");
  return false;
}

// Analyse: adds the missing repeated frames to Frames. Writes nothing on cancel or failure.
OfxStatus runAnalyse(void* instance) {
  const Params p = fetchParams(instance);
  const std::string framesBefore = readText(p.frames);
  const SourceClip clip(g_common, instance);
  SourceAdapter adapter(clip);

  ofx::ProgressScope progress;
  check(progress.start(g_common, instance, "Analysing repeated frames"), "progress start");
  HostJob job(instance, progress);
  fr::Analysis analysis;
  try {
    analysis = fr::analyse(adapter, job);
  } catch (const fr::Error& e) {
    progress.end();
    if (e.kind() == fr::ErrorKind::Cancelled) {
      setStatus(p, "Analyse cancelled; nothing was added to Frames.");
      return kOfxStatOK;
    }
    throw;
  }
  progress.end();
  if (job.cancelled()) {
    setStatus(p, "Analyse cancelled; nothing was added to Frames.");
    return kOfxStatOK;
  }

  // List and timing recheck: nothing is inserted if either changed during Analyse.
  const SourceClip recheck(g_common, instance);
  if (!recheck.sameTimeline(clip) || readText(p.frames) != framesBefore) {
    setStatus(p, "Frames or timing changed during Analyse; nothing was added. Press Analyse again.");
    return kOfxStatOK;
  }

  // Requested ordinals already listed by the user; only missing detections are appended.
  const fr::Requests existing = fr::parseFrames(framesBefore, clip.first(), clip.count());
  std::vector<std::int64_t> additions;
  for (std::size_t ordinal : analysis.duplicates) {
    if (ordinal >= clip.count()) continue;
    if (std::binary_search(existing.ordinals.begin(), existing.ordinals.end(), ordinal)) continue;
    const std::int64_t number = clip.first() + static_cast<std::int64_t>(ordinal);
    if (std::find(additions.begin(), additions.end(), number) == additions.end()) additions.push_back(number);
  }
  if (additions.empty()) {
    setStatus(p, "Analyse found no new repeated frames to add.");
    return kOfxStatOK;
  }

  const std::string updated = appendNumbers(framesBefore, additions);
  const std::string statusLine = "Analyse added " + std::to_string(additions.size()) + " frame(s) to Frames";
  ofx::ParamEditGroup group;
  check(group.begin(g_common, p.set, "Analyse frame repairs"), "undo group");
  check(ofx::setParamString(g_common, p.frames, updated.c_str()), "Frames write");
  check(ofx::setParamString(g_common, p.status, statusLine.c_str()), "Status write");
  check(group.end(), "undo group end");
  return kOfxStatOK;
}

// Generate: repairs the requested frames and publishes one snapshot. Keeps the previous snapshot on
// any failure, cancellation, empty or wholly unresolved result; an indeterminate manifest switch is
// reported as such instead of claiming the previous result is kept.
OfxStatus runGenerate(void* instance) {
  const Params p = fetchParams(instance);
  const std::string framesText = readText(p.frames);
  const fr::Engine engine = readEngine(p);
  const SourceClip clip(g_common, instance);
  SourceAdapter adapter(clip);

  fr::Requests requests;
  try {
    requests = fr::parseFrames(framesText, clip.first(), clip.count());
  } catch (const fr::Error& e) {
    setStatus(p, e.what());
    return kOfxStatOK;
  }

  const auto folder = readText(p.folder);
  store::PublishJob publish(store::Kind::FrameRepair, folder.empty() ? store::defaultResultsRoot() : folder);
  ofx::ProgressScope progress;
  check(progress.start(g_common, instance, "Generating frame repairs"), "progress start");
  HostJob job(instance, progress, true);
  RepairSink sink(publish);
  RecordingSource source(adapter, clip, publish);

  fr::GenerateOptions options;
  options.engine = engine;
  options.protectCuts = protectCuts(p);
  options.firstNumber = clip.first();
  options.rife.workerScript = workerScriptPath();

  fr::Summary summary;
  try {
    summary = fr::generate(source, requests, options, sink, job);
  } catch (const std::exception& e) {
    progress.end();
    const auto* core = dynamic_cast<const fr::Error*>(&e);
    if (core != nullptr && core->kind() == fr::ErrorKind::Cancelled) {
      setStatus(p, "Generate cancelled; the previous result is kept.");
    } else {
      setStatus(p, e.what());
    }
    return kOfxStatOK;
  }

  if (!summary.publish || summary.repaired.empty()) {
    setStatus(p, summary.status);
    return kOfxStatOK;
  }

  // Snapshot of the normalised requests and settings used for this generation.
  store::Snapshot snapshot;
  snapshot.settings = settingsFor(engine, options.protectCuts);
  snapshot.edits = editsFor(framesText, clip);

  store::InputReader reader = makeInputReader(clip);
  auto sourceKey = [](std::int64_t frame) {
    store::InputKey key;
    key.role = store::Role::Source;
    key.frame = frame;
    key.view = kViewId;
    return key;
  };
  for (const Staged& s : sink.staged()) {
    store::OutputRecord record;
    record.frame = clip.first() + static_cast<std::int64_t>(s.ordinal);
    record.view = kViewId;
    record.state = store::OutputState::Resolved;
    record.required = {sourceKey(record.frame),
                       sourceKey(clip.first() + static_cast<std::int64_t>(s.donorA)),
                       sourceKey(clip.first() + static_cast<std::int64_t>(s.donorB))};
    record.files = {s.payload};
    record.recipe = encodeRecipe(s.width, s.height, s.blend, s.engine);
    snapshot.outputs.push_back(record);
  }
  for (const fr::NotRepairable& group : summary.blocked) {
    for (std::size_t ordinal = group.first; ordinal <= group.last; ++ordinal) {
      store::OutputRecord record;
      record.frame = clip.first() + static_cast<std::int64_t>(ordinal);
      record.view = kViewId;
      record.state = store::OutputState::Unresolved;
      snapshot.outputs.push_back(record);
    }
  }

  const std::string statusLine = summary.status;
  store::PublishCallbacks callbacks;
  callbacks.reader = reader;
  callbacks.settings = [instance]() { return currentSettings(instance); };
  callbacks.edits = [instance]() { return currentEdits(instance); };
  callbacks.maskConnected = []() { return false; };
  std::size_t verified = 0;
  callbacks.cancelled = [&]() {
    job.progress("publishing", std::min(verified++, clip.count()), clip.count());
    return job.cancelled();
  };
  SwitchOutcome outcome = SwitchOutcome::OldConfirmed;
  callbacks.switchManifest = [instance, statusLine, &outcome](const std::string& text) {
    return switchManifest(instance, text, statusLine, outcome);
  };
  try {
    publish.publish(snapshot, callbacks);
  } catch (const std::exception& e) {
    if (outcome == SwitchOutcome::Indeterminate) {
      // The store's generic "the previous result is kept" claim was not observed; say what is known.
      setStatus(p, "Frame Repair result state is indeterminate; the previous result is not confirmed kept. "
                   "Check the manifest before rendering.");
    } else {
      setStatus(p, e.what());
    }
  }
  return kOfxStatOK;
}

// Pending-edit line (S-2a): shown when Frames or Engine differ from the active snapshot.
void refreshPendingLine(void* instance) {
  try {
    const Params p = fetchParams(instance);
    const std::string manifestText = readText(p.manifest);
    if (manifestText.empty()) return;
    const store::Manifest active = store::parseManifest(manifestText);
    const SourceClip clip(g_common, instance);
    const store::Pending pending = store::pendingChanges(active, settingsFor(readEngine(p), protectCuts(p)), currentEdits(instance));
    if (pending.edits) {
      setStatus(p, "Frames changed since Generate");
    } else if (pending.settings) {
      setStatus(p, "Settings changed since Generate");
    } else {
      setStatus(p, "Saved repairs active");
    }
    (void)clip;
  } catch (const std::exception&) {
    // A pending line is advisory: an unreadable state leaves the Status line unchanged.
  }
}

fr::Frame evaluate(const SourceClip& clip, const std::string& manifestText, std::int64_t frame, bool original) {
  fr::Frame own = clip.read(frame);
  if (original) return own;

  // The manifest outlives the result: RenderResult::record points into it.
  store::RenderResult result;
  store::Manifest active;
  if (!manifestText.empty()) {
    try {
      active = store::parseManifest(manifestText);
    } catch (const store::StoreError& e) {
      throw std::runtime_error(store::renderFailureText(store::Kind::FrameRepair, frame,
                                                       e.reason() == store::Reason::None ? store::Reason::DamagedRecord
                                                                                         : e.reason()));
    }
    try {
      result = store::verifyForRender(active, frame, kViewId, false, makeInputReader(clip, &own, frame));
    } catch (const store::StoreError& e) {
      throw std::runtime_error(store::renderFailureText(store::Kind::FrameRepair, frame,
                                                       e.reason() == store::Reason::None ? store::Reason::DamagedRecord
                                                                                         : e.reason()));
    }
  } else {
    result.passthrough = true;
  }

  const bool repaired = !result.passthrough && result.record != nullptr &&
                        result.record->state == store::OutputState::Resolved;
  if (!repaired) {
    // Unrequested, unresolved or no-result frames render the Source unchanged.
    return own;
  }

  // Recipe: width, height, blend, engine. The verified payload is raw RGBA float32, top-first.
  const std::vector<std::uint8_t>& recipe = result.record->recipe;
  if (recipe.size() != 13 || result.files.size() != 1) {
    throw std::runtime_error(store::renderFailureText(store::Kind::FrameRepair, frame, store::Reason::DamagedRecord));
  }
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  float blend = 1.0f;
  std::memcpy(&width, recipe.data(), 4);
  std::memcpy(&height, recipe.data() + 4, 4);
  std::memcpy(&blend, recipe.data() + 8, 4);
  const std::vector<std::uint8_t>& bytes = result.files[0];
  if (width != own.image.width || height != own.image.height ||
      bytes.size() != static_cast<std::size_t>(width) * height * sizeof(std::array<float, 4>)) {
    throw std::runtime_error(store::renderFailureText(store::Kind::FrameRepair, frame, store::Reason::DamagedRecord));
  }
  fr::Image solved(width, height);
  std::memcpy(solved.data.data(), bytes.data(), bytes.size());
  own.image = fr::restoreAlpha(own, solved, blend);
  return own;
}

OfxStatus identity(void* instance, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
  const double time = propDouble(inArgs, kOfxPropTime, 0);
  std::int64_t frame;
  if (!wholeNumber(time, &frame)) return kOfxStatReplyDefault;
  const SourceClip clip(g_common, instance);
  if (frame < clip.first() || frame - clip.first() >= static_cast<std::int64_t>(clip.count()))
    return kOfxStatReplyDefault;
  std::string text;
  check(ofx::getParamStringAtTime(g_common, fetchParams(instance).manifest, time, text), "manifest");
  if (!text.empty()) {
    const auto active = store::parseManifest(text);
    if (active.kind != store::Kind::FrameRepair) return kOfxStatReplyDefault;
    const auto* row = active.find(frame, kViewId);
    if (row && row->state == store::OutputState::Resolved) return kOfxStatReplyDefault;
  }
  check(ofx::setPropString(g_common, outArgs, kOfxPropName, kSourceClip), "identity Source");
  check(setDoubleAt(outArgs, kOfxPropTime, 0, time), "identity time");
  ofx::clearError(g_common, instance);
  return kOfxStatOK;
}

// Render: uses only the active saved snapshot. Never runs an engine, regenerates or writes a parameter.
OfxStatus runRender(void* instance, OfxPropertySetHandle inArgs) {
  const double time = propDouble(inArgs, kOfxPropTime, 0);
  const double scaleX = propDouble(inArgs, kOfxImageEffectPropRenderScale, 0);
  const double scaleY = propDouble(inArgs, kOfxImageEffectPropRenderScale, 1);
  if (scaleX != 1.0 || scaleY != 1.0) {
    reportFailure(instance, "Shiftloom Frame Repair renders saved results only at render scale 1.");
    return kOfxStatFailed;
  }
  std::int64_t frame = 0;
  if (!wholeNumber(time, &frame)) {
    reportFailure(instance, "Shiftloom Frame Repair needs whole native frame times (unsupported timing).");
    return kOfxStatFailed;
  }
  OfxRectI window{};
  window.x1 = propInt(inArgs, kOfxImageEffectPropRenderWindow, 0);
  window.y1 = propInt(inArgs, kOfxImageEffectPropRenderWindow, 1);
  window.x2 = propInt(inArgs, kOfxImageEffectPropRenderWindow, 2);
  window.y2 = propInt(inArgs, kOfxImageEffectPropRenderWindow, 3);

  const Params p = fetchParams(instance);
  std::string manifestText;
  check(ofx::getParamStringAtTime(g_common, p.manifest, time, manifestText), "manifest at time");
  const SourceClip clip(g_common, instance);
  OfxImageClipHandle out = nullptr;
  check(ofx::getClipHandle(g_common, instance, kOutputClip, &out), "Output clip handle");
  // ponytail: nullptr region asks the host for its default tiled region (at least the effect's ROI,
  // clipped to the Output RoD) per ofxImageEffect.h clipGetImage; no full-domain query needed.
  OfxPropertySetHandle imageHandle = nullptr;
  check(g_common.suites().imageEffect->clipGetImage(out, time, nullptr, &imageHandle), "Output image");
  ImageGuard guard(g_common, imageHandle);
  const auto result = evaluate(clip, manifestText, frame, false);
  writeOutput(guard.get(), window, result.image, result.placement);
  return kOfxStatOK;
}

// Frames needed: the frame itself and, for a repaired frame, its verified donors.
OfxStatus runFramesNeeded(void* instance, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
  const double time = propDouble(inArgs, kOfxPropTime, 0);
  std::int64_t frame = 0;
  if (!wholeNumber(time, &frame)) return kOfxStatReplyDefault;
  std::vector<std::int64_t> needed{frame};
  const Params p = fetchParams(instance);
  std::string manifestText;
  check(ofx::getParamStringAtTime(g_common, p.manifest, time, manifestText), "manifest at time");
  if (!manifestText.empty()) {
    try {
      const store::Manifest active = store::parseManifest(manifestText);
      if (const store::OutputRecord* record = active.find(frame, kViewId)) {
        for (const store::InputKey& key : record->required) {
          if (key.role == store::Role::Source && key.frame != frame) needed.push_back(key.frame);
        }
      }
    } catch (const std::exception&) {
      return kOfxStatReplyDefault;
    }
  }
  std::sort(needed.begin(), needed.end());
  const std::string property = std::string("OfxImageClipPropFrameRange_") + kSourceClip;
  for (std::size_t i = 0; i < needed.size(); ++i) {
    const double value = static_cast<double>(needed[i]);
    check(setDoubleAt(outArgs, property.c_str(), static_cast<int>(2 * i), value), "frames needed start");
    check(setDoubleAt(outArgs, property.c_str(), static_cast<int>(2 * i + 1), value), "frames needed end");
  }
  return kOfxStatOK;
}

// Analyse, Generate and the pending line run only from lawful user edits.
OfxStatus describe(const OfxCommon& common, void* effect) {
  (void)common;
  OfxPropertySetHandle props = nullptr;
  check(ofx::effectPropertySet(g_common, effect, &props), "effect properties");
  check(ofx::setPropString(g_common, props, kOfxPropLabel, kPluginLabel), "label");
  check(ofx::setPropString(g_common, props, kOfxImageEffectPluginPropGrouping, "Shiftloom"), "grouping");
  check(ofx::setPropString(g_common, props, kOfxImageEffectPropSupportedContexts,
                           kOfxImageEffectContextFilter),
        "contexts");
  check(setStringAt(props, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat), "pixel depths");
  // A saved repair verifies every pixel of each dependency, even for an RGB-only Viewer request.
  check(ofx::setPropInt(g_common, props, kOfxImageEffectPropSupportsTiles, 0), "tiles");
  check(ofx::setPropInt(g_common, props, kOfxImageEffectPropSupportsMultiResolution, 0), "multi-resolution");
  // Effect temporal access: the host asks GetFramesNeeded only when this is true on the effect.
  check(ofx::setPropInt(g_common, props, kOfxImageEffectPropTemporalClipAccess, 1), "temporal access");
  // Clip descriptors are defined in DescribeInContext (clipDefine is not valid in Describe).
  return kOfxStatOK;
}

OfxStatus describeInContext(const OfxCommon& common, void* effect, const char* context) {
  (void)common;
  if (std::strcmp(context, kOfxImageEffectContextFilter) != 0) return kOfxStatReplyDefault;
  OfxParamSetHandle params = nullptr;
  check(ofx::effectParamSet(g_common, effect, &params), "descriptor parameter set");

  // Clip definitions: each clip is defined once here and described through its returned descriptor.
  OfxPropertySetHandle source = nullptr;
  check(ofx::defineClip(g_common, effect, kSourceClip, &source), "Source clip definition");
  check(setStringAt(source, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA), "Source components");
  // Source temporal access: the host reads the frames GetFramesNeeded declares for this clip.
  check(ofx::setPropInt(g_common, source, kOfxImageEffectPropTemporalClipAccess, 1), "Source temporal access");

  OfxPropertySetHandle output = nullptr;
  check(ofx::defineClip(g_common, effect, kOutputClip, &output), "Output clip definition");
  check(setStringAt(output, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA), "Output components");

  OfxPropertySetHandle props = nullptr;
  definePreview(g_common, params);
  ofx::defineBounds(g_common, params, false);
  check(ofx::defineParam(g_common, params, kOfxParamTypePushButton, kParamAnalyse, &props), "Analyse");
  ofx::setPropInt(g_common, props, kOfxParamPropEvaluateOnChange, 0);
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Analyse"), "Analyse label");

  check(ofx::defineParam(g_common, params, kOfxParamTypeString, kParamFrames, &props), "Frames");
  ofx::setPropInt(g_common, props, kOfxParamPropEvaluateOnChange, 0);
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Frames"), "Frames label");
  check(ofx::setParamMultilineOnSet(g_common, props, true), "Frames multi-line");
  check(ofx::setPropString(g_common, props, kOfxParamPropDefault, ""), "Frames default");
  check(ofx::setParamCanUndoOnSet(g_common, props, true), "Frames undo");

  check(ofx::defineParam(g_common, params, kOfxParamTypeChoice, kParamEngine, &props), "Engine");
  ofx::setPropInt(g_common, props, kOfxParamPropEvaluateOnChange, 0);
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Engine"), "Engine label");
  check(setStringAt(props, kOfxParamPropChoiceOption, 0, "FFmpeg"), "Engine option");
  check(setStringAt(props, kOfxParamPropChoiceOption, 1, "RIFE CPU"), "Engine option");
  check(setStringAt(props, kOfxParamPropChoiceOption, 2, "RIFE CUDA"), "Engine option");
  check(ofx::setPropInt(g_common, props, kOfxParamPropDefault, 0), "Engine default");
  check(ofx::setParamCanUndoOnSet(g_common, props, true), "Engine undo");

  check(ofx::defineParam(g_common, params, kOfxParamTypePushButton, kParamGenerate, &props), "Generate");
  ofx::setPropInt(g_common, props, kOfxParamPropEvaluateOnChange, 0);
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Generate"), "Generate label");

  check(ofx::defineParam(g_common, params, kOfxParamTypeString, kParamStatus, &props), "Status");
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Status"), "Status label");
  check(ofx::setParamMultilineOnSet(g_common, props, true), "Status multiline");
  check(ofx::setPropInt(g_common, props, kOfxParamPropEnabled, 0), "Status read only");
  check(ofx::setPropInt(g_common, props, kOfxParamPropEvaluateOnChange, 0), "Status display");
  check(ofx::setPropString(g_common, props, kOfxParamPropDefault, "Not analysed yet"), "Status default");
  check(ofx::setParamPersistantOnSet(g_common, props, false), "Status persistence");

  check(ofx::defineParam(g_common, params, kOfxParamTypeString, kParamResultsFolder, &props), "Results folder");
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Results folder"), "Results label");
  check(ofx::setParamCanUndoOnSet(g_common, props, true), "Results undo");
  check(ofx::setPropInt(g_common, props, kOfxParamPropEvaluateOnChange, 0), "Results destination");
  check(ofx::setPropString(g_common, props, kOfxParamPropDefault, store::defaultResultsRoot().c_str()),
        "Results default");

  check(ofx::defineParam(g_common, params, kOfxParamTypeBoolean, "protectCuts", &props), "Protect cuts");
  ofx::setPropInt(g_common, props, kOfxParamPropEvaluateOnChange, 0);
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Protect cuts"), "Protect cuts label");
  check(ofx::setPropInt(g_common, props, kOfxParamPropDefault, 1), "Protect cuts default");
  check(ofx::setPropInt(g_common, props, kOfxParamPropAnimates, 0), "Protect cuts animation");

  // Hidden, persistent and undoable: the active snapshot manifest.
  check(ofx::defineParam(g_common, params, kOfxParamTypeString, kParamManifest, &props), "manifest");
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Manifest"), "manifest label");
  check(ofx::setParamSecretOnSet(g_common, props, true), "manifest secret");
  check(ofx::setParamPersistantOnSet(g_common, props, true), "manifest persistence");
  check(ofx::setParamCanUndoOnSet(g_common, props, true), "manifest undo");
  check(ofx::setPropString(g_common, props, kOfxParamPropDefault, ""), "manifest default");

  check(ofx::defineParam(g_common, params, kOfxParamTypePage, "frameRepairPage", &props), "Frame Repair page");
  check(ofx::setPropString(g_common, props, kOfxPropLabel, "Frame Repair"), "Frame Repair page label");
  int index = 0;
  for (const char* name : {kParamAnalyse, kParamFrames, kParamEngine, "protectCuts", kParamGenerate, kParamStatus, kParamResultsFolder})
    check(setStringAt(props, kOfxParamPropPageChild, index++, name), "Frame Repair page control");
  return kOfxStatOK;
}

OfxStatus createInstance(const OfxCommon& common, void* instance, OfxPropertySetHandle inArgs,
                         OfxPropertySetHandle outArgs) {
  (void)common;
  (void)instance;
  (void)inArgs;
  (void)outArgs;
  // Restored parameter values are never reset here; nothing per instance is allocated.
  return kOfxStatOK;
}

OfxStatus destroyInstance(const OfxCommon& common, void* instance) {
  (void)common;
  (void)instance;
  return kOfxStatOK;
}

OfxStatus instanceChanged(const OfxCommon& common, void* instance, OfxPropertySetHandle inArgs,
                          OfxPropertySetHandle outArgs) {
  (void)common;
  (void)outArgs;
  std::string name;
  check(ofx::getPropString(g_common, inArgs, kOfxPropName, name), "changed parameter name");
  if (name == "shiftloomPreview") return previewAction([&](Preview& request) {
    const SourceClip clip(g_common, instance);
    const auto frame = evaluate(clip, request.role == 2 ? readText(fetchParams(instance).manifest) : "",
                                request.frame, request.role != 2);
    request.sample(frame.image.width, frame.image.height, [&](int x, int y) {
      return frame.image.data[std::size_t(y) * frame.image.width + x].data();
    });
  });
  if (name == kParamAnalyse || name == kParamGenerate) {
    JobGuard guard;
    if (!guard.acquired) return kOfxStatFailed;
    const Params p = fetchParams(instance);
    try {
      setStatus(p, name == kParamAnalyse ? "Analysing repeated frames…" : "Generating repairs…");
      return name == kParamAnalyse ? runAnalyse(instance) : runGenerate(instance);
    } catch (const std::exception& e) {
      setStatus(p, e.what());
      return kOfxStatFailed;
    }
  }
  if (name == kParamFrames || name == kParamEngine || name == "protectCuts") {
    refreshPendingLine(instance);
    return kOfxStatOK;
  }
  return kOfxStatReplyDefault;
}

const ofx::EffectCallbacks kCallbacks{describe, describeInContext, createInstance, destroyInstance,
                                      instanceChanged};

OfxStatus mainEntryImpl(const char* action, const void* handle, OfxPropertySetHandle inArgs,
                        OfxPropertySetHandle outArgs) {
  void* instance = const_cast<void*>(handle);
  try {
    if (action == nullptr) return kOfxStatErrBadHandle;
    if (std::strcmp(action, kOfxImageEffectActionIsIdentity) == 0) return identity(instance, inArgs, outArgs);
    if (std::strcmp(action, kOfxImageEffectActionRender) == 0) {
      const auto status = runRender(instance, inArgs);
      if (status == kOfxStatOK) ofx::clearError(g_common, instance);
      return status;
    }
    if (std::strcmp(action, kOfxImageEffectActionGetFramesNeeded) == 0) {
      return runFramesNeeded(instance, inArgs, outArgs);
    }
    return ofx::dispatchAction(g_common, kCallbacks, action, handle, inArgs, outArgs);
  } catch (const std::exception& e) {
    reportFailure(instance, e.what());
    return kOfxStatFailed;
  } catch (...) {
    return kOfxStatFailed;
  }
}

}  // namespace

// Writes a picture (top-first, placed at `domain`) into the Output clip for the render window.
// Pixels outside the window are left untouched. Tiled renders are supported: the output bounds may
// cover any subregion; the window must lie within both the output bounds and the full picture.
void writeOutput(OfxPropertySetHandle props, const OfxRectI& window, const fr::Image& picture,
                 const fr::Placement& domain) {
  const int bx1 = propInt(props, kOfxImagePropBounds, 0);
  const int by1 = propInt(props, kOfxImagePropBounds, 1);
  const int bx2 = propInt(props, kOfxImagePropBounds, 2);
  const int by2 = propInt(props, kOfxImagePropBounds, 3);
  const std::int64_t dx1 = domain.originX;
  const std::int64_t dy1 = domain.originY;
  // Tiled output is valid: require the window inside the output bounds and inside the full picture.
  if (window.x1 < bx1 || window.y1 < by1 || window.x2 > bx2 || window.y2 > by2) {
    throw fr::Error(fr::ErrorKind::Input, "Render window lies outside the Output bounds (unsupported)");
  }
  if (window.x1 < dx1 || window.y1 < dy1 || window.x2 > dx1 + static_cast<std::int64_t>(picture.width) ||
      window.y2 > dy1 + static_cast<std::int64_t>(picture.height)) {
    throw fr::Error(fr::ErrorKind::Input, "Render window lies outside the Source picture (unsupported)");
  }
  const std::string depth = propString(props, kOfxImageEffectPropPixelDepth);
  if (depth != kOfxBitDepthFloat) {
    throw fr::Error(fr::ErrorKind::Input, "Output pixel depth must be float (unsupported depth)");
  }
  const std::string components = propString(props, kOfxImageEffectPropComponents);
  int channels = 0;
  if (components == kOfxImageComponentRGBA) {
    channels = 4;
  } else if (components == kOfxImageComponentRGB) {
    channels = 3;
  } else {
    throw fr::Error(fr::ErrorKind::Input, "Output components must be RGBA or RGB (unsupported components)");
  }
  const int rowBytes = propInt(props, kOfxImagePropRowBytes, 0);
  void* base = nullptr;
  check(g_common.suites().property->propGetPointer(props, kOfxImagePropData, 0, &base), "Output pixel data");
  if (base == nullptr) throw fr::Error(fr::ErrorKind::Input, "Output pixel data is missing");

  const std::int64_t xStart = std::max<std::int64_t>(window.x1, bx1);
  const std::int64_t xEnd = std::min<std::int64_t>(window.x2, bx2);
  const std::int64_t yStart = std::max<std::int64_t>(window.y1, by1);
  const std::int64_t yEnd = std::min<std::int64_t>(window.y2, by2);
  for (std::int64_t y = yStart; y < yEnd; ++y) {
    char* rowPtr = static_cast<char*>(base) + static_cast<std::ptrdiff_t>(y - by1) * rowBytes;
    float* row = reinterpret_cast<float*>(rowPtr);
    const std::uint32_t topRow = picture.height - 1 - static_cast<std::uint32_t>(y - dy1);
    for (std::int64_t x = xStart; x < xEnd; ++x) {
      const std::array<float, 4>& s =
          picture.data[static_cast<std::size_t>(topRow) * picture.width + static_cast<std::size_t>(x - dx1)];
      float* d = row + static_cast<std::size_t>(x - bx1) * channels;
      d[0] = s[0];
      d[1] = s[1];
      d[2] = s[2];
      if (channels == 4) d[3] = s[3];
    }
  }
}

// Resolves the packaged worker script next to this bundle. Report assumption: the packaged layout is
// <bundle>/Contents/Resources/tools/rife_worker.py. Empty when the bundle cannot be located.
#ifdef _WIN32
// UTF-8 text of a wide string, so a Unicode path reaches the worker unchanged. Empty on conversion failure.
std::string utf8FromWide(const std::wstring& wide) {
  if (wide.empty()) return "";
  const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr,
                                       nullptr);
  if (size <= 0) return "";
  std::string out(static_cast<std::size_t>(size), '\0');
  if (WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size, nullptr,
                          nullptr) <= 0) {
    return "";
  }
  return out;
}
#endif

std::string workerScriptPath() {
  std::filesystem::path binary;
#ifdef _WIN32
  HMODULE handle = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&OfxGetPlugin), &handle) != 0) {
    constexpr DWORD kCapacity = 32768;
    std::wstring buffer(kCapacity, L'\0');
    const DWORD length = GetModuleFileNameW(handle, buffer.data(), kCapacity);
    // A length at capacity means the module path was truncated: treat the bundle as not located.
    if (length > 0 && length < kCapacity) binary = std::filesystem::path(std::wstring(buffer.data(), length));
  }
#else
  Dl_info info{};
  if (dladdr(reinterpret_cast<void*>(&OfxGetPlugin), &info) != 0 && info.dli_fname != nullptr) {
    binary = std::filesystem::path(info.dli_fname);
  }
#endif
  if (binary.empty()) return "";
  const std::filesystem::path script = binary.parent_path().parent_path() / "Resources" / "tools" / "rife_worker.py";
#ifdef _WIN32
  return utf8FromWide(script.wstring());
#else
  return script.string();
#endif
}

}  // namespace shiftloom::ofxfr

// ---------------------------------------------------------------------------------------------
// OpenFX entry points: one plug-in, Filter context, identifier com.shiftloom.FrameRepair.
// ---------------------------------------------------------------------------------------------

namespace {

extern "C" void shiftloomSetHost(OfxHost* host) { shiftloom::ofxfr::g_common.setHost(host); }

extern "C" OfxStatus shiftloomMainEntry(const char* action, const void* handle, OfxPropertySetHandle inArgs,
                                        OfxPropertySetHandle outArgs) {
  return shiftloom::ofxfr::mainEntryImpl(action, handle, inArgs, outArgs);
}

OfxPlugin makePlugin() {
  OfxPlugin plugin{};
  plugin.pluginApi = kOfxImageEffectPluginApi;
  plugin.apiVersion = kOfxImageEffectPluginApiVersion;
  plugin.pluginIdentifier = shiftloom::ofxfr::kPluginIdentifier;
  plugin.pluginVersionMajor = 1;
  plugin.pluginVersionMinor = 0;
  plugin.setHost = shiftloomSetHost;
  plugin.mainEntry = shiftloomMainEntry;
  return plugin;
}

}  // namespace

// The target builds with -fvisibility=hidden, and the SDK's OfxExport is plain `extern` on Linux, so the
// entry points carry an explicit default-visibility attribute (or dllexport on Windows).
#ifdef _WIN32
#define SHIFTLOOM_OFX_EXPORT extern "C" __declspec(dllexport)
#else
#define SHIFTLOOM_OFX_EXPORT extern "C" __attribute__((visibility("default")))
#endif

SHIFTLOOM_OFX_EXPORT int OfxGetNumberOfPlugins(void) { return 1; }

SHIFTLOOM_OFX_EXPORT OfxPlugin* OfxGetPlugin(int nth) {
  static OfxPlugin plugin = makePlugin();
  return nth == 0 ? &plugin : nullptr;
}

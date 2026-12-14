// Input digests, publication (S-3, S-4) and render verification (S-2a, F-4, M-3, M-5). T12.
#include "store/Internal.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <system_error>
#include <tuple>

namespace shiftloom::store {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void invalid(const std::string& what) { throw StoreError(Code::InvalidArgument, "result store: " + what); }

// Versioned alpha-only mask record "MA1K" v1 (SERIALIZATION.md). Not MA1E compatible.
class MaskIdentity {
public:
  explicit MaskIdentity(const MaskMeta& m)
      : fx_(m.format[0]), fy_(m.format[1]), w_(m.format[2]), h_(m.format[3]), l_(m.bbox[0]), b_(m.bbox[1]),
        r_(m.bbox[2]), t_(m.bbox[3]) {
    // Same field rules as image metadata, through the frozen validator.
    FrameMeta f;
    f.role = "source";
    f.channels = "RGB";
    f.frame = m.frame;
    f.rangeFirst = m.rangeFirst;
    f.rangeLast = m.rangeLast;
    f.time = m.time;
    f.timeOrigin = m.timeOrigin;
    f.fps = m.fps;
    f.par = m.par;
    f.view = m.view;
    std::copy(m.proxy, m.proxy + 2, f.proxy);
    std::copy(m.format, m.format + 4, f.format);
    std::copy(m.bbox, m.bbox + 4, f.bbox);
    ma::validateMeta(f);
    if (w_ > std::numeric_limits<std::int64_t>::max() / 4 / h_) invalid("mask size overflow");
    expected_ = static_cast<std::uint64_t>(w_) * static_cast<std::uint64_t>(h_);
    sha_.update("MA1K", 4);
    num(1, 4);
    str("mask");
    i64(m.frame);
    i64(m.rangeFirst);
    i64(m.rangeLast);
    for (const Rational& q : {m.time, m.timeOrigin, m.fps, m.par}) {
      i64(q.num);
      i64(q.den);
    }
    str(m.view);
    for (const Rational& q : m.proxy) {
      i64(q.num);
      i64(q.den);
    }
    for (std::int64_t v : m.format) i64(v);
    for (std::int64_t v : m.bbox) i64(v);
    num(1, 1);  // representation: 1 = float32 LE alpha
    num(expected_, 8);
    num(expected_ * 4, 8);
  }
  void add(const std::uint8_t* p, std::size_t pixels) {
    if (pixels > expected_ - seen_) invalid("mask: more pixels than the format covers");
    seen_ += pixels;
    static const std::uint8_t zero[4] = {0, 0, 0, 0};
    for (std::size_t i = 0; i < pixels; ++i) {
      const std::int64_t x = fx_ + col_, y = fy_ + row_;
      sha_.update(x >= l_ && x < r_ && y >= b_ && y < t_ ? p + 4 * i : zero, 4);
      if (++col_ == w_) {
        col_ = 0;
        ++row_;
      }
    }
  }
  Digest finish() {
    if (seen_ != expected_) invalid("mask: format pixel count mismatch");
    return sha_.finish();
  }

private:
  void num(std::uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) {
      const auto b = static_cast<std::uint8_t>(v >> (8 * i));
      sha_.update(&b, 1);
    }
  }
  void i64(std::int64_t v) { num(static_cast<std::uint64_t>(v), 8); }
  void str(const std::string& s) {
    num(s.size(), 4);
    sha_.update(s.data(), s.size());
  }
  ma::Sha256 sha_;
  std::uint64_t expected_ = 0, seen_ = 0;
  std::int64_t fx_, fy_, w_, h_, l_, b_, r_, t_, col_ = 0, row_ = 0;
};

class Digester final : public FrameConsumer {
public:
  explicit Digester(const InputKey& key) : key_(key) {}

  void image(const FrameMeta& m) override {
    const char* role = key_.role == Role::Source ? "source" : key_.role == Role::Target ? "target" : "";
    begin(m.frame, m.view);
    if (m.role != role) invalid("input role does not match the requested role");
    image_ = std::make_unique<ma::FrameIdentity>(m);
  }
  void mask(const MaskMeta& m) override {
    begin(m.frame, m.view);
    if (key_.role != Role::Mask) invalid("mask supplied for an image request");
    mask_ = std::make_unique<MaskIdentity>(m);
  }
  void pixels(const std::uint8_t* le, std::size_t count) override {
    if (image_) image_->addPixels(le, count);
    else if (mask_) mask_->add(le, count);
    else invalid("pixels supplied before metadata");
  }
  Digest finish() {
    if (image_) return image_->finish();
    if (mask_) return mask_->finish();
    invalid("input reader supplied no image");
  }

private:
  void begin(std::int64_t frame, const std::string& view) {
    if (image_ || mask_) invalid("input reader supplied metadata twice");
    if (frame != key_.frame || view != key_.view) invalid("input frame/view does not match the request");
  }
  const InputKey& key_;
  std::unique_ptr<ma::FrameIdentity> image_;
  std::unique_ptr<MaskIdentity> mask_;
};

Reason changedReason(Role role) {
  return role == Role::Source ? Reason::SourceChanged : role == Role::Target ? Reason::TargetChanged : Reason::MaskChanged;
}

[[noreturn]] void refuse(Kind kind, std::int64_t frame, Reason reason) {
  throw StoreError(Code::RenderRefused, renderFailureText(kind, frame, reason), reason);
}

// Reads exactly the recorded bytes and verifies them; no symlink is followed out of the generation.
std::vector<std::uint8_t> loadVerified(const fs::path& dir, const FileRecord& f, Kind kind, std::int64_t frame) {
  std::error_code ec;
  const fs::path file = dir / detail::fromUtf8(f.name);
  for (const fs::path& p : {dir.parent_path(), dir, file}) {
    const fs::file_status s = fs::symlink_status(p, ec);
    if (s.type() == fs::file_type::not_found) refuse(kind, frame, Reason::MissingFile);
    if (ec || s.type() != (p == file ? fs::file_type::regular : fs::file_type::directory))
      refuse(kind, frame, Reason::DamagedFile);
  }
  const std::uintmax_t size = fs::file_size(file, ec);
  if (ec || size != f.size || size > std::numeric_limits<std::size_t>::max()) refuse(kind, frame, Reason::DamagedFile);
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  std::ifstream in(file, std::ios::binary);
  if (!bytes.empty()) in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!in) refuse(kind, frame, Reason::DamagedFile);
  ma::Sha256 sha;
  sha.update(bytes.data(), bytes.size());
  if (sha.finish() != f.sha256) refuse(kind, frame, Reason::DamagedFile);
  return bytes;
}

const InputRecord* findInput(const std::vector<InputRecord>& inputs, const InputKey& key) {
  for (const InputRecord& in : inputs)
    if (in.key == key) return &in;
  return nullptr;
}

void checkSnapshot(const Snapshot& s, const Manifest& m) {
  if (m.kind == Kind::FrameRepair && s.maskConnected) invalid("Frame Repair has no mask");
  if (std::none_of(s.outputs.begin(), s.outputs.end(), [](const OutputRecord& o) { return o.state == OutputState::Resolved; }))
    throw StoreError(Code::NothingToPublish, "result store: no frame was resolved; the previous result is kept");
  std::set<std::pair<std::int64_t, std::string>> seen;
  for (const OutputRecord& o : s.outputs) {
    if (!seen.emplace(o.frame, o.view).second) invalid("duplicate output frame");
    if (o.state != OutputState::Resolved && o.state != OutputState::Unresolved) invalid("unknown output state");
    for (const InputKey& key : o.required)
      if (!findInput(m.inputs, key)) invalid("required input was not recorded");
    // The same structural floor parseManifest enforces: incomplete evidence never reaches publication.
    if (const char* why = detail::outputStructureError(m.kind, s.maskConnected, o)) invalid(why);
  }
}

}  // namespace

Digest digestInput(const InputKey& key, const InputReader& reader) {
  if (!reader) invalid("no input reader");
  Digester d(key);
  reader(key, d);
  return d.finish();
}

std::string renderFailureText(Kind kind, std::int64_t frame, Reason reason) {
  const char* why = "";
  switch (reason) {
    case Reason::None: why = "unknown"; break;
    case Reason::MissingFile: why = kind == Kind::FrameRepair ? "missing file" : "saved sample missing"; break;
    case Reason::DamagedFile: why = kind == Kind::FrameRepair ? "damaged file" : "saved sample damaged"; break;
    case Reason::SourceChanged: why = "Source changed"; break;
    case Reason::TargetChanged: why = "Target changed"; break;
    case Reason::MaskChanged: why = "mask changed"; break;
    case Reason::NewerPlugin: why = "made by a newer plug-in"; break;
    case Reason::DamagedRecord: why = "damaged saved record"; break;
  }
  if (kind == Kind::FrameRepair)
    return "Shiftloom Frame Repair: frame " + std::to_string(frame) + " has no saved repair (" + why +
           "). Press Generate to repair it again.";
  return "Shiftloom Motion Align: Target frame " + std::to_string(frame) + " no longer matches the analysis (" + why +
         "). Press Analyse again.";
}

Pending pendingChanges(const Manifest& active, const Settings& settings, const Edits& edits) {
  Pending p;
  p.edits = detail::canonicalEdits(edits) != detail::canonicalEdits(active.snapshot.edits);
  p.settings = detail::canonicalSettings(settings) != detail::canonicalSettings(active.snapshot.settings);
  return p;
}

RenderResult verifyForRender(const Manifest& active, std::int64_t frame, const std::string& view, bool maskConnected,
                             const InputReader& reader) {
  const Kind kind = active.kind;
  RenderResult result;
  result.record = active.find(frame, view);
  if (!result.record) {
    if (kind == Kind::MotionAlign) refuse(kind, frame, Reason::TargetChanged);
    // A frame requested only for other views has no saved repair for this one.
    for (const OutputRecord& o : active.snapshot.outputs)
      if (o.frame == frame) refuse(kind, frame, Reason::MissingFile);
    result.passthrough = true;
    return result;
  }
  const OutputRecord& o = *result.record;
  if (kind == Kind::FrameRepair && o.state == OutputState::Unresolved) {
    result.passthrough = true;
    return result;
  }
  if (kind == Kind::MotionAlign && maskConnected != active.snapshot.maskConnected) refuse(kind, frame, Reason::MaskChanged);
  for (const InputKey& key : o.required) {
    const InputRecord* in = findInput(active.inputs, key);
    if (!in) refuse(kind, frame, Reason::DamagedRecord);
    if (digestInput(key, reader) != in->digest) refuse(kind, frame, changedReason(key.role));
  }
  const fs::path dir = detail::fromUtf8(active.root) / active.instanceUid / active.generationUuid;
  for (const std::string& name : o.files) {
    const auto f = std::find_if(active.files.begin(), active.files.end(), [&](const FileRecord& r) { return r.name == name; });
    if (f == active.files.end()) refuse(kind, frame, Reason::DamagedRecord);
    result.files.push_back(loadVerified(dir, *f, kind, frame));
  }
  return result;
}

PublishJob::PublishJob(Kind kind, const std::string& resultsRoot) {
  const fs::path root = detail::fromUtf8(resultsRoot);
  if (!root.is_absolute()) invalid("the results root must be absolute");
  manifest_.kind = kind;
  manifest_.root = root.u8string();
  manifest_.instanceUid = detail::newUuid();
  manifest_.generationUuid = detail::newUuid();
  const fs::path instance = root / manifest_.instanceUid;
  const fs::path staging = instance / (".staging-" + manifest_.generationUuid);
  detail::createDirectoriesDurable(instance);
  std::error_code ec;
  if (!fs::create_directory(staging, ec) || ec) throw StoreError(Code::Io, "result store: cannot create the staging folder");
  const fs::path scratch = fs::temp_directory_path(ec) / ("shiftloom-job-" + manifest_.generationUuid);
  if (ec || !fs::create_directory(scratch, ec) || ec) {
    fs::remove(staging, ec);
    throw StoreError(Code::Io, "result store: cannot create the scratch folder");
  }
  instanceDir_ = instance.u8string();
  staging_ = staging.u8string();
  scratch_ = scratch.u8string();
}

PublishJob::~PublishJob() {
  std::error_code ec;
  if (!published_) {
    fs::remove_all(detail::fromUtf8(staging_), ec);
    // Each job owns a fresh instance UUID. Never recursively remove its parent.
    const auto instance = detail::fromUtf8(instanceDir_);
    if (fs::is_directory(fs::symlink_status(instance, ec))) fs::remove(instance, ec);
  }
  fs::remove_all(detail::fromUtf8(scratch_), ec);
}

Digest PublishJob::recordInput(const InputKey& key, const InputReader& reader) {
  if (used_) invalid("the job has already published");
  const Digest d = digestInput(key, reader);
  recordInputDigest(key, d);
  return d;
}

void PublishJob::recordInputDigest(const InputKey& key, const Digest& d) {
  if (used_) invalid("the job has already published");
  if (key.view.empty() || (key.role != Role::Source && key.role != Role::Target && key.role != Role::Mask))
    invalid("invalid input role or view");
  if (const InputRecord* old = findInput(manifest_.inputs, key)) {
    if (old->digest != d)
      throw StoreError(Code::InputsChanged, "Inputs or settings changed during Generate/Analyse; press again");
  } else {
    manifest_.inputs.push_back({key, d});
  }
}

bool PublishJob::availablePayloadBytes(std::uintmax_t& bytes) const {
  std::error_code ec;
  const auto space = fs::space(detail::fromUtf8(staging_), ec);
  if (ec || space.available == std::uintmax_t(-1)) return false;
  bytes = space.available;
  return true;
}

void PublishJob::addPayload(const std::string& name, const void* data, std::size_t size) {
  if (used_) invalid("the job has already published");
  if (!detail::validPayloadName(name)) invalid("payload name must be a plain file name: " + name);
  detail::writeFileDurable(detail::fromUtf8(staging_) / detail::fromUtf8(name), data, size);
  ma::Sha256 sha;
  sha.update(data, size);
  manifest_.files.push_back({name, size, sha.finish()});
}

Manifest PublishJob::publish(const Snapshot& snapshot, const PublishCallbacks& cb) {
  if (used_) invalid("the job has already published");
  if (!cb.reader || !cb.settings || !cb.edits || !cb.switchManifest) invalid("missing publication callback");
  if (manifest_.kind == Kind::MotionAlign && !cb.maskConnected) invalid("missing mask state callback");
  const auto checkCancel = [&] {
    if (cb.cancelled && cb.cancelled()) throw StoreError(Code::Cancelled, "result store: cancelled");
  };
  const auto changed = [] {
    throw StoreError(Code::InputsChanged, "Inputs or settings changed during Generate/Analyse; press again");
  };
  checkCancel();
  checkSnapshot(snapshot, manifest_);
  Manifest next = manifest_;
  next.snapshot = snapshot;
  const std::string text = serializeManifest(next);  // fails before anything is published

  // S-3: fresh re-read of every evaluated input, then the settings and edit identity.
  for (const InputRecord& in : next.inputs) {
    checkCancel();
    if (digestInput(in.key, cb.reader) != in.digest) changed();
  }
  if (cb.maskConnected && cb.maskConnected() != snapshot.maskConnected) changed();
  if (detail::canonicalSettings(cb.settings()) != detail::canonicalSettings(snapshot.settings)) changed();
  if (detail::canonicalEdits(cb.edits()) != detail::canonicalEdits(snapshot.edits)) changed();
  checkCancel();

  const fs::path staging = detail::fromUtf8(staging_);
  detail::flushDirectory(staging);
  // Cancellation is rechecked immediately before the durable rename: cancelling here removes only this
  // job's own staging folder and keeps the previous manifest active.
  checkCancel();
  if (cb.beforeRename) cb.beforeRename();
  used_ = true;
  // From the rename on, the generation is immutable and is never removed, whatever fails afterwards.
  detail::renameDurable(staging, detail::fromUtf8(instanceDir_) / next.generationUuid, published_);

  // After the rename a cancellation leaves the new generation unreferenced and the previous manifest
  // active; the cancellation is still reported.
  checkCancel();
  bool switched = false;
  std::string why;
  try {
    switched = cb.switchManifest(text);
  } catch (const std::exception& error) {
    why = std::string(": ") + error.what();
  }
  if (!switched)
    throw StoreError(Code::ManifestSwitchFailed, "result store: the new result could not be saved to the project" + why +
                                                     "; the previous result is kept");
  return next;
}

}  // namespace shiftloom::store

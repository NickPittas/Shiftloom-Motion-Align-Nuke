// Shared immutable result store for Frame Repair and Motion Align (plan R3.1 S-1..S-4, F-4, M-3, M-5). T12.
//
// Host independent. The adapter (T16-T19) supplies authoritative native frame numbers, view names, full-scale evaluated
// pixels, current settings/edits and the host parameter write. The store never invents a view or an instance identity,
// never regenerates, never deletes a published generation and never touches original media.
// Encodings: store/SERIALIZATION.md. All strings and paths are UTF-8. All failures throw (StoreError, or whatever the
// adapter's own callback threw).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "engine/ContentIdentity.h"

namespace shiftloom::store {

using ma::Digest;
using ma::FrameMeta;
using ma::Rational;

constexpr std::uint32_t kManifestVersion = 1;

enum class Kind : std::uint8_t { FrameRepair = 1, MotionAlign = 2 };
enum class Role : std::uint8_t { Source = 1, Target = 2, Mask = 3 };

// One evaluated input image. `frame` is the native frame number, `view` the adapter's authoritative view name.
// Version 1 records full scale only (both proxies [1,1]).
struct InputKey {
  Role role = Role::Source;
  std::int64_t frame = 0;
  std::string view;
};
bool operator==(const InputKey& a, const InputKey& b);

struct InputRecord {
  InputKey key;
  Digest digest{};
};

// Match mask metadata. Same field rules as FrameMeta; the representation is one float32 alpha value per pixel.
struct MaskMeta {
  std::int64_t frame = 0;
  std::int64_t rangeFirst = 0;
  std::int64_t rangeLast = 0;
  Rational time;
  Rational timeOrigin;
  Rational fps;
  Rational par;
  std::string view;
  Rational proxy[2];
  std::int64_t format[4] = {0, 0, 0, 0};  // x, y, w, h
  std::int64_t bbox[4] = {0, 0, 0, 0};    // l, b, r, t half-open
};

// Receives one input image. Call exactly one of image()/mask(), then pixels() until the FULL format (w*h) is supplied:
// rows bottom-to-top, columns left-to-right in host coordinates. Source/Target: interleaved little-endian RGBA32F
// (16 bytes per pixel, alpha lane ignored for "RGB"). Mask: little-endian float32 alpha only (4 bytes per pixel).
class FrameConsumer {
public:
  virtual void image(const FrameMeta& meta) = 0;
  virtual void mask(const MaskMeta& meta) = 0;
  virtual void pixels(const std::uint8_t* le, std::size_t count) = 0;

protected:
  ~FrameConsumer() = default;
};

// Evaluates one input at full scale and feeds it to the consumer. MUST throw if the image cannot be read in full
// (a failed read of a connected mask is an error, never an absent mask).
using InputReader = std::function<void(const InputKey&, FrameConsumer&)>;

// Digest of one input as the reader delivers it now.
Digest digestInput(const InputKey& key, const InputReader& reader);

// Every output-affecting parameter as name/value text. Order does not matter; names must be unique. The adapter must
// format values deterministically (the same value always gives the same text).
using Settings = std::vector<std::pair<std::string, std::string>>;
Digest settingsRevision(const Settings& settings);

// Edit identity. Fill only the fields the product uses; leave the rest default.
struct Edits {
  std::vector<Rational> markerStarts;  // AE Frame Repair: exact Source-layer marker start times, in host order
  std::string frames;                  // Nuke Frame Repair: normalised Frames text
  std::vector<std::pair<std::int64_t, std::int64_t>> pairs;  // Motion Align: normalised (target, source) pairs
  bool holdEnabled = false;
  std::int64_t holdFrame = 0;  // ignored while holdEnabled is false
};

enum class OutputState : std::uint8_t {
  Resolved = 1,    // has a saved result / recipe
  Unresolved = 2,  // requested but not repairable / not solvable
};

// One output frame of the publication (FR: a requested frame; MA: a Target frame).
struct OutputRecord {
  std::int64_t frame = 0;
  std::string view;
  OutputState state = OutputState::Resolved;
  std::vector<InputKey> required;    // inputs render must verify (FR: frame + donors; MA: Target, donors, mask)
  std::vector<std::string> files;    // payload names added with PublishJob::addPayload
  std::vector<std::uint8_t> recipe;  // adapter-serialised recipe (method, times, weight, ...), opaque to the store
};

struct Snapshot {
  Settings settings;
  Edits edits;
  bool maskConnected = false;  // MA only
  std::vector<OutputRecord> outputs;
};

struct FileRecord {
  std::string name;
  std::uint64_t size = 0;
  Digest sha256{};
};

// The published record kept in the project parameter. It is the active snapshot (S-2a).
struct Manifest {
  Kind kind = Kind::FrameRepair;
  std::string instanceUid;
  std::string generationUuid;
  std::string root;  // absolute results root at write time
  Snapshot snapshot;
  std::vector<InputRecord> inputs;
  std::vector<FileRecord> files;

  std::string relativeGeneration() const { return instanceUid + "/" + generationUuid; }
  // nullptr if (frame, view) has no record.
  const OutputRecord* find(std::int64_t frame, const std::string& view) const;
};

// Printable ASCII, safe for a string or arbitrary-data host parameter.
std::string serializeManifest(const Manifest& manifest);
// Throws StoreError NewerVersion or DamagedManifest. An empty parameter means "no result": do not call this.
Manifest parseManifest(const std::string& text);
// Native single-view repair limits, enforced before decoding containers.
Manifest parseRepairManifest(const std::string& text);

enum class Code {
  InvalidArgument,
  Io,
  Cancelled,
  NothingToPublish,      // empty or wholly unresolved
  InputsChanged,         // S-3 refusal
  ManifestSwitchFailed,  // generation left published and unreferenced; previous manifest stays
  NewerVersion,
  DamagedManifest,
  RenderRefused,  // see Reason
};

enum class Reason {
  None,
  MissingFile,
  DamagedFile,
  SourceChanged,
  TargetChanged,
  MaskChanged,
  NewerPlugin,
  DamagedRecord,
};

class StoreError : public std::runtime_error {
public:
  StoreError(Code code, const std::string& message, Reason reason = Reason::None)
      : std::runtime_error(message), code_(code), reason_(reason) {}
  Code code() const noexcept { return code_; }
  Reason reason() const noexcept { return reason_; }

private:
  Code code_;
  Reason reason_;
};

// The F-4 / M-5 sentence. Also use it for a parseManifest failure during render (NewerPlugin / DamagedRecord).
std::string renderFailureText(Kind kind, std::int64_t frame, Reason reason);

// Pending-edit comparison for Status only (S-2a). Render never calls this.
struct Pending {
  bool edits = false;     // FR: "Markers/Frames changed since Generate"
  bool settings = false;  // "Settings changed since Analyse"
};
Pending pendingChanges(const Manifest& active, const Settings& settings, const Edits& edits);

struct RenderResult {
  bool passthrough = false;              // FR: not requested or not repairable; render the Source unchanged
  const OutputRecord* record = nullptr;  // points into the manifest; null only for unrequested FR frames
  std::vector<std::vector<std::uint8_t>> files;  // verified bytes, in record->files order
};

// Verifies the required inputs against the active snapshot, then loads and verifies the saved files. Never reads live
// settings, never writes anything. Throws StoreError RenderRefused with the F-4 / M-5 text; reader errors propagate.
RenderResult verifyForRender(const Manifest& active, std::int64_t frame, const std::string& view, bool maskConnected,
                             const InputReader& reader);

// Per-user results root: %LOCALAPPDATA%\ShiftloomPlugins\results or $XDG_DATA_HOME/ShiftloomPlugins/results
// (~/.local/share when unset).
std::string defaultResultsRoot();

struct PublishCallbacks {
  InputReader reader;                  // fresh evaluation of every recorded input
  std::function<Settings()> settings;  // current values
  std::function<Edits()> edits;        // current values (AE: marker start times only)
  std::function<bool()> maskConnected;  // required for Motion Align
  std::function<bool()> cancelled;      // optional
  // Writes the manifest text to the project parameter. Return false (or throw) on failure.
  std::function<bool(const std::string& manifestText)> switchManifest;
  std::function<void()> beforeRename;  // optional final host identity check after the last pre-rename progress update
};

// One publication attempt with a fresh instance UID and generation UUID (S-4). Owns its staging directory and a
// scratch directory and removes only those. Destroying the job without a successful publish() keeps the previous
// result untouched.
class PublishJob {
public:
  PublishJob(Kind kind, const std::string& resultsRoot);  // absolute root
  ~PublishJob();
  PublishJob(const PublishJob&) = delete;
  PublishJob& operator=(const PublishJob&) = delete;

  const std::string& scratchDirectory() const noexcept { return scratch_; }

  // Records the digest of an evaluated input. Record every Source/Target/mask image the job evaluates. Recording a
  // key twice with different pixels throws InputsChanged.
  Digest recordInput(const InputKey& key, const InputReader& reader);

  // Accept evidence already computed by digestInput during acquisition.
  // publish() still independently verifies every recorded input.
  void recordInputDigest(const InputKey& key, const Digest& digest);
  bool availablePayloadBytes(std::uintmax_t& bytes) const;

  // Writes and flushes one payload file. `name` is a plain file name [A-Za-z0-9._-], not starting with '.'.
  void addPayload(const std::string& name, const void* data, std::size_t size);

  // Re-reads all inputs, settings and edits, publishes the generation atomically and switches the manifest.
  Manifest publish(const Snapshot& snapshot, const PublishCallbacks& callbacks);

private:
  Manifest manifest_;
  std::string instanceDir_, staging_, scratch_;
  bool published_ = false;
  bool used_ = false;
};

}  // namespace shiftloom::store

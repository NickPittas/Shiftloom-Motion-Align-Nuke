#include "engine/perf/Face.h"

#include <cerrno>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <deque>
#include <iterator>
#include <mutex>
#include <unordered_map>

#include "engine/perf/Json.h"
#include "engine/perf/TrackerPool.h"

namespace shiftloom::ma::perf {
namespace {

constexpr std::size_t kModelBytes = 3758596;
const char* const kModelSha = "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff";
const char* const kPython = "3.12.9";
constexpr std::size_t kHeaderLimit = 1024;
constexpr std::size_t kReplyLimit = 256 * 1024;
constexpr std::size_t kLandmarks = 478;
constexpr std::size_t kScores = 52;
const char* const kWho = "the face worker";

[[noreturn]] void notProvisioned(const std::string& what) { workerNotProvisioned("face", what); }
[[noreturn]] void invalid(const std::string& what) { broke("the face worker's reply is invalid: " + what); }

std::vector<FaceObservation> checkReply(const Json& value, const FaceKey& key, std::uint32_t width, std::uint32_t height) {
  const Json* v = value.get("v");
  if (!v || !v->isNumber(1)) invalid("protocol version");
  const Json* seq = value.get("seq");
  if (!seq || !seq->isNumber(static_cast<double>(key.seq))) invalid("sequence");
  const Json* stream = value.get("stream");
  if (!stream || !stream->isString(key.stream == Stream::Target ? "target" : "source")) invalid("stream");
  const Json* graph = value.get("graph");
  if (!graph || !graph->isNumber(static_cast<double>(key.graph))) invalid("graph frame");
  const Json* error = value.get("error");
  if (error && error->type == Json::Type::String) broke(error->text);
  const Json* faces = value.get("faces");
  if (!faces || faces->type != Json::Type::Array) invalid("neither faces nor an error");
  if (faces->items.size() > 2) invalid("more than two faces");
  std::vector<FaceObservation> out;
  for (const Json& face : faces->items) {
    FaceObservation o;
    const Json* xyz = face.get("xyz");
    if (!xyz || xyz->type != Json::Type::Array) invalid("a face has no landmarks");
    if (xyz->items.size() != kLandmarks) invalid("a face's landmark count");
    const double scale[3] = {double(width), double(height), double(width)};
    for (const Json& point : xyz->items) {
      if (point.type != Json::Type::Array || point.items.size() != 3) invalid("a landmark is not a triple");
      std::array<float, 3> q{};
      for (int c = 0; c < 3; ++c) q[c] = finiteFloat(point.items[c], scale[c], "a nonfinite landmark", kWho);
      o.xyz.push_back(q);
    }
    const Json* scores = face.get("scores");
    if (!scores || scores->type != Json::Type::Object) invalid("a face has no scores");
    if (scores->fields.size() != kScores) invalid("a face's score count");
    for (const auto& f : scores->fields) o.scores[f.first] = finiteFloat(f.second, 1.0, "a nonfinite score", kWho);
    const Json* matrix = face.get("matrix");
    if (!matrix || matrix->type != Json::Type::Array) invalid("a face has no matrix");
    if (matrix->items.size() != 4) invalid("a face's matrix shape");
    for (int r = 0; r < 4; ++r) {
      const Json& row = matrix->items[r];
      if (row.type != Json::Type::Array || row.items.size() != 4) invalid("a face's matrix shape");
      for (int c = 0; c < 4; ++c) o.matrix[r][c] = finiteFloat(row.items[c], 1.0, "a nonfinite matrix value", kWho);
    }
    out.push_back(std::move(o));
  }
  return out;
}

}  // namespace

FaceProvision appFaceProvision(const std::string& dataDir, const std::string& toolsDir, const std::string& scratchDir) {
  namespace fs = std::filesystem;
  const fs::path data = fs::u8path(dataDir), tools = fs::u8path(toolsDir);
  FaceProvision p;
  p.root = (data / "python" / "motion-align-face" / "1.4.0").u8string();
  p.worker = (tools / "motion_align_face.py").u8string();
  p.lock = (tools / "motion-align-face-lock.txt").u8string();
  p.model = (data / "models" / "motion-align-face" / "float16-1" / "face_landmarker.task").u8string();
  p.scratch = scratchDir;
  return p;
}

void verifyFaceProvision(const FaceProvision& provision) {
  namespace fs = std::filesystem;
  std::error_code ec;
  if (!fs::is_regular_file(fs::u8path(provision.worker), ec)) notProvisioned("the face worker script (motion_align_face.py)");
  if (!fs::is_regular_file(fs::u8path(provision.lock), ec)) notProvisioned("the face wheel lock (motion-align-face-lock.txt)");
  ReceiptSpec spec;
  spec.subject = "face";
  spec.prefix = "Face";
  spec.pythonVersion = kPython;
  spec.protocol = 1;
  spec.root = provision.root;
  spec.lock = provision.lock;
  spec.model = provision.model;
  spec.modelBytes = kModelBytes;
  spec.modelSha256 = kModelSha;
  verifyReceipt(spec);
}

FaceSession::FaceSession(const FaceProvision& provision, const CancelFn& cancelled) : cancelled_(cancelled) {
  namespace fs = std::filesystem;
  std::error_code ec;
  verifyFaceProvision(provision);
  const std::string python = workerPython(provision.root);
  std::vector<std::pair<std::string, std::string>> env{{"PYTHONNOUSERSITE", "1"}, {"PYTHONDONTWRITEBYTECODE", "1"}};
  if (!provision.scratch.empty()) {
    fs::create_directories(fs::u8path(provision.scratch), ec);
    for (const char* name : {"TMP", "TEMP", "TMPDIR"}) env.emplace_back(name, provision.scratch);
  }
  checkCancel(cancelled_);
  std::string error;
  try {
    if (!process_.start({python, "-I", "-B", "-u", provision.worker, "--model", provision.model}, env, error))
      broke("Could not start the face worker: " + error);
    checkCancel(cancelled_);
  } catch (...) {
    // start can throw after acquiring the child. The caller does not own
    // a completed FaceSession yet, so check settlement here before unwinding.
    stop();
    throw;
  }
}

Measurement FaceSession::prepare(const FaceKey& key, const Picture& picture) {
  Measurement m;
  m.key = key;
  m.width = picture.formatWidth;
  m.height = picture.formatHeight;
  toRgb8(picture, m.rgb, &m.valid);
  return m;
}

Measurement FaceSession::detect(const FaceKey& key, const Picture& picture) {
  if (isCancelled(cancelled_)) {
    stop();
    cancelledError();
  }
  Measurement m = prepare(key, picture);
  ask(m);
  return m;
}

void FaceSession::ask(Measurement& m) {
  const FaceKey& key = m.key;
  const std::string header = std::string("{\"v\":1,\"seq\":") + std::to_string(key.seq) + ",\"stream\":" +
                             (key.stream == Stream::Target ? "\"target\"" : "\"source\"") + ",\"graph\":" + std::to_string(key.graph) +
                             ",\"w\":" + std::to_string(m.width) + ",\"h\":" + std::to_string(m.height) +
                             ",\"bytes\":" + std::to_string(m.rgb.size()) + "}";
  if (header.size() > kHeaderLimit) broke("the face request header is too large");
  std::vector<std::uint8_t> request;
  request.reserve(4 + header.size() + m.rgb.size());
  for (int shift = 24; shift >= 0; shift -= 8) request.push_back(static_cast<std::uint8_t>(header.size() >> shift));
  request.insert(request.end(), header.begin(), header.end());
  request.insert(request.end(), m.rgb.begin(), m.rgb.end());
  const std::string reply = exchange(process_, request, kReplyLimit, cancelled_, kWho);
  Json value;
  if (!Json::parse(reply, value)) {
    stop();
    broke("the face worker returned invalid, duplicate or excessive JSON data");
  }
  try {
    m.faces = checkReply(value, key, m.width, m.height);
  } catch (const Error&) {
    stop();
    throw;
  }
  if (isCancelled(cancelled_)) {
    stop();
    cancelledError();
  }
}

void FaceSession::stop() {
  try {
    stopWorker(process_, kWho);
  } catch (const WorkerExitUnconfirmed&) {
    throw FaceWorkerExitUnconfirmed();
  }
}

void FaceSession::finish() { finishWorker(process_, cancelled_, kWho); }

// ---- FaceTracker -------------------------------------------------------------------------------------------------

namespace {

// Kept faces (D11): key = digest of the RGB bytes + size + model digest. Failures are never kept; the oldest go first.
constexpr std::size_t kKeptPictures = 5000;

class KeptFaces {
 public:
  bool find(const std::string& key, std::vector<FaceObservation>& out) {
    std::lock_guard<std::mutex> lock(m_);
    const auto it = map_.find(key);
    if (it == map_.end()) return false;
    out = it->second;
    return true;
  }
  void put(const std::string& key, const std::vector<FaceObservation>& value) {
    std::lock_guard<std::mutex> lock(m_);
    if (!map_.emplace(key, value).second) return;
    order_.push_back(key);
    while (order_.size() > kKeptPictures) {
      map_.erase(order_.front());
      order_.pop_front();
    }
  }

 private:
  std::mutex m_;
  std::unordered_map<std::string, std::vector<FaceObservation>> map_;
  std::deque<std::string> order_;
};

KeptFaces& keptFaces() {
  static KeptFaces faces;
  return faces;
}

// Starts its worker on the first picture that needs one (a picture with a kept answer never does).
class LazyFace {
 public:
  LazyFace(FaceProvision provision, CancelFn cancelled) : provision_(std::move(provision)), cancelled_(std::move(cancelled)) {}
  Measurement measure(const FaceKey& key, const Picture& picture) {
    return answer(FaceSession::prepare(key, picture));
  }
  Measurement answer(Measurement m) {
    checkCancel(cancelled_);
    const std::string kept = sha256Hex(m.rgb.data(), m.rgb.size()) + ":" + std::to_string(m.width) + "x" +
                             std::to_string(m.height) + ":" + kModelSha;
    if (keptFaces().find(kept, m.faces)) return m;
    if (!real_) real_ = std::make_unique<FaceSession>(provision_, cancelled_);
    real_->ask(m);
    keptFaces().put(kept, m.faces);
    return m;
  }
  void finish() {
    if (real_) real_->finish();
  }
  void stop() {
    if (real_) real_->stop();
  }

 private:
  FaceProvision provision_;
  CancelFn cancelled_;
  std::unique_ptr<FaceSession> real_;
};

}  // namespace

struct FaceTracker::Impl {
  SessionPool<LazyFace> pool;
  Impl(const FaceProvision& provision, std::size_t workers, CancelFn cancelled, std::function<void()> pump)
      : pool(
            workers,
            [provision](const CancelFn& c) -> std::unique_ptr<LazyFace> { return std::make_unique<LazyFace>(provision, c); },
            std::move(cancelled), std::move(pump)) {}
};

FaceTracker::FaceTracker(const FaceProvision& provision, std::size_t workers, CancelFn cancelled, std::function<void()> pump)
    : impl_(std::make_unique<Impl>(provision, workers, std::move(cancelled), std::move(pump))) {}

FaceTracker::~FaceTracker() = default;

void FaceTracker::submit(const FaceKey& key, std::shared_ptr<const Picture> picture, std::shared_ptr<FaceResult> result) {
  impl_->pool.submit([key, picture = std::move(picture), result = std::move(result)](LazyFace& session) mutable {
    result->measurement = session.measure(key, *picture);
    picture.reset();
    result->ready.store(true, std::memory_order_release);
  });
}

void FaceTracker::submitPlaced(const FaceKey& key, std::vector<std::uint8_t> rgb, std::uint32_t width, std::uint32_t height,
                               std::shared_ptr<FaceResult> result) {
  impl_->pool.submit([key, rgb = std::move(rgb), width, height, result = std::move(result)](LazyFace& session) mutable {
    Measurement m;
    m.key = key;
    m.width = width;
    m.height = height;
    m.rgb = std::move(rgb);
    result->measurement = session.answer(std::move(m));
    std::vector<std::uint8_t>().swap(result->measurement.rgb);
    std::vector<std::uint8_t>().swap(result->measurement.valid);
    result->ready.store(true, std::memory_order_release);
  });
}

void FaceTracker::finish() { impl_->pool.finish(); }

void FaceTracker::stop() { impl_->pool.stop(); }

}  // namespace shiftloom::ma::perf

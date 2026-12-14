#include "engine/perf/Face.h"

#include <cerrno>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "engine/perf/Json.h"

namespace shiftloom::ma::perf {
namespace {

constexpr std::size_t kModelBytes = 3758596;
const char* const kModelSha = "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff";
const char* const kPython = "3.12.9";
constexpr std::size_t kHeaderLimit = 1024;
constexpr std::size_t kReplyLimit = 256 * 1024;
constexpr std::size_t kLandmarks = 478;
constexpr std::size_t kScores = 52;
constexpr float kAlphaFloor = 1e-6f;

[[noreturn]] void notProvisioned(const std::string& what) {
  broke("Motion Align face measurements are not provisioned: missing " + what);
}
[[noreturn]] void invalid(const std::string& what) { broke("the face worker's reply is invalid: " + what); }

std::string readFile(const std::string& path, const std::string& what, std::size_t limit) {
  const auto file = std::filesystem::u8path(path);
  const auto fail = [&](const char* action, int code) {
    const auto detail = code ? " (errno " + std::to_string(code) + ")" : std::string();
    broke("Face: " + std::string(action) + " " + what + detail + ": " + path);
  };
  errno = 0;
  std::ifstream in(file, std::ios::binary);
  const int openError = errno;
  if (!in) fail("cannot open", openError);
  std::string out;
  char buffer[65536];
  while (in) {
    errno = 0;
    in.read(buffer, sizeof buffer);
    const int readError = errno;
    if (in.bad() || (in.fail() && !in.eof())) fail("cannot read", readError);
    const auto bytes = static_cast<std::size_t>(in.gcount());
    if (bytes > limit - out.size()) fail("oversized", 0);
    out.append(buffer, bytes);
  }
  if (!in.eof()) fail("incomplete read of", 0);
  return out;
}

float linearToSrgb(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }

// face.rs to_rgb8: the placed picture on the format grid, straight, sRGB u8; unsupported pixels are black.
void toRgb8(const Picture& p, Measurement& m) {
  const std::size_t w = p.formatWidth, h = p.formatHeight;
  m.width = p.formatWidth;
  m.height = p.formatHeight;
  m.rgb.assign(w * h * 3, 0);
  m.valid.assign(w * h, 0);
  for (std::int64_t y = 0; y < p.height; ++y) {
    const std::int64_t ty = y + p.originY;
    if (ty < 0 || ty >= static_cast<std::int64_t>(h)) continue;
    for (std::int64_t x = 0; x < p.width; ++x) {
      const std::int64_t tx = x + p.originX;
      if (tx < 0 || tx >= static_cast<std::int64_t>(w)) continue;
      const float* px = &p.rgba[(static_cast<std::size_t>(y) * p.width + static_cast<std::size_t>(x)) * 4];
      float v[3] = {px[0], px[1], px[2]};
      if (p.alpha != Alpha::None) {
        const float a = px[3];
        if (!std::isfinite(a) || a <= kAlphaFloor) continue;
        if (p.alpha == Alpha::Premultiplied)
          for (float& c : v) c /= a;
      }
      if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) continue;
      const std::size_t at = static_cast<std::size_t>(ty) * w + static_cast<std::size_t>(tx);
      for (int c = 0; c < 3; ++c) {
        const float clamped = std::fmin(std::fmax(v[c], 0.0f), 1.0f);
        m.rgb[at * 3 + c] = static_cast<std::uint8_t>(linearToSrgb(clamped) * 255.0f + 0.5f);
      }
      m.valid[at] = 1;
    }
  }
}

float finiteFloat(const Json& v, double scale, const char* what) {
  if (v.type != Json::Type::Number || !std::isfinite(v.number)) invalid(what);
  const float out = static_cast<float>(v.number * scale);
  if (!std::isfinite(out)) invalid(what);
  return out;
}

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
      for (int c = 0; c < 3; ++c) q[c] = finiteFloat(point.items[c], scale[c], "a nonfinite landmark");
      o.xyz.push_back(q);
    }
    const Json* scores = face.get("scores");
    if (!scores || scores->type != Json::Type::Object) invalid("a face has no scores");
    if (scores->fields.size() != kScores) invalid("a face's score count");
    for (const auto& f : scores->fields) o.scores[f.first] = finiteFloat(f.second, 1.0, "a nonfinite score");
    const Json* matrix = face.get("matrix");
    if (!matrix || matrix->type != Json::Type::Array) invalid("a face has no matrix");
    if (matrix->items.size() != 4) invalid("a face's matrix shape");
    for (int r = 0; r < 4; ++r) {
      const Json& row = matrix->items[r];
      if (row.type != Json::Type::Array || row.items.size() != 4) invalid("a face's matrix shape");
      for (int c = 0; c < 4; ++c) o.matrix[r][c] = finiteFloat(row.items[c], 1.0, "a nonfinite matrix value");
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

FaceSession::FaceSession(const FaceProvision& provision, const CancelFn& cancelled) : cancelled_(cancelled) {
  namespace fs = std::filesystem;
  const fs::path root = fs::u8path(provision.root);
  std::error_code ec;
  if (!fs::is_regular_file(fs::u8path(provision.worker), ec)) notProvisioned("the face worker script (motion_align_face.py)");
  if (!fs::is_regular_file(fs::u8path(provision.lock), ec)) notProvisioned("the face wheel lock (motion-align-face-lock.txt)");
  Json receipt;
  if (!Json::parse(readFile((root / "ready.json").u8string(), "the readiness receipt", 65536), receipt))
    notProvisioned("the readiness receipt is unreadable");
#ifdef _WIN32
  const char* platform = "windows-x86_64";
  const fs::path python = root / "venv" / "Scripts" / "python.exe";
#else
  const char* platform = "linux-x86_64";
  const fs::path python = root / "venv" / "bin" / "python";
#endif
  const Json* v = receipt.get("python");
  if (!v || !v->isString(kPython)) notProvisioned(std::string("the receipt names another Python than ") + kPython);
  v = receipt.get("platform");
  if (!v || !v->isString(platform)) notProvisioned(std::string("the receipt is for another platform than ") + platform);
  v = receipt.get("protocol");
  if (!v || !v->isNumber(1)) notProvisioned("the receipt names another protocol than 1");
  v = receipt.get("model_sha256");
  if (!v || !v->isString(kModelSha)) notProvisioned("the receipt names another face model");
  const std::string lock = readFile(provision.lock, "the wheel lock", 65536);
  v = receipt.get("lock_sha256");
  if (!v || !v->isString(sha256Hex(lock.data(), lock.size()))) notProvisioned("the installed wheel lock does not match the receipt");
  const std::string model = readFile(provision.model, "the face model", kModelBytes);
  if (model.size() != kModelBytes || sha256Hex(model.data(), model.size()) != kModelSha)
    notProvisioned("the face model does not match its pinned digest");
  if (!fs::is_regular_file(python, ec)) notProvisioned("the face Python environment");
  std::vector<std::pair<std::string, std::string>> env{{"PYTHONNOUSERSITE", "1"}, {"PYTHONDONTWRITEBYTECODE", "1"}};
  if (!provision.scratch.empty()) {
    fs::create_directories(fs::u8path(provision.scratch), ec);
    for (const char* name : {"TMP", "TEMP", "TMPDIR"}) env.emplace_back(name, provision.scratch);
  }
  checkCancel(cancelled_);
  std::string error;
  try {
    if (!process_.start({python.u8string(), "-I", "-B", "-u", provision.worker, "--model", provision.model}, env, error))
      broke("Could not start the face worker: " + error);
    checkCancel(cancelled_);
  } catch (...) {
    // start can throw after acquiring the child. The caller does not own
    // a completed FaceSession yet, so check settlement here before unwinding.
    stop();
    throw;
  }
}

Measurement FaceSession::detect(const FaceKey& key, const Picture& picture) {
  if (isCancelled(cancelled_)) {
    stop();
    cancelledError();
  }
  Measurement m;
  m.key = key;
  toRgb8(picture, m);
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
  std::string reply, error;
  const Status status = process_.exchange(request, kReplyLimit, reply, cancelled_, error);
  if (status == Status::Cancelled) cancelledError();
  if (status != Status::Ok) broke("the face worker stopped: " + error);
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
  return m;
}

void FaceSession::stop() {
  if (!process_.terminate()) throw FaceWorkerExitUnconfirmed();
}

void FaceSession::finish() {
  std::string error;
  const Status status = process_.finish(cancelled_, error);
  if (status == Status::Cancelled) cancelledError();
  if (status != Status::Ok) broke(error.empty() ? std::string("the face worker failed") : "the face worker failed: " + error);
}

}  // namespace shiftloom::ma::perf

#include "engine/perf/People.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>

#include "engine/NativeInput.h"
#include "engine/Proxy.h"
#include "engine/perf/Canvas.h"
#include "engine/perf/Json.h"
#include "engine/perf/Process.h"

namespace shiftloom::ma::perf {
namespace {

// ---- pose worker session -----------------------------------------------------------------------------------------

constexpr std::size_t kFaceModelBytes = 3758596;
const char* const kFaceModelSha = "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff";
constexpr std::size_t kPoseModelBytes = 9398198;
const char* const kPoseModelSha = "4eaa5eb7a98365221087693fcc286334cf0858e2eb6e15b506aa4a7ecdcec4ad";
const char* const kPython = "3.12.9";
constexpr std::size_t kHeaderLimit = 4 * 1024;
constexpr std::size_t kReplyLimit = 64 * 1024;
const char* const kWho = "the pose worker";
const char* const kNeedsSetup = "People needs the pose model. Run setup.";

[[noreturn]] void invalid(const std::string& what) { broke("the pose worker's reply is invalid: " + what); }

float unitOrNull(const Json& v, const char* what, bool& present) {
  present = v.type != Json::Type::Null;
  if (!present) return 0;
  const float f = finiteFloat(v, 1.0, what, kWho);
  if (f < 0 || f > 1) invalid(what);
  return f;
}

std::vector<Pose> checkReply(const Json& value, Role role, std::int64_t frame, std::uint64_t seq) {
  const Json* v = value.get("v");
  if (!v || !v->isNumber(1)) invalid("protocol version");
  const Json* s = value.get("seq");
  if (!s || !s->isNumber(static_cast<double>(seq))) invalid("sequence");
  const Json* stream = value.get("stream");
  if (!stream || !stream->isString(role == Role::Target ? "target" : "source")) invalid("stream");
  const Json* f = value.get("frame");
  if (!f || !f->isNumber(static_cast<double>(frame))) invalid("frame");
  const Json* error = value.get("error");
  if (error && error->type == Json::Type::String) broke(error->text);
  const Json* poses = value.get("poses");
  if (!poses || poses->type != Json::Type::Array) invalid("neither poses nor an error");
  if (poses->items.size() > kMaxPoses) invalid("more than eight poses");
  std::vector<Pose> out;
  out.reserve(poses->items.size());
  for (const Json& pose : poses->items) {
    const Json* lm = pose.get("lm");
    if (!lm || lm->type != Json::Type::Array) invalid("a pose has no landmarks");
    if (lm->items.size() != kPoseLandmarks) invalid("a pose's landmark count");
    Pose p;
    for (std::size_t i = 0; i < kPoseLandmarks; ++i) {
      const Json& q = lm->items[i];
      if (q.type != Json::Type::Array || q.items.size() != 4) invalid("a landmark is not a quadruple");
      PoseLandmark& l = p.landmarks[i];
      l.x = finiteFloat(q.items[0], 1.0, "a nonfinite landmark", kWho);
      l.y = finiteFloat(q.items[1], 1.0, "a nonfinite landmark", kWho);
      bool present = false;
      float c = unitOrNull(q.items[2], "a visibility outside 0..1", present);
      if (present) l.visibility = c;
      c = unitOrNull(q.items[3], "a presence outside 0..1", present);
      if (present) l.presence = c;
    }
    out.push_back(std::move(p));
  }
  return out;
}

// The Face model sits next to the Face runtime: <data>/python/motion-align-face/1.4.0 -> <data>/models/...
std::string faceModelOf(const std::string& root) {
  namespace fs = std::filesystem;
  fs::path p = fs::u8path(root);
  if (!p.has_filename()) p = p.parent_path();
  const fs::path data = p.parent_path().parent_path().parent_path();
  return (data / "models" / "motion-align-face" / "float16-1" / "face_landmarker.task").u8string();
}

void verifyPoseRuntime(const PoseProvision& provision) {
  namespace fs = std::filesystem;
  const auto needsSetup = []() { broke(kNeedsSetup); };
  std::error_code ec;
  if (!fs::is_regular_file(fs::u8path(provision.worker), ec) || !fs::is_regular_file(fs::u8path(provision.lock), ec)) needsSetup();
  try {
    ReceiptSpec spec;  // the Face receipt exactly as setup wrote it; nothing is added to it for the pose model
    spec.subject = "face";
    spec.prefix = "People";
    spec.pythonVersion = kPython;
    spec.protocol = 1;
    spec.root = provision.root;
    spec.lock = provision.lock;
    spec.model = faceModelOf(provision.root);
    spec.modelBytes = kFaceModelBytes;
    spec.modelSha256 = kFaceModelSha;
    verifyReceipt(spec);
    const std::string model = readFile(provision.model, "the pose model", kPoseModelBytes, "People");
    if (model.size() != kPoseModelBytes || sha256Hex(model.data(), model.size()) != kPoseModelSha) needsSetup();
  } catch (const Error& e) {
    if (e.status == Status::Cancelled) throw;
    needsSetup();
  }
}

class PoseSessionImpl final : public PoseSession {
 public:
  PoseSessionImpl(const PoseProvision& provision, const CancelFn& cancelled) : cancelled_(cancelled) {
    namespace fs = std::filesystem;
    verifyPoseRuntime(provision);
    const std::string python = workerPython(provision.root);
    std::vector<std::pair<std::string, std::string>> env{{"PYTHONNOUSERSITE", "1"}, {"PYTHONDONTWRITEBYTECODE", "1"}};
    std::error_code ec;
    if (!provision.scratch.empty()) {
      fs::create_directories(fs::u8path(provision.scratch), ec);
      for (const char* name : {"TMP", "TEMP", "TMPDIR"}) env.emplace_back(name, provision.scratch);
    }
    checkCancel(cancelled_);
    std::string error;
    try {
      if (!process_.start({python, "-I", "-B", "-u", provision.worker, "--model", provision.model}, env, error))
        broke("Could not start the pose worker: " + error);
      checkCancel(cancelled_);
    } catch (...) {
      stop();  // the caller does not own a completed session yet
      throw;
    }
  }

  std::vector<Pose> detect(Role role, std::int64_t frame, std::uint32_t width, std::uint32_t height,
                           const std::uint8_t* rgb, std::uint64_t seq) override {
    if (role != Role::Target && role != Role::Source) broke("People reads only the Target and the Source.");
    if (isCancelled(cancelled_)) {
      stop();
      cancelledError();
    }
    if (width == 0 || height == 0 || !rgb) broke("the pose worker was given an empty picture");
    const std::size_t bytes = static_cast<std::size_t>(checkedMul(checkedMul(width, height), 3));
    const std::string header = std::string("{\"v\":1,\"seq\":") + std::to_string(seq) + ",\"stream\":" +
                               (role == Role::Target ? "\"target\"" : "\"source\"") + ",\"frame\":" + std::to_string(frame) +
                               ",\"w\":" + std::to_string(width) + ",\"h\":" + std::to_string(height) +
                               ",\"bytes\":" + std::to_string(bytes) + "}";
    if (header.size() > kHeaderLimit) broke("the pose request header is too large");
    std::vector<std::uint8_t> request;
    request.reserve(4 + header.size() + bytes);
    for (int shift = 24; shift >= 0; shift -= 8) request.push_back(static_cast<std::uint8_t>(header.size() >> shift));
    request.insert(request.end(), header.begin(), header.end());
    request.insert(request.end(), rgb, rgb + bytes);
    const std::string reply = exchange(process_, request, kReplyLimit, cancelled_, kWho);
    Json value;
    if (!Json::parse(reply, value)) {
      stop();
      broke("the pose worker returned invalid, duplicate or excessive JSON data");
    }
    std::vector<Pose> poses;
    try {
      poses = checkReply(value, role, frame, seq);
    } catch (const Error&) {
      stop();
      throw;
    }
    if (isCancelled(cancelled_)) {
      stop();
      cancelledError();
    }
    return poses;
  }

  void finish() override { finishWorker(process_, cancelled_, kWho); }

  void stop() override {
    try {
      stopWorker(process_, kWho);
    } catch (const WorkerExitUnconfirmed&) {
      throw PoseWorkerExitUnconfirmed();
    }
  }

 private:
  CancelFn cancelled_;
  Process process_;
};

}  // namespace

const char* poseModelSha256() { return kPoseModelSha; }

std::unique_ptr<PoseSession> openPoseSession(const PoseProvision& provision, const CancelFn& cancelled) {
  return std::make_unique<PoseSessionImpl>(provision, cancelled);
}

PoseProvision appPoseProvision(const std::string& dataDir, const std::string& toolsDir, const std::string& scratchDir) {
  namespace fs = std::filesystem;
  const fs::path data = fs::u8path(dataDir), tools = fs::u8path(toolsDir);
  PoseProvision p;
  p.root = (data / "python" / "motion-align-face" / "1.4.0").u8string();
  p.worker = (tools / "motion_align_pose.py").u8string();
  p.lock = (tools / "motion-align-face-lock.txt").u8string();
  p.model = (data / "models" / "motion-align-pose" / "e356612" / "pose_landmarker_full.task").u8string();
  p.scratch = scratchDir;
  return p;
}

// ---- cached detections -------------------------------------------------------------------------------------------

PoseDetections::PoseDetections(std::size_t targetFrames, std::size_t sourceFrames, std::uint64_t budgetBytes) {
  const std::uint64_t worst = checkedMul(checkedAdd(targetFrames, sourceFrames), kPoseFrameBytesMax);
  if (worst > budgetBytes) refuse("Not enough memory for People detection. Shorten the range or free memory.");
  target_.resize(targetFrames);
  source_.resize(sourceFrames);
}

void PoseDetections::put(Role role, std::size_t index, const std::vector<Pose>& poses) {
  auto& list = role == Role::Target ? target_ : source_;
  if (role == Role::Mask || index >= list.size() || poses.size() > kMaxPoses) broke("a People detection is out of range");
  FramePoses f;
  f.detected = true;
  f.poses.reserve(poses.size());
  for (const Pose& pose : poses) {
    CachedPose c;
    for (std::size_t i = 0; i < kPoseLandmarks; ++i) {
      const PoseLandmark& l = pose.landmarks[i];
      c.lm[i].x = l.x;
      c.lm[i].y = l.y;
      if (l.visibility) c.lm[i].confidence = *l.visibility;
      else if (l.presence) c.lm[i].confidence = *l.presence;
      else {
        c.lm[i].confidence = 1;
        ++f.confidenceAbsent;
      }
    }
    f.poses.push_back(c);
  }
  list[index] = std::move(f);
}

const FramePoses& PoseDetections::at(Role role, std::size_t index) const {
  const auto& list = role == Role::Target ? target_ : source_;
  if (index >= list.size()) broke("a People detection is out of range");
  return list[index];
}

void detectPeople(PoseSession& session, Role role, const std::vector<std::size_t>& indices,
                  const PicturePoseProvider& picture, PoseDetections& out, const CancelFn& cancelled,
                  const ProgressFn& progress, float from, float to, std::uint64_t& seq) {
  std::vector<std::uint8_t> rgb;
  std::size_t done = 0;
  for (const std::size_t index : indices) {
    if (isCancelled(cancelled)) {
      session.stop();
      cancelledError();
    }
    const PoseFrame f = picture(index, rgb);
    if (rgb.size() != static_cast<std::size_t>(checkedMul(checkedMul(f.width, f.height), 3)))
      broke("a People picture does not match its size");
    out.put(role, index, session.detect(role, f.frame, f.width, f.height, rgb.data(), ++seq));
    ++done;
    if (progress) progress(Stage::Reading, from + (to - from) * static_cast<float>(done) / static_cast<float>(indices.size()));
  }
}

// ---- the People cost ---------------------------------------------------------------------------------------------

namespace {

constexpr std::size_t kQ = static_cast<std::size_t>(kProxyWidth) * kProxyHeight;
constexpr int kRefW = kProxyWidth / 4, kRefH = kProxyHeight / 4;
constexpr std::size_t kRefCells = static_cast<std::size_t>(kRefW) * kRefH;
constexpr double kNoSupport = 1e-6;
constexpr double kWeights[4] = {0.4, 0.25, 0.15, 0.2};
constexpr double kUsableConfidence = 0.5;
constexpr std::size_t kMinLandmarks = 8;
constexpr double kLinkRadius = 0.25;   // x canvas height
constexpr double kDNorm = 0.5;
constexpr double kMinSpeed = 0.05;     // scale / s
constexpr double kRoiExpand = 0.5;     // x box height
constexpr double kMinScale = 1.0;      // px
constexpr std::size_t kPlaneCache = 48;

struct Pt {
  double x = 0, y = 0;
};

struct Person {
  std::array<Pt, kPoseLandmarks> p;
  std::uint64_t usable = 0;
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  double area = 0, height = 0;
  Pt centre;
};

int bitCount(std::uint64_t v) {
  int n = 0;
  for (; v; v &= v - 1) ++n;
  return n;
}

// Picture px -> out px mapping used to read a detection.
struct Mapping {
  double srcW = 0, srcH = 0;
  Affine2 m;
  const ClipPoly* clip = nullptr;
  double outW = 0, outH = 0;
};

bool insideConvex(const ClipPoly& clip, double x, double y) {
  bool positive = false, negative = false;
  double area2 = 0;
  for (std::uint8_t i = 0; i < clip.n; ++i) {
    const std::uint8_t j = static_cast<std::uint8_t>((i + 1) % clip.n);
    area2 += clip.x[i] * clip.y[j] - clip.x[j] * clip.y[i];
  }
  // A zero-area clip (AE's n=3 all-zero sentinel for a fully clipped layer) shows nothing.
  if (!(std::fabs(area2) > 1e-9)) return false;
  for (std::uint8_t i = 0; i < clip.n; ++i) {
    const std::uint8_t j = static_cast<std::uint8_t>((i + 1) % clip.n);
    const double cross = (clip.x[j] - clip.x[i]) * (y - clip.y[i]) - (clip.y[j] - clip.y[i]) * (x - clip.x[i]);
    if (cross > 1e-9) positive = true;
    if (cross < -1e-9) negative = true;
  }
  return !(positive && negative);
}

struct Extracted {
  std::vector<Person> kept;       // <= 4, largest first
  std::vector<double> detected;   // areas of every person (>= 8 usable landmarks), largest first
};

// C6 detection: usable iff finite, c >= 0.5, inside the picture and the canvas (and the clip) and the role's own
// coverage >= 0.5 at the landmark. Person = >= 8 usable; size = usable bbox area; keep the four largest.
Extracted extract(const FramePoses& frame, const std::uint8_t* coverageQ, const Mapping& map) {
  Extracted out;
  std::vector<Person> all;
  for (const CachedPose& pose : frame.poses) {
    Person person;
    bool first = true;
    for (std::size_t i = 0; i < kPoseLandmarks; ++i) {
      const CachedLandmark& l = pose.lm[i];
      if (!std::isfinite(l.x) || !std::isfinite(l.y) || !std::isfinite(l.confidence) || l.confidence < kUsableConfidence) continue;
      if (!(l.x >= 0 && l.x < 1 && l.y >= 0 && l.y < 1)) continue;
      const int qx = std::min(kProxyWidth - 1, static_cast<int>(l.x * kProxyWidth));
      const int qy = std::min(kProxyHeight - 1, static_cast<int>(l.y * kProxyHeight));
      if (coverageQ[static_cast<std::size_t>(qy) * kProxyWidth + qx] < 128) continue;
      const double px = static_cast<double>(l.x) * map.srcW, py = static_cast<double>(l.y) * map.srcH;
      const double X = map.m.a * px + map.m.b * py + map.m.tx, Y = map.m.c * px + map.m.d * py + map.m.ty;
      if (!(X >= 0 && X < map.outW && Y >= 0 && Y < map.outH)) continue;
      if (map.clip && map.clip->n != 0 && !insideConvex(*map.clip, X, Y)) continue;
      person.p[i] = {X, Y};
      person.usable |= std::uint64_t(1) << i;
      if (first) {
        person.x0 = person.x1 = X;
        person.y0 = person.y1 = Y;
        first = false;
      } else {
        person.x0 = std::min(person.x0, X);
        person.x1 = std::max(person.x1, X);
        person.y0 = std::min(person.y0, Y);
        person.y1 = std::max(person.y1, Y);
      }
    }
    if (static_cast<std::size_t>(bitCount(person.usable)) < kMinLandmarks) continue;
    person.height = person.y1 - person.y0;
    person.area = (person.x1 - person.x0) * person.height;
    person.centre = {(person.x0 + person.x1) / 2, (person.y0 + person.y1) / 2};
    all.push_back(person);
  }
  std::stable_sort(all.begin(), all.end(), [](const Person& a, const Person& b) {
    if (a.area != b.area) return a.area > b.area;
    if (a.centre.x != b.centre.x) return a.centre.x < b.centre.x;
    return a.centre.y < b.centre.y;
  });
  for (const Person& p : all) out.detected.push_back(p.area);
  for (std::size_t i = 0; i < all.size() && i < kKeptPeople; ++i) out.kept.push_back(all[i]);
  return out;
}

double median(std::vector<double> v) {
  if (v.empty()) return 0;
  std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
  return v[v.size() / 2];
}

// Greedy global-nearest assignment of `a` to `b`; match[i] = j or -1; pairs at or beyond `maxDistance` are never made.
std::vector<int> greedyMatch(const std::vector<Pt>& a, const std::vector<Pt>& b, double maxDistance) {
  struct Edge {
    double d;
    std::size_t i, j;
  };
  std::vector<Edge> edges;
  for (std::size_t i = 0; i < a.size(); ++i)
    for (std::size_t j = 0; j < b.size(); ++j) {
      const double d = std::hypot(a[i].x - b[j].x, a[i].y - b[j].y);
      if (d < maxDistance) edges.push_back({d, i, j});
    }
  std::stable_sort(edges.begin(), edges.end(), [](const Edge& l, const Edge& r) { return l.d < r.d; });
  std::vector<int> match(a.size(), -1);
  std::vector<char> taken(b.size(), 0);
  for (const Edge& e : edges)
    if (match[e.i] < 0 && !taken[e.j]) {
      match[e.i] = static_cast<int>(e.j);
      taken[e.j] = 1;
    }
  return match;
}

// Centres relative to the frame's mean kept centre, divided by the role scale.
std::vector<Pt> relativeCentres(const std::vector<Person>& people, double scale) {
  Pt mean;
  for (const Person& p : people) {
    mean.x += p.centre.x;
    mean.y += p.centre.y;
  }
  if (!people.empty()) {
    mean.x /= static_cast<double>(people.size());
    mean.y /= static_cast<double>(people.size());
  }
  std::vector<Pt> out;
  for (const Person& p : people) out.push_back({(p.centre.x - mean.x) / scale, (p.centre.y - mean.y) / scale});
  return out;
}

std::vector<Pt> absoluteCentres(const std::vector<Person>& people) {
  std::vector<Pt> out;
  for (const Person& p : people) out.push_back(p.centre);
  return out;
}

// Mean displacement of the common usable landmarks of `a` -> `b` (>= 8 common), in scale units per second.
bool velocity(const Person& a, const Person& b, double perSecond, double scale, Pt& out) {
  const std::uint64_t common = a.usable & b.usable;
  if (static_cast<std::size_t>(bitCount(common)) < kMinLandmarks) return false;
  Pt sum;
  int n = 0;
  for (std::size_t i = 0; i < kPoseLandmarks; ++i)
    if (common >> i & 1) {
      sum.x += b.p[i].x - a.p[i].x;
      sum.y += b.p[i].y - a.p[i].y;
      ++n;
    }
  out = {sum.x / n * perSecond / scale, sum.y / n * perSecond / scale};
  return true;
}

struct RefineTap {
  std::int32_t x0 = 0, y0 = 0;
  float fx = 0, fy = 0;
  bool inside = false;
};

// Canvas cell centres -> Source layer-native plane coordinates through inverse(placement) (as refineTiming does).
void buildTaps(const Placement& placement, double canvasW, double canvasH, double sourceW, double sourceH,
               std::vector<RefineTap>& taps) {
  const Affine2& m = placement.m;
  const double det = m.a * m.d - m.b * m.c;
  const bool usable = std::isfinite(det) && std::abs(det) > 1e-12 && !(placement.clip.n != 0 && placement.clip.n < 3);
  const double ia = usable ? m.d / det : 0, ib = usable ? -m.b / det : 0, ic = usable ? -m.c / det : 0,
               id = usable ? m.a / det : 0;
  taps.assign(kRefCells, RefineTap{});
  for (int y = 0; y < kRefH; ++y)
    for (int x = 0; x < kRefW; ++x) {
      RefineTap& t = taps[static_cast<std::size_t>(y) * kRefW + x];
      if (!usable) continue;
      const double cx = (x + 0.5) * canvasW / kRefW, cy = (y + 0.5) * canvasH / kRefH;
      if (placement.clip.n != 0 && !insideConvex(placement.clip, cx, cy)) continue;
      const double dx = cx - m.tx, dy = cy - m.ty;
      const double px = ia * dx + ib * dy, py = ic * dx + id * dy;
      if (!(px >= 0 && px < sourceW && py >= 0 && py < sourceH)) continue;
      const double u = px / sourceW * kRefW - 0.5, v = py / sourceH * kRefH - 0.5;
      const double fu = std::floor(u), fv = std::floor(v);
      t.x0 = static_cast<std::int32_t>(fu);
      t.y0 = static_cast<std::int32_t>(fv);
      t.fx = static_cast<float>(u - fu);
      t.fy = static_cast<float>(v - fv);
      t.inside = true;
    }
}

float bilinear(const float* plane, const RefineTap& t) {
  const int x0 = std::clamp<int>(t.x0, 0, kRefW - 1), x1 = std::clamp<int>(t.x0 + 1, 0, kRefW - 1);
  const int y0 = std::clamp<int>(t.y0, 0, kRefH - 1), y1 = std::clamp<int>(t.y0 + 1, 0, kRefH - 1);
  const float top = plane[y0 * kRefW + x0] * (1 - t.fx) + plane[y0 * kRefW + x1] * t.fx;
  const float bottom = plane[y1 * kRefW + x0] * (1 - t.fx) + plane[y1 * kRefW + x1] * t.fx;
  return top * (1 - t.fy) + bottom * t.fy;
}

// 4x4 mean of a Q plane, /255, into 160x90.
void reducePlane(const std::uint8_t* q, float* dst) {
  for (int y = 0; y < kRefH; ++y)
    for (int x = 0; x < kRefW; ++x) {
      int sum = 0;
      for (int j = 0; j < 4; ++j) {
        const std::uint8_t* r = q + static_cast<std::size_t>(4 * y + j) * kProxyWidth + 4 * x;
        sum += r[0] + r[1] + r[2] + r[3];
      }
      dst[y * kRefW + x] = static_cast<float>(sum) / (16.f * 255.f);
    }
}

// Reduced donor planes, bounded; rows advance with the donors so the lowest index goes first.
struct PlaneCache {
  std::map<std::size_t, std::vector<float>> planes;
  const std::vector<float>& get(std::size_t index, const std::uint8_t* q) {
    auto it = planes.find(index);
    if (it != planes.end()) return it->second;
    while (planes.size() >= kPlaneCache) planes.erase(planes.begin());
    std::vector<float> plane(kRefCells);
    reducePlane(q + index * kQ, plane.data());
    return planes.emplace(index, std::move(plane)).first->second;
  }
};

struct IntTerms {
  bool valid = false, dOk = false, vOk = false, mOk = false;
  double d = 0, v = 0, m = 0;
};

constexpr std::size_t kNone = ~std::size_t(0);

}  // namespace

struct PeopleCost::Impl {
  Impl(const PeopleInput& in, const PoseDetections& det, const CancelFn& cancel)
      : in(in), det(det), cancel(cancel) {}

  const PeopleInput& in;
  const PoseDetections& det;
  CancelFn cancel;
  std::size_t nT = 0, nS = 0;
  double canvasW = 0, canvasH = 0;

  std::vector<std::size_t> shotOf;                 // Target row -> shot (kNone outside every shot)
  std::vector<std::vector<Person>> tPeople;        // kept people per Target row (canvas)
  std::vector<std::vector<double>> tDetected;      // detected areas per Target row
  std::vector<std::size_t> nextRow, prevRow;       // adjacent different native Target frame inside the shot
  std::vector<double> shotScaleT, shotScaleS;      // per shot: median kept bbox height (canvas px; Source in native px)
  std::vector<PeopleShotCounts> counts;

  struct RowState {
    bool evaluated = false, fallback = false;
    std::vector<PeopleCandidateTerms> cand;
  };
  std::vector<RowState> rows;
  struct Sums {
    double term[4]{}, cost = 0;
    std::uint32_t termRows[4]{}, rows = 0;
    double mCost = 0;  // cost summed over rows that carry M
  };
  std::vector<Sums> sums;  // per shot

  // Row context (one row planned at a time).
  struct RowCtx {
    std::size_t row = kNone, shot = 0;
    double scaleT = 0, scaleS = 0;
    Placement placement;
    double placementScale = 1;
    std::vector<RefineTap> taps;
    std::vector<float> roi, covT, diffT;
    bool targetAdjacent = false;
    double targetRate = 0;
    std::map<std::size_t, Extracted> source;  // donor -> kept people mapped by this row's placement
  } ctx;
  PlaneCache sQ, sCov;

  void build() {
    nT = in.targetNative.size();
    nS = in.inputs.coverage.native.size();
    if (in.targetQ.size() < checkedMul(nT, kQ) || in.targetCoverage.size() < checkedMul(nT, kQ) ||
        in.sourceQ.size() < checkedMul(nS, kQ) || in.sourceCoverage.size() < checkedMul(nS, kQ) ||
        in.inputs.sourceVeto.size() != nS || det.size(Role::Target) != nT || det.size(Role::Source) != nS ||
        !(in.sourceWidth > 0 && in.sourceHeight > 0))
      broke("the People inputs are incomplete");
    canvasW = in.canvas.width ? in.canvas.width : in.sourceWidth;
    canvasH = in.canvas.height ? in.canvas.height : in.sourceHeight;
    const auto& shots = in.inputs.shots;
    shotOf.assign(nT, kNone);
    tPeople.assign(nT, {});
    tDetected.assign(nT, {});
    nextRow.assign(nT, kNone);
    prevRow.assign(nT, kNone);
    rows.assign(nT, {});
    shotScaleT.assign(shots.size(), 0);
    shotScaleS.assign(shots.size(), 0);
    counts.assign(shots.size(), {});
    sums.assign(shots.size(), {});
    for (std::size_t s = 0; s < shots.size(); ++s) {
      const Shot& shot = shots[s];
      if (shot.targetEnd > nT || shot.sourceEnd > nS || shot.targetBegin > shot.targetEnd || shot.sourceBegin > shot.sourceEnd)
        broke("the People inputs are incomplete");
      std::vector<double> heightsT, heightsS;
      Mapping canvasMap;
      canvasMap.srcW = canvasMap.outW = canvasW;
      canvasMap.srcH = canvasMap.outH = canvasH;
      for (std::size_t t = shot.targetBegin; t < shot.targetEnd; ++t) {
        checkCancel(cancel);
        shotOf[t] = s;
        const FramePoses& f = det.at(Role::Target, t);
        if (!f.detected) broke("a People Target frame was never detected");
        Extracted e = extract(f, in.targetCoverage.data() + t * kQ, canvasMap);
        counts[s].maxDetected = std::max<std::uint32_t>(counts[s].maxDetected, static_cast<std::uint32_t>(e.detected.size()));
        if (!e.kept.empty()) ++counts[s].targetFrames;
        for (const Person& p : e.kept) heightsT.push_back(p.height);
        tPeople[t] = std::move(e.kept);
        tDetected[t] = std::move(e.detected);
      }
      Mapping nativeMap;
      nativeMap.srcW = nativeMap.outW = in.sourceWidth;
      nativeMap.srcH = nativeMap.outH = in.sourceHeight;
      for (std::size_t d = shot.sourceBegin; d < shot.sourceEnd; ++d) {
        checkCancel(cancel);
        if (in.inputs.sourceVeto[d]) continue;
        const FramePoses& f = det.at(Role::Source, d);
        if (!f.detected) broke("a People Source frame was never detected");
        const Extracted e = extract(f, in.sourceCoverage.data() + d * kQ, nativeMap);
        counts[s].maxDetected = std::max<std::uint32_t>(counts[s].maxDetected, static_cast<std::uint32_t>(e.detected.size()));
        if (!e.kept.empty()) ++counts[s].sourceFrames;
        for (const Person& p : e.kept) heightsS.push_back(p.height);
      }
      shotScaleT[s] = median(heightsT);
      shotScaleS[s] = median(heightsS);
      // Adjacent different native Target frame inside the shot (next for V, previous for M).
      const std::size_t b = shot.targetBegin, e = shot.targetEnd;
      for (std::size_t t = b; t < e; ++t)
        if (t > b) prevRow[t] = in.targetNative[t] != in.targetNative[t - 1] ? t - 1 : prevRow[t - 1];
      for (std::size_t t = e; t-- > b;)
        if (t + 1 < e) nextRow[t] = in.targetNative[t + 1] != in.targetNative[t] ? t + 1 : nextRow[t + 1];
      for (std::size_t t = b; t < e; ++t) {
        if (prevRow[t] != kNone && in.targetNative[t] - in.targetNative[prevRow[t]] <= 0) prevRow[t] = kNone;
        if (nextRow[t] != kNone && in.targetNative[nextRow[t]] - in.targetNative[t] <= 0) nextRow[t] = kNone;
      }
    }
  }

  const Extracted& sourcePeople(std::size_t donor) {
    auto it = ctx.source.find(donor);
    if (it != ctx.source.end()) return it->second;
    Mapping m;
    m.srcW = in.sourceWidth;
    m.srcH = in.sourceHeight;
    m.outW = canvasW;
    m.outH = canvasH;
    m.m = ctx.placement.m;
    m.clip = &ctx.placement.clip;
    return ctx.source.emplace(donor, extract(det.at(Role::Source, donor), in.sourceCoverage.data() + donor * kQ, m)).first->second;
  }

  // Motion term M of one (row, donor) against the row's Target motion; false when dropped.
  bool motion(std::size_t donor, std::size_t sourceBegin, double& out) {
    const auto& native = in.inputs.coverage.native;
    if (!ctx.targetAdjacent || donor <= sourceBegin || native[donor - 1] != native[donor] - 1) return false;
    const std::vector<float>& q1 = sQ.get(donor, in.sourceQ.data());
    const std::vector<float>& q0 = sQ.get(donor - 1, in.sourceQ.data());
    const std::vector<float>& cov = sCov.get(donor, in.sourceCoverage.data());
    double sw = 0, st = 0, ss = 0;
    for (std::size_t c = 0; c < kRefCells; ++c) {
      const RefineTap& tap = ctx.taps[c];
      if (!tap.inside) continue;
      const double w = static_cast<double>(ctx.roi[c]) * ctx.covT[c] * bilinear(cov.data(), tap);
      if (w <= 0) continue;
      sw += w;
      st += w * ctx.diffT[c];
      ss += w * std::abs(bilinear(q1.data(), tap) - bilinear(q0.data(), tap));
    }
    if (sw <= kNoSupport) return false;
    const double eT = st / sw * ctx.targetRate, eS = ss / sw * in.sourceNativeRate;
    out = std::abs(eT - eS) / std::max({eT, eS, 1e-3});
    return std::isfinite(out);
  }

  IntTerms evalDonor(std::size_t donor) {
    IntTerms r;
    const Shot& shot = in.inputs.shots[ctx.shot];
    const auto& native = in.inputs.coverage.native;
    const std::vector<Person>& T = tPeople[ctx.row];
    const std::vector<Person>& S = sourcePeople(donor).kept;
    if (T.empty() || S.empty()) return r;
    const double sT = ctx.scaleT, sS = ctx.scaleS;
    const bool scaleOk = sT >= kMinScale && sS >= kMinScale;
    const std::vector<int> match = greedyMatch(relativeCentres(T, scaleOk ? sT : 1), relativeCentres(S, scaleOk ? sS : 1),
                                               std::numeric_limits<double>::infinity());
    std::vector<std::pair<std::size_t, std::size_t>> pairs;  // valid associated persons (>= 8 common usable landmarks)
    for (std::size_t i = 0; i < T.size(); ++i)
      if (match[i] >= 0 && static_cast<std::size_t>(bitCount(T[i].usable & S[match[i]].usable)) >= kMinLandmarks)
        pairs.emplace_back(i, static_cast<std::size_t>(match[i]));
    if (pairs.empty()) return r;
    r.valid = true;
    if (scaleOk) {
      double sum = 0;
      std::size_t n = 0;
      for (const auto& [i, j] : pairs) {
        const std::uint64_t common = T[i].usable & S[j].usable;
        for (std::size_t k = 0; k < kPoseLandmarks; ++k)
          if (common >> k & 1) {
            const double ux = (T[i].p[k].x - T[i].centre.x) / sT - (S[j].p[k].x - S[j].centre.x) / sS;
            const double uy = (T[i].p[k].y - T[i].centre.y) / sT - (S[j].p[k].y - S[j].centre.y) / sS;
            sum += std::hypot(ux, uy);
            ++n;
          }
      }
      r.d = std::min(1.0, sum / static_cast<double>(n) / kDNorm);
      r.dOk = std::isfinite(r.d);
      // V: next adjacent native frame of each role.
      const std::size_t nt = nextRow[ctx.row];
      if (nt != kNone && donor + 1 < shot.sourceEnd && native[donor + 1] == native[donor] + 1 && !in.inputs.sourceVeto[donor + 1]) {
        const std::vector<Person>& Tn = tPeople[nt];
        const std::vector<Person>& Sn = sourcePeople(donor + 1).kept;
        const std::vector<int> linkT = greedyMatch(absoluteCentres(T), absoluteCentres(Tn), kLinkRadius * canvasH);
        const std::vector<int> linkS = greedyMatch(absoluteCentres(S), absoluteCentres(Sn), kLinkRadius * canvasH);
        const double perT = in.targetNativeRate / static_cast<double>(in.targetNative[nt] - in.targetNative[ctx.row]);
        const double perS = in.sourceNativeRate;
        Pt vT, vS;
        int n2 = 0;
        for (const auto& [i, j] : pairs) {
          if (linkT[i] < 0 || linkS[j] < 0) continue;
          Pt a, b;
          if (!velocity(T[i], Tn[linkT[i]], perT, sT, a) || !velocity(S[j], Sn[linkS[j]], perS, sS, b)) continue;
          vT.x += a.x;
          vT.y += a.y;
          vS.x += b.x;
          vS.y += b.y;
          ++n2;
        }
        if (n2 > 0) {
          vT = {vT.x / n2, vT.y / n2};
          vS = {vS.x / n2, vS.y / n2};
          const double speedT = std::hypot(vT.x, vT.y), speedS = std::hypot(vS.x, vS.y);
          if (speedT >= kMinSpeed && speedS >= kMinSpeed) {
            const double cosine = (vT.x * vS.x + vT.y * vS.y) / (speedT * speedS);
            r.v = (1 - std::clamp(cosine, -1.0, 1.0)) / 2;
            r.vOk = std::isfinite(r.v);
          }
        }
      }
    }
    r.mOk = motion(donor, shot.sourceBegin, r.m);
    return r;
  }
};

PeopleCost::PeopleCost(const PeopleInput& input, const PoseDetections& detections, const CancelFn& cancelled)
    : impl_(std::make_unique<Impl>(input, detections, cancelled)) {
  impl_->build();
}
PeopleCost::~PeopleCost() = default;

PeopleShotCounts PeopleCost::shotPeople(std::size_t shotIndex) const {
  if (shotIndex >= impl_->counts.size()) broke("a People shot is out of range");
  return impl_->counts[shotIndex];
}

void PeopleCost::roiQ(std::size_t row, std::uint8_t* out) const {
  Impl& s = *impl_;
  if (row >= s.nT) broke("a People row is out of range");
  std::fill(out, out + kQ, std::uint8_t(0));
  const double sx = kProxyWidth / s.canvasW, sy = kProxyHeight / s.canvasH;
  for (const Person& p : s.tPeople[row]) {
    const double pad = kRoiExpand * p.height;
    const int x0 = std::max(0, static_cast<int>(std::floor((p.x0 - pad) * sx)));
    const int x1 = std::min(kProxyWidth, static_cast<int>(std::ceil((p.x1 + pad) * sx)));
    const int y0 = std::max(0, static_cast<int>(std::floor((p.y0 - pad) * sy)));
    const int y1 = std::min(kProxyHeight, static_cast<int>(std::ceil((p.y1 + pad) * sy)));
    for (int y = y0; y < y1; ++y) std::fill(out + static_cast<std::size_t>(y) * kProxyWidth + x0, out + static_cast<std::size_t>(y) * kProxyWidth + std::max(x0, x1), std::uint8_t(255));
  }
}

PeopleRowPlan PeopleCost::planRow(std::size_t row, const std::vector<PeopleCandidate>& candidates) {
  Impl& s = *impl_;
  if (row >= s.nT || s.shotOf[row] == kNone) broke("a People row is out of range");
  checkCancel(s.cancel);
  PeopleRowPlan plan;
  Impl::RowState& state = s.rows[row];
  state = {};
  state.evaluated = true;
  const auto fallback = [&]() {
    state.fallback = true;
    return plan;
  };
  if (candidates.empty()) return plan;
  if (s.tPeople[row].empty()) return fallback();

  Impl::RowCtx& c = s.ctx;
  c = {};
  c.row = row;
  c.shot = s.shotOf[row];
  const Shot& shot = s.in.inputs.shots[c.shot];
  c.placement = s.in.canvas.source.size() > row ? s.in.canvas.source[row] : identityPlacement();
  const Affine2& m = c.placement.m;
  const double det = std::abs(m.a * m.d - m.b * m.c);
  c.placementScale = std::isfinite(det) && det > 0 ? std::sqrt(det) : 1.0;
  c.scaleT = s.shotScaleT[c.shot];
  c.scaleS = s.shotScaleS[c.shot] * c.placementScale;

  // ROI, Target coverage and the Target motion plane of the row (all at 160x90).
  std::vector<std::uint8_t> roiFull(kQ);
  roiQ(row, roiFull.data());
  c.roi.resize(kRefCells);
  c.covT.resize(kRefCells);
  reducePlane(roiFull.data(), c.roi.data());
  reducePlane(s.in.targetCoverage.data() + row * kQ, c.covT.data());
  const std::size_t prev = s.prevRow[row];
  if (prev != kNone) {
    c.targetAdjacent = true;
    c.targetRate = s.in.targetNativeRate / static_cast<double>(s.in.targetNative[row] - s.in.targetNative[prev]);
    std::vector<float> a(kRefCells), b(kRefCells);
    reducePlane(s.in.targetQ.data() + row * kQ, a.data());
    reducePlane(s.in.targetQ.data() + prev * kQ, b.data());
    c.diffT.resize(kRefCells);
    for (std::size_t i = 0; i < kRefCells; ++i) c.diffT[i] = std::abs(a[i] - b[i]);
  }
  buildTaps(c.placement, s.canvasW, s.canvasH, s.in.sourceWidth, s.in.sourceHeight, c.taps);

  // Integer terms of every donor the candidates touch.
  std::map<std::size_t, IntTerms> donors;
  for (const PeopleCandidate& cand : candidates) {
    for (const std::uint32_t d : {cand.lo, cand.between ? cand.hi : cand.lo}) {
      if (d < shot.sourceBegin || d >= shot.sourceEnd || s.in.inputs.sourceVeto[d]) return fallback();
      checkCancel(s.cancel);
      if (!donors.count(d)) donors.emplace(d, s.evalDonor(d));
    }
  }
  plan.candidates.resize(candidates.size());
  bool setD = true, setV = true, setM = true;
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    const PeopleCandidate& cand = candidates[i];
    const IntTerms& a = donors.at(cand.lo);
    const IntTerms& b = donors.at(cand.between ? cand.hi : cand.lo);
    if (!a.valid || !b.valid) return fallback();  // every candidate (both endpoints) needs a valid pair
    const double f = cand.between ? cand.fraction : 0.0;
    PeopleCandidateTerms& t = plan.candidates[i];
    t.has[kTermD] = a.dOk && b.dOk;
    t.has[kTermV] = a.vOk && b.vOk;
    t.has[kTermM] = a.mOk && b.mOk;
    t.value[kTermD] = (1 - f) * a.d + f * b.d;
    t.value[kTermV] = (1 - f) * a.v + f * b.v;
    t.value[kTermM] = (1 - f) * a.m + f * b.m;
    setD = setD && t.has[kTermD];
    setV = setV && t.has[kTermV];
    setM = setM && t.has[kTermM];
  }
  plan.applies = true;
  plan.inSet[kTermD] = setD;
  plan.inSet[kTermV] = setV;
  plan.inSet[kTermM] = setM;
  return plan;
}

bool PeopleCost::finishRow(std::size_t row, PeopleRowPlan& plan, const std::vector<double>& e,
                           const std::vector<std::uint8_t>& eEvidence, std::vector<double>& cost) {
  Impl& s = *impl_;
  if (row >= s.nT) broke("a People row is out of range");
  Impl::RowState& state = s.rows[row];
  const std::size_t n = plan.candidates.size();
  if (!plan.applies || e.size() != n || eEvidence.size() != n) broke("the People row plan does not match its candidates");
  bool setE = true;
  for (std::size_t i = 0; i < n; ++i) setE = setE && eEvidence[i];
  plan.inSet[kTermE] = setE;
  double weight = 0;
  for (std::size_t k = 0; k < 4; ++k)
    if (plan.inSet[k]) weight += kWeights[k];
  if (weight <= 0) {  // every term dropped: General for all candidates
    plan.applies = false;
    state.fallback = true;
    return false;
  }
  cost.assign(n, 0.0);
  for (std::size_t i = 0; i < n; ++i) {
    PeopleCandidateTerms& t = plan.candidates[i];
    t.value[kTermE] = e[i];
    t.has[kTermE] = eEvidence[i] != 0;
    double sum = 0;
    for (std::size_t k = 0; k < 4; ++k)
      if (plan.inSet[k]) sum += kWeights[k] * t.value[k];
    t.cost = sum / weight;
    cost[i] = t.cost;
  }
  state.fallback = false;
  state.cand = plan.candidates;
  // Remember which terms the row used (has[] doubles as "in the set" from here on).
  for (PeopleCandidateTerms& t : state.cand)
    for (std::size_t k = 0; k < 4; ++k) t.has[k] = plan.inSet[k];
  return true;
}

void PeopleCost::chosen(std::size_t row, std::size_t candidate) {
  Impl& s = *impl_;
  if (row >= s.nT || s.shotOf[row] == kNone) return;
  const Impl::RowState& state = s.rows[row];
  if (state.fallback || candidate >= state.cand.size()) return;
  const PeopleCandidateTerms& t = state.cand[candidate];
  Impl::Sums& sum = s.sums[s.shotOf[row]];
  ++sum.rows;
  sum.cost += t.cost;
  for (std::size_t k = 0; k < 4; ++k)
    if (t.has[k]) {
      sum.term[k] += t.value[k];
      ++sum.termRows[k];
    }
  if (t.has[kTermM]) sum.mCost += t.cost;
}

void PeopleCost::fillReport(std::size_t shotIndex, RefineReport& report) const {
  const Impl& s = *impl_;
  if (shotIndex >= s.counts.size()) broke("a People shot is out of range");
  const Shot& shot = s.in.inputs.shots[shotIndex];
  report.peopleTargetFrames = s.counts[shotIndex].targetFrames;
  report.peopleSourceFrames = s.counts[shotIndex].sourceFrames;
  report.peopleMaxDetected = s.counts[shotIndex].maxDetected;
  report.peopleFallbackRows = 0;
  report.confidenceAbsent = 0;
  report.peopleRows.clear();
  for (std::size_t t = shot.targetBegin; t < shot.targetEnd; ++t) {
    if (s.rows[t].evaluated && s.rows[t].fallback) ++report.peopleFallbackRows;
    report.confidenceAbsent += s.det.at(Role::Target, t).confidenceAbsent;
    if (report.peopleRows.size() < kReportRows && s.tDetected[t].size() >= 5) {
      PeopleRowAreas a;
      a.row = static_cast<std::uint32_t>(t);
      a.detected = s.tDetected[t];
      for (const Person& p : s.tPeople[t]) a.kept.push_back(p.area);
      report.peopleRows.push_back(std::move(a));
    }
  }
  for (std::size_t d = shot.sourceBegin; d < shot.sourceEnd; ++d) report.confidenceAbsent += s.det.at(Role::Source, d).confidenceAbsent;
  const Impl::Sums& sum = s.sums[shotIndex];
  for (std::size_t k = 0; k < 4; ++k) report.termMean[k] = sum.termRows[k] ? sum.term[k] / sum.termRows[k] : 0.0;
  const double meanCostM = sum.termRows[kTermM] ? sum.mCost / sum.termRows[kTermM] : 0.0;
  report.motionShare = meanCostM > 0 ? kWeights[kTermM] * report.termMean[kTermM] / meanCostM : 0.0;
}

}  // namespace shiftloom::ma::perf

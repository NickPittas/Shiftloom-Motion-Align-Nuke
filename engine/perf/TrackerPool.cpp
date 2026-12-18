#include "engine/perf/TrackerPool.h"

#include <cmath>
#include <map>
#include <string>
#include <unordered_map>

#include "engine/twopass/Limits.h"

namespace shiftloom::ma::perf {
namespace {

namespace lim = twopass::limits;

// Names the window layout in the kept-answer key: the full picture, then 3 x 3 half-size windows at quarter steps.
const char* const kLayout = "full+3x3-half-quarter-step/v1";
constexpr std::size_t kKeptPictures = 20000;
constexpr int kFirstPoint = 5;                           // index 0 of TrackedPerson
constexpr int kPointCount = 23;                          // the script's table up to point 22

// ---- mp_track.py one() -------------------------------------------------------------------------------------------

struct Candidate {
  double score = 0;
  std::array<float, kPointCount> x{}, y{};
  std::array<bool, kPointCount> vis{};
  float box[4] = {0, 0, 0, 0};  // x0, y0, x1, y1 of the visible points
  float area() const { return (box[2] - box[0]) * (box[3] - box[1]); }
};

// Mean over 12 float32 values the way numpy sums a short contiguous float32 array (8 lanes, then the rest).
float meanOf12(const float* a) {
  float r[8];
  for (int i = 0; i < 8; ++i) r[i] = a[i];
  float sum = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
  for (int i = 8; i < 12; ++i) sum += a[i];
  return sum / 12.0f;
}

float meanBodyDistance(const Candidate& a, const Candidate& b) {
  float d[12];
  for (int i = 0; i < 12; ++i) {
    const int p = lim::kTrackBodyPoints[i];
    const float dx = a.x[p] - b.x[p], dy = a.y[p] - b.y[p];
    d[i] = std::sqrt(dx * dx + dy * dy);
  }
  return meanOf12(d);
}

void addPoses(const std::vector<Pose>& poses, std::uint32_t cw, std::uint32_t ch, std::int64_t x0, std::int64_t y0,
              bool whole, std::vector<Candidate>& out) {
  for (const Pose& pose : poses) {
    Candidate c;
    int n = 0;
    for (const auto& row : lim::kTrackPointMap) {
      const PoseLandmark& l = pose.landmarks[static_cast<std::size_t>(row[1])];
      const int p = row[0];
      c.x[p] = static_cast<float>(static_cast<double>(l.x) * cw + static_cast<double>(x0));
      c.y[p] = static_cast<float>(static_cast<double>(l.y) * ch + static_cast<double>(y0));
      // A missing visibility counts as 0.
      const bool seen = l.visibility && static_cast<double>(*l.visibility) > lim::kTrackVisibilityMin && l.x >= 0 &&
                        l.x <= 1 && l.y >= 0 && l.y <= 1;
      c.vis[p] = seen;
      n += seen ? 1 : 0;
    }
    c.x[18] = c.x[17], c.y[18] = c.y[17];  // copies; never visible, never counted
    c.x[21] = c.x[20], c.y[21] = c.y[20];
    if (n < lim::kTrackMinPoints) continue;
    bool first = true;
    for (int p = kFirstPoint; p < kPointCount; ++p) {
      if (!c.vis[p]) continue;
      if (first) {
        c.box[0] = c.box[2] = c.x[p];
        c.box[1] = c.box[3] = c.y[p];
        first = false;
      } else {
        c.box[0] = std::min(c.box[0], c.x[p]), c.box[2] = std::max(c.box[2], c.x[p]);
        c.box[1] = std::min(c.box[1], c.y[p]), c.box[3] = std::max(c.box[3], c.y[p]);
      }
    }
    c.score = n - (whole ? 0.0 : lim::kTrackWindowPenalty);
    out.push_back(c);
  }
}

// ---- kept answers (D11) ------------------------------------------------------------------------------------------

class KeptAnswers {
 public:
  bool find(const std::string& key, TrackedPeople& out) {
    std::lock_guard<std::mutex> lock(m_);
    const auto it = map_.find(key);
    if (it == map_.end()) return false;
    out = it->second;
    return true;
  }
  void put(const std::string& key, const TrackedPeople& value) {
    std::lock_guard<std::mutex> lock(m_);
    if (!map_.emplace(key, value).second) return;
    order_.push_back(key);
    while (order_.size() > kKeptPictures) {  // the oldest go first
      map_.erase(order_.front());
      order_.pop_front();
    }
  }

 private:
  std::mutex m_;
  std::unordered_map<std::string, TrackedPeople> map_;
  std::deque<std::string> order_;
};

KeptAnswers& kept() {
  static KeptAnswers answers;
  return answers;
}

// Opens its pose session on the first picture that needs one (a picture with a kept answer never does).
class LazyPose final : public PoseSession {
 public:
  LazyPose(PeopleTracker::OpenPose open, CancelFn cancelled) : open_(std::move(open)), cancelled_(std::move(cancelled)) {}
  std::vector<Pose> detect(Role role, std::int64_t frame, std::uint32_t width, std::uint32_t height,
                           const std::uint8_t* rgb, std::uint64_t seq) override {
    if (!real_) real_ = open_(cancelled_);
    return real_->detect(role, frame, width, height, rgb, seq);
  }
  void finish() override {
    if (real_) real_->finish();
  }
  void stop() override {
    if (real_) real_->stop();
  }

 private:
  PeopleTracker::OpenPose open_;
  CancelFn cancelled_;
  std::unique_ptr<PoseSession> real_;
};

}  // namespace

TrackedPeople trackPeople(PoseSession& session, Role role, std::int64_t frame, std::uint32_t width, std::uint32_t height,
                          const std::uint8_t* rgb) {
  if (width == 0 || height == 0 || !rgb) broke("the pose worker was given an empty picture");
  std::vector<Candidate> found;
  std::uint64_t seq = 0;
  std::vector<std::uint8_t> crop;
  const std::int64_t w = width, h = height;
  const auto detect = [&](std::int64_t x0, std::int64_t y0, std::uint32_t cw, std::uint32_t ch, bool whole) {
    const std::uint8_t* data = rgb;
    if (!whole) {
      crop.resize(static_cast<std::size_t>(cw) * ch * 3);
      for (std::uint32_t r = 0; r < ch; ++r)
        std::copy_n(rgb + (static_cast<std::size_t>(y0 + r) * width + static_cast<std::size_t>(x0)) * 3,
                    static_cast<std::size_t>(cw) * 3, crop.data() + static_cast<std::size_t>(r) * cw * 3);
      data = crop.data();
    }
    addPoses(session.detect(role, frame, cw, ch, data, ++seq), cw, ch, x0, y0, whole, found);
  };
  detect(0, 0, width, height, true);
  for (int gy = 0; gy < lim::kTrackWindowGrid; ++gy)  // rows outside, columns inside
    for (int gx = 0; gx < lim::kTrackWindowGrid; ++gx)
      detect(gx * w / lim::kTrackWindowStepDiv, gy * h / lim::kTrackWindowStepDiv, width / 2, height / 2,
             width / 2 == width);

  std::stable_sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
  std::vector<Candidate> merged;
  for (const Candidate& c : found) {
    const float hh = std::max(c.box[3] - c.box[1], 1.0f);
    bool distinct = true;
    for (const Candidate& o : merged)
      if (!(meanBodyDistance(c, o) > static_cast<float>(lim::kTrackDuplicateFrac) * hh)) {
        distinct = false;
        break;
      }
    if (distinct) merged.push_back(c);
  }
  std::stable_sort(merged.begin(), merged.end(), [](const Candidate& a, const Candidate& b) { return a.area() > b.area(); });
  if (merged.size() > static_cast<std::size_t>(lim::kTrackKeepPeople)) merged.resize(lim::kTrackKeepPeople);

  TrackedPeople people;
  people.reserve(merged.size());
  for (const Candidate& c : merged) {
    TrackedPerson p;
    for (std::size_t i = 0; i < kTrackPoints; ++i) {
      p.x[i] = c.x[kFirstPoint + i], p.y[i] = c.y[kFirstPoint + i], p.visible[i] = c.vis[kFirstPoint + i];
    }
    p.x0 = c.box[0], p.y0 = c.box[1], p.x1 = c.box[2], p.y1 = c.box[3];
    people.push_back(p);
  }
  return people;
}

int trackerCount(std::uint64_t availableBytes) {
  const unsigned cores = std::thread::hardware_concurrency();
  std::uint64_t n = std::clamp<std::uint64_t>(cores / 4, 1, 8);
  n = std::min<std::uint64_t>(n, availableBytes / kWorkerBytes);
  return static_cast<int>(std::max<std::uint64_t>(n, 1));
}

// ---- PeopleTracker -----------------------------------------------------------------------------------------------

struct PeopleTracker::Slots {
  std::mutex m;
  std::map<std::size_t, TrackedPeople> people;
};

PeopleTracker::PeopleTracker(std::size_t workers, OpenPose open, CancelFn cancelled,
                             SessionPool<PoseSession>::Pump pump)
    : slots_(std::make_shared<Slots>()) {
  pool_ = std::make_unique<SessionPool<PoseSession>>(
      workers,
      [open](const CancelFn& c) -> std::unique_ptr<PoseSession> { return std::make_unique<LazyPose>(open, c); },
      std::move(cancelled), std::move(pump));
}

PeopleTracker::~PeopleTracker() = default;

void PeopleTracker::submit(std::size_t slot, Role role, std::int64_t frame, std::uint32_t width, std::uint32_t height,
                           std::vector<std::uint8_t> rgb) {
  if (rgb.size() % 3 != 0 || rgb.size() / 3 != static_cast<std::uint64_t>(width) * height)
    broke("a People picture does not match its size");
  auto pixels = std::make_shared<std::vector<std::uint8_t>>(std::move(rgb));
  const std::shared_ptr<Slots> slots = slots_;
  pool_->submit([slots, slot, role, frame, width, height, pixels](PoseSession& session) {
    // The digest is computed here, on the worker thread.
    const std::string key = sha256Hex(pixels->data(), pixels->size()) + ":" + std::to_string(width) + "x" +
                            std::to_string(height) + ":" + poseModelSha256() + ":" + kLayout;
    TrackedPeople people;
    if (!kept().find(key, people)) {
      people = trackPeople(session, role, frame, width, height, pixels->data());
      kept().put(key, people);
    }
    pixels->clear();
    pixels->shrink_to_fit();
    std::lock_guard<std::mutex> lock(slots->m);
    slots->people[slot] = std::move(people);
  });
}

std::vector<TrackedPeople> PeopleTracker::finish() {
  pool_->finish();
  std::lock_guard<std::mutex> lock(slots_->m);
  std::vector<TrackedPeople> out(slots_->people.empty() ? 0 : slots_->people.rbegin()->first + 1);
  for (auto& entry : slots_->people) out[entry.first] = std::move(entry.second);
  slots_->people.clear();
  return out;
}

}  // namespace shiftloom::ma::perf

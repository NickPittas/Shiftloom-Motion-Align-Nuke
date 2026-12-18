// Shared fast CPU solver (fast-host-r3 T2). See FastSolve.h.
#include "engine/FastSolve.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/video.hpp>

#include "engine/Decision.h"
#include "engine/NativeInput.h"

#ifndef _WIN32
#include <dlfcn.h>
#include <limits.h>
#include <stdlib.h>
#endif

namespace shiftloom::ma {

namespace {

constexpr const char* kPolicyVersion = "ma-fast-policy-r3";

// ---- original thresholds (match_frames.py / repair.py / phase.py) -----------------------------------------------
constexpr double kDescriptorCut = 17.0;     // mean absolute gray change that breaks a descriptor neighbourhood
constexpr double kShotCut = 20.0;           // repair.py cuts(): Target/Source shot boundaries (strict >)
constexpr int kNeighbourBack = 6;           // neighbours: [max(left,i-6), min(right,i+7)) without i
constexpr int kNeighbourFwd = 7;
constexpr double kSigmaDetail = 1.3, kSigmaInnovation = 1.4;
constexpr float kLimitMotion = 22.0f, kLimitInnovation = 7.0f, kLimitDetail = 12.0f;
constexpr float kFamilyWeight[3] = {0.40f, 0.40f, 0.20f};
constexpr float kMinNorm = 1e-6f;
constexpr float kSeedMargin = 0.02f, kSeedScore = 0.35f;
constexpr float kSweepScore = 0.35f, kSweepBestSlack = 0.025f, kSweepRunnerMargin = 0.015f;
constexpr int kTile = 32;                   // fixed 32 Target x 32 Source ordinal blocks

constexpr int kW = kProxyWidth, kH = kProxyHeight;
constexpr std::size_t kQ = static_cast<std::size_t>(kW) * kH;  // 230,400
constexpr int kLatW = 160, kLatH = 120;
constexpr int kLatN = kLatW * kLatH;                           // 19,200 elements per row descriptor
constexpr int kRowsPerFrame = 6;                               // 3 families x 2 lattices
constexpr int kBandW = 320, kBandH = 180;
constexpr int kBandN = kBandW * kBandH;                        // 57,600 floats per frame
constexpr int kAppW = 48, kAppH = 27, kAppN = kAppW * kAppH;   // 1,296

using Clock = std::chrono::steady_clock;
double secondsSince(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

// ---- computation policy -----------------------------------------------------------------------------------------

struct PolicyState {
  std::once_flag once;
  bool ok = false;
  FastPolicyIdentity id;
  std::string error;
};
PolicyState& policyState() {
  static PolicyState s;
  return s;
}

std::string trim(const std::string& s) {
  std::size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string parallelFrameworkFromBuildInfo(const std::string& info) {
  const std::string key = "Parallel framework:";
  std::size_t p = info.find(key);
  if (p == std::string::npos) return std::string();
  std::size_t e = info.find('\n', p);
  std::string v = trim(info.substr(p + key.size(), e == std::string::npos ? std::string::npos : e - p - key.size()));
  // "pthreads" or "pthreads (nstripes ...)" style values: first token.
  std::size_t sp = v.find_first_of(" \t");
  return sp == std::string::npos ? v : v.substr(0, sp);
}

#ifndef _WIN32
std::string realPath(const std::string& p) {
  char buf[PATH_MAX];
  if (realpath(p.c_str(), buf) == nullptr) return std::string();
  return buf;
}
std::string dirOf(const std::string& p) {
  std::size_t s = p.find_last_of('/');
  return s == std::string::npos ? std::string() : p.substr(0, s);
}
std::string baseOf(const std::string& p) {
  std::size_t s = p.find_last_of('/');
  return s == std::string::npos ? p : p.substr(s + 1);
}
std::string objectOfAddress(void* addr) {
  Dl_info info;
  if (addr == nullptr || dladdr(addr, &info) == 0 || info.dli_fname == nullptr) return std::string();
  return realPath(info.dli_fname);
}

// Positive, pre-mutation binding check (Linux private shared OpenCV): the engine's own bound references to core, imgproc
// and video resolve to three libraries in one directory, no other libopencv_* object exists in the process, and the
// process-global lookup of the thread-control symbols (when visible) names the same code. Changes no OpenCV setting.
bool verifyPrivateBinding(const std::string& expectedDir, FastPolicyIdentity& id, std::string& err) {
  void* core1 = reinterpret_cast<void*>(static_cast<void (*)(int)>(&cv::setNumThreads));
  void* core2 = reinterpret_cast<void*>(static_cast<int (*)()>(&cv::getNumThreads));
  void* core3 = reinterpret_cast<void*>(static_cast<void (*)(cv::InputArray, cv::InputArray, double, cv::InputArray, double,
                                                           cv::OutputArray, int)>(&cv::gemm));
  void* core4 = reinterpret_cast<void*>(static_cast<void (*)(const cv::Range&, const cv::ParallelLoopBody&, double)>(&cv::parallel_for_));
  void* img1 = reinterpret_cast<void*>(static_cast<void (*)(cv::InputArray, cv::OutputArray, cv::Size, double, double, int,
                                                          cv::AlgorithmHint)>(&cv::GaussianBlur));
  void* img2 = reinterpret_cast<void*>(static_cast<void (*)(cv::InputArray, cv::OutputArray, cv::Size, double, double, int)>(&cv::resize));
  void* vid1 = reinterpret_cast<void*>(static_cast<cv::Ptr<cv::DISOpticalFlow> (*)(int)>(&cv::DISOpticalFlow::create));

  const std::string core = objectOfAddress(core1);
  for (void* a : {core2, core3, core4})
    if (objectOfAddress(a) != core) { err = "core symbols resolve to different objects"; return false; }
  const std::string imgproc = objectOfAddress(img1);
  if (objectOfAddress(img2) != imgproc) { err = "imgproc symbols resolve to different objects"; return false; }
  const std::string video = objectOfAddress(vid1);
  if (core.empty() || imgproc.empty() || video.empty()) { err = "cannot resolve the bound OpenCV libraries"; return false; }
  if (baseOf(core).rfind("libopencv_core", 0) != 0 || baseOf(imgproc).rfind("libopencv_imgproc", 0) != 0 ||
      baseOf(video).rfind("libopencv_video", 0) != 0) {
    err = "bound OpenCV symbols do not come from libopencv_{core,imgproc,video} (" + core + ", " + imgproc + ", " + video + ")";
    return false;
  }
  const std::string dir = dirOf(core);
  if (dirOf(imgproc) != dir || dirOf(video) != dir) { err = "core/imgproc/video are loaded from different directories"; return false; }
  if (!expectedDir.empty()) {
    const std::string want = realPath(expectedDir);
    if (want.empty() || want != dir) { err = "bound OpenCV directory " + dir + " differs from the expected " + expectedDir; return false; }
  }
  // No other libopencv_* may exist in the process (a second instance could interpose or hold the thread pool).
  std::set<std::string> mapped;
  if (FILE* f = std::fopen("/proc/self/maps", "r")) {
    char line[4096];
    while (std::fgets(line, sizeof line, f) != nullptr) {
      const char* slash = std::strchr(line, '/');
      if (slash == nullptr) continue;
      std::string path = trim(slash);
      if (baseOf(path).rfind("libopencv_", 0) == 0) mapped.insert(realPath(path));
    }
    std::fclose(f);
  } else {
    err = "cannot read /proc/self/maps to establish exclusive library use";
    return false;
  }
  const std::set<std::string> expected = {core, imgproc, video};
  if (mapped != expected) {
    std::string have;
    for (const auto& m : mapped) have += (have.empty() ? "" : ", ") + m;
    err = "the process maps other OpenCV objects than the bound private set: " + have;
    return false;
  }
  // Global-scope lookup of the thread-control symbols, when visible, must name the same code.
  if (void* g = dlsym(RTLD_DEFAULT, "_ZN2cv13setNumThreadsEi"))
    if (g != core1) { err = "process-global setNumThreads resolves to a different definition"; return false; }
  if (void* g = dlsym(RTLD_DEFAULT, "_ZN2cv13getNumThreadsEv"))
    if (g != core2) { err = "process-global getNumThreads resolves to a different definition"; return false; }
  id.binding = "verified-private-shared";
  id.bindingSource = expectedDir.empty() ? "derived" : "expected";
  id.libraryDir = dir;
  id.coreLib = core;
  id.imgprocLib = imgproc;
  id.videoLib = video;
  return true;
}
#endif

bool doInitialize(const FastPolicyRequest& req, FastPolicyIdentity& id, std::string& err) {
  id = FastPolicyIdentity();
  id.version = kPolicyVersion;
  id.opencvVersion = cv::getVersionString();
  if (id.opencvVersion != "4.12.0") { err = "OpenCV " + id.opencvVersion + " is bound; exactly 4.12.0 is required"; return false; }
  const std::string info = cv::getBuildInformation();
  {
    Sha256 h;
    h.update(info.data(), info.size());
    id.buildFingerprint = toHex(h.finish());
  }
  id.parallelFramework = parallelFrameworkFromBuildInfo(info);
#ifdef _WIN32
  (void)req;
  id.binding = "static";
  id.bindingSource = "static";
#else
  if (id.parallelFramework != "pthreads") {
    err = "the bound OpenCV build reports parallel framework '" + id.parallelFramework + "', pthreads is required";
    return false;
  }
  if (!verifyPrivateBinding(req.expectedLibraryDir, id, err)) return false;
#endif
  // Binding established: the only setter call of the fast path.
  cv::setNumThreads(kFastLanes);
  id.lanes = cv::getNumThreads();
  if (id.lanes != kFastLanes) {
    err = "OpenCV reports " + std::to_string(id.lanes) + " lanes after setNumThreads(" + std::to_string(kFastLanes) + ")";
    return false;
  }
  id.disPreset = "MEDIUM";
  id.disSpatialPropagation = true;
  markFastPolicyActive();
  return true;
}

// ---- cancellation / parallel helpers ----------------------------------------------------------------------------

struct Ctx {
  const FastSolveOptions& opt;
  std::atomic<bool> abort{false};
  bool cancelled = false;
  std::mutex mu;  // guards err / cancelled / callback invocation
  std::string err;
  // Progress bookkeeping (units are whole indices / tiles / rows / recipe frames actually completed).
  std::uint64_t total = 0;
  std::atomic<std::uint64_t> done{0};
  std::atomic<const char*> stageName{""};
  std::atomic<std::int64_t> lastEmitNs{-1000000000};
  std::mutex pmu;  // serializes callback invocation
  explicit Ctx(const FastSolveOptions& o) : opt(o) {}
  void fail(const std::string& m) {
    std::lock_guard<std::mutex> lk(mu);
    if (err.empty()) err = m;
    abort.store(true);
  }
  // Safe from worker threads: the user callback is serialized and skipped if another lane is inside it.
  bool poll() {
    if (abort.load(std::memory_order_relaxed)) return true;
    bool c = cancelFlag().load(std::memory_order_relaxed);
    if (!c && opt.cancelRequested && mu.try_lock()) {
      try { c = opt.cancelRequested(); } catch (...) { c = true; }
      mu.unlock();
    }
    if (c) {
      std::lock_guard<std::mutex> lk(mu);
      cancelled = true;
      abort.store(true);
    }
    return abort.load();
  }
  void emit(bool force) {
    if (!opt.progress) return;
    std::unique_lock<std::mutex> lk(pmu, std::defer_lock);
    if (force) lk.lock();
    else if (!lk.try_lock()) return;
    const std::uint64_t d = std::min(done.load(std::memory_order_relaxed), total);  // read under the lock: delivered values never go backwards
    try { opt.progress(stageName.load(std::memory_order_relaxed), d, total); } catch (...) {}
  }
  // Main thread: names the phase and reports it immediately.
  void beginStage(const char* name) {
    stageName.store(name, std::memory_order_relaxed);
    emit(true);
  }
  // Any lane: k more units completed; reports at most every ~50 ms (and never from a lane that finds the callback busy).
  void units(std::uint64_t k) {
    done.fetch_add(k, std::memory_order_relaxed);
    if (!opt.progress) return;
    const std::int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::int64_t last = lastEmitNs.load(std::memory_order_relaxed);
    if (now - last < 50000000 || !lastEmitNs.compare_exchange_strong(last, now)) return;
    emit(false);
  }
};

struct Aborted {};

template <class F>
class RangeBody : public cv::ParallelLoopBody {
 public:
  RangeBody(Ctx& c, F& f, bool count) : c_(c), f_(f), count_(count) {}
  void operator()(const cv::Range& r) const override {
    for (int k = r.start; k < r.end; ++k) {
      if (c_.poll()) return;
      try {
        f_(k);
        if (count_) c_.units(1);
      } catch (const std::exception& e) {
        c_.fail(e.what());
        return;
      } catch (...) {
        c_.fail("unknown error in compute region");
        return;
      }
    }
  }

 private:
  Ctx& c_;
  F& f_;
  bool count_;
};

// One top-level OpenCV parallel region over [0,count); each index has a single writer. Throws Aborted afterwards when the
// run was cancelled or failed.
// countUnits=false: the region reports no progress units itself (the caller accounts for its own work).
template <class F>
void parallelFor(Ctx& c, int count, F body, bool countUnits = true) {
  if (count <= 0) return;
  if (c.poll()) throw Aborted{};
  RangeBody<F> b(c, body, countUnits);
  cv::parallel_for_(cv::Range(0, count), b, static_cast<double>(count));
  if (c.abort.load()) throw Aborted{};
}

// ---- checked arithmetic / admission -----------------------------------------------------------------------------

std::uint64_t mulChecked(std::uint64_t a, std::uint64_t b) {
  if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) throw std::runtime_error("admission arithmetic overflow");
  return a * b;
}
std::uint64_t addChecked(std::uint64_t a, std::uint64_t b) {
  if (b > std::numeric_limits<std::uint64_t>::max() - a) throw std::runtime_error("admission arithmetic overflow");
  return a + b;
}

// ---- descriptors ------------------------------------------------------------------------------------------------

struct RoleView {
  const std::uint8_t* q = nullptr;
  int n = 0;
  const std::uint8_t* plane(int i) const { return q + static_cast<std::size_t>(i) * kQ; }
};

// Mean absolute gray change between adjacent frames (original cv.norm(a,b,NORM_L1)/a.size).
void computeChanges(Ctx& c, const RoleView& r, std::vector<double>& changes) {
  changes.assign(r.n > 1 ? static_cast<std::size_t>(r.n - 1) : 0, 0.0);
  parallelFor(c, r.n - 1, [&](int i) {
    cv::Mat a(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(r.plane(i)));
    cv::Mat b(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(r.plane(i + 1)));
    changes[static_cast<std::size_t>(i)] = cv::norm(a, b, cv::NORM_L1) / static_cast<double>(kQ);
  });
}

// Shot spans from cuts at changes > threshold (np.r_[0, flatnonzero(changes>t)+1, n]).
std::vector<ShotSpan> shotsFromChanges(const std::vector<double>& changes, int n, double threshold) {
  std::vector<ShotSpan> out;
  std::uint32_t begin = 0;
  for (int i = 0; i + 1 < n; ++i) {
    if (changes[static_cast<std::size_t>(i)] > threshold) {
      out.push_back({begin, static_cast<std::uint32_t>(i + 1)});
      begin = static_cast<std::uint32_t>(i + 1);
    }
  }
  out.push_back({begin, static_cast<std::uint32_t>(n)});
  return out;
}

inline float clampf(float v, float lim) { return v < -lim ? -lim : (v > lim ? lim : v); }

// Builds the six normalized float32 row descriptors of frame `i` (both lattices of motion, innovation, detail), written to
// rows[(0..5) * kLatN]. Slot = family*2 + lattice.
void buildFrameDescriptor(const RoleView& r, int i, int left, int right, float* rows) {
  cv::Mat y8(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(r.plane(i)));
  cv::Mat y;
  y8.convertTo(y, CV_32F);
  cv::Mat ref(kH, kW, CV_32F, cv::Scalar(0));
  const int lo = std::max(left, i - kNeighbourBack), hi = std::min(right, i + kNeighbourFwd);
  int count = 0;
  {
    float* rp = ref.ptr<float>();
    for (int k = lo; k < hi; ++k) {
      if (k == i) continue;
      const std::uint8_t* np = r.plane(k);
      for (std::size_t p = 0; p < kQ; ++p) rp[p] += static_cast<float>(np[p]);  // float32 sequential in index order
      ++count;
    }
    if (count > 0) {
      const float fc = static_cast<float>(count);
      for (std::size_t p = 0; p < kQ; ++p) rp[p] = rp[p] / fc;
    } else {
      y.copyTo(ref);
    }
  }
  cv::Mat motion(kH, kW, CV_32F);
  {
    const float *yp = y.ptr<float>(), *rp = ref.ptr<float>();
    float* mp = motion.ptr<float>();
    for (std::size_t p = 0; p < kQ; ++p) mp[p] = yp[p] - rp[p];
  }
  ref.release();
  cv::Mat blur, innovation(kH, kW, CV_32F), detail(kH, kW, CV_32F);
  cv::GaussianBlur(y, blur, cv::Size(0, 0), kSigmaDetail);
  {
    const float *yp = y.ptr<float>(), *bp = blur.ptr<float>();
    float* dp = detail.ptr<float>();
    for (std::size_t p = 0; p < kQ; ++p) dp[p] = yp[p] - bp[p];
  }
  cv::GaussianBlur(motion, blur, cv::Size(0, 0), kSigmaInnovation);
  {
    const float *mp = motion.ptr<float>(), *bp = blur.ptr<float>();
    float* ip = innovation.ptr<float>();
    for (std::size_t p = 0; p < kQ; ++p) ip[p] = mp[p] - bp[p];
  }
  const cv::Mat* fields[3] = {&motion, &innovation, &detail};
  const float limits[3] = {kLimitMotion, kLimitInnovation, kLimitDetail};
  for (int k = 0; k < 3; ++k) {
    for (int s = 0; s < 2; ++s) {
      float* row = rows + static_cast<std::size_t>(k * 2 + s) * kLatN;
      // field[::3,::4] and field[1::3,2::4], flattened row-major, clipped after all fields are formed.
      const int r0 = s == 0 ? 0 : 1, c0 = s == 0 ? 0 : 2;
      std::size_t idx = 0;
      for (int ry = 0; ry < kLatH; ++ry) {
        const float* fp = fields[k]->ptr<float>(r0 + 3 * ry);
        for (int cx = 0; cx < kLatW; ++cx) row[idx++] = clampf(fp[c0 + 4 * cx], limits[k]);
      }
      // x -= mean; x / max(norm, 1e-6)
      double sum = 0.0;
      for (int p = 0; p < kLatN; ++p) sum += row[p];
      const float mean = static_cast<float>(sum / kLatN);
      double ss = 0.0;
      for (int p = 0; p < kLatN; ++p) {
        row[p] -= mean;
        ss += static_cast<double>(row[p]) * row[p];
      }
      const float norm = std::max(static_cast<float>(std::sqrt(ss)), kMinNorm);
      for (int p = 0; p < kLatN; ++p) row[p] = row[p] / norm;
    }
  }
}

void buildDescriptors(Ctx& c, const RoleView& r, const std::vector<ShotSpan>& descShots, std::vector<float>& desc) {
  desc.assign(static_cast<std::size_t>(r.n) * kRowsPerFrame * kLatN, 0.0f);
  std::vector<std::uint32_t> shotOf(static_cast<std::size_t>(r.n));
  for (std::size_t s = 0; s < descShots.size(); ++s)
    for (std::uint32_t i = descShots[s].begin; i < descShots[s].end; ++i) shotOf[i] = static_cast<std::uint32_t>(s);
  parallelFor(c, r.n, [&](int i) {
    const ShotSpan& sp = descShots[shotOf[static_cast<std::size_t>(i)]];
    buildFrameDescriptor(r, i, static_cast<int>(sp.begin), static_cast<int>(sp.end), desc.data() + static_cast<std::size_t>(i) * kRowsPerFrame * kLatN);
  });
}

// ---- tiled correlation ------------------------------------------------------------------------------------------

// forward = split 0, check = split 1, score = (forward + check) * .5, all n x m float32. Each 32x32 tile has one writer;
// every cv::gemm covers the whole 19,200 feature dimension; accumulation order is fixed (motion, innovation, detail).
void correlate(Ctx& c, const std::vector<float>& dT, int n, const std::vector<float>& dS, int m, std::vector<float>& fwd,
               std::vector<float>& chk, std::vector<float>& score, std::uint64_t& tiles) {
  const std::size_t cells = static_cast<std::size_t>(n) * m;
  fwd.assign(cells, 0.0f);
  chk.assign(cells, 0.0f);
  score.assign(cells, 0.0f);
  const int ti = (n + kTile - 1) / kTile, tj = (m + kTile - 1) / kTile;
  tiles = static_cast<std::uint64_t>(ti) * tj;
  const std::size_t stride = static_cast<std::size_t>(kRowsPerFrame) * kLatN * sizeof(float);
  parallelFor(c, ti * tj, [&](int t) {
    const int a0 = (t / tj) * kTile, b0 = (t % tj) * kTile;
    const int ra = std::min(kTile, n - a0), rb = std::min(kTile, m - b0);
    float acc[2][kTile * kTile];
    for (int s = 0; s < 2; ++s) {
      cv::Mat C[3];
      for (int k = 0; k < 3; ++k) {
        const int slot = k * 2 + s;
        cv::Mat A(ra, kLatN, CV_32F, const_cast<float*>(dT.data() + (static_cast<std::size_t>(a0) * kRowsPerFrame + slot) * kLatN), stride);
        cv::Mat B(rb, kLatN, CV_32F, const_cast<float*>(dS.data() + (static_cast<std::size_t>(b0) * kRowsPerFrame + slot) * kLatN), stride);
        cv::gemm(A, B, 1.0, cv::noArray(), 0.0, C[k], cv::GEMM_2_T);
      }
      for (int a = 0; a < ra; ++a) {
        const float *p0 = C[0].ptr<float>(a), *p1 = C[1].ptr<float>(a), *p2 = C[2].ptr<float>(a);
        for (int b = 0; b < rb; ++b) acc[s][a * kTile + b] = (kFamilyWeight[0] * p0[b] + kFamilyWeight[1] * p1[b]) + kFamilyWeight[2] * p2[b];
      }
    }
    for (int a = 0; a < ra; ++a)
      for (int b = 0; b < rb; ++b) {
        const std::size_t o = static_cast<std::size_t>(a0 + a) * m + (b0 + b);
        const float f = acc[0][a * kTile + b], k = acc[1][a * kTile + b];
        fwd[o] = f;
        chk[o] = k;
        score[o] = (f + k) * 0.5f;
      }
  });
}

// ---- matching (match_frames.py align) ----------------------------------------------------------------------------

int argmaxF(const float* p, int cnt) {  // first maximum
  int b = 0;
  for (int k = 1; k < cnt; ++k)
    if (p[k] > p[b]) b = k;
  return b;
}
void top2(const float* p, int cnt, float& m1, float& m2) {  // largest and second largest of the multiset
  m1 = -std::numeric_limits<float>::infinity();
  m2 = -std::numeric_limits<float>::infinity();
  for (int k = 0; k < cnt; ++k) {
    if (p[k] > m1) { m2 = m1; m1 = p[k]; }
    else if (p[k] > m2) m2 = p[k];
  }
}

struct MatchOut {
  std::vector<int> best, choice, status, display;  // status 0 unresolved, 1 reciprocal, 2 bidirectional
  std::vector<float> margin;
  std::uint64_t seeds = 0, anchors = 0, bidirectional = 0;
};

// Returns an empty string on success, otherwise the refusal reason.
// Polls cancellation inside the long serial loops and reports 2n + m units: n rows scored, m columns reduced, n sweep rows + anchors
// (every non-anchor row belongs to exactly one interval). Result values and accumulation order are unchanged.
std::string runMatch(Ctx& cx, const float* score, const float* fwd, const float* chk, int n, int m, MatchOut& o, bool allowNoAnchors = false) {
  std::uint64_t pending = 0;  // units completed since the last report
  auto tick = [&](std::uint64_t k) {  // call after completing k units
    pending += k;
    if (pending >= 16) {
      if (cx.poll()) throw Aborted{};
      cx.units(pending);
      pending = 0;
    }
  };
  auto S = [&](int i, int j) { return score[static_cast<std::size_t>(i) * m + j]; };
  o.best.assign(static_cast<std::size_t>(n), 0);
  o.margin.assign(static_cast<std::size_t>(n), 0.0f);
  std::vector<int> reverse(static_cast<std::size_t>(m), 0);
  std::vector<int> fArg(static_cast<std::size_t>(n)), cArg(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i) {
    o.best[static_cast<std::size_t>(i)] = argmaxF(score + static_cast<std::size_t>(i) * m, m);
    float m1, m2;
    top2(score + static_cast<std::size_t>(i) * m, m, m1, m2);
    o.margin[static_cast<std::size_t>(i)] = m1 - m2;
    fArg[static_cast<std::size_t>(i)] = argmaxF(fwd + static_cast<std::size_t>(i) * m, m);
    cArg[static_cast<std::size_t>(i)] = argmaxF(chk + static_cast<std::size_t>(i) * m, m);
    tick(1);
  }
  for (int j = 0; j < m; ++j) {
    int b = 0;
    for (int i = 1; i < n; ++i)
      if (S(i, j) > S(b, j)) b = i;
    reverse[static_cast<std::size_t>(j)] = b;
    tick(1);
  }
  std::vector<int> ids;
  for (int i = 0; i < n; ++i) {
    const int b = o.best[static_cast<std::size_t>(i)];
    const bool reciprocal = reverse[static_cast<std::size_t>(b)] == i;
    const bool agrees = fArg[static_cast<std::size_t>(i)] == cArg[static_cast<std::size_t>(i)];
    if (reciprocal && agrees && o.margin[static_cast<std::size_t>(i)] > kSeedMargin && S(i, b) > kSeedScore) ids.push_back(i);
  }
  o.seeds = ids.size();
  // Maximum-support strictly increasing chain.
  const int ns = static_cast<int>(ids.size());
  std::vector<double> weights(static_cast<std::size_t>(ns), 0.0);
  std::vector<int> prev(static_cast<std::size_t>(ns), -1);
  for (int k = 0; k < ns; ++k) {
    const int i = ids[static_cast<std::size_t>(k)];
    int pbest = -1;
    for (int q = 0; q < k; ++q) {
      if (o.best[static_cast<std::size_t>(ids[static_cast<std::size_t>(q)])] < o.best[static_cast<std::size_t>(i)])
        if (pbest < 0 || weights[static_cast<std::size_t>(q)] > weights[static_cast<std::size_t>(pbest)]) pbest = q;
    }
    if (pbest >= 0) {
      prev[static_cast<std::size_t>(k)] = pbest;
      weights[static_cast<std::size_t>(k)] = weights[static_cast<std::size_t>(pbest)];
    }
    weights[static_cast<std::size_t>(k)] += 1.0 + static_cast<double>(o.margin[static_cast<std::size_t>(i)]);
  }
  o.choice.assign(static_cast<std::size_t>(n), -1);
  o.status.assign(static_cast<std::size_t>(n), 0);
  std::vector<std::pair<int, int>> anchors;  // (i, j)
  if (ns > 0) {
    int k = 0;
    for (int q = 1; q < ns; ++q)
      if (weights[static_cast<std::size_t>(q)] > weights[static_cast<std::size_t>(k)]) k = q;
    while (k >= 0) {
      const int i = ids[static_cast<std::size_t>(k)];
      anchors.push_back({i, o.best[static_cast<std::size_t>(i)]});
      k = prev[static_cast<std::size_t>(k)];
    }
    std::sort(anchors.begin(), anchors.end());
  }
  o.anchors = anchors.size();
  tick(anchors.size());
  for (const auto& a : anchors) {
    o.status[static_cast<std::size_t>(a.first)] = 1;
    o.choice[static_cast<std::size_t>(a.first)] = a.second;
  }
  // Interval sweeps between reliable anchors.
  std::vector<std::pair<int, int>> bounds;
  bounds.push_back({-1, -1});
  bounds.insert(bounds.end(), anchors.begin(), anchors.end());
  bounds.push_back({n, m});
  for (std::size_t q = 0; q + 1 < bounds.size(); ++q) {
    const int i0 = bounds[q].first, j0 = bounds[q].second, i1 = bounds[q + 1].first, j1 = bounds[q + 1].second;
    const int left = j0 + 1, right = j1;
    if (left >= right || i0 + 1 == i1) { tick(static_cast<std::uint64_t>(i1 - i0 - 1)); continue; }
    std::vector<int> found[2];
    for (int pass = 0; pass < 2; ++pass) {
      const bool descending = pass == 1;
      found[pass].assign(static_cast<std::size_t>(n), -1);
      int lo = left, hi = right;
      const int first = descending ? i1 - 1 : i0 + 1;
      const int step = descending ? -1 : 1;
      for (int i = first; descending ? i > i0 : i < i1; i += step) {
        if (lo >= hi) break;
        if ((i & 15) == 0 && cx.poll()) throw Aborted{};
        const float* row = score + static_cast<std::size_t>(i) * m;
        const int j = lo + argmaxF(row + lo, hi - lo);
        float runner = -1.0f;
        if (hi - lo > 1) {
          float m1, m2;
          top2(row + lo, hi - lo, m1, m2);
          runner = m2;
        }
        int srcArg = i0 + 1;  // argmax of score[i0+1:i1, j] (first maximum)
        for (int t = i0 + 2; t < i1; ++t)
          if (S(t, j) > S(srcArg, j)) srcArg = t;
        const std::size_t ro = static_cast<std::size_t>(i) * m;
        if (S(i, j) > kSweepScore && S(i, j) >= S(i, o.best[static_cast<std::size_t>(i)]) - kSweepBestSlack &&
            S(i, j) - runner > kSweepRunnerMargin && srcArg == i && lo + argmaxF(fwd + ro + lo, hi - lo) == j &&
            lo + argmaxF(chk + ro + lo, hi - lo) == j) {
          found[pass][static_cast<std::size_t>(i)] = j;
          if (descending) hi = j;
          else lo = j + 1;
        }
      }
    }
    tick(static_cast<std::uint64_t>(i1 - i0 - 1));  // the interval's rows are counted once, after both passes
    for (int i = i0 + 1; i < i1; ++i)
      if (found[0][static_cast<std::size_t>(i)] >= 0 && found[1][static_cast<std::size_t>(i)] == found[0][static_cast<std::size_t>(i)]) {
        o.status[static_cast<std::size_t>(i)] = 2;
        o.choice[static_cast<std::size_t>(i)] = found[0][static_cast<std::size_t>(i)];
        ++o.bidirectional;
      }
  }
  std::vector<int> known;
  for (int i = 0; i < n; ++i)
    if (o.choice[static_cast<std::size_t>(i)] >= 0) known.push_back(i);
  if (known.empty()) {
    if (!allowNoAnchors) return "No verified anchors";
    o.display = o.choice;  // all -1: the opted-in timing stage does not use display donors
    cx.units(pending);
    return std::string();
  }
  for (std::size_t k = 1; k < known.size(); ++k)
    if (!(o.choice[static_cast<std::size_t>(known[k])] > o.choice[static_cast<std::size_t>(known[k - 1])])) return "Inconsistent sequence";
  o.display = o.choice;
  for (int i = 0; i < n; ++i) {
    if (o.choice[static_cast<std::size_t>(i)] >= 0) continue;
    int bestK = known[0], bestD = std::abs(known[0] - i);
    for (std::size_t k = 1; k < known.size(); ++k) {
      const int d = std::abs(known[k] - i);
      if (d < bestD) { bestD = d; bestK = known[k]; }  // earlier known frame wins ties
    }
    o.display[static_cast<std::size_t>(i)] = o.choice[static_cast<std::size_t>(bestK)];
  }
  cx.units(pending);
  return std::string();
}

}  // namespace

std::uint64_t fastSolveWorkUnits(std::size_t nT, std::size_t nS, bool timingStage) {
  const std::uint64_t n = nT, m = nS;
  const std::uint64_t tiles = ((n + kTile - 1) / kTile) * ((m + kTile - 1) / kTile);
  // shots (n-1 + m-1) + descriptors (n + m) + correlation tiles + matching (2n + m) + exposure (bands n + m, tiles, n-1 intervals, m fits)
  // + recipe frames (n)
  return (n - 1) + (m - 1) + (n + m) + tiles + (2 * n + m) + (n + m) + tiles + (n - 1) + m + n + (timingStage ? n : 0);
}

bool fastTimingGuided(const std::uint8_t* mask, std::size_t nTarget) {
  if (mask == nullptr) return false;
  for (std::size_t i = 0; i < nTarget; ++i) {
    const std::uint8_t* p = mask + i * kQ;
    if (std::memcmp(p + 1, p, kQ - 1) != 0) return true;  // p[k+1] != p[k] somewhere: two different byte values
  }
  return false;
}

bool fastTimingStageActive(const FastSolveOptions& o, std::size_t nTarget) {
  return o.bestEffortTiming && (!o.detectCuts || o.wholeSourceFrames || fastTimingGuided(o.targetMask, nTarget));
}

namespace {

// ---- exposure fit (phase.py) ------------------------------------------------------------------------------------

// af/bf bands: 57,600 floats per frame (band(frame)[::2,::2]); app: 48x27 appearance (float of the area-resized u8).
void buildBand(const std::uint8_t* plane, float* out) {
  cv::Mat u8(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(plane));
  cv::Mat b8;
  cv::GaussianBlur(u8, b8, cv::Size(3, 3), 0.65);
  cv::Mat x, bl;
  b8.convertTo(x, CV_32F);
  cv::GaussianBlur(x, bl, cv::Size(0, 0), 3.0);
  for (int ry = 0; ry < kBandH; ++ry) {
    const float *xp = x.ptr<float>(2 * ry), *bp = bl.ptr<float>(2 * ry);
    for (int cx = 0; cx < kBandW; ++cx) out[ry * kBandW + cx] = xp[2 * cx] - 0.8f * bp[2 * cx];
  }
}
void buildApp(const std::uint8_t* plane, float* out) {
  cv::Mat u8(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(plane));
  cv::Mat small;
  cv::resize(u8, small, cv::Size(kAppW, kAppH), 0, 0, cv::INTER_AREA);
  for (int p = 0; p < kAppN; ++p) out[p] = static_cast<float>(small.data[p]);
}

}  // namespace

// ---- policy API -------------------------------------------------------------------------------------------------

bool initializeFastPolicy(const FastPolicyRequest& request, FastPolicyIdentity& identity, std::string& error) {
  PolicyState& s = policyState();
  std::call_once(s.once, [&] { s.ok = doInitialize(request, s.id, s.error); });
  if (!s.ok) {
    error = s.error;
    return false;
  }
  identity = s.id;
  return true;
}
bool fastPolicyInitialized() { return policyState().ok; }
const FastPolicyIdentity& fastPolicyIdentity() { return policyState().id; }

bool fastPolicyMatches(const FastPolicyIdentity& saved, std::string& why) {
  if (!fastPolicyInitialized()) { why = "fast computation policy is not initialized"; return false; }
  const FastPolicyIdentity& cur = fastPolicyIdentity();
  if (saved.version != cur.version) { why = "policy version " + saved.version + " vs " + cur.version; return false; }
  if (saved.opencvVersion != cur.opencvVersion) { why = "OpenCV version " + saved.opencvVersion + " vs " + cur.opencvVersion; return false; }
  if (saved.buildFingerprint != cur.buildFingerprint) { why = "OpenCV build fingerprint differs"; return false; }
  if (saved.parallelFramework != cur.parallelFramework) { why = "parallel backend " + saved.parallelFramework + " vs " + cur.parallelFramework; return false; }
  if (saved.lanes != cur.lanes) { why = "lane count differs"; return false; }
  if (saved.disPreset != cur.disPreset || saved.disSpatialPropagation != cur.disSpatialPropagation) { why = "DIS settings differ"; return false; }
  if (cv::getNumThreads() != cur.lanes) { why = "the process lane setting changed since initialization"; return false; }
  return true;
}

namespace {
std::timed_mutex& computeMutex() {
  static std::timed_mutex m;
  return m;
}
}  // namespace

FastComputeRegion::FastComputeRegion(const std::function<bool()>& cancelled) {
  for (;;) {
    if (computeMutex().try_lock_for(std::chrono::milliseconds(5))) {
      held_ = true;
      return;
    }
    if (cancelFlag().load() || (cancelled && cancelled())) return;
  }
}
FastComputeRegion::~FastComputeRegion() {
  if (held_) computeMutex().unlock();
}

// ---- solver -----------------------------------------------------------------------------------------------------

namespace {

// Effective Source phase of a recipe: direct/single warp = donor0; blend = donor0 + (donor1 - donor0) * (1 - weight on donor0), evaluated
// on the persisted double weight exactly as a reader of the recipe would.
inline double blendPhase(int d0, int d1, double weightOnDonor0) { return d0 + static_cast<double>(d1 - d0) * (1.0 - weightOnDonor0); }

struct RepairOption {
  double phase = 0.0;  // effective Source phase (see blendPhase)
  double score = 0.0;
  FastMethod method = FastMethod::Direct;
  int donors[2] = {-1, -1};
  cv::Mat field[2];  // CV_32FC2 360x640
  cv::Mat image;     // the scored uint8 plane
  double alpha = 1.0;
};

// Repair state shared across flagged frames (serial; DIS uses the policy's three lanes).
struct Repairer {
  const RoleView& T;
  const RoleView& S;
  const std::vector<double>& exposure;
  cv::Mat baseX, baseY;
  Repairer(const RoleView& t, const RoleView& s, const std::vector<double>& e) : T(t), S(s), exposure(e) {
    baseX.create(kH, kW, CV_32F);
    baseY.create(kH, kW, CV_32F);
    for (int y = 0; y < kH; ++y)
      for (int x = 0; x < kW; ++x) {
        baseX.at<float>(y, x) = static_cast<float>(x);
        baseY.at<float>(y, x) = static_cast<float>(y);
      }
  }

  cv::Mat warp(const cv::Mat& im, const cv::Mat& field) const {
    std::vector<cv::Mat> ch;
    cv::split(field, ch);
    cv::Mat mx = baseX + ch[0], my = baseY + ch[1], out;
    cv::remap(im, out, mx, my, cv::INTER_LINEAR, cv::BORDER_REFLECT_101);
    return out;
  }
  static cv::Mat feature(const cv::Mat& u8) {
    cv::Mat y, bl;
    u8.convertTo(y, CV_32F);
    cv::GaussianBlur(y, bl, cv::Size(0, 0), 3.0);
    cv::Mat f(kH, kW, CV_32F);
    const float *yp = y.ptr<float>(), *bp = bl.ptr<float>();
    float* fp = f.ptr<float>();
    for (std::size_t p = 0; p < kQ; ++p) fp[p] = yp[p] - 0.7f * bp[p];
    return f;
  }
};

struct FrameRepairResult {
  FastMethod method = FastMethod::Direct;
  int donors[2] = {-1, -1};
  double alpha = 1.0;
  Digest digest[2]{};
  double score = 0.0;
  std::uint32_t candidates = 0;
  std::uint64_t dis = 0, options = 0;
};

// Candidate Source donors for one repaired Target frame. `indices` are scored in order (direct + single warp each); when pre/post
// (positions in `indices`) are both >= 0 a temporally bracketing blend of the two warped donors is scored too, weight u on `post`.
struct RepairCands {
  std::vector<int> indices;
  int pre = -1, post = -1;
  double u = 0.0;
};

// Original candidate selection (repair.py): lo/hi = Target shot, gl/gh = paired Source shot. Unchanged legacy arithmetic.
RepairCands legacyCandidates(const Repairer& R, int i, int lo, int hi, int gl, int gh, int jold) {
  RepairCands rc;
  const std::vector<double>& exposure = R.exposure;
  std::vector<int> js;
  for (int j = gl; j < gh; ++j) js.push_back(j);
  std::stable_sort(js.begin(), js.end(), [&](int a, int b) {
    return std::fabs(exposure[static_cast<std::size_t>(a)] - i) < std::fabs(exposure[static_cast<std::size_t>(b)] - i);
  });
  std::vector<int> indices;
  const double lowB = lo - 0.025, highB = hi - 1 + 0.025;
  for (std::size_t k = 0; k < js.size() && k < 3; ++k) {
    const double e = exposure[static_cast<std::size_t>(js[k])];
    if (lowB <= e && e <= highB) indices.push_back(js[k]);
  }
  if (gl <= jold && jold < gh) {
    const double e = exposure[static_cast<std::size_t>(jold)];
    if (lowB <= e && e <= highB && std::find(indices.begin(), indices.end(), jold) == indices.end()) indices.push_back(jold);
  }
  if (indices.empty()) indices.push_back(js[0]);
  // Temporally bracketing pair (positions in `indices`): the nearest exposure before and after the Target frame.
  int pre = -1, post = -1;
  for (std::size_t q = 0; q < indices.size(); ++q) {
    const double e = exposure[static_cast<std::size_t>(indices[q])];
    if (e < i && (pre < 0 || e > exposure[static_cast<std::size_t>(indices[static_cast<std::size_t>(pre)])])) pre = static_cast<int>(q);
    if (e > i && (post < 0 || e < exposure[static_cast<std::size_t>(indices[static_cast<std::size_t>(post)])])) post = static_cast<int>(q);
  }
  if (pre >= 0 && post >= 0) {
    const double ej = exposure[static_cast<std::size_t>(indices[static_cast<std::size_t>(pre)])];
    const double ek = exposure[static_cast<std::size_t>(indices[static_cast<std::size_t>(post)])];
    rc.u = (i - ej) / (ek - ej);
  }
  rc.pre = pre;
  rc.post = post;
  rc.indices = std::move(indices);
  return rc;
}

// Scores the candidates for Target frame i (lo/hi = its Target shot) and selects the best option. `mask` (nullable, 640*360 top-down u8
// alpha of this frame) re-weights the Target-only scoring map for SELECTION only; a zero total falls back to the unweighted map. Never
// touches a pixel or field. nullptr = legacy arithmetic.
// minPhase: only options whose effective phase is >= minPhase may be selected (all candidates are still evaluated: an eligible blend needs both
// fields). -infinity = every option eligible = legacy selection.
FrameRepairResult repairScore(Repairer& R, int i, int lo, int hi, const RepairCands& rc, const std::uint8_t* mask, double minPhase, Ctx& c) {
  FrameRepairResult res;
  const std::vector<int>& indices = rc.indices;

  // Target-only scoring data: motion weights (frame-i same-shot), feature, weighted [::2,::2] lattice.
  cv::Mat target(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(R.T.plane(i)));
  cv::Mat prevM(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(R.T.plane(std::max(lo, i - 1))));
  cv::Mat nextM(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(R.T.plane(std::min(hi - 1, i + 1))));
  cv::Mat weight(kH, kW, CV_32F);
  {
    cv::Mat tf32, pf, nf, change(kH, kW, CV_32F), smooth;
    target.convertTo(tf32, CV_32F);
    prevM.convertTo(pf, CV_32F);
    nextM.convertTo(nf, CV_32F);
    const float *tp = tf32.ptr<float>(), *pp = pf.ptr<float>(), *np = nf.ptr<float>();
    float* cp = change.ptr<float>();
    for (std::size_t p = 0; p < kQ; ++p) cp[p] = std::max(std::fabs(tp[p] - pp[p]), std::fabs(tp[p] - np[p]));
    cv::GaussianBlur(change, smooth, cv::Size(0, 0), 1.6);
    const float* sp = smooth.ptr<float>();
    float* wp = weight.ptr<float>();
    for (std::size_t p = 0; p < kQ; ++p) wp[p] = 0.15f + std::min(std::max(sp[p], 0.0f), 15.0f);
  }
  const cv::Mat tfeat = Repairer::feature(target);
  double wsum = 0.0;
  for (int y = 0; y < kH; y += 2) {
    const float* wp = weight.ptr<float>(y);
    for (int x = 0; x < kW; x += 2) wsum += wp[x];
  }
  if (mask != nullptr) {
    cv::Mat masked(kH, kW, CV_32F);
    double msum = 0.0;
    for (int y = 0; y < kH; ++y) {
      const float* wp = weight.ptr<float>(y);
      float* mp = masked.ptr<float>(y);
      const std::uint8_t* qp = mask + static_cast<std::size_t>(y) * kW;
      for (int x = 0; x < kW; ++x) mp[x] = wp[x] * (static_cast<float>(qp[x]) * (1.0f / 255.0f));
      if ((y & 1) == 0)
        for (int x = 0; x < kW; x += 2) msum += mp[x];
    }
    if (msum > 1e-9) {
      weight = masked;
      wsum = msum;
    }
  }
  auto score = [&](const cv::Mat& im) {
    const cv::Mat f = Repairer::feature(im);
    double acc = 0.0;
    for (int y = 0; y < kH; y += 2) {
      const float *fp = f.ptr<float>(y), *tp = tfeat.ptr<float>(y), *wp = weight.ptr<float>(y);
      for (int x = 0; x < kW; x += 2) acc += static_cast<double>(std::fabs(fp[x] - tp[x])) * wp[x];
    }
    return acc / wsum;
  };

  std::vector<RepairOption> options;
  std::vector<int> motionOpt(indices.size(), -1);
  for (std::size_t q = 0; q < indices.size(); ++q) {
    if (c.poll()) throw Aborted{};
    const int j = indices[q];
    cv::Mat donor(kH, kW, CV_8UC1, const_cast<std::uint8_t*>(R.S.plane(j)));
    cv::Mat field;  // empty: no initial flow
    cv::Ptr<cv::DISOpticalFlow> dis = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_MEDIUM);
    dis->calc(target, donor, field);
    ++res.dis;
    if (field.empty() || field.rows != kH || field.cols != kW || field.type() != CV_32FC2 || !field.isContinuous())
      throw std::runtime_error("DIS: unexpected output");
    const float* fp = field.ptr<float>();
    for (std::size_t k = 0; k < kFieldFloats; ++k)
      if (!std::isfinite(fp[k])) throw std::runtime_error("DIS: non-finite flow");
    cv::Mat aligned = R.warp(donor, field);
    RepairOption direct;
    direct.score = score(donor);
    direct.method = FastMethod::Direct;
    direct.phase = j;
    direct.donors[0] = j;
    direct.image = donor;
    options.push_back(std::move(direct));
    RepairOption warped;
    warped.score = score(aligned) * 1.01;
    warped.method = FastMethod::SingleWarp;
    warped.phase = j;
    warped.donors[0] = j;
    warped.field[0] = field;
    warped.image = aligned;
    motionOpt[q] = static_cast<int>(options.size());
    options.push_back(std::move(warped));
  }
  // Temporally bracketing pair: both donors warped into the Target coordinates first, then blended.
  if (rc.pre >= 0 && rc.post >= 0) {
    const int pre = rc.pre, post = rc.post;
    const int j = indices[static_cast<std::size_t>(pre)], k = indices[static_cast<std::size_t>(post)];
    const double u = rc.u;
    const RepairOption& p = options[static_cast<std::size_t>(motionOpt[static_cast<std::size_t>(pre)])];
    const RepairOption& q = options[static_cast<std::size_t>(motionOpt[static_cast<std::size_t>(post)])];
    cv::Mat blended;
    cv::addWeighted(p.image, 1.0 - u, q.image, u, 0.0, blended);
    RepairOption b;
    b.score = score(blended) * 1.02;
    b.method = FastMethod::DoubleWarp;
    b.donors[0] = j;
    b.donors[1] = k;
    b.field[0] = p.field[0];
    b.field[1] = q.field[0];
    b.alpha = 1.0 - u;
    b.phase = blendPhase(j, k, b.alpha);
    options.push_back(std::move(b));
  }
  res.options = options.size();
  res.candidates = static_cast<std::uint32_t>(indices.size());
  std::size_t bi = options.size();
  for (std::size_t k = 0; k < options.size(); ++k) {
    if (options[k].phase < minPhase) continue;
    if (bi == options.size() || options[k].score < options[bi].score) bi = k;  // first minimum among the eligible options
  }
  if (bi == options.size()) throw std::runtime_error("timing: no option at or after the preceding Source phase");
  const RepairOption& best = options[bi];
  res.method = best.method;
  res.donors[0] = best.donors[0];
  res.donors[1] = best.donors[1];
  res.alpha = best.alpha;
  res.score = best.score;
  if (best.method != FastMethod::Direct) res.digest[0] = fieldDigest(best.field[0].ptr<float>());
  if (best.method == FastMethod::DoubleWarp) res.digest[1] = fieldDigest(best.field[1].ptr<float>());
  return res;
}

FrameRepairResult repairFrame(Repairer& R, int i, int lo, int hi, int gl, int gh, int jold, const FastSolveOptions&, Ctx& c) {
  return repairScore(R, i, lo, hi, legacyCandidates(R, i, lo, hi, gl, gh, jold), nullptr, -std::numeric_limits<double>::infinity(), c);
}

int shotIndexOf(const std::vector<ShotSpan>& shots, int i) {
  for (std::size_t s = 0; s < shots.size(); ++s)
    if (static_cast<int>(shots[s].begin) <= i && i < static_cast<int>(shots[s].end)) return static_cast<int>(s);
  return static_cast<int>(shots.size()) - 1;
}

void releaseVec(std::vector<float>& v) { std::vector<float>().swap(v); }

// ---- best-effort timing stage (Match mask R3) -------------------------------------------------------------------------------------
//
// Cues are computed on the whole 640x360 Q plane in 20x20 tiles (32 x 18 = 576 tiles). Per tile and frame: the signed central gradient
// (gx, gy; one-sided at the image border; taken from the unmasked plane before any weighting) and the luma. Per Target/Source pair and
// tile: the Target-mask-weighted cosine of the gradient vectors (cue 1) and of the weighted-mean-centred luma (cue 2); a tile whose
// either vector is flat contributes 0. Pair score of a cue = sum_t Wt * max(cos,0)^4 / sum_t Wt, Wt = the tile's summed Target weight
// (400 when the Target frame is unguided; tiles with Wt == 0 are skipped). The Source has no mask. No spatial shift is searched.

constexpr int kTT = 20;                              // tile edge
constexpr int kTilesX = kW / kTT, kTilesY = kH / kTT;
constexpr int kTimingTiles = kTilesX * kTilesY;      // 576
constexpr int kTG = 2 * kTT * kTT;                   // 800 gradient values per tile
constexpr int kTL = kTT * kTT;                       // 400 luma values per tile
constexpr int kTD = kTG + kTL;                       // 1200
constexpr double kFlatMeanSq = 1e-4;                 // mean square (per weighted element) at or below which a tile vector is flat
constexpr int kRowBlock = 16, kColBlock = 64;
static_assert(kW % kTT == 0 && kH % kTT == 0, "the proxy must tile exactly");

// Gradient of the tile at (x0,y0): gx -> g[0..400), gy -> g[400..800), both in pixel units per pixel.
void tileGradient(const std::uint8_t* q, int x0, int y0, float* g) {
  float* gx = g;
  float* gy = g + kTL;
  for (int yy = 0; yy < kTT; ++yy) {
    const int y = y0 + yy;
    const std::uint8_t* row = q + static_cast<std::size_t>(y) * kW;
    for (int xx = 0; xx < kTT; ++xx) {
      const int x = x0 + xx;
      float dx, dy;
      if (x == 0) dx = static_cast<float>(row[1]) - row[0];
      else if (x == kW - 1) dx = static_cast<float>(row[kW - 1]) - row[kW - 2];
      else dx = (static_cast<float>(row[x + 1]) - row[x - 1]) * 0.5f;
      if (y == 0) dy = static_cast<float>(row[x + kW]) - row[x];
      else if (y == kH - 1) dy = static_cast<float>(row[x]) - row[x - kW];
      else dy = (static_cast<float>(row[x + kW]) - row[x - kW]) * 0.5f;
      gx[yy * kTT + xx] = dx;
      gy[yy * kTT + xx] = dy;
    }
  }
}
void tileLuma(const std::uint8_t* q, int x0, int y0, float* l) {
  for (int yy = 0; yy < kTT; ++yy) {
    const std::uint8_t* row = q + static_cast<std::size_t>(y0 + yy) * kW + x0;
    for (int xx = 0; xx < kTT; ++xx) l[yy * kTT + xx] = static_cast<float>(row[xx]);
  }
}
inline double cosPow4(double c) {
  if (!(c > 0.0)) return 0.0;
  const double c2 = c * c;
  return c2 * c2;
}

// Scores every (Target tb+i, Source sb+j) pair of one paired shot. G (gradient cue) and L (luma cue): nt*ns floats, row i = Target i.
// Source frames are shared by all Targets, so Source features are built once per tile; Target frames build once per tile too.
void timingScores(Ctx& c, const RoleView& T, const RoleView& S, int tb, int nt, int sb, int ns, const std::uint8_t* mask,
                  const std::vector<std::uint8_t>& guided, const std::vector<std::uint8_t>& need, std::vector<float>& G, std::vector<float>& L) {
  bool anyGuided = false;
  for (int i = 0; i < nt; ++i)
    if (guided[static_cast<std::size_t>(tb + i)]) { anyGuided = true; break; }
  const std::size_t unt = static_cast<std::size_t>(nt), uns = static_cast<std::size_t>(ns);
  std::vector<float> tFeat(unt * kTD), tW(anyGuided ? unt * kTL : 0);
  std::vector<float> sGrad(uns * kTG), sLuma(uns * kTL), sGrad2(anyGuided ? uns * kTG : 0), sLuma2(anyGuided ? uns * kTL : 0);
  std::vector<float> invG(uns), invL(uns);
  std::vector<double> tWt(unt), tNa(unt), tVa(unt), wsum(unt, 0.0);
  std::vector<std::uint8_t> tFlag(unt);  // 1 skip tile, 2 gradient flat, 4 luma flat
  G.assign(unt * uns, 0.0f);
  L.assign(unt * uns, 0.0f);
  const int nRB = (nt + kRowBlock - 1) / kRowBlock, nCB = (ns + kColBlock - 1) / kColBlock;
  std::uint64_t unitsDone = 0;
  for (int tile = 0; tile < kTimingTiles; ++tile) {
    if (c.poll()) throw Aborted{};
    const int x0 = (tile % kTilesX) * kTT, y0 = (tile / kTilesX) * kTT;
    // ---- features for this tile ----
    parallelFor(c, nt + ns, [&](int f) {
      if (f >= nt) {  // Source frame
        const std::size_t j = static_cast<std::size_t>(f - nt);
        const std::uint8_t* q = S.plane(sb + static_cast<int>(j));
        float* g = sGrad.data() + j * kTG;
        float* l = sLuma.data() + j * kTL;
        tileGradient(q, x0, y0, g);
        tileLuma(q, x0, y0, l);
        double ng = 0.0, sum = 0.0;
        for (int k = 0; k < kTG; ++k) ng += static_cast<double>(g[k]) * g[k];
        for (int k = 0; k < kTL; ++k) sum += l[k];
        const float mu = static_cast<float>(sum / kTL);
        double nl = 0.0;
        for (int k = 0; k < kTL; ++k) { l[k] -= mu; nl += static_cast<double>(l[k]) * l[k]; }
        invG[j] = ng <= kFlatMeanSq * kTG ? 0.0f : static_cast<float>(1.0 / std::sqrt(ng));
        invL[j] = nl <= kFlatMeanSq * kTL ? 0.0f : static_cast<float>(1.0 / std::sqrt(nl));
        if (anyGuided) {
          float* g2 = sGrad2.data() + j * kTG;
          float* l2 = sLuma2.data() + j * kTL;
          for (int k = 0; k < kTG; ++k) g2[k] = g[k] * g[k];
          for (int k = 0; k < kTL; ++k) l2[k] = l[k] * l[k];
        }
        return;
      }
      const std::size_t i = static_cast<std::size_t>(f);
      if (!need[i]) { tFlag[i] = 1; tWt[i] = 0.0; return; }  // never enters a pass: no features, no scores
      const std::uint8_t* q = T.plane(tb + f);
      float* feat = tFeat.data() + i * kTD;
      float* g = feat;
      float* l = feat + kTG;
      tileGradient(q, x0, y0, g);
      tileLuma(q, x0, y0, l);
      std::uint8_t flag = 0;
      if (!guided[static_cast<std::size_t>(tb + f)]) {
        double ng = 0.0, sum = 0.0;
        for (int k = 0; k < kTG; ++k) ng += static_cast<double>(g[k]) * g[k];
        for (int k = 0; k < kTL; ++k) sum += l[k];
        const float mu = static_cast<float>(sum / kTL);
        double nl = 0.0;
        for (int k = 0; k < kTL; ++k) { l[k] -= mu; nl += static_cast<double>(l[k]) * l[k]; }
        if (ng <= kFlatMeanSq * kTG) { flag |= 2; std::memset(g, 0, sizeof(float) * kTG); }
        else { const float inv = static_cast<float>(1.0 / std::sqrt(ng)); for (int k = 0; k < kTG; ++k) g[k] *= inv; }
        if (nl <= kFlatMeanSq * kTL) { flag |= 4; std::memset(l, 0, sizeof(float) * kTL); }
        else { const float inv = static_cast<float>(1.0 / std::sqrt(nl)); for (int k = 0; k < kTL; ++k) l[k] *= inv; }
        tWt[i] = static_cast<double>(kTL);
      } else {
        const std::uint8_t* mp = mask + static_cast<std::size_t>(tb + f) * kQ;
        float* w = tW.data() + i * kTL;
        double wt = 0.0;
        for (int yy = 0; yy < kTT; ++yy)
          for (int xx = 0; xx < kTT; ++xx) {
            const float v = static_cast<float>(mp[static_cast<std::size_t>(y0 + yy) * kW + x0 + xx]) * (1.0f / 255.0f);
            w[yy * kTT + xx] = v;
            wt += v;
          }
        tWt[i] = wt;
        if (wt <= 1e-6) {
          flag |= 1;
        } else {
          double na = 0.0, wl = 0.0;
          for (int k = 0; k < kTL; ++k) {
            na += static_cast<double>(w[k]) * (static_cast<double>(g[k]) * g[k] + static_cast<double>(g[kTL + k]) * g[kTL + k]);
            wl += static_cast<double>(w[k]) * l[k];
          }
          const float ma = static_cast<float>(wl / wt);
          double va = 0.0;
          for (int k = 0; k < kTL; ++k) {
            l[k] -= ma;
            va += static_cast<double>(w[k]) * l[k] * l[k];
          }
          for (int k = 0; k < kTL; ++k) { g[k] *= w[k]; g[kTL + k] *= w[k]; l[k] *= w[k]; }
          tNa[i] = na;
          tVa[i] = va;
          if (na <= kFlatMeanSq * 2.0 * wt) flag |= 2;
          if (va <= kFlatMeanSq * wt) flag |= 4;
        }
      }
      tFlag[i] = flag;
    }, false);
    // ---- scores for this tile: disjoint (row block x column block) cells, one writer each ----
    parallelFor(c, nRB * nCB, [&](int u) {
      const int r0 = (u / nCB) * kRowBlock, r1 = std::min(nt, r0 + kRowBlock);
      const int c0 = (u % nCB) * kColBlock, c1 = std::min(ns, c0 + kColBlock);
      const int nc = c1 - c0;
      int un[kRowBlock], gd[kRowBlock];
      int nu = 0, ngd = 0;
      for (int r = r0; r < r1; ++r) {
        if (tFlag[static_cast<std::size_t>(r)] & 1) continue;
        if (guided[static_cast<std::size_t>(tb + r)]) gd[ngd++] = r; else un[nu++] = r;
      }
      const cv::Mat Bg(nc, kTG, CV_32F, sGrad.data() + static_cast<std::size_t>(c0) * kTG);
      const cv::Mat Bl(nc, kTL, CV_32F, sLuma.data() + static_cast<std::size_t>(c0) * kTL);
      if (nu > 0) {
        cv::Mat Ag(nu, kTG, CV_32F), Al(nu, kTL, CV_32F), Cg, Cl;
        for (int a = 0; a < nu; ++a) {
          const float* f = tFeat.data() + static_cast<std::size_t>(un[a]) * kTD;
          std::memcpy(Ag.ptr<float>(a), f, sizeof(float) * kTG);
          std::memcpy(Al.ptr<float>(a), f + kTG, sizeof(float) * kTL);
        }
        cv::gemm(Ag, Bg, 1.0, cv::noArray(), 0.0, Cg, cv::GEMM_2_T);
        cv::gemm(Al, Bl, 1.0, cv::noArray(), 0.0, Cl, cv::GEMM_2_T);
        for (int a = 0; a < nu; ++a) {
          const std::size_t row = static_cast<std::size_t>(un[a]) * uns;
          for (int b = 0; b < nc; ++b) {
            const std::size_t j = static_cast<std::size_t>(c0 + b);
            G[row + j] += static_cast<float>(kTL * cosPow4(static_cast<double>(Cg.at<float>(a, b)) * invG[j]));
            L[row + j] += static_cast<float>(kTL * cosPow4(static_cast<double>(Cl.at<float>(a, b)) * invL[j]));
          }
        }
      }
      if (ngd > 0) {
        const cv::Mat Bg2(nc, kTG, CV_32F, sGrad2.data() + static_cast<std::size_t>(c0) * kTG);
        const cv::Mat Bl2(nc, kTL, CV_32F, sLuma2.data() + static_cast<std::size_t>(c0) * kTL);
        cv::Mat Ag(ngd, kTG, CV_32F), Wg(ngd, kTG, CV_32F), Al(ngd, kTL, CV_32F), Wl(ngd, kTL, CV_32F);
        cv::Mat Dg, Ng, Dl, S1, S2;
        for (int a = 0; a < ngd; ++a) {
          const float* f = tFeat.data() + static_cast<std::size_t>(gd[a]) * kTD;
          const float* w = tW.data() + static_cast<std::size_t>(gd[a]) * kTL;
          std::memcpy(Ag.ptr<float>(a), f, sizeof(float) * kTG);
          std::memcpy(Al.ptr<float>(a), f + kTG, sizeof(float) * kTL);
          std::memcpy(Wg.ptr<float>(a), w, sizeof(float) * kTL);
          std::memcpy(Wg.ptr<float>(a) + kTL, w, sizeof(float) * kTL);
          std::memcpy(Wl.ptr<float>(a), w, sizeof(float) * kTL);
        }
        cv::gemm(Ag, Bg, 1.0, cv::noArray(), 0.0, Dg, cv::GEMM_2_T);
        cv::gemm(Wg, Bg2, 1.0, cv::noArray(), 0.0, Ng, cv::GEMM_2_T);
        cv::gemm(Al, Bl, 1.0, cv::noArray(), 0.0, Dl, cv::GEMM_2_T);
        cv::gemm(Wl, Bl, 1.0, cv::noArray(), 0.0, S1, cv::GEMM_2_T);
        cv::gemm(Wl, Bl2, 1.0, cv::noArray(), 0.0, S2, cv::GEMM_2_T);
        for (int a = 0; a < ngd; ++a) {
          const std::size_t r = static_cast<std::size_t>(gd[a]);
          const std::size_t row = r * uns;
          const double wt = tWt[r];
          const std::uint8_t flag = tFlag[r];
          for (int b = 0; b < nc; ++b) {
            const std::size_t j = static_cast<std::size_t>(c0 + b);
            double cg = 0.0, cl = 0.0;
            if (!(flag & 2)) {
              const double nb = Ng.at<float>(a, b);
              if (nb > kFlatMeanSq * 2.0 * wt) cg = Dg.at<float>(a, b) / std::sqrt(tNa[r] * nb);
            }
            if (!(flag & 4)) {
              const double s1 = S1.at<float>(a, b), s2 = S2.at<float>(a, b);
              const double var = s2 - s1 * s1 / wt;
              if (var > kFlatMeanSq * wt) cl = Dl.at<float>(a, b) / std::sqrt(tVa[r] * var);
            }
            G[row + j] += static_cast<float>(wt * cosPow4(cg));
            L[row + j] += static_cast<float>(wt * cosPow4(cl));
          }
        }
      }
    }, false);
    for (int i = 0; i < nt; ++i)
      if (!(tFlag[static_cast<std::size_t>(i)] & 1)) wsum[static_cast<std::size_t>(i)] += tWt[static_cast<std::size_t>(i)];
    // progress: this paired shot's nt Target frames spread over its 576 tile steps (the pairs sum to exactly nTarget)
    const std::uint64_t target = static_cast<std::uint64_t>(nt) * static_cast<std::uint64_t>(tile + 1) / kTimingTiles;
    c.units(target - unitsDone);
    unitsDone = target;
  }
  for (int i = 0; i < nt; ++i) {
    const double w = wsum[static_cast<std::size_t>(i)];
    float* g = G.data() + static_cast<std::size_t>(i) * uns;
    float* l = L.data() + static_cast<std::size_t>(i) * uns;
    for (int j = 0; j < ns; ++j) {
      g[j] = w > 0.0 ? static_cast<float>(g[j] / w) : 0.0f;
      l[j] = w > 0.0 ? static_cast<float>(l[j] / w) : 0.0f;
    }
  }
}

struct PassIn { int i, lo, hi; };  // local Target index, inclusive local Source window
struct PassOut {
  FastTimingTier tier = FastTimingTier::NotRun;  // Timed / Approximate on the chain, otherwise NotRun
  int jg = -1, jl = -1;                          // forward winners (gradient, luma)
};

// One pass: forward winners inside each window, reverse winners over ALL frames of the pass, Timed / Approximate classification, then the
// longest nondecreasing chain (ordering donor = gradient winner; then highest summed score; then earliest). Only positive scores count and
// ties resolve to the earliest ordinal, so the result is deterministic. `out` is indexed by local Target index.
void solvePass(Ctx& c, const std::vector<PassIn>& pass, const std::vector<float>& G, const std::vector<float>& L, int ns, std::vector<PassOut>& out) {
  const std::size_t uns = static_cast<std::size_t>(ns);
  std::vector<int> revG(uns, -1), revL(uns, -1);
  std::vector<float> bestG(uns, 0.0f), bestL(uns, 0.0f);
  for (const PassIn& p : pass) {
    if ((p.i & 15) == 0 && c.poll()) throw Aborted{};
    const float* g = G.data() + static_cast<std::size_t>(p.i) * uns;
    const float* l = L.data() + static_cast<std::size_t>(p.i) * uns;
    for (std::size_t j = 0; j < uns; ++j) {
      if (g[j] > bestG[j]) { bestG[j] = g[j]; revG[j] = p.i; }
      if (l[j] > bestL[j]) { bestL[j] = l[j]; revL[j] = p.i; }
    }
  }
  struct Sup { int i, d; double score; };
  std::vector<Sup> sup;
  for (const PassIn& p : pass) {
    const float* g = G.data() + static_cast<std::size_t>(p.i) * uns;
    const float* l = L.data() + static_cast<std::size_t>(p.i) * uns;
    int jg = -1, jl = -1;
    float bg = 0.0f, bl = 0.0f;
    for (int j = p.lo; j <= p.hi; ++j) {
      if (g[j] > bg) { bg = g[j]; jg = j; }
      if (l[j] > bl) { bl = l[j]; jl = j; }
    }
    if (jg < 0 || jl < 0) continue;
    const int rg = revG[static_cast<std::size_t>(jg)], rl = revL[static_cast<std::size_t>(jl)];
    PassOut& o = out[static_cast<std::size_t>(p.i)];
    if (jg == jl && rg == p.i && rl == p.i) o.tier = FastTimingTier::Timed;
    else if (std::abs(jg - jl) <= 1 && std::abs(rg - p.i) <= 1 && std::abs(rl - p.i) <= 1) o.tier = FastTimingTier::Approximate;
    else continue;
    o.jg = jg;
    o.jl = jl;
    sup.push_back({p.i, jg, static_cast<double>(bg) + static_cast<double>(bl)});
  }
  // Longest nondecreasing chain by (length, summed score, earliest): prefix maximum over the donor ordinal (Fenwick tree).
  struct Node { int len = 0; double sum = 0.0; int idx = -1; };
  auto better = [](const Node& a, const Node& b) { return a.len != b.len ? a.len > b.len : (a.sum != b.sum ? a.sum > b.sum : a.idx < b.idx); };
  std::vector<Node> fen(uns + 1);
  std::vector<int> pred(sup.size(), -1);
  Node bestEnd;
  for (std::size_t k = 0; k < sup.size(); ++k) {
    Node q;  // best chain ending at a donor <= sup[k].d
    for (int x = sup[k].d + 1; x > 0; x -= x & -x)
      if (fen[static_cast<std::size_t>(x)].idx >= 0 && (q.idx < 0 || better(fen[static_cast<std::size_t>(x)], q))) q = fen[static_cast<std::size_t>(x)];
    Node me;
    me.len = q.len + 1;
    me.sum = q.sum + sup[k].score;
    me.idx = static_cast<int>(k);
    pred[k] = q.idx;
    for (int x = sup[k].d + 1; x <= ns; x += x & -x)
      if (fen[static_cast<std::size_t>(x)].idx < 0 || better(me, fen[static_cast<std::size_t>(x)])) fen[static_cast<std::size_t>(x)] = me;
    if (bestEnd.idx < 0 || better(me, bestEnd)) bestEnd = me;
  }
  std::vector<std::uint8_t> keep(sup.size(), 0);
  for (int k = bestEnd.idx; k >= 0; k = pred[static_cast<std::size_t>(k)]) keep[static_cast<std::size_t>(k)] = 1;
  for (std::size_t k = 0; k < sup.size(); ++k)
    if (!keep[k]) out[static_cast<std::size_t>(sup[k].i)] = PassOut();
}

// Per-Target plan: which donors the recipe step may use (global Source ordinals).
struct PlanFrame {
  FastTimingTier tier = FastTimingTier::NotRun;
  int donor = -1;           // Accepted / Timed: the fixed donor
  int cand[2] = {-1, -1};   // otherwise: candidate donors, in scoring order
  int ncand = 0;
  bool blend = false;       // cand[0], cand[1] adjacent: score a blend, weight u on cand[1]
  double u = 0.0;
  int upper = 0;            // donor0 may not exceed this (next supported donor, or the paired Source shot's last frame)
};

// Plans all paired shots. `guided` is per Target ordinal. Throws Aborted on cancellation.
void buildTimingPlan(Ctx& c, const RoleView& T, const RoleView& S, const std::vector<ShotSpan>& tShots, const std::vector<ShotSpan>& sShots,
                     const MatchOut& mo, const std::uint8_t* mask, const std::vector<std::uint8_t>& guided, std::vector<PlanFrame>& plan,
                     FastCounters& cnt) {
  std::vector<float> G, L;
  for (std::size_t sh = 0; sh < tShots.size(); ++sh) {
    const int tb = static_cast<int>(tShots[sh].begin), nt = static_cast<int>(tShots[sh].end) - tb;
    const int sb = static_cast<int>(sShots[sh].begin), ns = static_cast<int>(sShots[sh].end) - sb;
    std::vector<PassOut> res(static_cast<std::size_t>(nt));
    std::vector<int> fixedD(static_cast<std::size_t>(nt), -1);  // Accepted anchors (local donor)
    bool shotGuided = false;
    for (int i = 0; i < nt; ++i) shotGuided = shotGuided || guided[static_cast<std::size_t>(tb + i)] != 0;
    // Rows that enter a pass (forward or reverse) are the only rows that need scores. Unguided shot: every non-anchor frame (anchors are fixed
    // before scoring). Guided shot: guided frames (pass 1) and unguided frames (pass 2), i.e. every frame.
    std::vector<std::uint8_t> need(static_cast<std::size_t>(nt), 1);
    if (!shotGuided) {
      for (int i = 0; i < nt; ++i) {
        const int ch = mo.choice[static_cast<std::size_t>(tb + i)];
        if (ch >= sb && ch < sb + ns) { fixedD[static_cast<std::size_t>(i)] = ch - sb; need[static_cast<std::size_t>(i)] = 0; }
      }
    }
    bool anyNeeded = false;
    for (int i = 0; i < nt; ++i) anyNeeded = anyNeeded || need[static_cast<std::size_t>(i)] != 0;
    if (anyNeeded) {
      timingScores(c, T, S, tb, nt, sb, ns, mask, guided, need, G, L);
      ++cnt.timingShots;
      cnt.timingTileSteps += kTimingTiles;
    } else {
      c.units(static_cast<std::uint64_t>(nt));  // fully fixed by accepted matches: nothing to score, progress still accounted
    }
    if (!shotGuided) {
      // No effective guide: the legacy matcher's accepted matches inside this paired shot are hard anchors; each gap between them is
      // searched over the donors between its anchors (both end donors included); open ends search to the shot's end.
      std::vector<PassIn> pass;
      int prevD = 0;                 // donor of the nearest anchor before (shot start when none)
      std::vector<int> nextD(static_cast<std::size_t>(nt) + 1, ns - 1);  // donor of the nearest anchor at or after i (shot end when none)
      for (int i = nt - 1; i >= 0; --i)
        nextD[static_cast<std::size_t>(i)] = fixedD[static_cast<std::size_t>(i)] >= 0 ? fixedD[static_cast<std::size_t>(i)] : nextD[static_cast<std::size_t>(i) + 1];
      for (int i = 0; i < nt; ++i) {
        if (fixedD[static_cast<std::size_t>(i)] >= 0) { prevD = fixedD[static_cast<std::size_t>(i)]; continue; }
        pass.push_back({i, prevD, std::max(prevD, nextD[static_cast<std::size_t>(i)])});
      }
      solvePass(c, pass, G, L, ns, res);
    } else {
      // Guided frames first, with no fixed matches (whole Source shot); their supported results then bound the unguided frames.
      std::vector<PassIn> p1, p2;
      for (int i = 0; i < nt; ++i)
        if (guided[static_cast<std::size_t>(tb + i)]) p1.push_back({i, 0, ns - 1});
      solvePass(c, p1, G, L, ns, res);
      std::vector<int> prevS(static_cast<std::size_t>(nt)), nextS(static_cast<std::size_t>(nt) + 1, ns - 1);
      {
        int d = 0;
        for (int i = 0; i < nt; ++i) {
          prevS[static_cast<std::size_t>(i)] = d;
          if (res[static_cast<std::size_t>(i)].tier != FastTimingTier::NotRun) d = res[static_cast<std::size_t>(i)].jg;
        }
        for (int i = nt - 1; i >= 0; --i)
          nextS[static_cast<std::size_t>(i)] = res[static_cast<std::size_t>(i)].tier != FastTimingTier::NotRun ? res[static_cast<std::size_t>(i)].jg : nextS[static_cast<std::size_t>(i) + 1];
      }
      for (int i = 0; i < nt; ++i)
        if (!guided[static_cast<std::size_t>(tb + i)]) p2.push_back({i, prevS[static_cast<std::size_t>(i)], std::max(prevS[static_cast<std::size_t>(i)], nextS[static_cast<std::size_t>(i)])});
      solvePass(c, p2, G, L, ns, res);
    }
    releaseVec(G);
    releaseVec(L);
    // ---- fill: supported frames (Accepted / Timed / Approximate) anchor the rest ----
    std::vector<int> sup;  // local Target indices, ascending
    std::vector<int> dd(static_cast<std::size_t>(nt), -1);  // supported donor (local)
    for (int i = 0; i < nt; ++i) {
      if (fixedD[static_cast<std::size_t>(i)] >= 0) { dd[static_cast<std::size_t>(i)] = fixedD[static_cast<std::size_t>(i)]; sup.push_back(i); }
      else if (res[static_cast<std::size_t>(i)].tier != FastTimingTier::NotRun) { dd[static_cast<std::size_t>(i)] = res[static_cast<std::size_t>(i)].jg; sup.push_back(i); }
    }
    std::vector<int> nextSup(static_cast<std::size_t>(nt) + 1, -1);  // local index of the first supported frame strictly after i
    for (int i = nt - 1; i >= 0; --i)
      nextSup[static_cast<std::size_t>(i)] = i + 1 < nt && dd[static_cast<std::size_t>(i) + 1] >= 0 ? i + 1 : (i + 1 < nt ? nextSup[static_cast<std::size_t>(i) + 1] : -1);
    int prevSup = -1;
    for (int i = 0; i < nt; ++i) {
      PlanFrame& pf = plan[static_cast<std::size_t>(tb + i)];
      const int ns1 = nextSup[static_cast<std::size_t>(i)];
      pf.upper = sb + (ns1 >= 0 ? dd[static_cast<std::size_t>(ns1)] : ns - 1);
      const int self = dd[static_cast<std::size_t>(i)];
      if (self >= 0) {
        if (fixedD[static_cast<std::size_t>(i)] >= 0) {
          pf.tier = FastTimingTier::Accepted;
          pf.donor = sb + self;
        } else if (res[static_cast<std::size_t>(i)].tier == FastTimingTier::Timed) {
          pf.tier = FastTimingTier::Timed;
          pf.donor = sb + self;
        } else {
          pf.tier = FastTimingTier::Approximate;
          pf.cand[pf.ncand++] = sb + res[static_cast<std::size_t>(i)].jg;
          if (res[static_cast<std::size_t>(i)].jl != res[static_cast<std::size_t>(i)].jg) pf.cand[pf.ncand++] = sb + res[static_cast<std::size_t>(i)].jl;
        }
        prevSup = i;
        continue;
      }
      if (sup.empty()) {  // nothing supported in the whole paired shot: play Source on 1:1 from its first frame
        pf.tier = FastTimingTier::Unsupported;
        pf.cand[pf.ncand++] = sb + std::min(i, ns - 1);
        pf.upper = sb + ns - 1;
        continue;
      }
      if (prevSup < 0) {  // leading open end: hold the first supported donor, or mirror 1:1 backwards from it
        const int dn = dd[static_cast<std::size_t>(ns1)];
        const int play = std::max(0, dn - (ns1 - i));
        pf.tier = FastTimingTier::OpenEnd;
        pf.cand[pf.ncand++] = sb + dn;
        if (play != dn) pf.cand[pf.ncand++] = sb + play;
      } else if (ns1 < 0) {  // trailing open end: hold the last supported donor, or play on 1:1 from it, clamped to the shot
        const int dp = dd[static_cast<std::size_t>(prevSup)];
        const int play = std::min(ns - 1, dp + (i - prevSup));
        pf.tier = FastTimingTier::OpenEnd;
        pf.cand[pf.ncand++] = sb + dp;
        if (play != dp) pf.cand[pf.ncand++] = sb + play;
      } else {  // between two supported frames: linear donor position, floor / ceiling (blend when they differ)
        const std::int64_t da = dd[static_cast<std::size_t>(prevSup)];
        const std::int64_t db = std::max<std::int64_t>(da, dd[static_cast<std::size_t>(ns1)]);
        const std::int64_t den = ns1 - prevSup, num = (db - da) * (i - prevSup);
        const std::int64_t fl = da + num / den, rem = num % den;
        pf.tier = FastTimingTier::Interpolated;
        pf.cand[pf.ncand++] = sb + static_cast<int>(fl);
        if (rem > 0 && fl + 1 <= db) {
          pf.cand[pf.ncand++] = sb + static_cast<int>(fl + 1);
          pf.blend = true;
          pf.u = static_cast<double>(rem) / static_cast<double>(den);
        }
      }
    }
    c.poll();
  }
}


}  // namespace

FastSolveResult fastSolve(const FastRoleInput& target, const FastRoleInput& source, const FastSolveOptions& options) {
  FastSolveResult out;
  const auto fail = [&](FastSolveResult::Status st, const std::string& msg) {
    out.status = st;
    out.message = msg;
    out.recipes.clear();
    out.timing.clear();
    out.sourceExposure.clear();
    out.sourceVeto.clear();
    return out;
  };
  Ctx ctx(options);  // declared before the try: the Aborted handler reads it, so it must outlive the try block
  try {
    if (!fastPolicyInitialized()) return fail(FastSolveResult::Status::InvalidInput, "fast computation policy is not initialized (initializeFastPolicy refused or was not called)");
    out.policy = fastPolicyIdentity();
    {
      std::string why;
      if (!fastPolicyMatches(out.policy, why)) return fail(FastSolveResult::Status::InvalidInput, "computation policy changed: " + why);
    }
    const std::size_t nT = target.frames.size(), nS = source.frames.size();
    if (nT < 2 || nS < 2) return fail(FastSolveResult::Status::InvalidInput, "both roles need at least two frames");
    if (nT > 1000000 || nS > 1000000 || target.q == nullptr || source.q == nullptr) return fail(FastSolveResult::Status::InvalidInput, "invalid role input");
    const int n = static_cast<int>(nT), m = static_cast<int>(nS);
    out.targetAnalysisIdentity = target.analysisIdentity;
    out.sourceAnalysisIdentity = source.analysisIdentity;
    out.counters.targetFrames = nT;
    out.counters.sourceFrames = nS;

    // ---- timing stage activation (opt-in) ----
    std::vector<std::uint8_t> guided;  // per Target ordinal: its mask plane is guided
    bool anyGuided = false;
    if (options.bestEffortTiming && options.targetMask != nullptr) {
      guided.assign(nT, 0);
      for (std::size_t i = 0; i < nT; ++i) {
        const std::uint8_t* p = options.targetMask + i * kQ;
        if (std::memcmp(p + 1, p, kQ - 1) != 0) { guided[i] = 1; anyGuided = true; }
        if ((i & 7) == 7 && (cancelFlag().load(std::memory_order_relaxed) || (options.cancelRequested && options.cancelRequested())))
          return fail(FastSolveResult::Status::Cancelled, "cancelled; no result published");
      }
    }
    const bool wholeFrames = options.bestEffortTiming && options.wholeSourceFrames;
    const bool stageActive = options.bestEffortTiming && (!options.detectCuts || wholeFrames || anyGuided);
    if (stageActive && guided.empty()) guided.assign(nT, 0);

    // ---- admission (checked arithmetic, before any engine allocation) ----
    const std::uint64_t un = nT, um = nS, fN = un + um;
    const std::uint64_t laneScratch = mulChecked(kFastLanes, 24ull * kQ * sizeof(float));
    const std::uint64_t pairBytes = mulChecked(4, mulChecked(un, um));
    const std::uint64_t phase1 = addChecked(addChecked(mulChecked(fN, static_cast<std::uint64_t>(kRowsPerFrame) * kLatN * 4), mulChecked(3, pairBytes)), laneScratch);
    const std::uint64_t phase2 = addChecked(addChecked(addChecked(mulChecked(2, pairBytes), mulChecked(fN, static_cast<std::uint64_t>(kBandN) * 4)),
                                                       mulChecked(fN, static_cast<std::uint64_t>(kAppN) * 4)), laneScratch);
    const std::uint64_t phase3 = addChecked(mulChecked(8, kFieldFloats * 4ull), mulChecked(64, kQ * 4ull));
    // Timing stage (worst case: one paired shot over the whole clip, every frame guided): two n x m cue matrices, the per-tile Target and
    // Source feature arrays (the Source also keeps its squares), per-lane gemm blocks and per-Target plan/guide state.
    std::uint64_t phase4 = 0;
    if (stageActive) {
      const std::uint64_t tileT = mulChecked(un, static_cast<std::uint64_t>(kTD + kTL) * 4 + 160);
      const std::uint64_t tileS = mulChecked(um, static_cast<std::uint64_t>(kTG + kTL) * 8 + 16);
      phase4 = addChecked(addChecked(mulChecked(2, pairBytes), addChecked(tileT, tileS)), addChecked(mulChecked(kFastLanes, 1ull << 20), mulChecked(un, 160)));
    }
    const std::uint64_t peak = std::max(std::max(phase1, phase2), std::max(phase3, phase4));
    out.counters.admittedPeakBytes = peak;
    if (peak > options.maxResidentBytes)
      return fail(FastSolveResult::Status::Refused, "admission: the solve needs " + std::to_string(peak) + " bytes, above the limit " + std::to_string(options.maxResidentBytes));

    ctx.total = fastSolveWorkUnits(nT, nS, stageActive);
    ctx.beginStage("waiting");  // distinct, cancellable: another Motion Align computation may hold the slot
    FastComputeRegion region(options.cancelRequested);
    if (!region.acquired()) return fail(FastSolveResult::Status::Cancelled, "cancelled before the compute slot was granted");
    const RoleView T{target.q, n}, S{source.q, m};

    // ---- t0: descriptor construction (shot neighbourhoods first, one descriptor build per frame) ----
    const auto t0 = Clock::now();
    std::vector<double> changeT, changeS;
    ctx.beginStage("shots");
    computeChanges(ctx, T, changeT);
    computeChanges(ctx, S, changeS);
    out.sourceVeto.assign(m, 0);
    for (int j = 1; j < m; ++j) out.sourceVeto[j] = changeS[j - 1] > kShotCut;
    // detectCuts off: one span per role (changes are still measured so progress totals are unchanged).
    const auto spans = [&](const std::vector<double>& ch, int len, double thr) {
      return options.detectCuts ? shotsFromChanges(ch, len, thr) : std::vector<ShotSpan>{{0u, static_cast<std::uint32_t>(len)}};
    };
    const std::vector<ShotSpan> descShotsT = spans(changeT, n, kDescriptorCut);
    const std::vector<ShotSpan> descShotsS = spans(changeS, m, kDescriptorCut);
    out.counters.targetCuts17 = descShotsT.size() - 1;
    out.counters.sourceCuts17 = descShotsS.size() - 1;
    out.targetShots = spans(changeT, n, kShotCut);
    out.sourceShots = spans(changeS, m, kShotCut);
    out.counters.targetCuts20 = out.targetShots.size() - 1;
    out.counters.sourceCuts20 = out.sourceShots.size() - 1;
    if (out.targetShots.size() != out.sourceShots.size())
      return fail(FastSolveResult::Status::Refused, "Shot-count mismatch: Target " + std::to_string(out.targetShots.size()) + " vs Source " + std::to_string(out.sourceShots.size()));

    std::vector<float> dT, dS, fwd, chk, score;
    ctx.beginStage("descriptors");
    buildDescriptors(ctx, T, descShotsT, dT);
    buildDescriptors(ctx, S, descShotsS, dS);
    out.counters.descriptorBuilds = fN;
    const auto tDesc = Clock::now();

    ctx.beginStage("correlation");
    correlate(ctx, dT, n, dS, m, fwd, chk, score, out.counters.tiles);
    out.counters.pairs = static_cast<std::uint64_t>(n) * m;
    releaseVec(dT);  // descriptors are released before phase fitting
    releaseVec(dS);
    const auto tCorr = Clock::now();

    ctx.beginStage("matching");
    MatchOut mo;
    const std::string refuse = runMatch(ctx, score.data(), fwd.data(), chk.data(), n, m, mo, stageActive);
    releaseVec(fwd);
    releaseVec(chk);
    if (!refuse.empty()) return fail(FastSolveResult::Status::Refused, refuse);
    std::vector<float> matchScoreOf(static_cast<std::size_t>(n), 0.0f);
    for (int i = 0; i < n; ++i)
      if (mo.choice[static_cast<std::size_t>(i)] >= 0) matchScoreOf[static_cast<std::size_t>(i)] = score[static_cast<std::size_t>(i) * m + static_cast<std::size_t>(mo.choice[static_cast<std::size_t>(i)])];
    out.counters.seeds = mo.seeds;
    out.counters.anchors = mo.anchors;
    out.counters.bidirectional = mo.bidirectional;

    // Repair flags: no accepted match OR displayed donor outside the paired Source shot.
    std::vector<std::uint8_t> flagged(static_cast<std::size_t>(n), 0);
    std::vector<int> shotOfT(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
      const int sh = shotIndexOf(out.targetShots, i);
      shotOfT[static_cast<std::size_t>(i)] = sh;
      if (stageActive) continue;  // the timing stage decides recipes and flags itself
      const ShotSpan& g = out.sourceShots[static_cast<std::size_t>(sh)];
      const bool unresolved = mo.choice[static_cast<std::size_t>(i)] < 0;
      const int d = mo.display[static_cast<std::size_t>(i)];
      const bool outside = !(static_cast<int>(g.begin) <= d && d < static_cast<int>(g.end));
      if (unresolved || outside) {
        flagged[static_cast<std::size_t>(i)] = 1;
        ++out.counters.flagged;
        if (unresolved) ++out.counters.flaggedUnresolved;
        else ++out.counters.flaggedCrossShot;
      }
    }
    const auto t1 = Clock::now();

    ctx.beginStage("exposure");
    // ---- exposure fit for EVERY Source frame ----
    std::vector<float> bandT, bandS, appT, appS;
    bandT.assign(static_cast<std::size_t>(n) * kBandN, 0.0f);
    bandS.assign(static_cast<std::size_t>(m) * kBandN, 0.0f);
    appT.assign(static_cast<std::size_t>(n) * kAppN, 0.0f);
    appS.assign(static_cast<std::size_t>(m) * kAppN, 0.0f);
    parallelFor(ctx, n, [&](int i) {
      buildBand(T.plane(i), bandT.data() + static_cast<std::size_t>(i) * kBandN);
      buildApp(T.plane(i), appT.data() + static_cast<std::size_t>(i) * kAppN);
    });
    parallelFor(ctx, m, [&](int j) {
      buildBand(S.plane(j), bandS.data() + static_cast<std::size_t>(j) * kBandN);
      buildApp(S.plane(j), appS.data() + static_cast<std::size_t>(j) * kAppN);
    });
    // dist = |a|^2 + |b|^2 - 2 a.b (n x m), tiled like the score matrix.
    std::vector<float> a2(static_cast<std::size_t>(n)), b2(static_cast<std::size_t>(m)), dist(static_cast<std::size_t>(n) * m);
    for (int i = 0; i < n; ++i) {
      double s = 0.0;
      for (int k = 0; k < kAppN; ++k) s += static_cast<double>(appT[static_cast<std::size_t>(i) * kAppN + k]) * appT[static_cast<std::size_t>(i) * kAppN + k];
      a2[static_cast<std::size_t>(i)] = static_cast<float>(s);
    }
    for (int j = 0; j < m; ++j) {
      double s = 0.0;
      for (int k = 0; k < kAppN; ++k) s += static_cast<double>(appS[static_cast<std::size_t>(j) * kAppN + k]) * appS[static_cast<std::size_t>(j) * kAppN + k];
      b2[static_cast<std::size_t>(j)] = static_cast<float>(s);
    }
    {
      const int ti = (n + kTile - 1) / kTile, tj = (m + kTile - 1) / kTile;
      out.counters.appearanceTiles = static_cast<std::uint64_t>(ti) * tj;
      parallelFor(ctx, ti * tj, [&](int t) {
        const int a0 = (t / tj) * kTile, b0 = (t % tj) * kTile;
        const int ra = std::min(kTile, n - a0), rb = std::min(kTile, m - b0);
        cv::Mat A(ra, kAppN, CV_32F, appT.data() + static_cast<std::size_t>(a0) * kAppN);
        cv::Mat B(rb, kAppN, CV_32F, appS.data() + static_cast<std::size_t>(b0) * kAppN);
        cv::Mat C;
        cv::gemm(A, B, 1.0, cv::noArray(), 0.0, C, cv::GEMM_2_T);
        for (int a = 0; a < ra; ++a) {
          const float* cp = C.ptr<float>(a);
          for (int b = 0; b < rb; ++b)
            dist[static_cast<std::size_t>(a0 + a) * m + (b0 + b)] = (a2[static_cast<std::size_t>(a0 + a)] + b2[static_cast<std::size_t>(b0 + b)]) - 2.0f * cp[b];
        }
      });
    }
    std::vector<double> dd(static_cast<std::size_t>(n - 1), 0.0);  // sum(d*d) per Target interval
    parallelFor(ctx, n - 1, [&](int i) {
      const float *a = bandT.data() + static_cast<std::size_t>(i) * kBandN, *b = bandT.data() + static_cast<std::size_t>(i + 1) * kBandN;
      double s = 0.0;
      for (int k = 0; k < kBandN; ++k) {
        const float d = b[k] - a[k];
        s += static_cast<double>(d) * d;
      }
      dd[static_cast<std::size_t>(i)] = s;
    });
    out.sourceExposure.assign(static_cast<std::size_t>(m), 0.0);
    parallelFor(ctx, m, [&](int j) {
      // Candidates: five highest scores (stable, later index wins ties) and five smallest appearance distances.
      std::vector<int> byScore(static_cast<std::size_t>(n)), byDist(static_cast<std::size_t>(n));
      for (int i = 0; i < n; ++i) { byScore[static_cast<std::size_t>(i)] = i; byDist[static_cast<std::size_t>(i)] = i; }
      auto sc = [&](int i) { return score[static_cast<std::size_t>(i) * m + j]; };
      auto ds = [&](int i) { return dist[static_cast<std::size_t>(i) * m + j]; };
      const std::size_t k5 = std::min<std::size_t>(5, static_cast<std::size_t>(n));
      std::partial_sort(byScore.begin(), byScore.begin() + static_cast<std::ptrdiff_t>(k5), byScore.end(), [&](int a, int b) { return sc(a) > sc(b) || (sc(a) == sc(b) && a > b); });
      std::partial_sort(byDist.begin(), byDist.begin() + static_cast<std::ptrdiff_t>(k5), byDist.end(), [&](int a, int b) { return ds(a) < ds(b) || (ds(a) == ds(b) && a < b); });
      std::set<int> cand;
      auto addCand = [&](int i) { cand.insert(std::min(std::max(i, 0), n - 2)); };
      for (std::size_t k = 0; k < k5; ++k) {
        addCand(byScore[k]);
        addCand(byScore[k] - 1);
        addCand(byDist[k]);
        addCand(byDist[k] - 1);
      }
      const float* g = bandS.data() + static_cast<std::size_t>(j) * kBandN;
      double bestScore = std::numeric_limits<double>::infinity(), bestPos = 0.0;
      for (int i : cand) {
        const float *a = bandT.data() + static_cast<std::size_t>(i) * kBandN, *b = bandT.data() + static_cast<std::size_t>(i + 1) * kBandN;
        double ed = 0.0;
        for (int k = 0; k < kBandN; ++k) ed += static_cast<double>(g[k] - a[k]) * (b[k] - a[k]);
        float alpha = static_cast<float>(ed / std::max(dd[static_cast<std::size_t>(i)], 1e-8));
        alpha = std::min(std::max(alpha, 0.0f), 1.0f);
        double res = 0.0;
        for (int k = 0; k < kBandN; ++k) {
          const float d = b[k] - a[k];
          const float e = g[k] - a[k];
          const float r = std::min(std::fabs(e - alpha * d), 30.0f);
          res += static_cast<double>(r) * r;
        }
        res /= kBandN;
        const double pos = static_cast<double>(i) + static_cast<double>(alpha);
        if (res < bestScore || (res == bestScore && pos < bestPos)) { bestScore = res; bestPos = pos; }
      }
      out.sourceExposure[static_cast<std::size_t>(j)] = bestPos;
    });
    out.counters.exposureFits = static_cast<std::uint64_t>(m);
    releaseVec(bandT);
    releaseVec(bandS);
    releaseVec(appT);
    releaseVec(appS);
    releaseVec(score);
    releaseVec(dist);
    const auto tExp = Clock::now();

    std::vector<PlanFrame> plan;
    auto tPlan = tExp;
    if (stageActive) {
      ctx.beginStage("timing");  // nTarget units over the paired shots' tile steps
      plan.assign(static_cast<std::size_t>(n), PlanFrame());
      buildTimingPlan(ctx, T, S, out.targetShots, out.sourceShots, mo, options.targetMask, guided, plan, out.counters);
      tPlan = Clock::now();
    }
    ctx.beginStage("repair");  // one unit per Target recipe frame (direct frames are quick; flagged frames run the repair)
    // ---- recipes: unflagged direct with zero DIS; flagged repair ----
    out.recipes.assign(static_cast<std::size_t>(n), FastRecipe());
    Repairer repairer(T, S, out.sourceExposure);
    if (stageActive) out.timing.assign(static_cast<std::size_t>(n), FastTiming());
    int stageShot = -1;
    double minPhase = 0.0;  // timing stage: effective Source phase of the preceding recipe in the paired shot (phases never decrease)
    std::vector<double> phaseOf(stageActive ? static_cast<std::size_t>(n) : 0);
    for (int i = 0; i < n; ++i) {
      if (ctx.poll()) throw Aborted{};
      FastRecipe& r = out.recipes[static_cast<std::size_t>(i)];
      const int sh = shotOfT[static_cast<std::size_t>(i)];
      const ShotSpan& tsp = out.targetShots[static_cast<std::size_t>(sh)];
      const ShotSpan& gsp = out.sourceShots[static_cast<std::size_t>(sh)];
      r.targetIndex = static_cast<std::uint32_t>(i);
      r.targetFrame = target.frames[static_cast<std::size_t>(i)].frame;
      r.flagged = flagged[static_cast<std::size_t>(i)] != 0;
      r.targetShot = static_cast<std::uint32_t>(sh);
      r.sourceShot = static_cast<std::uint32_t>(sh);
      const int ch = mo.choice[static_cast<std::size_t>(i)];
      r.displayDonor = static_cast<std::uint32_t>(mo.display[static_cast<std::size_t>(i)]);
      r.matchMargin = mo.margin[static_cast<std::size_t>(i)];
      if (ch >= 0) {
        r.matchKind = mo.status[static_cast<std::size_t>(i)] == 2 ? FastMatchKind::Bidirectional : FastMatchKind::Reciprocal;
        r.matchIndex = static_cast<std::uint32_t>(ch);
      }
      const int disp = mo.display[static_cast<std::size_t>(i)];
      if (stageActive) {
        const PlanFrame& pf = plan[static_cast<std::size_t>(i)];
        if (sh != stageShot) { stageShot = sh; minPhase = static_cast<double>(gsp.begin); }
        const bool g = guided[static_cast<std::size_t>(i)] != 0;
        if (pf.donor >= 0) {  // Accepted / Timed: clean direct copy of the donor, no DIS
          r.method = FastMethod::Direct;
          r.donorIndex[0] = static_cast<std::uint32_t>(pf.donor);
          ++out.counters.methodDirect;
        } else if (wholeFrames) {  // whole Source frames only: one discrete donor from the plan, no repair scoring, DIS, warp or blend
          int d = pf.cand[0];
          if (pf.tier == FastTimingTier::Interpolated) {
            if (pf.blend && pf.ncand == 2 && pf.u > 0.5) d = pf.cand[1];  // nearest integer phase; a tie keeps the earlier donor
          } else if (pf.tier == FastTimingTier::OpenEnd) {
            d = pf.cand[pf.ncand - 1];  // 1:1 play-on (clamped to the paired Source shot) is the last candidate
          }
          const int shotLast = static_cast<int>(gsp.end) - 1;
          const int lo = std::min(static_cast<int>(std::ceil(minPhase)), shotLast);  // never behind the preceding donor
          d = std::max(d, lo);
          d = std::min(d, std::max(pf.upper, lo));
          r.method = FastMethod::Direct;
          r.donorIndex[0] = static_cast<std::uint32_t>(d);
          ++out.counters.methodDirect;
        } else {
          RepairCands rc;
          // Candidates inside the legal upper bound that can still be chosen without stepping behind the preceding effective phase. An
          // eligible blend keeps BOTH of its donors (its two fields are needed even if the floor donor alone is behind).
          const bool blendOk = pf.blend && pf.ncand == 2 && pf.cand[1] <= pf.upper && blendPhase(pf.cand[0], pf.cand[1], 1.0 - pf.u) >= minPhase;
          for (int k = 0; k < pf.ncand; ++k)
            if (pf.cand[k] <= pf.upper && (pf.cand[k] >= minPhase || blendOk)) rc.indices.push_back(pf.cand[k]);
          if (rc.indices.empty()) {  // bounded best effort: the first donor at or after the preceding phase, never past the upper bound
            rc.indices.push_back(std::min(static_cast<int>(std::ceil(minPhase)), pf.upper));
          } else if (blendOk) {
            rc.pre = 0; rc.post = 1; rc.u = pf.u;
          }
          const FrameRepairResult fr = repairScore(repairer, i, static_cast<int>(tsp.begin), static_cast<int>(tsp.end), rc,
                                                   g ? options.targetMask + static_cast<std::size_t>(i) * kQ : nullptr, minPhase, ctx);
          r.method = fr.method;
          r.donorIndex[0] = static_cast<std::uint32_t>(fr.donors[0]);
          if (fr.donors[1] >= 0) r.donorIndex[1] = static_cast<std::uint32_t>(fr.donors[1]);
          r.blendWeight = fr.alpha;
          r.fieldDigest[0] = fr.digest[0];
          r.fieldDigest[1] = fr.digest[1];
          r.selectedScore = fr.score;
          r.candidateCount = fr.candidates;
          out.counters.disEvaluations += fr.dis;
          out.counters.optionsScored += fr.options;
          if (fr.method == FastMethod::Direct) ++out.counters.methodDirect;
          else if (fr.method == FastMethod::SingleWarp) ++out.counters.methodSingleWarp;
          else ++out.counters.methodDoubleWarp;
        }
        phaseOf[static_cast<std::size_t>(i)] = r.method == FastMethod::DoubleWarp
                                                   ? blendPhase(static_cast<int>(r.donorIndex[0]), static_cast<int>(r.donorIndex[1]), r.blendWeight)
                                                   : static_cast<double>(r.donorIndex[0]);
        minPhase = phaseOf[static_cast<std::size_t>(i)];
        r.flagged = !(ch >= 0 && r.method == FastMethod::Direct && static_cast<int>(r.donorIndex[0]) == ch);
        if (disp < 0) r.displayDonor = r.donorIndex[0];
        if (r.flagged) {
          ++out.counters.flagged;
          if (ch < 0) ++out.counters.flaggedUnresolved;
        }
        FastTiming& ft = out.timing[static_cast<std::size_t>(i)];
        ft.tier = pf.tier;
        ft.guided = g;
        if (wholeFrames && pf.tier == FastTimingTier::Interpolated && pf.blend && pf.ncand == 2 &&
            pf.cand[1] == pf.cand[0] + 1 && pf.cand[1] <= pf.upper &&
            changeS[pf.cand[0]] <= kShotCut)
          ft.fractionalPhase = pf.cand[0] + pf.u;
        ft.held = pf.tier != FastTimingTier::Accepted && pf.tier != FastTimingTier::Timed && i > static_cast<int>(tsp.begin) &&
                  phaseOf[static_cast<std::size_t>(i) - 1] == phaseOf[static_cast<std::size_t>(i)];
        switch (pf.tier) {
          case FastTimingTier::Accepted: ++out.counters.timingAccepted; break;
          case FastTimingTier::Timed: ++out.counters.timingTimed; break;
          case FastTimingTier::Approximate: ++out.counters.timingApproximate; break;
          case FastTimingTier::Interpolated: ++out.counters.timingInterpolated; break;
          case FastTimingTier::OpenEnd: ++out.counters.timingOpenEnd; break;
          default: ++out.counters.timingUnsupported; break;
        }
        if (g) ++out.counters.timingGuided;
      } else if (!r.flagged) {
        r.method = FastMethod::Direct;
        r.donorIndex[0] = static_cast<std::uint32_t>(disp);
        ++out.counters.methodDirect;
      } else {
        const FrameRepairResult fr = repairFrame(repairer, i, static_cast<int>(tsp.begin), static_cast<int>(tsp.end), static_cast<int>(gsp.begin),
                                                 static_cast<int>(gsp.end), disp, options, ctx);
        r.method = fr.method;
        r.donorIndex[0] = static_cast<std::uint32_t>(fr.donors[0]);
        if (fr.donors[1] >= 0) r.donorIndex[1] = static_cast<std::uint32_t>(fr.donors[1]);
        r.blendWeight = fr.alpha;
        r.fieldDigest[0] = fr.digest[0];
        r.fieldDigest[1] = fr.digest[1];
        r.selectedScore = fr.score;
        r.candidateCount = fr.candidates;
        out.counters.disEvaluations += fr.dis;
        out.counters.optionsScored += fr.options;
        if (fr.method == FastMethod::Direct) ++out.counters.methodDirect;
        else if (fr.method == FastMethod::SingleWarp) ++out.counters.methodSingleWarp;
        else ++out.counters.methodDoubleWarp;
      }
      r.donorFrame[0] = source.frames[r.donorIndex[0]].frame;
      r.donorFrame[1] = r.method == FastMethod::DoubleWarp ? source.frames[r.donorIndex[1]].frame : r.donorFrame[0];
      r.matchScore = matchScoreOf[static_cast<std::size_t>(i)];
      ctx.units(1);
    }
    const auto t2 = Clock::now();
    out.times.descriptors = secondsSince(t0, tDesc);
    out.times.correlation = secondsSince(tDesc, tCorr);
    out.times.matching = secondsSince(tCorr, t1);
    out.times.exposure = secondsSince(t1, tExp);
    out.times.repair = secondsSince(tPlan, t2);
    out.times.timing = secondsSince(tExp, tPlan);
    out.times.t0ToT1 = secondsSince(t0, t1);
    out.times.t0ToT2 = secondsSince(t0, t2);
    if (ctx.poll()) throw Aborted{};
    out.status = FastSolveResult::Status::Ok;
    out.message.clear();
    return out;
  } catch (const Aborted&) {
    if (!ctx.cancelled && !ctx.err.empty()) return fail(FastSolveResult::Status::Failed, ctx.err);
    return fail(FastSolveResult::Status::Cancelled, "cancelled; no result published");
  } catch (const Cancelled&) {
    return fail(FastSolveResult::Status::Cancelled, "cancelled; no result published");
  } catch (const std::bad_alloc&) {
    return fail(FastSolveResult::Status::Failed, "out of memory; no result published");
  } catch (const std::exception& e) {
    return fail(FastSolveResult::Status::Failed, e.what());
  } catch (...) {
    return fail(FastSolveResult::Status::Failed, "unknown error; no result published");
  }
}

FastSolveResult::Status fastShotSpans(const std::uint8_t* targetQ, int targetFrames, const std::uint8_t* sourceQ, int sourceFrames,
                                      const std::function<bool()>& cancelRequested, std::vector<ShotSpan>& targetShots,
                                      std::vector<ShotSpan>& sourceShots, std::string& message) {
  using Status = FastSolveResult::Status;
  message.clear();
  if (targetQ == nullptr || sourceQ == nullptr || targetFrames < 1 || sourceFrames < 1) {
    message = "invalid role input";
    return Status::InvalidInput;
  }
  FastSolveOptions options;
  options.cancelRequested = cancelRequested;
  Ctx ctx(options);
  try {
    std::vector<double> changeT, changeS;
    computeChanges(ctx, RoleView{targetQ, targetFrames}, changeT);
    computeChanges(ctx, RoleView{sourceQ, sourceFrames}, changeS);
    std::vector<ShotSpan> t = shotsFromChanges(changeT, targetFrames, kShotCut), s = shotsFromChanges(changeS, sourceFrames, kShotCut);
    if (t.size() != s.size()) {
      message = "Shot-count mismatch: Target " + std::to_string(t.size()) + " vs Source " + std::to_string(s.size());
      return Status::Refused;
    }
    targetShots = std::move(t);
    sourceShots = std::move(s);
    return Status::Ok;
  } catch (const Aborted&) {
    if (!ctx.cancelled && !ctx.err.empty()) {
      message = ctx.err;
      return Status::Failed;
    }
  } catch (const std::bad_alloc&) {
    message = "out of memory";
    return Status::Failed;
  } catch (const std::exception& e) {
    message = e.what();
    return Status::Failed;
  }
  message = "cancelled";
  return Status::Cancelled;
}


// ---- host render seam -------------------------------------------------------------------------------------------

Digest fastFieldDigest(const float* topDownField) { return fieldDigest(topDownField); }

void fastFieldToHost(float* field) {
  const std::size_t rowFloats = static_cast<std::size_t>(kProxyWidth) * kFieldChannels;
  for (int r = 0; r < kProxyHeight / 2; ++r) {
    float* a = field + static_cast<std::size_t>(r) * rowFloats;
    float* b = field + static_cast<std::size_t>(kProxyHeight - 1 - r) * rowFloats;
    for (std::size_t k = 0; k < rowFloats; ++k) std::swap(a[k], b[k]);
  }
  for (int r = 0; r < kProxyHeight; ++r) {
    float* a = field + static_cast<std::size_t>(r) * rowFloats;
    for (int x = 0; x < kProxyWidth; ++x) a[2 * x + 1] = -a[2 * x + 1];
  }
}

bool regenerateFastHostField(const std::uint8_t* targetQ, const std::uint8_t* donorQ, const Digest& expected, float* hostField,
                             const std::function<bool()>& cancelled, std::string& error) {
  if (!targetQ || !donorQ || !hostField) { error = "missing input"; return false; }
  if (!fastPolicyInitialized()) { error = "fast computation policy is not initialized"; return false; }
  std::string why;
  if (!fastPolicyMatches(fastPolicyIdentity(), why)) { error = "computation policy changed: " + why; return false; }
  FastComputeRegion region(cancelled);
  if (!region.acquired()) { error = "cancelled"; return false; }
  try {
    std::vector<float> tmp(kFieldFloats);
    computeDisField(targetQ, donorQ, tmp.data());
    if (fastFieldDigest(tmp.data()) != expected) { error = "field digest mismatch; the recipe is stale (Analyze required)"; return false; }
    fastFieldToHost(tmp.data());
    std::memcpy(hostField, tmp.data(), kFieldFloats * sizeof(float));
    return true;
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
}

// ---- recipe serialization ---------------------------------------------------------------------------------------

namespace {

std::string esc(const std::string& s) {
  static const char* hex = "0123456789abcdef";
  std::string o;
  for (unsigned char ch : s) {
    if (ch <= 0x20 || ch == '%' || ch >= 0x7f) { o += '%'; o += hex[ch >> 4]; o += hex[ch & 15]; }
    else o += static_cast<char>(ch);
  }
  return o.empty() ? std::string("%") : o;  // lone '%' = empty string
}
bool unesc(const std::string& s, std::string& out) {
  out.clear();
  if (s == "%") return true;
  for (std::size_t k = 0; k < s.size(); ++k) {
    if (s[k] != '%') { out += s[k]; continue; }
    if (k + 2 >= s.size()) return false;
    auto hv = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1); };
    const int a = hv(s[k + 1]), b = hv(s[k + 2]);
    if (a < 0 || b < 0) return false;
    out += static_cast<char>(a * 16 + b);
    k += 2;
  }
  return true;
}
std::string hexd(double v) {
  char b[64];
  std::snprintf(b, sizeof b, "%a", v);
  return b;
}
std::string digestOrDash(const Digest& d, bool present) { return present ? toHex(d) : std::string("-"); }
bool parseDigest(const std::string& s, Digest& d) {
  if (s.size() != 64) return false;
  for (std::size_t k = 0; k < 32; ++k) {
    auto hv = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1); };
    const int a = hv(s[2 * k]), b = hv(s[2 * k + 1]);
    if (a < 0 || b < 0) return false;
    d[k] = static_cast<std::uint8_t>(a * 16 + b);
  }
  return true;
}

std::vector<std::string> tokens(const std::string& line) {
  std::vector<std::string> t;
  std::istringstream is(line);
  std::string w;
  while (is >> w) t.push_back(w);
  return t;
}
bool toI64(const std::string& s, std::int64_t& v) {
  if (s.empty()) return false;
  char* e = nullptr;
  errno = 0;
  v = std::strtoll(s.c_str(), &e, 10);
  return errno == 0 && e != nullptr && *e == '\0';
}
bool toU64(const std::string& s, std::uint64_t& v) {
  std::int64_t x;
  if (!toI64(s, x) || x < 0) return false;
  v = static_cast<std::uint64_t>(x);
  return true;
}
bool toDouble(const std::string& s, double& v) {
  if (s.empty()) return false;
  char* e = nullptr;
  v = std::strtod(s.c_str(), &e);
  return e != nullptr && *e == '\0' && std::isfinite(v);
}

}  // namespace

std::string serializeFastRecipe(const FastSolveResult& r) {
  std::ostringstream o;
  const FastPolicyIdentity& p = r.policy;
  o << kFastRecipeFormat << "\n";
  o << "policy " << esc(p.version) << " " << esc(p.opencvVersion) << " " << esc(p.buildFingerprint) << " " << esc(p.parallelFramework) << " " << p.lanes
    << " " << esc(p.disPreset) << " " << (p.disSpatialPropagation ? 1 : 0) << " " << esc(p.binding) << "\n";
  o << "analysis " << esc(r.targetAnalysisIdentity) << " " << esc(r.sourceAnalysisIdentity) << "\n";
  o << "counts " << r.counters.targetFrames << " " << r.counters.sourceFrames << "\n";
  o << "shots target " << r.targetShots.size();
  for (const auto& s : r.targetShots) o << " " << s.begin << " " << s.end;
  o << "\nshots source " << r.sourceShots.size();
  for (const auto& s : r.sourceShots) o << " " << s.begin << " " << s.end;
  o << "\nexposure " << r.sourceExposure.size();
  for (double e : r.sourceExposure) o << " " << hexd(e);
  o << "\n";
  for (const FastRecipe& f : r.recipes) {
    const bool warp = f.method != FastMethod::Direct;
    o << "r " << f.targetIndex << " " << f.targetFrame << " " << static_cast<int>(f.method) << " " << f.donorIndex[0] << " " << f.donorIndex[1] << " "
      << f.donorFrame[0] << " " << f.donorFrame[1] << " " << hexd(f.blendWeight) << " " << digestOrDash(f.fieldDigest[0], warp) << " "
      << digestOrDash(f.fieldDigest[1], f.method == FastMethod::DoubleWarp) << " " << (f.flagged ? 1 : 0) << " " << static_cast<int>(f.matchKind) << " "
      << f.matchIndex << " " << f.displayDonor << " " << hexd(static_cast<double>(f.matchScore)) << " " << hexd(static_cast<double>(f.matchMargin)) << " "
      << f.targetShot << " " << f.sourceShot << " " << hexd(f.selectedScore) << " " << f.candidateCount << "\n";
  }
  o << "end " << r.recipes.size() << "\n";
  return o.str();
}

bool parseFastRecipe(const std::string& text, FastSolveResult& result, std::string& error) {
  FastSolveResult out;
  std::istringstream is(text);
  std::string line;
  auto bad = [&](const std::string& m) {
    error = "fast recipe: " + m;
    return false;
  };
  if (!std::getline(is, line) || line != kFastRecipeFormat) return bad("unsupported or missing format line");
  auto next = [&](const char* key, std::vector<std::string>& t) {
    if (!std::getline(is, line)) return false;
    t = tokens(line);
    return !t.empty() && t[0] == key;
  };
  std::vector<std::string> t;
  if (!next("policy", t) || t.size() != 9) return bad("policy line");
  FastPolicyIdentity& p = out.policy;
  std::uint64_t u = 0;
  if (!unesc(t[1], p.version) || !unesc(t[2], p.opencvVersion) || !unesc(t[3], p.buildFingerprint) || !unesc(t[4], p.parallelFramework) || !toU64(t[5], u) ||
      !unesc(t[6], p.disPreset) || !unesc(t[8], p.binding))
    return bad("policy fields");
  p.lanes = static_cast<int>(u);
  p.disSpatialPropagation = t[7] == "1";
  if (!next("analysis", t) || t.size() != 3 || !unesc(t[1], out.targetAnalysisIdentity) || !unesc(t[2], out.sourceAnalysisIdentity)) return bad("analysis line");
  if (!next("counts", t) || t.size() != 3 || !toU64(t[1], out.counters.targetFrames) || !toU64(t[2], out.counters.sourceFrames)) return bad("counts line");
  for (int role = 0; role < 2; ++role) {
    if (!next("shots", t) || t.size() < 3 || t[1] != (role == 0 ? "target" : "source") || !toU64(t[2], u) || t.size() != 3 + 2 * u) return bad("shots line");
    auto& shots = role == 0 ? out.targetShots : out.sourceShots;
    for (std::uint64_t k = 0; k < u; ++k) {
      std::uint64_t b, e;
      if (!toU64(t[3 + 2 * k], b) || !toU64(t[4 + 2 * k], e) || e <= b) return bad("shot span");
      shots.push_back({static_cast<std::uint32_t>(b), static_cast<std::uint32_t>(e)});
    }
  }
  if (!next("exposure", t) || t.size() < 2 || !toU64(t[1], u) || t.size() != 2 + u || u != out.counters.sourceFrames) return bad("exposure line");
  for (std::uint64_t k = 0; k < u; ++k) {
    double v;
    if (!toDouble(t[2 + k], v)) return bad("exposure value");
    out.sourceExposure.push_back(v);
  }
  std::uint64_t rows = 0;
  bool ended = false;
  while (std::getline(is, line)) {
    t = tokens(line);
    if (t.empty()) continue;
    if (t[0] == "end") {
      if (t.size() != 2 || !toU64(t[1], u) || u != rows) return bad("end line");
      ended = true;
      break;
    }
    if (t[0] != "r" || t.size() != 21) return bad("recipe line");
    FastRecipe f;
    std::uint64_t a;
    double d;
    if (!toU64(t[1], a)) return bad("recipe index");
    f.targetIndex = static_cast<std::uint32_t>(a);
    if (!toI64(t[2], f.targetFrame)) return bad("recipe frame");
    if (!toU64(t[3], a) || a > 2) return bad("recipe method");
    f.method = static_cast<FastMethod>(a);
    if (!toU64(t[4], a)) return bad("donor 0");
    f.donorIndex[0] = static_cast<std::uint32_t>(a);
    if (!toU64(t[5], a)) return bad("donor 1");
    f.donorIndex[1] = static_cast<std::uint32_t>(a);
    if (!toI64(t[6], f.donorFrame[0]) || !toI64(t[7], f.donorFrame[1])) return bad("donor frames");
    if (!toDouble(t[8], f.blendWeight)) return bad("blend weight");
    const bool warp = f.method != FastMethod::Direct;
    if (warp != (t[9] != "-") || (f.method == FastMethod::DoubleWarp) != (t[10] != "-")) return bad("digest presence does not match the method");
    if (warp && !parseDigest(t[9], f.fieldDigest[0])) return bad("field digest 0");
    if (f.method == FastMethod::DoubleWarp && !parseDigest(t[10], f.fieldDigest[1])) return bad("field digest 1");
    f.flagged = t[11] == "1";
    if (!toU64(t[12], a) || a > 2) return bad("match kind");
    f.matchKind = static_cast<FastMatchKind>(a);
    if (!toU64(t[13], a)) return bad("match index");
    f.matchIndex = static_cast<std::uint32_t>(a);
    if (!toU64(t[14], a)) return bad("display donor");
    f.displayDonor = static_cast<std::uint32_t>(a);
    if (!toDouble(t[15], d)) return bad("match score");
    f.matchScore = static_cast<float>(d);
    if (!toDouble(t[16], d)) return bad("match margin");
    f.matchMargin = static_cast<float>(d);
    if (!toU64(t[17], a)) return bad("target shot");
    f.targetShot = static_cast<std::uint32_t>(a);
    if (!toU64(t[18], a)) return bad("source shot");
    f.sourceShot = static_cast<std::uint32_t>(a);
    if (!toDouble(t[19], f.selectedScore)) return bad("selected score");
    if (!toU64(t[20], a)) return bad("candidate count");
    f.candidateCount = static_cast<std::uint32_t>(a);
    if (f.targetIndex != rows) return bad("recipe ordinals are not consecutive");
    if (f.donorIndex[0] >= out.counters.sourceFrames || (f.method == FastMethod::DoubleWarp && f.donorIndex[1] >= out.counters.sourceFrames)) return bad("donor ordinal out of range");
    if (f.method == FastMethod::DoubleWarp && (f.blendWeight < 0.0 || f.blendWeight > 1.0)) return bad("blend weight outside [0,1]");
    out.recipes.push_back(f);
    ++rows;
  }
  if (!ended || rows != out.counters.targetFrames) return bad("truncated recipe");
  out.status = FastSolveResult::Status::Ok;
  result = std::move(out);
  return true;
}

}  // namespace shiftloom::ma


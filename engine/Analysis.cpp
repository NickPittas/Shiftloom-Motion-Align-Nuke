// Correspondence + donor selection (plan R6 sec. 5.1 steps 1-2, engine contract r1 sec. 1-6). T09 unit 1.
//
// Stage order (everything is deterministic: single thread, strict > comparisons so the
// lowest index wins every tie, fixed reduction orders, no FMA):
//   P0  per-role Q pass: inter-frame change statistic (NORM_L1/size), 48x27 appearance
//   P1  all Target x Source pairs in 16x16 tiles -> row/column summaries + score spool
//   P2  reciprocal split-agree margin seeds, maximal-support strictly increasing chain
//   P3  independent ascending / descending interval sweeps over the spool
//   P4  960x540 +/-3 fine rank check
//   P5  fractional exposure per Source frame (top-5 similarity + top-5 appearance)
//   P6  shot correspondence (cut > 20), donor ordering, safe unresolved donors
#include "engine/MotionAlignment.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "engine/NativeInput.h"

namespace shiftloom::ma {
namespace {

constexpr std::size_t kQ = static_cast<std::size_t>(kProxyWidth) * kProxyHeight;   // 230,400
constexpr std::size_t kF = static_cast<std::size_t>(kFineWidth) * kFineHeight;     // 518,400
constexpr std::size_t kSplitRows = 120, kSplitCols = 160, kSplitN = kSplitRows * kSplitCols;  // 19,200
constexpr std::size_t kDesc = 6 * kSplitN;  // 2 splits x 3 fields, float32 = 460,800 B/frame
constexpr std::size_t kTile = 16;
constexpr std::size_t kRingCap = 16;
constexpr std::size_t kAppW = 48, kAppH = 27, kAppN = kAppW * kAppH;  // 1,296 floats = 5,184 B
constexpr std::size_t kBandN = 57600;       // 180 x 320 (Q [::2,::2] band / F [1::3,1::3] fine band)
constexpr std::size_t kFineWindow = 7;      // +/-3
constexpr std::size_t kExposureBandCache = 32;
constexpr std::size_t kMaxDonors = 4;       // <= 3 nearest exposure + the prior match (fallback is a single donor)
constexpr std::uint64_t kBandBytes = kBandN * 4;
constexpr std::uint64_t kP0Transient = 2 * kQ + kQ * 4 + kAppN * 4;  // prev/cur Y8, float Q plane, 48x27 (one role at a time)
constexpr std::uint64_t kFineTransient = kF + 2 * kF * 4;             // fineBand: Y8 + two float F planes
constexpr std::uint64_t kExposureTransient = 2 * kQ + 2 * kQ * 4;     // exposureBand: Y8 + blurred Y8 + two float Q planes
constexpr std::uint64_t kProfilePerFrame =
    sizeof(double) + kAppN * sizeof(float) + 2 * (sizeof(ShotSpan) + sizeof(std::uint32_t) + sizeof(std::uint8_t));  // change, appearance, 2 shot sets
constexpr float kUnset = -3.0f;
constexpr float kExcluded = -2.0f;

// ---- accounting -----------------------------------------------------------------------------

// RESERVED bytes (cur/peak) are the admission reservations (Holds), enforced against `limit`
// before the allocation they cover. OBSERVED bytes (ocur/opeak) are the capacity()*sizeof of
// engine-owned containers, recorded at allocation/release; they are compared with the declared bound.
struct Ledger {
  std::uint64_t cur = 0, peak = 0;
  std::uint64_t ocur = 0, opeak = 0;
  std::uint64_t limit = std::numeric_limits<std::uint64_t>::max();
  void add(std::uint64_t n) {
    const std::uint64_t next = checkedAdd(cur, n);
    if (next > limit) throw std::runtime_error("admission: engine reservation exceeds the declared resident bound");
    cur = next;
    if (cur > peak) peak = cur;
  }
  void sub(std::uint64_t n) { cur = n > cur ? 0 : cur - n; }
  void oadd(std::uint64_t n) {
    ocur = checkedAdd(ocur, n);
    if (ocur > opeak) opeak = ocur;
  }
  void osub(std::uint64_t n) { ocur = n > ocur ? 0 : ocur - n; }
};

template <class T>
std::uint64_t capBytes(const std::vector<T>& v) {
  return checkedMul(v.capacity(), sizeof(T));
}

// Reserves `bytes` BEFORE the covered allocation (construct the Hold first). observe()/unobserve()
// record the actual container storage inside the reservation; exceeding it is an accounting FAIL.
class Hold {
public:
  Hold(Ledger& l, std::uint64_t bytes) : l_(l), b_(bytes) { l_.add(b_); }
  ~Hold() {
    l_.osub(o_);
    l_.sub(b_);
  }
  Hold(const Hold&) = delete;
  Hold& operator=(const Hold&) = delete;
  void observe(std::uint64_t n) {
    if (checkedAdd(o_, n) > b_) throw std::runtime_error("accounting: observed allocation exceeds its reservation");
    o_ += n;
    l_.oadd(n);
  }
  void unobserve(std::uint64_t n) {
    n = n > o_ ? o_ : n;
    o_ -= n;
    l_.osub(n);
  }

private:
  Ledger& l_;
  std::uint64_t b_;
  std::uint64_t o_ = 0;
};

struct Run {
  const AnalysisOptions& opt;
  AnalysisCounters& ctr;
  Ledger& led;
  void check() const {
    throwIfCancelled();
    if (opt.cancelRequested && opt.cancelRequested()) throw Cancelled{};
  }
  void progress(const char* stage, std::uint64_t done, std::uint64_t total) const {
    if (opt.progress) opt.progress(stage, done, total);
  }
};

inline float combineScore(float f, float c) { return (f + c) * 0.5f; }

// ---- shots / cuts ---------------------------------------------------------------------------

struct Shots {
  std::vector<ShotSpan> spans;
  std::vector<std::uint32_t> shotOf;
  std::vector<std::uint8_t> cutBefore;  // per span: 1 iff the span starts at a MEASURED cut (not a barrier / clip start)
  std::uint64_t cuts = 0;
};

// An adjacent distance that involves a non-finite frame is unknown (NaN): it is neither >17 nor >20
// evidence (no cut is counted), but both sides of a non-finite frame are hard span barriers.
Shots buildShots(const std::vector<double>& change, double threshold) {
  Shots s;
  const std::size_t n = change.size();
  s.spans.reserve(n);  // worst case one span per frame: capacity is exactly n, never doubled
  s.cutBefore.reserve(n);
  s.shotOf.assign(n, 0);
  std::uint32_t begin = 0;
  std::uint8_t startsAtCut = 0;
  for (std::size_t i = 1; i < n; ++i) {
    if (std::isnan(change[i])) {  // barrier, not a cut
      s.spans.push_back({begin, static_cast<std::uint32_t>(i)});
      s.cutBefore.push_back(startsAtCut);
      begin = static_cast<std::uint32_t>(i);
      startsAtCut = 0;
    } else if (change[i] > threshold) {
      s.spans.push_back({begin, static_cast<std::uint32_t>(i)});
      s.cutBefore.push_back(startsAtCut);
      begin = static_cast<std::uint32_t>(i);
      startsAtCut = 1;
      ++s.cuts;
    }
    s.shotOf[i] = static_cast<std::uint32_t>(s.spans.size());
  }
  s.spans.push_back({begin, static_cast<std::uint32_t>(n)});
  s.cutBefore.push_back(startsAtCut);
  return s;
}

struct Seq {
  const ProxySequence* p = nullptr;
  std::size_t n = 0;
  std::vector<double> change;       // vs previous frame; [0] = 0
  std::vector<float> appearance;    // n * kAppN
  Shots shots17, shots20;
  bool bad(std::size_t i) const { return !p->nonFinite.empty() && p->nonFinite[i] != 0; }
  std::size_t spanBegin17(std::size_t i) const { return shots17.spans[shots17.shotOf[i]].begin; }
  std::size_t spanEnd17(std::size_t i) const { return shots17.spans[shots17.shotOf[i]].end; }
};

void readPlane(Run& r, const ProxySequence& p, std::size_t idx, ProxyGrid g, std::uint8_t* out) {
  r.check();
  p.readY8(idx, g, out);
  if (g == ProxyGrid::Q) ++r.ctr.qPlaneReads; else ++r.ctr.fPlaneReads;
}

// P0: one sequential Q pass per role.
void profileSequence(Run& r, const ProxySequence& p, Seq& s) {
  // Persistent change/appearance/shot storage is reserved by the caller (kProfilePerFrame * n).
  s.p = &p;
  s.n = p.frames.size();
  s.change.assign(s.n, 0.0);
  s.appearance.assign(checkedMul(s.n, kAppN), 0.0f);
  Hold hold(r.led, kP0Transient);
  std::vector<std::uint8_t> prev(kQ), cur(kQ);
  std::vector<float> asFloat(kQ), small(kAppN);
  hold.observe(capBytes(prev) + capBytes(cur) + capBytes(asFloat) + capBytes(small));
  for (std::size_t i = 0; i < s.n; ++i) {
    readPlane(r, p, i, ProxyGrid::Q, cur.data());
    if (i > 0) {
      std::uint64_t sum = 0;
      for (std::size_t k = 0; k < kQ; ++k) sum += static_cast<std::uint64_t>(cur[k] > prev[k] ? cur[k] - prev[k] : prev[k] - cur[k]);
      s.change[i] = static_cast<double>(sum) / static_cast<double>(kQ);
      if (s.bad(i) || s.bad(i - 1)) s.change[i] = std::numeric_limits<double>::quiet_NaN();
    }
    for (std::size_t k = 0; k < kQ; ++k) asFloat[k] = static_cast<float>(cur[k]);
    cv::Mat src(kProxyHeight, kProxyWidth, CV_32F, asFloat.data());
    cv::Mat dst(static_cast<int>(kAppH), static_cast<int>(kAppW), CV_32F, small.data());
    cv::resize(src, dst, dst.size(), 0.0, 0.0, cv::INTER_AREA);
    std::memcpy(&s.appearance[i * kAppN], small.data(), kAppN * sizeof(float));
    std::swap(prev, cur);
  }
  s.shots17 = buildShots(s.change, 17.0);
  s.shots20 = buildShots(s.change, 20.0);
}

std::uint64_t profileBytes(const Seq& s) {
  std::uint64_t b = capBytes(s.change) + capBytes(s.appearance);
  for (const Shots* sh : {&s.shots17, &s.shots20}) b = checkedAdd(b, checkedAdd(checkedAdd(capBytes(sh->spans), capBytes(sh->shotOf)), capBytes(sh->cutBefore)));
  return b;
}

// ---- Q plane ring (<= 16 planes per role) -----------------------------------------------------

class PlaneRing {
public:
  PlaneRing(Run& r, const ProxySequence& p) : r_(r), p_(p), hold_(r.led, kRingCap * kQ) {}
  void window(std::size_t a, std::size_t b) {
    if (b - a > kRingCap) throw std::runtime_error("analysis: descriptor window exceeds ring capacity");
    for (auto it = planes_.begin(); it != planes_.end();) {
      if (it->first < a || it->first >= b) {
        hold_.unobserve(capBytes(it->second));
        it = planes_.erase(it);
      } else {
        ++it;
      }
    }
    for (std::size_t idx = a; idx < b; ++idx) {
      if (planes_.count(idx)) continue;
      std::vector<std::uint8_t> v(kQ);  // covered by the constructor's 16-plane reservation
      hold_.observe(capBytes(v));
      readPlane(r_, p_, idx, ProxyGrid::Q, v.data());
      planes_.emplace(idx, std::move(v));
    }
  }
  const std::uint8_t* at(std::size_t idx) const { return planes_.at(idx).data(); }

private:
  Run& r_;
  const ProxySequence& p_;
  Hold hold_;
  std::map<std::size_t, std::vector<std::uint8_t>> planes_;
};

// ---- descriptors (engine contract 1.2) -------------------------------------------------------

void normalizeVector(float* v, std::size_t n) {
  double sum = 0.0;
  for (std::size_t k = 0; k < n; ++k) sum += static_cast<double>(v[k]);
  const double mean = sum / static_cast<double>(n);
  for (std::size_t k = 0; k < n; ++k) v[k] = static_cast<float>(static_cast<double>(v[k]) - mean);
  double ss = 0.0;
  for (std::size_t k = 0; k < n; ++k) ss += static_cast<double>(v[k]) * static_cast<double>(v[k]);
  const double norm = std::sqrt(ss);
  const double d = norm > 1e-6 ? norm : 1e-6;
  for (std::size_t k = 0; k < n; ++k) v[k] = static_cast<float>(static_cast<double>(v[k]) / d);
}

class DescriptorBuilder {
public:
  DescriptorBuilder(Run& r, const Seq& s)
      : r_(r), s_(s), hold_(r.led, 3 * kQ * 4), ring_(r, *s.p), y_(kQ), a_(kQ), b_(kQ) {
    hold_.observe(capBytes(y_) + capBytes(a_) + capBytes(b_));
  }

  // out: kDesc floats laid out [split][field][19,200]; field 0 motion, 1 innovation, 2 detail.
  void build(std::size_t i, float* out) {
    r_.check();
    ++r_.ctr.descriptorBuilds;
    const std::size_t left = s_.spanBegin17(i), right = s_.spanEnd17(i);
    std::size_t a = left;
    if (i >= 6 && i - 6 > a) a = i - 6;
    const std::size_t b = std::min(right, i + 7);
    ring_.window(a, b);
    float* y = y_.data();
    float* A = a_.data();
    float* B = b_.data();
    const std::uint8_t* cur = ring_.at(i);
    for (std::size_t k = 0; k < kQ; ++k) y[k] = static_cast<float>(cur[k]);
    for (std::size_t k = 0; k < kQ; ++k) A[k] = 0.0f;
    std::size_t count = 0;
    for (std::size_t j = a; j < b; ++j) {
      if (j == i) continue;
      const std::uint8_t* pj = ring_.at(j);
      for (std::size_t k = 0; k < kQ; ++k) A[k] += static_cast<float>(pj[k]);  // exact integer sums
      ++count;
    }
    if (count == 0) {
      for (std::size_t k = 0; k < kQ; ++k) A[k] = 0.0f;  // reference = the frame itself
    } else {
      const float cnt = static_cast<float>(count);
      for (std::size_t k = 0; k < kQ; ++k) A[k] = y[k] - A[k] / cnt;
    }
    cv::Mat ym(kProxyHeight, kProxyWidth, CV_32F, y), am(kProxyHeight, kProxyWidth, CV_32F, A),
        bm(kProxyHeight, kProxyWidth, CV_32F, B);
    cv::GaussianBlur(am, bm, cv::Size(0, 0), 1.4);
    for (std::size_t k = 0; k < kQ; ++k) B[k] = A[k] - B[k];  // innovation (unclipped motion)
    clipPlane(B, 7.0f);
    sample(B, 1, out);
    clipPlane(A, 22.0f);
    sample(A, 0, out);
    cv::GaussianBlur(ym, bm, cv::Size(0, 0), 1.3);
    for (std::size_t k = 0; k < kQ; ++k) B[k] = y[k] - B[k];  // detail
    clipPlane(B, 12.0f);
    sample(B, 2, out);
  }

private:
  static void clipPlane(float* p, float lim) {
    for (std::size_t k = 0; k < kQ; ++k) {
      if (p[k] > lim) p[k] = lim;
      else if (p[k] < -lim) p[k] = -lim;
    }
  }
  // splits: [::3,::4] and [1::3,2::4]
  static void sample(const float* plane, std::size_t field, float* out) {
    for (std::size_t sp = 0; sp < 2; ++sp) {
      float* dst = out + (sp * 3 + field) * kSplitN;
      const std::size_t r0 = sp ? 1 : 0, c0 = sp ? 2 : 0;
      for (std::size_t rr = 0; rr < kSplitRows; ++rr) {
        const float* row = plane + (r0 + 3 * rr) * kProxyWidth;
        for (std::size_t cc = 0; cc < kSplitCols; ++cc) dst[rr * kSplitCols + cc] = row[c0 + 4 * cc];
      }
      normalizeVector(dst, kSplitN);
    }
  }

  Run& r_;
  const Seq& s_;
  Hold hold_;  // declared first: reserved before the float planes below are allocated
  PlaneRing ring_;
  std::vector<float> y_, a_, b_;
};

double dotv(const float* a, const float* b, std::size_t n) {
  // Canonical order: lanes k%4 accumulate separately over the multiple-of-4 prefix,
  // then the remainder joins lane 0, then (s0+s1)+(s2+s3).
  double s0 = 0, s1 = 0, s2 = 0, s3 = 0;
  const std::size_t main = n - (n & 3u);
  for (std::size_t k = 0; k < main; k += 4) {
    s0 += static_cast<double>(a[k]) * static_cast<double>(b[k]);
    s1 += static_cast<double>(a[k + 1]) * static_cast<double>(b[k + 1]);
    s2 += static_cast<double>(a[k + 2]) * static_cast<double>(b[k + 2]);
    s3 += static_cast<double>(a[k + 3]) * static_cast<double>(b[k + 3]);
  }
  for (std::size_t t = 0; t < (n & 3u); ++t) s0 += static_cast<double>(a[main + t]) * static_cast<double>(b[main + t]);
  return (s0 + s1) + (s2 + s3);
}

void pairScores(const float* t, const float* s, float& fwd, float& chk) {
  double v[2];
  for (std::size_t sp = 0; sp < 2; ++sp) {
    const float* tp = t + sp * 3 * kSplitN;
    const float* sq = s + sp * 3 * kSplitN;
    const double dm = dotv(tp, sq, kSplitN);
    const double di = dotv(tp + kSplitN, sq + kSplitN, kSplitN);
    const double dd = dotv(tp + 2 * kSplitN, sq + 2 * kSplitN, kSplitN);
    v[sp] = 0.40 * dm + 0.40 * di + 0.20 * dd;
  }
  fwd = static_cast<float>(v[0]);
  chk = static_cast<float>(v[1]);
}

// ---- spool of (forward, check) pair scores -----------------------------------------------------

// The file is created exclusively (create-new, no symlink following) under a name unique to this
// invocation and every later read/write goes through that creation handle, never through the path
// again. POSIX: the name is unlinked right after creation (verified to still be our file), so the
// spool cannot outlive the descriptor on any exit. Windows: FILE_FLAG_DELETE_ON_CLOSE.
class ScoreSpool {
public:
  ScoreSpool(const std::filesystem::path& dir, std::size_t nt, std::size_t ns, AnalysisCounters& ctr)
      : ns_(ns), ctr_(ctr) {
    ctr_.spoolFileBytes = checkedMul(checkedMul(nt, ns), 8);
    static std::atomic<std::uint64_t> counter{0};
    std::random_device rd;
    for (int attempt = 0; attempt < 64; ++attempt) {
      const std::uint64_t nonce = (static_cast<std::uint64_t>(rd()) << 32) ^ rd();
      char name[96];
      std::snprintf(name, sizeof(name), ".ma-t09-scores-%llu-%llu-%016llx.spool",
                    static_cast<unsigned long long>(processId()), static_cast<unsigned long long>(counter.fetch_add(1)),
                    static_cast<unsigned long long>(nonce));
      bool created = false;
      try {
        created = createExclusive(dir / name);
      } catch (...) {
        closeHandle();  // the destructor does not run for a throwing constructor
        throw;
      }
      if (created) return;
    }
    throw std::runtime_error("analysis: cannot exclusively create a score spool");
  }
  ~ScoreSpool() { closeHandle(); }
  ScoreSpool(const ScoreSpool&) = delete;
  ScoreSpool& operator=(const ScoreSpool&) = delete;

  void writeBlock(std::size_t i0, std::size_t j0, std::size_t rows, std::size_t cols, const float* fc) {
    for (std::size_t r = 0; r < rows; ++r) {
      if (!writeAt(offset(i0 + r, j0), fc + r * cols * 2, cols * 8)) throw std::runtime_error("analysis: score spool write failed");
      ctr_.spoolBytesWritten += cols * 8;
    }
  }
  void flush() {}  // positional writes are unbuffered; failures were reported by writeBlock
  // out: 2*count floats (forward, check interleaved).
  void readSpan(std::size_t i, std::size_t j0, std::size_t count, float* out) {
    if (!readAt(offset(i, j0), out, count * 8)) throw std::runtime_error("analysis: score spool read failed");
    ctr_.spoolBytesRead += count * 8;
  }
  float readCombined(std::size_t i, std::size_t j) {
    float v[2];
    readSpan(i, j, 1, v);
    return combineScore(v[0], v[1]);
  }

private:
  std::uint64_t offset(std::size_t i, std::size_t j) const {
    return checkedMul(checkedAdd(checkedMul(i, ns_), j), 8);
  }

#if defined(_WIN32)
  static std::uint64_t processId() { return GetCurrentProcessId(); }
  // false = name already exists (retry); throws on any other failure.
  bool createExclusive(const std::filesystem::path& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      const DWORD e = GetLastError();
      if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS) return false;
      throw std::runtime_error("analysis: cannot create score spool");
    }
    h_ = h;
    return true;
  }
  void closeHandle() {
    if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    h_ = INVALID_HANDLE_VALUE;
  }
  bool writeAt(std::uint64_t off, const void* data, std::size_t n) {
    const char* p = static_cast<const char*>(data);
    while (n > 0) {
      OVERLAPPED ov{};
      ov.Offset = static_cast<DWORD>(off & 0xFFFFFFFFull);
      ov.OffsetHigh = static_cast<DWORD>(off >> 32);
      DWORD done = 0;
      const DWORD chunk = static_cast<DWORD>(n > 0x40000000u ? 0x40000000u : n);
      if (!WriteFile(h_, p, chunk, &done, &ov) || done == 0) return false;
      p += done;
      n -= done;
      off += done;
    }
    return true;
  }
  bool readAt(std::uint64_t off, void* data, std::size_t n) {
    char* p = static_cast<char*>(data);
    while (n > 0) {
      OVERLAPPED ov{};
      ov.Offset = static_cast<DWORD>(off & 0xFFFFFFFFull);
      ov.OffsetHigh = static_cast<DWORD>(off >> 32);
      DWORD done = 0;
      const DWORD chunk = static_cast<DWORD>(n > 0x40000000u ? 0x40000000u : n);
      if (!ReadFile(h_, p, chunk, &done, &ov) || done == 0) return false;
      p += done;
      n -= done;
      off += done;
    }
    return true;
  }
  HANDLE h_ = INVALID_HANDLE_VALUE;
#else
  static std::uint64_t processId() { return static_cast<std::uint64_t>(::getpid()); }
  bool createExclusive(const std::filesystem::path& path) {
    int flags = O_RDWR | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    const int fd = ::open(path.c_str(), flags, 0600);
    if (fd < 0) {
      if (errno == EEXIST) return false;
      throw std::runtime_error("analysis: cannot create score spool");
    }
    fd_ = fd;
    // Remove only the name this call just created: unlink if the path still resolves to our inode.
    struct stat fs {}, ps {};
    if (::fstat(fd_, &fs) == 0 && ::lstat(path.c_str(), &ps) == 0 && fs.st_dev == ps.st_dev && fs.st_ino == ps.st_ino)
      ::unlink(path.c_str());
    else
      throw std::runtime_error("analysis: score spool name changed after creation");
    return true;
  }
  void closeHandle() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }
  bool writeAt(std::uint64_t off, const void* data, std::size_t n) {
    const char* p = static_cast<const char*>(data);
    while (n > 0) {
      const ssize_t w = ::pwrite(fd_, p, n, static_cast<off_t>(off));
      if (w < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      if (w == 0) return false;
      p += w;
      n -= static_cast<std::size_t>(w);
      off += static_cast<std::uint64_t>(w);
    }
    return true;
  }
  bool readAt(std::uint64_t off, void* data, std::size_t n) {
    char* p = static_cast<char*>(data);
    while (n > 0) {
      const ssize_t g = ::pread(fd_, p, n, static_cast<off_t>(off));
      if (g < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      if (g == 0) return false;
      p += g;
      n -= static_cast<std::size_t>(g);
      off += static_cast<std::uint64_t>(g);
    }
    return true;
  }
  int fd_ = -1;
#endif
  std::size_t ns_;
  AnalysisCounters& ctr_;
};

// ---- summaries ------------------------------------------------------------------------------

template <class V, bool Larger>
struct Top5 {
  V v[5];
  std::uint32_t idx[5];
  int n = 0;
  // Called in ascending index order; ties keep the earlier index.
  void insert(V value, std::uint32_t index) {
    int p = 0;
    while (p < n && !(Larger ? value > v[p] : value < v[p])) ++p;
    if (p >= 5) return;
    const int last = n < 5 ? n : 4;
    for (int q = last; q > p; --q) {
      v[q] = v[q - 1];
      idx[q] = idx[q - 1];
    }
    v[p] = value;
    idx[p] = index;
    if (n < 5) ++n;
  }
};

struct RowStat {
  float top1 = kUnset, top2 = kUnset;
  std::uint32_t best = 0;
  float fBest = kUnset, cBest = kUnset;
  std::uint32_t fIdx = 0, cIdx = 0;
};

struct ColStat {
  float best = kUnset;
  std::uint32_t idx = 0;
  Top5<float, true> sim;
};

// ---- band descriptors ----------------------------------------------------------------------

using BandPtr = std::shared_ptr<const std::vector<float>>;

// A band's storage is recorded as observed live when built (inside the builder) and released when
// the last reference dies, so a band evicted from a cache while still referenced stays counted.
BandPtr wrapBand(Ledger& led, std::vector<float>&& v) {
  const std::uint64_t bytes = capBytes(v);
  std::unique_ptr<std::vector<float>> up(new std::vector<float>(std::move(v)));
  Ledger* l = &led;
  // On a throwing shared_ptr constructor the deleter runs on the released pointer (no double free).
  return BandPtr(up.release(), [l, bytes](const std::vector<float>* x) {
    l->osub(bytes);
    delete x;
  });
}

// Engine contract 4: x = float32(GaussianBlur_uint8(gray,(3,3),.65)) (the 3x3 blur stays uint8, OpenCV
// rounding included, before the float conversion); band = x - .8*GaussianBlur(x,(0,0),3); [::2,::2].
// Reservation: kExposureTransient here; the returned band belongs to the caller's band reservation.
std::vector<float> exposureBand(Run& r, const ProxySequence& p, std::size_t idx) {
  ++r.ctr.exposureBandBuilds;
  Hold hold(r.led, kExposureTransient);
  std::vector<std::uint8_t> u8(kQ), ub(kQ);
  std::vector<float> x(kQ), g(kQ);
  hold.observe(capBytes(u8) + capBytes(ub) + capBytes(x) + capBytes(g));
  readPlane(r, p, idx, ProxyGrid::Q, u8.data());
  cv::Mat um(kProxyHeight, kProxyWidth, CV_8U, u8.data()), ubm(kProxyHeight, kProxyWidth, CV_8U, ub.data());
  cv::GaussianBlur(um, ubm, cv::Size(3, 3), 0.65);  // uint8 in, uint8 out
  for (std::size_t k = 0; k < kQ; ++k) x[k] = static_cast<float>(ub[k]);
  cv::Mat xm(kProxyHeight, kProxyWidth, CV_32F, x.data()), gm(kProxyHeight, kProxyWidth, CV_32F, g.data());
  cv::GaussianBlur(xm, gm, cv::Size(0, 0), 3.0);
  std::vector<float> out(kBandN);
  r.led.oadd(capBytes(out));  // released by wrapBand's deleter
  for (std::size_t rr = 0; rr < 180; ++rr)
    for (std::size_t cc = 0; cc < 320; ++cc) {
      const std::size_t k = (2 * rr) * kProxyWidth + 2 * cc;
      out[rr * 320 + cc] = x[k] - 0.8f * g[k];
    }
  return out;
}

// Engine contract 3: band = y - GaussianBlur(y,(0,0),1.6), clipped +/-18, [1::3,1::3] at 960x540.
std::vector<float> fineBand(Run& r, const ProxySequence& p, std::size_t idx, std::uint64_t& builds) {
  ++builds;
  Hold hold(r.led, kFineTransient);
  std::vector<std::uint8_t> u8(kF);
  std::vector<float> y(kF), bl(kF);
  hold.observe(capBytes(u8) + capBytes(y) + capBytes(bl));
  readPlane(r, p, idx, ProxyGrid::F, u8.data());
  for (std::size_t k = 0; k < kF; ++k) y[k] = static_cast<float>(u8[k]);
  cv::Mat ym(kFineHeight, kFineWidth, CV_32F, y.data()), bm(kFineHeight, kFineWidth, CV_32F, bl.data());
  cv::GaussianBlur(ym, bm, cv::Size(0, 0), 1.6);
  std::vector<float> out(kBandN);
  r.led.oadd(capBytes(out));  // released by wrapBand's deleter
  for (std::size_t rr = 0; rr < 180; ++rr)
    for (std::size_t cc = 0; cc < 320; ++cc) {
      const std::size_t k = (1 + 3 * rr) * kFineWidth + 1 + 3 * cc;
      float v = y[k] - bl[k];
      if (v > 18.0f) v = 18.0f;
      else if (v < -18.0f) v = -18.0f;
      out[rr * 320 + cc] = v;
    }
  return out;
}

double meanAbsDiff(const std::vector<float>& a, const std::vector<float>& b) {
  double s = 0.0;
  for (std::size_t k = 0; k < kBandN; ++k) s += std::fabs(static_cast<double>(a[k]) - static_cast<double>(b[k]));
  return s / static_cast<double>(kBandN);
}

// Small FIFO band cache (capacity-bounded; eviction of the oldest insertion). Builders return plain
// vectors whose storage is already observed; get() wraps them so release follows the last reference.
class BandCache {
public:
  using Builder = std::function<std::vector<float>(std::size_t)>;
  BandCache(Ledger& led, std::size_t cap, Builder b) : led_(led), cap_(cap), build_(std::move(b)) {}
  BandPtr get(std::size_t idx) {
    auto it = map_.find(idx);
    if (it != map_.end()) return it->second;
    BandPtr p = wrapBand(led_, build_(idx));
    if (map_.size() >= cap_) {
      map_.erase(order_.front());
      order_.pop_front();
    }
    map_.emplace(idx, p);
    order_.push_back(idx);
    return p;
  }

private:
  Ledger& led_;
  std::size_t cap_;
  Builder build_;
  std::map<std::size_t, BandPtr> map_;
  std::deque<std::size_t> order_;
};

// ---- validation -----------------------------------------------------------------------------

std::string validate(const ProxySequence& p, const char* what) {
  if (p.frames.empty()) return std::string(what) + ": no frames";
  if (!p.readY8) return std::string(what) + ": no proxy reader";
  if (!p.contentDigests.empty() && p.contentDigests.size() != p.frames.size()) return std::string(what) + ": digest count mismatch";
  if (!p.nonFinite.empty() && p.nonFinite.size() != p.frames.size()) return std::string(what) + ": non-finite flag count mismatch";
  if (p.frames.size() > 0xFFFFFFFFull - 1) return std::string(what) + ": frame count exceeds 32-bit index";
  return {};
}

struct MatchRow {
  std::int64_t donor = -1;
  MatchEvidence evidence = MatchEvidence::None;
};
struct FenCell {
  double w = -1.0;
  std::int64_t idx = -1;
};

// Declared bytes per named allocation set. Every Hold below takes its amount from here, so each
// reservation is a member of exactly one declared item. Items are summed as if simultaneous.
struct Budget {
  std::uint64_t small = 0, profileT = 0, profileS = 0, resCopies = 0, summaries = 0, descCaches = 0, rings = 0,
                streaming = 0, seedKeep = 0, seedTemp = 0, sweep = 0, decisions = 0, donors = 0, srcExposure = 0,
                shotCorr = 0, exposure = 0, fine = 0, p6 = 0;
};

std::vector<AdmissionItem> buildAdmission(std::size_t nt, std::size_t ns, std::uint64_t& resident, Budget& b) {
  const std::uint64_t n = checkedAdd(nt, ns);
  b.small = checkedAdd(checkedAdd(20 * sizeof(std::int64_t) + 14 * sizeof(double) + 7 * sizeof(std::int64_t) + 7,
                                  2 * kFineWindow * sizeof(BandPtr)),
                       2 * kMaxDonors * sizeof(std::uint32_t));
  b.profileT = checkedMul(nt, kProfilePerFrame);
  b.profileS = checkedMul(ns, kProfilePerFrame);
  b.resCopies = checkedMul(n, sizeof(double) + sizeof(ShotSpan));
  b.summaries = checkedAdd(checkedMul(nt, sizeof(RowStat)), checkedMul(ns, sizeof(ColStat)));
  b.descCaches = checkedMul(2 * kTile * kDesc + kTile * kTile * 2, 4);
  b.rings = checkedMul(2 * kRingCap, kQ);
  b.streaming = 2 * 3 * kQ * 4;
  b.seedKeep = checkedMul(nt, 3 + sizeof(double) + sizeof(MatchRow));  // seed, marginOk, contradiction, margin, match
  b.seedTemp = checkedAdd(checkedMul(nt, 2 * sizeof(double)), checkedMul(checkedAdd(ns, 2), sizeof(FenCell)));
  b.sweep = checkedAdd(checkedAdd(checkedMul(checkedAdd(nt, 2), sizeof(std::pair<std::int64_t, std::int64_t>)),
                                  checkedMul(ns, 2 * sizeof(float))),
                       checkedMul(nt, 2 * sizeof(std::int64_t)));
  b.decisions = checkedMul(nt, sizeof(TargetDecision));
  b.donors = checkedMul(checkedMul(nt, kMaxDonors), sizeof(DonorCandidate));
  b.srcExposure = checkedMul(ns, sizeof(ExposureFit));
  b.shotCorr = checkedMul(nt, sizeof(ShotCorrespondence));
  b.exposure = checkedAdd(checkedMul(kExposureBandCache + 2, kBandBytes), kExposureTransient);
  b.fine = checkedAdd(checkedMul(2 * kFineWindow + 1, kBandBytes), kFineTransient);
  // evidence + prevD/nextD (24 B/Target) + shot ranks and chain L/R/count (16 B/Target) ; exposure positions,
  // exposure order (12 B/Source) + Source shot ranks/inverse/Fenwick (12 B/Source); +32 for the +2 guard cells.
  b.p6 = checkedAdd(checkedAdd(checkedMul(nt, 40), checkedMul(ns, 24)), 32);
  std::vector<AdmissionItem> v;
  v.push_back({"bounded small working state (<=20 exposure candidates, <=7-wide fine/safe-donor locals, <=4-donor lists)", b.small});
  v.push_back({"per-role profile storage: change + 48x27 appearance + two shot sets (exact capacity)", checkedAdd(b.profileT, b.profileS)});
  v.push_back({"per-role P0 transients (Y8 x2, float Q plane, 48x27; one role at a time)", kP0Transient});
  v.push_back({"result copies: change statistics + cut>20 shot spans", b.resCopies});
  v.push_back({"O(N_t) row summaries + O(N_s) column top-five summaries", b.summaries});
  v.push_back({"descriptor caches (2 x 16 frames x 6 float32 arrays) + 16x16 pair block", b.descCaches});
  v.push_back({"Q Y8 plane rings (2 x 16)", b.rings});
  v.push_back({"descriptor streaming temporaries (2 x 3 float32 Q planes)", b.streaming});
  v.push_back({"seed/chain state kept to the end (seed, margin, marginOk, match, contradiction)", b.seedKeep});
  v.push_back({"seed DP temporaries (weight, pred, Fenwick)", b.seedTemp});
  v.push_back({"interval sweeps (bounds, one-row spool read buffer 8*N_s, forward/backward rows)", b.sweep});
  v.push_back({"result: TargetDecision per Target", b.decisions});
  v.push_back({"result: donor candidate capacity (4 per Target)", b.donors});
  v.push_back({"result: Source exposure fits", b.srcExposure});
  v.push_back({"result: shot correspondence", b.shotCorr});
  v.push_back({"exposure band cache 32 + 1 evicted-but-referenced/in-flight + 1 Source band, + exposureBand transients", b.exposure});
  v.push_back({"fine bands: 15 retained/in-flight (safe-donor 2x7 + 1) + fineBand transients (P4 uses <=10)", b.fine});
  v.push_back({"P6 working vectors (shot ranks/evidence/chain counts, known-donor brackets, exposure positions, exposure order)", b.p6});
  resident = 0;
  for (const auto& it : v) resident = checkedAdd(resident, it.bytes);
  v.push_back({"score spool (disk, 8 B/pair; never resident)", checkedMul(checkedMul(nt, ns), 8)});
  return v;
}

// ---- main flow ------------------------------------------------------------------------------

// An unaccepted match is never public match state: the donor moves to the rejected* diagnostics.
void demoteMatch(TargetDecision& d) {
  if (!d.hasMatch) return;
  d.hasRejectedMatch = true;
  d.rejectedEvidence = d.evidence;
  d.rejectedSourceIndex = d.matchSourceIndex;
  d.rejectedSourceFrame = d.matchSourceFrame;
  d.rejectedScore = d.matchScore;
  d.hasMatch = false;
  d.evidence = MatchEvidence::None;
  d.matchSourceIndex = 0;
  d.matchSourceFrame = 0;
  d.matchScore = 0.0;
}

void runAnalysis(Run& r, const ProxySequence& tp, const ProxySequence& sp, CorrespondenceResult& res) {
  const std::size_t nt = tp.frames.size(), ns = sp.frames.size();
  AnalysisCounters& ctr = r.ctr;
  ctr.targetFrames = nt;
  ctr.sourceFrames = ns;
  ctr.pairsExpected = checkedMul(nt, ns);
  Budget bud;
  res.admission = buildAdmission(nt, ns, res.residentBoundBytes, bud);
  ctr.declaredBoundBytes = res.residentBoundBytes;
  // Admission precedes every engine allocation below; the ledger refuses any reservation that
  // would take the simultaneous total past the declared bound.
  if (res.residentBoundBytes > r.opt.maxResidentBytes) throw std::runtime_error("admission: resident bound exceeds maxResidentBytes");
  r.led.limit = res.residentBoundBytes;
  const std::uint64_t spoolBytes = checkedMul(ctr.pairsExpected, 8);
  if (spoolBytes > r.opt.maxSpoolBytes) throw std::runtime_error("admission: score spool exceeds maxSpoolBytes");
  if (r.opt.spoolDirectory.empty() || !std::filesystem::is_directory(r.opt.spoolDirectory))
    throw std::runtime_error("admission: spoolDirectory is not an existing directory");
  Hold smallHold(r.led, bud.small);  // tiny bounded locals (reserved, not individually observed)

  // P0 -----------------------------------------------------------------------------------------
  Seq T, S;
  r.progress("profile", 0, 2);
  Hold profT(r.led, bud.profileT), profS(r.led, bud.profileS);
  profileSequence(r, tp, T);
  profT.observe(profileBytes(T));
  r.progress("profile", 1, 2);
  profileSequence(r, sp, S);
  profS.observe(profileBytes(S));
  r.progress("profile", 2, 2);
  Hold copyHold(r.led, bud.resCopies);
  ctr.targetCuts17 = T.shots17.cuts;
  ctr.sourceCuts17 = S.shots17.cuts;
  ctr.targetCuts20 = T.shots20.cuts;
  ctr.sourceCuts20 = S.shots20.cuts;
  res.targetChange = T.change;
  res.sourceChange = S.change;
  res.targetShots = T.shots20.spans;
  res.sourceShots = S.shots20.spans;
  copyHold.observe(capBytes(res.targetChange) + capBytes(res.sourceChange) + capBytes(res.targetShots) + capBytes(res.sourceShots));

  // P1: all pairs in tiles -------------------------------------------------------------------------
  Hold statHold(r.led, bud.summaries);
  std::vector<RowStat> rows(nt);
  std::vector<ColStat> cols(ns);
  statHold.observe(capBytes(rows) + capBytes(cols));
  ScoreSpool spool(r.opt.spoolDirectory, nt, ns, ctr);
  {
    DescriptorBuilder tb(r, T), sb(r, S);
    Hold cacheHold(r.led, bud.descCaches);
    std::vector<float> tcache(kTile * kDesc), scache(kTile * kDesc), block(kTile * kTile * 2);
    cacheHold.observe(capBytes(tcache) + capBytes(scache) + capBytes(block));
    std::uint64_t doneTiles = 0;
    const std::uint64_t totalTiles = checkedMul((nt + kTile - 1) / kTile, (ns + kTile - 1) / kTile);
    for (std::size_t t0 = 0; t0 < nt; t0 += kTile) {
      const std::size_t tr = std::min(kTile, nt - t0);
      for (std::size_t a = 0; a < tr; ++a) tb.build(t0 + a, &tcache[a * kDesc]);
      for (std::size_t s0 = 0; s0 < ns; s0 += kTile) {
        r.check();
        const std::size_t sc = std::min(kTile, ns - s0);
        for (std::size_t b = 0; b < sc; ++b) sb.build(s0 + b, &scache[b * kDesc]);
        for (std::size_t a = 0; a < tr; ++a)
          for (std::size_t b = 0; b < sc; ++b) {
            float f, c;
            if (T.bad(t0 + a) || S.bad(s0 + b)) {
              f = c = kExcluded;
              ++ctr.pairsExcludedNonFinite;
            } else {
              pairScores(&tcache[a * kDesc], &scache[b * kDesc], f, c);
            }
            block[(a * sc + b) * 2] = f;
            block[(a * sc + b) * 2 + 1] = c;
            ++ctr.pairsCompared;
          }
        // Row summaries (ascending j) and column summaries (ascending i).
        for (std::size_t a = 0; a < tr; ++a) {
          RowStat& rs = rows[t0 + a];
          if (T.bad(t0 + a)) continue;  // invalid data is omitted before ranking (pairs were still counted)
          for (std::size_t b = 0; b < sc; ++b) {
            if (S.bad(s0 + b)) continue;
            const float f = block[(a * sc + b) * 2], c = block[(a * sc + b) * 2 + 1];
            const float v = combineScore(f, c);
            const std::uint32_t j = static_cast<std::uint32_t>(s0 + b);
            if (v > rs.top1) {
              rs.top2 = rs.top1;
              rs.top1 = v;
              rs.best = j;
            } else if (v > rs.top2) {
              rs.top2 = v;
            }
            if (f > rs.fBest) { rs.fBest = f; rs.fIdx = j; }
            if (c > rs.cBest) { rs.cBest = c; rs.cIdx = j; }
          }
        }
        for (std::size_t b = 0; b < sc; ++b) {
          ColStat& cs = cols[s0 + b];
          if (S.bad(s0 + b)) continue;
          for (std::size_t a = 0; a < tr; ++a) {
            if (T.bad(t0 + a)) continue;
            const float v = combineScore(block[(a * sc + b) * 2], block[(a * sc + b) * 2 + 1]);
            const std::uint32_t i = static_cast<std::uint32_t>(t0 + a);
            if (v > cs.best) { cs.best = v; cs.idx = i; }
            cs.sim.insert(v, i);
          }
        }
        spool.writeBlock(t0, s0, tr, sc, block.data());
        ++ctr.tileCount;
        r.progress("pairs", ++doneTiles, totalTiles);
      }
    }
    spool.flush();
  }
  if (ctr.pairsCompared != ctr.pairsExpected) throw std::runtime_error("analysis: pair count mismatch");

  // P2: seeds + maximal-support strictly increasing chain -----------------------------------------
  std::size_t finiteSources = 0;
  for (std::size_t j = 0; j < ns; ++j) if (!S.bad(j)) ++finiteSources;
  Hold keepHold(r.led, bud.seedKeep);
  std::vector<std::uint8_t> seed(nt, 0);
  std::vector<double> margin(nt, 0.0);
  std::vector<std::uint8_t> marginOk(nt, 0);
  keepHold.observe(capBytes(seed) + capBytes(margin) + capBytes(marginOk));
  for (std::size_t i = 0; i < nt; ++i) {
    const RowStat& rs = rows[i];
    if (finiteSources >= 2 && !T.bad(i)) {
      marginOk[i] = 1;
      margin[i] = static_cast<double>(rs.top1) - static_cast<double>(rs.top2);
    }
    const bool reciprocal = cols[rs.best].idx == i;
    const bool agree = rs.fIdx == rs.cIdx;
    seed[i] = !T.bad(i) && marginOk[i] && reciprocal && agree && margin[i] > 0.02 && static_cast<double>(rs.top1) > 0.35;
    if (seed[i]) ++ctr.seeds;
  }
  std::vector<MatchRow> match(nt);
  keepHold.observe(capBytes(match));
  {
    // Fenwick max over donor index: (weight, earliest seed) with strict donor increase.
    using Cell = FenCell;
    Hold tempHold(r.led, bud.seedTemp);
    std::vector<Cell> fen(ns + 2);
    auto better = [](const Cell& a, const Cell& b) { return a.idx >= 0 && (b.idx < 0 || a.w > b.w || (a.w == b.w && a.idx < b.idx)); };
    std::vector<double> weight(nt, 0.0);
    std::vector<std::int64_t> pred(nt, -1);
    tempHold.observe(capBytes(fen) + capBytes(weight) + capBytes(pred));
    for (std::size_t i = 0; i < nt; ++i) {
      if (!seed[i]) continue;
      Cell q;
      for (std::size_t pos = rows[i].best; pos > 0; pos -= pos & (~pos + 1))
        if (better(fen[pos], q)) q = fen[pos];
      pred[i] = q.idx;
      weight[i] = (1.0 + margin[i]) + (q.idx >= 0 ? weight[static_cast<std::size_t>(q.idx)] : 0.0);
      const Cell c{weight[i], static_cast<std::int64_t>(i)};
      for (std::size_t pos = static_cast<std::size_t>(rows[i].best) + 1; pos <= ns; pos += pos & (~pos + 1))
        if (better(c, fen[pos])) fen[pos] = c;
    }
    std::int64_t end = -1;
    for (std::size_t i = 0; i < nt; ++i)
      if (seed[i] && (end < 0 || weight[i] > weight[static_cast<std::size_t>(end)])) end = static_cast<std::int64_t>(i);
    for (std::int64_t k = end; k >= 0; k = pred[static_cast<std::size_t>(k)]) {
      match[static_cast<std::size_t>(k)].donor = rows[static_cast<std::size_t>(k)].best;
      match[static_cast<std::size_t>(k)].evidence = MatchEvidence::ReciprocalAnchor;
      ++ctr.chainAnchors;
    }
  }

  // P3: independent interval sweeps -------------------------------------------------------------
  {
    Hold sweepHold(r.led, bud.sweep);
    std::vector<std::pair<std::int64_t, std::int64_t>> bounds;
    bounds.reserve(checkedAdd(nt, 2));  // <= one bound per matched row + two sentinels: exact capacity
    bounds.push_back({-1, -1});
    for (std::size_t i = 0; i < nt; ++i)
      if (match[i].donor >= 0) bounds.push_back({static_cast<std::int64_t>(i), match[i].donor});
    bounds.push_back({static_cast<std::int64_t>(nt), static_cast<std::int64_t>(ns)});
    sweepHold.observe(capBytes(bounds));
    std::vector<float> buf;
    buf.reserve(checkedMul(ns, 2));  // the one-row spool read buffer (8*N_s bytes) never reallocates
    sweepHold.observe(capBytes(buf));
    auto evaluate = [&](std::size_t i, std::size_t lo, std::size_t hi, std::int64_t i0, std::int64_t i1) -> std::int64_t {
      const std::size_t cnt = hi - lo;
      if (cnt == 0 || T.bad(i)) return -1;
      buf.resize(cnt * 2);
      spool.readSpan(i, lo, cnt, buf.data());
      // Runner-up: -1 for a non-empty one-column window, else the second-largest combined score.
      double top = -1e9, run = -1.0;
      std::size_t valid = 0;
      std::size_t bj = lo, fj = lo, cj = lo;
      float fb = kUnset, cb = kUnset;
      for (std::size_t k = 0; k < cnt; ++k) {
        if (S.bad(lo + k)) continue;  // invalid Source frames are omitted before ranking
        ++valid;
        const float f = buf[2 * k], c = buf[2 * k + 1];
        const double v = static_cast<double>(combineScore(f, c));
        if (v > top) { run = valid > 1 ? top : -1.0; top = v; bj = lo + k; }
        else if (v > run) run = v;
        if (f > fb) { fb = f; fj = lo + k; }
        if (c > cb) { cb = c; cj = lo + k; }
      }
      if (valid == 0) return -1;
      if (!(top > 0.35)) return -1;
      if (!(top >= static_cast<double>(rows[i].top1) - 0.025)) return -1;
      if (!(top - run > 0.015)) return -1;
      if (fj != bj || cj != bj) return -1;
      // Reverse winner: argmax over ALL valid interior Target rows between the anchors (earliest on ties),
      // identical in both sweeps.
      const std::size_t rb = static_cast<std::size_t>(i0 + 1);
      const std::size_t re = static_cast<std::size_t>(i1);
      double bestV = -1e9;
      std::size_t bestRow = rb;
      for (std::size_t q = rb; q < re; ++q) {
        if (T.bad(q)) continue;
        const double v = static_cast<double>(spool.readCombined(q, bj));
        if (v > bestV) { bestV = v; bestRow = q; }
      }
      if (bestRow != i) return -1;
      return static_cast<std::int64_t>(bj);
    };
    for (std::size_t b = 0; b + 1 < bounds.size(); ++b) {
      r.check();
      const std::int64_t i0 = bounds[b].first, j0 = bounds[b].second, i1 = bounds[b + 1].first, j1 = bounds[b + 1].second;
      ++ctr.intervals;
      if (i1 - i0 < 2 || j1 - j0 < 2) { ++ctr.degenerateIntervals; continue; }
      const std::size_t nrows = static_cast<std::size_t>(i1 - i0 - 1);
      std::vector<std::int64_t> fwd(nrows, -1), bwd(nrows, -1);
      const std::uint64_t rowBytes = capBytes(fwd) + capBytes(bwd);
      sweepHold.observe(rowBytes);
      {
        std::size_t lo = static_cast<std::size_t>(j0 + 1), hi = static_cast<std::size_t>(j1);
        for (std::size_t k = 0; k < nrows && lo < hi; ++k) {
          r.check();
          ++ctr.intervalRowsForward;
          const std::int64_t j = evaluate(static_cast<std::size_t>(i0 + 1) + k, lo, hi, i0, i1);
          if (j >= 0) { fwd[k] = j; lo = static_cast<std::size_t>(j) + 1; }
        }
      }
      {
        std::size_t lo = static_cast<std::size_t>(j0 + 1), hi = static_cast<std::size_t>(j1);
        for (std::size_t k = nrows; k-- > 0 && lo < hi;) {
          r.check();
          ++ctr.intervalRowsBackward;
          const std::int64_t j = evaluate(static_cast<std::size_t>(i0 + 1) + k, lo, hi, i0, i1);
          if (j >= 0) { bwd[k] = j; hi = static_cast<std::size_t>(j); }
        }
      }
      for (std::size_t k = 0; k < nrows; ++k) {
        if (fwd[k] >= 0 && fwd[k] == bwd[k]) {
          MatchRow& m = match[static_cast<std::size_t>(i0 + 1) + k];
          m.donor = fwd[k];
          m.evidence = MatchEvidence::BidirectionalInterval;
          ++ctr.bidirectionalAccepted;
        }
      }
      sweepHold.unobserve(rowBytes);
    }
  }

  // Strict-increase post-condition: a violation is a per-frame state, never an error.
  std::vector<std::uint8_t> contradiction(nt, 0);
  keepHold.observe(capBytes(contradiction));
  {
    std::int64_t runMax = -1;
    for (std::size_t i = 0; i < nt; ++i) {
      if (match[i].donor < 0) continue;
      if (match[i].donor <= runMax) {
        contradiction[i] = 1;
        match[i] = MatchRow{};
        ++ctr.orderContradictions;
      } else {
        runMax = match[i].donor;
      }
    }
  }

  // Decisions skeleton -----------------------------------------------------------------------
  Hold decHold(r.led, bud.decisions), donorHold(r.led, bud.donors);
  res.decisions.assign(nt, TargetDecision{});
  decHold.observe(capBytes(res.decisions));
  for (std::size_t i = 0; i < nt; ++i) {
    TargetDecision& d = res.decisions[i];
    d.targetIndex = static_cast<std::uint32_t>(i);
    d.targetFrame = tp.frames[i].frame;
    d.orderContradiction = contradiction[i] != 0;
    d.targetShot = T.shots20.shotOf[i];
    d.marginValid = marginOk[i] != 0;
    d.matchMargin = margin[i];
    if (T.bad(i)) d.status = MatchStatus::NonFiniteInput;
    if (match[i].donor >= 0) {
      d.hasMatch = true;
      d.evidence = match[i].evidence;
      d.matchSourceIndex = static_cast<std::uint32_t>(match[i].donor);
      d.matchSourceFrame = sp.frames[static_cast<std::size_t>(match[i].donor)].frame;
      d.matchScore = static_cast<double>(spool.readCombined(i, static_cast<std::size_t>(match[i].donor)));
      // A non-finite Target never holds an accepted match; the donor stays diagnostic only.
      if (d.status == MatchStatus::NonFiniteInput) demoteMatch(d);
    }
  }

  // P4: fine +/-3 rank check -----------------------------------------------------------------
  {
    // target cache 1 + source cache 7 + in-flight builds (the safe-donor phase later reserves its own 15).
    Hold fineHold(r.led, checkedMul(10, kBandBytes));
    BandCache tcache(r.led, 1, [&](std::size_t idx) { return fineBand(r, tp, idx, ctr.fineBandBuilds); });
    BandCache scache(r.led, kFineWindow, [&](std::size_t idx) { return fineBand(r, sp, idx, ctr.fineBandBuilds); });
    std::uint64_t done = 0, total = 0;
    for (std::size_t i = 0; i < nt; ++i) if (match[i].donor >= 0) ++total;
    for (std::size_t i = 0; i < nt; ++i) {
      if (match[i].donor < 0) continue;
      r.check();
      TargetDecision& d = res.decisions[i];
      const std::size_t j = static_cast<std::size_t>(match[i].donor);
      const std::size_t lo = j >= 3 ? j - 3 : 0, hi = std::min(ns - 1, j + 3);
      BandPtr tb = tcache.get(i);
      std::vector<double> err(hi - lo + 1);
      for (std::size_t k = lo; k <= hi; ++k) {
        // Non-finite Source competitors take no part in the rank; the matched donor itself always does.
        if (k != j && S.bad(k)) {
          err[k - lo] = std::numeric_limits<double>::infinity();
          continue;
        }
        BandPtr sb = scache.get(k);
        err[k - lo] = meanAbsDiff(*tb, *sb);
        ++ctr.fineComparisons;
      }
      std::uint32_t rank = 1;
      std::size_t bestK = lo;
      for (std::size_t k = lo; k <= hi; ++k) {
        if (err[k - lo] < err[bestK - lo]) bestK = k;
        if (k != j && (err[k - lo] < err[j - lo] || (err[k - lo] == err[j - lo] && k < j))) ++rank;
      }
      d.fineChecked = true;
      d.fineRank = rank;
      d.fineError = err[j - lo];
      d.fineBestIndex = static_cast<std::uint32_t>(bestK);
      d.fineBestError = err[bestK - lo];
      ++ctr.fineChecked;
      if (rank == 1) {
        if (d.status != MatchStatus::NonFiniteInput) d.status = MatchStatus::Matched;
      } else {
        if (d.status != MatchStatus::NonFiniteInput) d.status = MatchStatus::FineCheckRejected;
        demoteMatch(d);  // rank != 1: choice cleared, donor kept only as rejected* diagnostics
        ++ctr.fineRejected;
      }
      r.progress("fine", ++done, total);
    }
  }

  // P5: fractional exposure ------------------------------------------------------------------
  Hold srcHold(r.led, bud.srcExposure);
  res.sourceExposure.assign(ns, ExposureFit{});
  srcHold.observe(capBytes(res.sourceExposure));
  if (nt >= 2) {
    // 32 cached + 1 evicted-but-still-referenced (or the in-flight build) + 1 Source band; the
    // exposureBand transients reserve themselves (kExposureTransient).
    Hold bandHold(r.led, checkedMul(kExposureBandCache + 2, kBandBytes));
    BandCache tbands(r.led, kExposureBandCache, [&](std::size_t idx) { return exposureBand(r, tp, idx); });
    for (std::size_t g = 0; g < ns; ++g) {
      r.check();
      if (S.bad(g)) {  // invalid Source frames are omitted from fitting: valid = false
        r.progress("exposure", g + 1, ns);
        continue;
      }
      // Appearance top-5 (squared distance via Gram expansion, double accumulation).
      Top5<double, false> app;
      const float* bg = &S.appearance[g * kAppN];
      const double nb = dotv(bg, bg, kAppN);
      for (std::size_t i = 0; i < nt; ++i) {
        if (T.bad(i)) continue;
        const float* ai = &T.appearance[i * kAppN];
        const double na = dotv(ai, ai, kAppN);
        app.insert(na + nb - 2.0 * dotv(ai, bg, kAppN), static_cast<std::uint32_t>(i));
        ++ctr.appearanceDistances;
      }
      std::vector<std::int64_t> cand;
      cand.reserve(20);  // <= 2 per top-five entry, 10 entries
      auto push = [&](std::int64_t c) {
        c = std::max<std::int64_t>(0, std::min<std::int64_t>(c, static_cast<std::int64_t>(nt) - 2));
        // An interval is never interpolated across a non-finite Target frame.
        if (T.bad(static_cast<std::size_t>(c)) || T.bad(static_cast<std::size_t>(c) + 1)) return;
        cand.push_back(c);
      };
      for (int q = 0; q < cols[g].sim.n; ++q) { push(cols[g].sim.idx[q]); push(static_cast<std::int64_t>(cols[g].sim.idx[q]) - 1); }
      for (int q = 0; q < app.n; ++q) { push(app.idx[q]); push(static_cast<std::int64_t>(app.idx[q]) - 1); }
      std::sort(cand.begin(), cand.end());
      cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
      if (cand.empty()) {  // no finite interval to fit: ExposureFit stays invalid
        r.progress("exposure", g + 1, ns);
        continue;
      }
      const BandPtr gbp = wrapBand(r.led, exposureBand(r, sp, g));
      const std::vector<float>& gb = *gbp;
      ExposureFit best;
      best.valid = true;
      double bestScore = 1e300;
      for (std::int64_t ci : cand) {
        const std::size_t i = static_cast<std::size_t>(ci);
        BandPtr b0 = tbands.get(i), b1 = tbands.get(i + 1);
        double dd = 0.0, de = 0.0;
        for (std::size_t k = 0; k < kBandN; ++k) {
          const double d = static_cast<double>((*b1)[k]) - static_cast<double>((*b0)[k]);
          const double e = static_cast<double>(gb[k]) - static_cast<double>((*b0)[k]);
          dd += d * d;
          de += e * d;
        }
        double alpha = de / std::max(dd, 1e-8);
        alpha = std::min(1.0, std::max(0.0, alpha));
        double sc = 0.0;
        for (std::size_t k = 0; k < kBandN; ++k) {
          const double d = static_cast<double>((*b1)[k]) - static_cast<double>((*b0)[k]);
          const double e = static_cast<double>(gb[k]) - static_cast<double>((*b0)[k]);
          const double rr = std::min(std::fabs(e - alpha * d), 30.0);
          sc += rr * rr;
        }
        sc /= static_cast<double>(kBandN);
        ++ctr.exposureCandidateEvals;
        if (sc < bestScore) {
          bestScore = sc;
          best.interval = static_cast<std::uint32_t>(i);
          best.alpha = alpha;
          best.position = static_cast<double>(i) + alpha;
          best.score = sc;
        }
      }
      best.candidates = static_cast<std::uint32_t>(cand.size());
      res.sourceExposure[g] = best;
      r.progress("exposure", g + 1, ns);
    }
  }

  // P6: shot correspondence -------------------------------------------------------------------
  const std::size_t nts = T.shots20.spans.size(), nss = S.shots20.spans.size();
  Hold shotHold(r.led, bud.shotCorr);
  res.shotCorrespondence.assign(nts, ShotCorrespondence{});
  shotHold.observe(capBytes(res.shotCorrespondence));
  Hold p6Hold(r.led, bud.p6);
  {
    // Spans that are a lone non-finite frame (hard barrier spans) are not shots: they are ranked out.
    constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    std::vector<std::uint32_t> tRank(nts, kNone), sRank(nss, kNone), sOfRank(nss, kNone);
    std::vector<std::uint32_t> chainL(nts, 0), chainR(nts, 0), chainCnt(nts + 2, 0), fen(nss + 2, 0);
    // evidence[t]: source shot RANK (>= 0), -1 none, -2 conflicting (finite fine-rank-1 matches only)
    std::vector<std::int64_t> evidence(nts, -1);
    const std::uint64_t p6Obs = capBytes(tRank) + capBytes(sRank) + capBytes(sOfRank) + capBytes(chainL) + capBytes(chainR) +
                                capBytes(chainCnt) + capBytes(fen) + capBytes(evidence);
    p6Hold.observe(p6Obs);
    std::uint32_t nvt = 0, nvs = 0;
    for (std::size_t t = 0; t < nts; ++t) if (!T.bad(T.shots20.spans[t].begin)) tRank[t] = nvt++;
    for (std::size_t q = 0; q < nss; ++q)
      if (!S.bad(S.shots20.spans[q].begin)) { sRank[q] = nvs; sOfRank[nvs] = static_cast<std::uint32_t>(q); ++nvs; }
    for (std::size_t i = 0; i < nt; ++i) {
      const TargetDecision& d = res.decisions[i];
      if (d.status != MatchStatus::Matched || !d.hasMatch) continue;
      const std::int64_t ss = sRank[S.shots20.shotOf[d.matchSourceIndex]];
      if (ss < 0 || sRank[S.shots20.shotOf[d.matchSourceIndex]] == kNone) continue;
      std::int64_t& ev = evidence[d.targetShot];
      if (ev == -1) ev = ss;
      else if (ev != ss) ev = -2;
    }
    for (std::size_t t = 0; t < nts; ++t) res.shotCorrespondence[t].targetShot = static_cast<std::uint32_t>(t);
    if (nvt == nvs) {
      for (std::size_t t = 0; t < nts; ++t) {
        ShotCorrespondence& sc = res.shotCorrespondence[t];
        if (tRank[t] == kNone) continue;  // Mismatch (default)
        const std::int64_t ev = evidence[t];
        if (ev == -2 || (ev >= 0 && ev != static_cast<std::int64_t>(tRank[t]))) continue;
        sc.kind = ShotCorrespondenceKind::PositionalEqualCount;
        sc.hasSourceShot = true;
        sc.sourceShot = sOfRank[tRank[t]];
      }
    } else if (nvt > 0 && nvs > 0) {
      // Unequal counts: a Target shot is supported only by one unambiguous Source shot. Keep the pairs
      // present in EVERY maximum-cardinality strictly increasing one-to-one chain (no chain enumeration):
      // L = longest chain ending here, R = longest starting here; on a maximum chain iff L+R-1 == max;
      // in all maximum chains iff it is the only on-chain element with its L.
      auto fenQuery = [&](std::size_t pos) {
        std::uint32_t m = 0;
        for (; pos > 0; pos -= pos & (~pos + 1)) m = std::max(m, fen[pos]);
        return m;
      };
      auto fenUpdate = [&](std::size_t pos, std::uint32_t v) {
        for (; pos <= nvs; pos += pos & (~pos + 1)) fen[pos] = std::max(fen[pos], v);
      };
      std::uint32_t lmax = 0;
      for (std::size_t t = 0; t < nts; ++t) {
        if (evidence[t] < 0) continue;
        const std::size_t v = static_cast<std::size_t>(evidence[t]);
        chainL[t] = fenQuery(v) + 1;  // ranks < v live at positions 1..v
        fenUpdate(v + 1, chainL[t]);
        lmax = std::max(lmax, chainL[t]);
      }
      std::fill(fen.begin(), fen.end(), 0u);
      for (std::size_t t = nts; t-- > 0;) {
        if (evidence[t] < 0) continue;
        const std::size_t v = static_cast<std::size_t>(evidence[t]);
        chainR[t] = fenQuery(nvs - v - 1) + 1;  // ranks > v mirrored to positions 1..nvs-v-1
        fenUpdate(nvs - v, chainR[t]);
      }
      for (std::size_t t = 0; t < nts; ++t)
        if (evidence[t] >= 0 && chainL[t] + chainR[t] - 1 == lmax) ++chainCnt[chainL[t]];
      for (std::size_t t = 0; t < nts; ++t) {
        if (evidence[t] < 0 || chainL[t] + chainR[t] - 1 != lmax || chainCnt[chainL[t]] != 1) continue;
        ShotCorrespondence& sc = res.shotCorrespondence[t];
        sc.kind = ShotCorrespondenceKind::AnchorEvidence;
        sc.hasSourceShot = true;
        sc.sourceShot = sOfRank[static_cast<std::size_t>(evidence[t])];
      }
    }
    p6Hold.unobserve(p6Obs);
  }
  for (std::size_t i = 0; i < nt; ++i) {
    TargetDecision& d = res.decisions[i];
    const ShotCorrespondence& sc = res.shotCorrespondence[d.targetShot];
    d.hasSourceShot = sc.hasSourceShot;
    d.sourceShot = sc.sourceShot;
    if (!sc.hasSourceShot && d.status != MatchStatus::NonFiniteInput) d.status = MatchStatus::ShotMismatch;
    if (d.status != MatchStatus::Matched) demoteMatch(d);  // only a fine-rank-1 (Matched) frame keeps public match fields
  }
  // Unmatched frames keep Unresolved; frames with hasMatch but no fine check cannot occur.

  // Donor ordering (engine contract 6) ------------------------------------------------------------
  std::vector<double> expos(ns, 0.0);
  p6Hold.observe(capBytes(expos));
  const bool exposureOk = nt >= 2;
  for (std::size_t g = 0; g < ns; ++g) expos[g] = res.sourceExposure[g].position;
  for (std::size_t i = 0; i < nt; ++i) {
    r.check();
    TargetDecision& d = res.decisions[i];
    if (!d.hasSourceShot || d.status == MatchStatus::NonFiniteInput) continue;
    const ShotSpan ts = T.shots20.spans[d.targetShot];
    const ShotSpan ss = S.shots20.spans[d.sourceShot];
    const double lo = ts.begin, hiX = static_cast<double>(ts.end) - 1.0;
    std::vector<std::uint32_t> order;
    order.reserve(ns);
    p6Hold.observe(capBytes(order));
    struct OrderRelease {  // the per-target order list dies at the end of this iteration
      Hold& h;
      std::uint64_t n;
      ~OrderRelease() { h.unobserve(n); }
    } orderRelease{p6Hold, capBytes(order)};
    if (exposureOk) {
      for (std::uint32_t j = ss.begin; j < ss.end; ++j) if (!S.bad(j) && res.sourceExposure[j].valid) order.push_back(j);
      std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
        return std::fabs(expos[a] - static_cast<double>(i)) < std::fabs(expos[b] - static_cast<double>(i));
      });
    }
    auto rankOf = [&](std::uint32_t j) -> std::uint32_t {
      for (std::size_t q = 0; q < order.size(); ++q) if (order[q] == j) return static_cast<std::uint32_t>(q);
      return 0;
    };
    auto gate = [&](std::uint32_t j) { return exposureOk && res.sourceExposure[j].valid && expos[j] >= lo - 0.025 && expos[j] <= hiX + 0.025; };
    auto make = [&](std::uint32_t j, DonorOrigin origin) {
      DonorCandidate c;
      c.sourceIndex = j;
      c.sourceFrame = sp.frames[j].frame;
      c.confidence = static_cast<double>(spool.readCombined(i, j));
      c.exposureValid = exposureOk;
      c.exposure = expos[j];
      c.origin = origin;
      c.exposureOrder = rankOf(j);
      c.sameShot = j >= ss.begin && j < ss.end;
      c.exposureGatePassed = gate(j);
      c.isPriorMatch = origin != DonorOrigin::NearestExposureFallback && d.hasMatch && d.status == MatchStatus::Matched && d.matchSourceIndex == j;
      c.targetShot = d.targetShot;
      c.sourceShot = d.sourceShot;
      return c;
    };
    std::vector<std::uint32_t> list, gated;
    list.reserve(kMaxDonors);   // <= 3 nearest + prior (reserved by smallHold)
    gated.reserve(kMaxDonors);
    for (std::size_t q = 0; q < order.size() && q < 3; ++q) list.push_back(order[q]);
    bool addedPrior = false;
    std::uint32_t prior = 0;
    const bool havePrior = d.status == MatchStatus::Matched && d.matchSourceIndex >= ss.begin && d.matchSourceIndex < ss.end;
    if (havePrior) {
      prior = d.matchSourceIndex;
      if (std::find(list.begin(), list.end(), prior) == list.end()) { list.push_back(prior); addedPrior = true; }
    }
    for (std::uint32_t j : list) if (gate(j)) gated.push_back(j);
    // Empty post-prior list: the flagged unverified fallback is order[0] (nearest fitted exposure); it
    // never creates a match or enables direct. `mixed` is the distinct case where that fallback's
    // fitted exposure sits within .025 of a MEASURED cut bounding this Target shot (first incoming
    // frame c => edge c-.5). Clip terminals and non-finite barriers are not cuts.
    d.mixed = false;
    if (exposureOk && gated.empty() && !order.empty()) {
      const double e = expos[order[0]];
      const std::size_t tsIdx = d.targetShot;
      if (ts.begin > 0 && T.shots20.cutBefore[tsIdx] && std::fabs(e - (static_cast<double>(ts.begin) - 0.5)) <= 0.025) d.mixed = true;
      if (tsIdx + 1 < T.shots20.spans.size() && T.shots20.cutBefore[tsIdx + 1] &&
          std::fabs(e - (static_cast<double>(ts.end) - 0.5)) <= 0.025)
        d.mixed = true;
    }
    if (!exposureOk && havePrior) gated.push_back(prior);  // no exposure evidence: only the measured match
    d.donors.reserve(kMaxDonors);  // reserved by donorHold (4 per Target)
    donorHold.observe(capBytes(d.donors));
    if (gated.empty() && !order.empty()) {
      d.fallbackDonor = true;
      d.donors.push_back(make(order[0], DonorOrigin::NearestExposureFallback));
    } else {
      for (std::uint32_t j : gated) {
        const bool isPriorAdded = addedPrior && j == prior;
        d.donors.push_back(make(j, isPriorAdded ? DonorOrigin::PriorMatch : DonorOrigin::NearestExposure));
      }
    }
  }

  // Safe unresolved donors: fine-error minimum in the known-donor bracket ------------------------------------
  {
    std::vector<std::int64_t> prevD(nt, -1), nextD(nt, -1);
    p6Hold.observe(capBytes(prevD) + capBytes(nextD));
    std::int64_t last = -1;
    for (std::size_t i = 0; i < nt; ++i) {
      if (res.decisions[i].status == MatchStatus::Matched) last = res.decisions[i].matchSourceIndex;
      prevD[i] = last;
    }
    last = -1;
    for (std::size_t i = nt; i-- > 0;) {
      if (res.decisions[i].status == MatchStatus::Matched) last = res.decisions[i].matchSourceIndex;
      nextD[i] = last;
    }
    auto wants = [&](std::size_t i) {
      const TargetDecision& d = res.decisions[i];
      return (d.status == MatchStatus::Unresolved || d.status == MatchStatus::FineCheckRejected) && d.hasSourceShot;
    };
    std::size_t i = 0;
    while (i < nt) {
      if (!wants(i)) { ++i; continue; }
      std::size_t e = i + 1;
      while (e < nt && wants(e) && res.decisions[e].targetShot == res.decisions[i].targetShot &&
             prevD[e] == prevD[i] && nextD[e] == nextD[i])
        ++e;
      r.check();
      const ShotSpan ss = S.shots20.spans[res.decisions[i].sourceShot];
      std::int64_t blo = prevD[i] >= 0 ? prevD[i] : ss.begin;
      std::int64_t bhi = nextD[i] >= 0 ? nextD[i] : static_cast<std::int64_t>(ss.end) - 1;
      blo = std::max<std::int64_t>(blo, ss.begin);
      bhi = std::min<std::int64_t>(bhi, static_cast<std::int64_t>(ss.end) - 1);
      if (blo <= bhi) {
        // 2 x 7 retained bands + 1 in-flight build (a slot's old band outlives the build of its replacement)
        Hold th(r.led, checkedMul(2 * kFineWindow + 1, kBandBytes));
        std::vector<BandPtr> tb(kFineWindow), sbv(kFineWindow);
        for (std::size_t r0 = i; r0 < e; r0 += kFineWindow) {
          const std::size_t rn = std::min(kFineWindow, e - r0);
          for (std::size_t a = 0; a < rn; ++a) tb[a] = wrapBand(r.led, fineBand(r, tp, r0 + a, ctr.safeDonorBandBuilds));
          std::vector<double> bestErr(rn, 1e300);
          std::vector<std::int64_t> bestJ(rn, -1);
          for (std::int64_t c0 = blo; c0 <= bhi; c0 += static_cast<std::int64_t>(kFineWindow)) {
            const std::size_t cn = static_cast<std::size_t>(std::min<std::int64_t>(static_cast<std::int64_t>(kFineWindow), bhi - c0 + 1));
            std::vector<std::uint8_t> skip(cn, 0);
            for (std::size_t b = 0; b < cn; ++b) {
              if (S.bad(static_cast<std::size_t>(c0) + b)) { skip[b] = 1; continue; }
              sbv[b] = wrapBand(r.led, fineBand(r, sp, static_cast<std::size_t>(c0) + b, ctr.safeDonorBandBuilds));
            }
            for (std::size_t a = 0; a < rn; ++a)
              for (std::size_t b = 0; b < cn; ++b) {
                if (skip[b]) continue;
                const double e2 = meanAbsDiff(*tb[a], *sbv[b]);
                ++ctr.safeDonorComparisons;
                if (e2 < bestErr[a]) { bestErr[a] = e2; bestJ[a] = c0 + static_cast<std::int64_t>(b); }
              }
            r.check();
          }
          for (std::size_t a = 0; a < rn; ++a) {
            if (bestJ[a] < 0) continue;
            TargetDecision& d = res.decisions[r0 + a];
            d.hasSafeDonor = true;
            d.safeDonorIndex = static_cast<std::uint32_t>(bestJ[a]);
            d.safeDonorFrame = sp.frames[static_cast<std::size_t>(bestJ[a])].frame;
            d.safeDonorFineError = bestErr[a];
          }
        }
      }
      i = e;
    }
  }
}

}  // namespace

CorrespondenceResult analyzeCorrespondence(const ProxySequence& target, const ProxySequence& source,
                                           const AnalysisOptions& options) {
  CorrespondenceResult res;
  AnalysisCounters ctr;
  Ledger led;
  Run run{options, ctr, led};
  std::string bad = validate(target, "target");
  if (bad.empty()) bad = validate(source, "source");
  if (!bad.empty()) {
    res.status = CorrespondenceResult::Status::InvalidInput;
    res.message = bad;
    return res;
  }
  try {
    initializeProxyBackend();
    runAnalysis(run, target, source, res);
    run.check();  // cancellation before any result is returned
    // Observed live high water is a measurement and must fit the declared bound; a breach is a FAIL.
    if (led.opeak > res.residentBoundBytes || led.peak > res.residentBoundBytes)
      throw std::runtime_error("accounting: observed engine allocation peak exceeds the declared resident bound");
    res.status = CorrespondenceResult::Status::Ok;
  } catch (const Cancelled&) {
    res = CorrespondenceResult{};
    res.status = CorrespondenceResult::Status::Cancelled;
    res.message = "cancelled";
  } catch (const std::exception& e) {
    res = CorrespondenceResult{};
    res.status = CorrespondenceResult::Status::Failed;
    res.message = e.what();
  } catch (...) {  // reader/progress/cancel callbacks may throw anything
    res = CorrespondenceResult{};
    res.status = CorrespondenceResult::Status::Failed;
    res.message = "analysis: non-standard exception from a caller callback";
  }
  ctr.peakEngineBytes = led.peak;
  ctr.peakObservedLiveBytes = led.opeak;
  res.counters = ctr;
  return res;
}

}  // namespace shiftloom::ma

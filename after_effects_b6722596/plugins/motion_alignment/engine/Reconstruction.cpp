// Generated-only reconstruction, per-option scoring and residuals (plan R6 sec. 4.2-4.4, 5.1, 6.2; T09 unit 2).
#include "engine/Decision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/video.hpp>

#include "engine/NativeInput.h"

namespace shiftloom::ma {
namespace {

constexpr std::size_t kQ = static_cast<std::size_t>(kProxyWidth) * kProxyHeight;
constexpr std::size_t kF = static_cast<std::size_t>(kFineWidth) * kFineHeight;

void holdAdd(ReconstructionCounters& c, std::uint64_t n) {
  c.currentBytes = checkedAdd(c.currentBytes, n);
  if (c.currentBytes > c.peakBytes) c.peakBytes = c.currentBytes;
}
void holdSub(ReconstructionCounters& c, std::uint64_t n) { c.currentBytes = n > c.currentBytes ? 0 : c.currentBytes - n; }

class Hold {
public:
  Hold(ReconstructionCounters& c, std::uint64_t n) : c_(c), n_(n) { holdAdd(c_, n_); }
  ~Hold() { holdSub(c_, n_); }
  Hold(const Hold&) = delete;
  Hold& operator=(const Hold&) = delete;

private:
  ReconstructionCounters& c_;
  std::uint64_t n_;
};

Digest hashFloats(const float* data, std::size_t count) {
  Sha256 sha;
  std::uint8_t b[4096];
  std::size_t i = 0;
  while (i < count) {
    const std::size_t n = std::min<std::size_t>(1024, count - i);
    for (std::size_t k = 0; k < n; ++k) {
      std::uint32_t v;
      std::memcpy(&v, &data[i + k], 4);
      b[4 * k] = static_cast<std::uint8_t>(v);
      b[4 * k + 1] = static_cast<std::uint8_t>(v >> 8);
      b[4 * k + 2] = static_cast<std::uint8_t>(v >> 16);
      b[4 * k + 3] = static_cast<std::uint8_t>(v >> 24);
    }
    sha.update(b, n * 4);
    i += n;
  }
  return sha.finish();
}

}  // namespace

// ---- native frames / geometry ------------------------------------------------------------------------

// ---- OsFile: one owned synchronous handle ------------------------------------------------------------

namespace {
constexpr std::uint64_t kIoSpan = 8ull << 20;
#if defined(_WIN32)
constexpr std::uint64_t kMaxFileOffset = std::numeric_limits<LONGLONG>::max();
#else
constexpr std::uint64_t kMaxFileOffset = std::numeric_limits<off_t>::max();
#endif
}

OsOpen OsFile::openRead(const std::filesystem::path& file) { return openRead(file, false); }
OsOpen OsFile::openReadPrivate(const std::filesystem::path& file) { return openRead(file, true); }
OsOpen OsFile::openWrite(const std::filesystem::path& file) { return openWrite(file, false); }
OsOpen OsFile::openWriteNew(const std::filesystem::path& file) { return openWrite(file, true); }

#if defined(_WIN32)
namespace {
inline HANDLE asHandle(std::intptr_t h) { return reinterpret_cast<HANDLE>(h); }
}  // namespace

OsFile::~OsFile() {
  if (h_ != -1) CloseHandle(asHandle(h_));
}

OsOpen OsFile::openRead(const std::filesystem::path& file, bool privateRead) {
  const DWORD sharing = privateRead ? FILE_SHARE_READ : (FILE_SHARE_READ | FILE_SHARE_WRITE);
  HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, sharing, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    err_ = static_cast<int>(GetLastError());
    if (err_ == ERROR_FILE_NOT_FOUND || err_ == ERROR_PATH_NOT_FOUND) return OsOpen::Absent;
    const DWORD attr = GetFileAttributesW(file.c_str());  // error path only: tell a directory from a permission failure
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return OsOpen::NotRegular;
    return OsOpen::Failed;
  }
  h_ = reinterpret_cast<std::intptr_t>(h);
  return OsOpen::Ok;
}

OsOpen OsFile::openWrite(const std::filesystem::path& file, bool exclusive) {
  HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, exclusive ? 0 : FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         exclusive ? CREATE_NEW : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    err_ = static_cast<int>(GetLastError());
    return (err_ == ERROR_FILE_NOT_FOUND || err_ == ERROR_PATH_NOT_FOUND) ? OsOpen::Absent : OsOpen::Failed;
  }
  h_ = reinterpret_cast<std::intptr_t>(h);
  return OsOpen::Ok;
}

OsXfer OsFile::readExactAt(std::uint64_t offset, void* dst, std::uint64_t bytes) {
  throwIfCancelled();
  if (offset > kMaxFileOffset || bytes > kMaxFileOffset - offset) {
    err_ = ERROR_ARITHMETIC_OVERFLOW;
    return OsXfer::Failed;
  }
  LARGE_INTEGER pos;
  pos.QuadPart = static_cast<LONGLONG>(offset);
  if (!SetFilePointerEx(asHandle(h_), pos, nullptr, FILE_BEGIN)) {
    err_ = static_cast<int>(GetLastError());
    return OsXfer::Failed;
  }
  return readExact(dst, bytes);
}

bool OsFile::queryRegular(bool& regular, std::uint64_t& size) {
  HANDLE h = asHandle(h_);
  SetLastError(NO_ERROR);  // GetLastError is meaningful only for FILE_TYPE_UNKNOWN, so clear any stale value first
  const DWORD type = GetFileType(h);
  if (type != FILE_TYPE_DISK) {
    if (type == FILE_TYPE_UNKNOWN && GetLastError() != NO_ERROR) {  // the query itself failed
      err_ = static_cast<int>(GetLastError());
      return false;
    }
    regular = false;  // character device, pipe, or unknown without an error: an identified nonregular object
    size = 0;
    return true;
  }
  BY_HANDLE_FILE_INFORMATION info;
  LARGE_INTEGER len;
  if (!GetFileInformationByHandle(h, &info) || !GetFileSizeEx(h, &len)) {
    err_ = static_cast<int>(GetLastError());
    return false;
  }
  regular = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
  size = static_cast<std::uint64_t>(len.QuadPart);
  return true;
}

OsXfer OsFile::readExact(void* dst, std::uint64_t bytes) {
  char* p = static_cast<char*>(dst);
  for (std::uint64_t at = 0; at < bytes;) {
    throwIfCancelled();
    const DWORD want = static_cast<DWORD>(std::min<std::uint64_t>(kIoSpan, bytes - at));
    DWORD got = 0;
    if (!ReadFile(asHandle(h_), p + at, want, &got, nullptr)) {
      err_ = static_cast<int>(GetLastError());
      return OsXfer::Failed;
    }
    if (got == 0) return OsXfer::Short;
    at += got;
  }
  return OsXfer::Ok;
}

OsXfer OsFile::writeExact(const void* src, std::uint64_t bytes) {
  const char* p = static_cast<const char*>(src);
  for (std::uint64_t at = 0; at < bytes;) {
    throwIfCancelled();
    const DWORD want = static_cast<DWORD>(std::min<std::uint64_t>(kIoSpan, bytes - at));
    DWORD put = 0;
    if (!WriteFile(asHandle(h_), p + at, want, &put, nullptr)) {
      err_ = static_cast<int>(GetLastError());
      return OsXfer::Failed;
    }
    if (put == 0) {
      err_ = static_cast<int>(ERROR_WRITE_FAULT);
      return OsXfer::Failed;
    }
    at += put;
  }
  return OsXfer::Ok;
}

bool OsFile::close() {
  HANDLE h = asHandle(h_);
  h_ = -1;
  if (h == INVALID_HANDLE_VALUE || reinterpret_cast<std::intptr_t>(h) == -1) return true;
  if (!CloseHandle(h)) {
    err_ = static_cast<int>(GetLastError());
    return false;
  }
  return true;
}
#else
OsFile::~OsFile() {
  if (h_ != -1) {
    const int saved = errno;
    ::close(static_cast<int>(h_));  // unwind cleanup: the primary error wins, never retried
    errno = saved;
  }
}

OsOpen OsFile::openRead(const std::filesystem::path& file, bool privateRead) {
  // O_NONBLOCK prevents a writer-less FIFO from blocking the type check.
  const int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY | (privateRead ? O_NOFOLLOW : 0);
  for (;;) {
    const int fd = ::open(file.c_str(), flags);
    if (fd >= 0) {
      h_ = fd;
      return OsOpen::Ok;
    }
    err_ = errno;
    if (err_ == EINTR) {
      throwIfCancelled();
      continue;
    }
    return (err_ == ENOENT || err_ == ENOTDIR) ? OsOpen::Absent : OsOpen::Failed;
  }
}

OsOpen OsFile::openWrite(const std::filesystem::path& file, bool exclusive) {
  const int flags = O_WRONLY | O_CREAT | O_CLOEXEC | (exclusive ? O_EXCL : O_TRUNC);
  const mode_t mode = exclusive ? 0600 : 0666;
  for (;;) {
    const int fd = ::open(file.c_str(), flags, mode);
    if (fd >= 0) {
      h_ = fd;
      return OsOpen::Ok;
    }
    err_ = errno;
    if (err_ == EINTR) {
      throwIfCancelled();
      continue;
    }
    return (err_ == ENOENT || err_ == ENOTDIR) ? OsOpen::Absent : OsOpen::Failed;
  }
}

OsXfer OsFile::readExactAt(std::uint64_t offset, void* dst, std::uint64_t bytes) {
  if (offset > kMaxFileOffset || bytes > kMaxFileOffset - offset) {
    err_ = EOVERFLOW;
    return OsXfer::Failed;
  }
  char* p = static_cast<char*>(dst);
  for (std::uint64_t at = 0; at < bytes;) {
    throwIfCancelled();
    const std::size_t want = static_cast<std::size_t>(std::min(kIoSpan, bytes - at));
    const ssize_t got = ::pread(static_cast<int>(h_), p + at, want, static_cast<off_t>(offset + at));
    if (got > 0) {
      at += static_cast<std::uint64_t>(got);
    } else if (got == 0) {
      return OsXfer::Short;
    } else {
      err_ = errno;
      if (err_ == EINTR) continue;
      return OsXfer::Failed;
    }
  }
  return OsXfer::Ok;
}

bool OsFile::queryRegular(bool& regular, std::uint64_t& size) {
  struct stat st;
  if (::fstat(static_cast<int>(h_), &st) != 0) {
    err_ = errno;
    return false;
  }
  regular = S_ISREG(st.st_mode);
  size = static_cast<std::uint64_t>(st.st_size);
  return true;
}

OsXfer OsFile::readExact(void* dst, std::uint64_t bytes) {
  char* p = static_cast<char*>(dst);
  for (std::uint64_t at = 0; at < bytes;) {
    throwIfCancelled();
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(kIoSpan, bytes - at));
    const ssize_t got = ::read(static_cast<int>(h_), p + at, want);
    if (got > 0) {
      at += static_cast<std::uint64_t>(got);
    } else if (got == 0) {
      return OsXfer::Short;
    } else {
      err_ = errno;
      if (err_ == EINTR) continue;  // cancellation is observed at the top of the loop
      return OsXfer::Failed;
    }
  }
  return OsXfer::Ok;
}

OsXfer OsFile::writeExact(const void* src, std::uint64_t bytes) {
  const char* p = static_cast<const char*>(src);
  for (std::uint64_t at = 0; at < bytes;) {
    throwIfCancelled();
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(kIoSpan, bytes - at));
    const ssize_t put = ::write(static_cast<int>(h_), p + at, want);
    if (put > 0) {
      at += static_cast<std::uint64_t>(put);
    } else if (put == 0) {
      err_ = EIO;  // zero progress
      return OsXfer::Failed;
    } else {
      err_ = errno;
      if (err_ == EINTR) continue;
      return OsXfer::Failed;
    }
  }
  return OsXfer::Ok;
}

bool OsFile::close() {
  const int fd = static_cast<int>(h_);
  h_ = -1;
  if (fd < 0) return true;
  if (::close(fd) != 0) {  // never retried, even on EINTR
    err_ = errno;
    return false;
  }
  return true;
}
#endif

void loadNativeFrameInPlace(const std::filesystem::path& file, const FrameMeta& meta, NativeFrameBuffer& out,
                            const Digest* expectedRawSha) {
  const std::int64_t fx = meta.format[0], fy = meta.format[1], w = meta.format[2], h = meta.format[3];
  if (w <= 0 || h <= 0) throw GeometryError("native frame: non-positive format");
  const std::uint64_t floats = checkedMul(checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h)), 4);
  if (out.rgba.size() != floats) throw std::runtime_error("native frame: destination is not the admitted size");
  const std::uint64_t bytes = checkedMul(floats, 4);
  if (bytes != nativeFrameBytes(w, h)) throw std::runtime_error("native frame: size arithmetic mismatch");
  {
    const std::uint16_t one = 1;
    std::uint8_t first;
    std::memcpy(&first, &one, 1);
    if (first != 1) throw std::runtime_error("native frame: big-endian hosts are not supported");
  }
  char* dst = reinterpret_cast<char*>(out.rgba.data());
  {
    // Open first; type and size come from the opened handle (no separate path preflight).
    OsFile f;
    switch (f.openRead(file)) {
      case OsOpen::Ok: break;
      case OsOpen::Absent:
        if (expectedRawSha) throw std::runtime_error("cannot open file for hashing: " + file.u8string());
        throw std::runtime_error("native frame is not a regular file: " + file.u8string());
      case OsOpen::NotRegular: throw std::runtime_error("native frame is not a regular file: " + file.u8string());
      case OsOpen::Failed: throw std::runtime_error("cannot open native frame: " + file.u8string());
    }
    bool regular = false;
    std::uint64_t actual = 0;
    if (!f.queryRegular(regular, actual)) throw std::runtime_error("cannot stat native frame: " + file.u8string());
    if (!regular) throw std::runtime_error("native frame is not a regular file: " + file.u8string());
    if (actual != bytes) {
      if (expectedRawSha) throw std::runtime_error("stored hash mismatch for native frame " + file.u8string());
      throw std::runtime_error("native frame has wrong length: " + file.u8string());
    }
    out.meta = meta;
    if (f.readExact(dst, bytes) != OsXfer::Ok) throw std::runtime_error("truncated native frame: " + file.u8string());
    if (!f.close()) throw std::runtime_error("cannot open native frame: " + file.u8string());
  }
  if (expectedRawSha) {  // first use: whole-file SHA over the raw destination bytes, BEFORE canonicalisation
    Sha256 sha;
    for (std::uint64_t at = 0; at < bytes; at += kIoSpan) {
      throwIfCancelled();
      sha.update(dst + at, static_cast<std::size_t>(std::min<std::uint64_t>(kIoSpan, bytes - at)));
    }
    if (sha.finish() != *expectedRawSha) throw std::runtime_error("stored hash mismatch for native frame " + file.u8string());
  }
  // Canonicalise in place: +0 outside bbox ∩ format; the unused A lane of RGB frames is +0.
  const std::int64_t l = std::max(meta.bbox[0], fx), b = std::max(meta.bbox[1], fy);
  const std::int64_t r = std::min(meta.bbox[2], fx + w), t = std::min(meta.bbox[3], fy + h);
  const bool absentAlpha = meta.channels == "RGB";
  const bool empty = l >= r || b >= t;
  float* base = out.rgba.data();
  const std::size_t stride = static_cast<std::size_t>(w) * 4;
  for (std::int64_t row = 0; row < h; ++row) {
    float* rp = base + static_cast<std::size_t>(row) * stride;
    const std::int64_t y = fy + row;
    if (empty || y < b || y >= t) {
      std::memset(rp, 0, stride * sizeof(float));
      continue;
    }
    const std::size_t cl = static_cast<std::size_t>(l - fx), cr = static_cast<std::size_t>(r - fx);
    std::memset(rp, 0, cl * 4 * sizeof(float));
    std::memset(rp + cr * 4, 0, (static_cast<std::size_t>(w) - cr) * 4 * sizeof(float));
    if (absentAlpha)
      for (std::size_t c = cl; c < cr; ++c) rp[4 * c + 3] = 0.0f;
  }
}

// Compatibility entry point: sizes the destination, then fills it in place (no loader-owned frame-sized buffer, no raw-hash check).
void loadNativeFrame(const std::filesystem::path& file, const FrameMeta& meta, NativeFrameBuffer& out) {
  const std::int64_t w = meta.format[2], h = meta.format[3];
  if (w <= 0 || h <= 0) throw GeometryError("native frame: non-positive format");
  const std::uint64_t floats = checkedMul(checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h)), 4);
  out.rgba.assign(static_cast<std::size_t>(floats), 0.0f);
  loadNativeFrameInPlace(file, meta, out, nullptr);
}

SamplingGeometry makeGeometry(const FrameMeta& target, const FrameMeta& source) {
  SamplingGeometry g;
  g.tx = target.format[0]; g.ty = target.format[1]; g.tw = target.format[2]; g.th = target.format[3];
  g.sx = source.format[0]; g.sy = source.format[1]; g.sw = source.format[2]; g.sh = source.format[3];
  if (g.tw <= 0 || g.th <= 0 || g.sw <= 0 || g.sh <= 0) throw GeometryError("geometry: non-positive format extent");
  const std::int64_t lim = std::numeric_limits<int>::max() / 4;
  if (g.tw > lim || g.th > lim || g.sw > lim || g.sh > lim) throw GeometryError("geometry: extent exceeds supported range");
  if (target.par.num <= 0 || target.par.den <= 0 || source.par.num <= 0 || source.par.den <= 0)
    throw GeometryError("geometry: non-positive pixel aspect");
  try {
    // (Sw*PARx_S)/(Sh*PARy_S) == (Tw*PARx_T)/(Th*PARy_T), cross-multiplied with checked arithmetic.
    auto u = [](std::int64_t v) { return static_cast<std::uint64_t>(v); };
    const std::uint64_t lhs = checkedMul(checkedMul(u(g.sw), u(source.par.num)), checkedMul(u(g.th), u(target.par.den)));
    const std::uint64_t rhs = checkedMul(checkedMul(u(g.tw), u(target.par.num)), checkedMul(u(g.sh), u(source.par.den)));
    if (lhs != rhs) throw GeometryError("geometry: display aspect ratios differ");
  } catch (const GeometryError&) {
    throw;
  } catch (const std::runtime_error&) {
    throw GeometryError("geometry: aspect arithmetic overflow");
  }
  return g;
}

// ---- fields -------------------------------------------------------------------------------------------

Digest fieldDigest(const float* field) { return hashFloats(field, kFieldFloats); }

// Product path: the single owning field. `field` MUST be empty on entry (an empty output Mat is what keeps OpenCV out of
// initial-flow mode); calc() allocates the 8Q CV_32FC2 result which the caller owns, admitted and counted BEFORE this call.
// On any failure `field` is released before the exception leaves.
static void computeDisFieldMat(const std::uint8_t* targetQ8, const std::uint8_t* donorQ8, cv::Mat& field) {
  if (!targetQ8 || !donorQ8) throw std::runtime_error("DIS: missing input");
  if (!field.empty()) throw std::runtime_error("DIS: output Mat must be empty (no initial flow)");
  try {
    applyLegacyThreadPolicy();
    cv::Mat t(kProxyHeight, kProxyWidth, CV_8UC1, const_cast<std::uint8_t*>(targetQ8));
    cv::Mat d(kProxyHeight, kProxyWidth, CV_8UC1, const_cast<std::uint8_t*>(donorQ8));
    cv::Ptr<cv::DISOpticalFlow> dis = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_MEDIUM);
    dis->calc(t, d, field);
    if (field.empty() || field.rows != kProxyHeight || field.cols != kProxyWidth || field.type() != CV_32FC2 || !field.isContinuous())
      throw std::runtime_error("DIS: unexpected output");
    const float* src = field.ptr<float>();
    for (std::size_t k = 0; k < kFieldFloats; ++k)
      if (!std::isfinite(src[k])) throw std::runtime_error("DIS: non-finite flow");
  } catch (...) {
    field.release();
    throw;
  }
}

// Wrapper (no product caller; see Decision.h for the contract): the caller admits 16Q (its own field + one transient Mat).
void computeDisField(const std::uint8_t* targetQ8, const std::uint8_t* donorQ8, float* field) {
  if (!targetQ8 || !donorQ8 || !field) throw std::runtime_error("DIS: missing input");
  applyLegacyThreadPolicy();
  cv::Mat t(kProxyHeight, kProxyWidth, CV_8UC1, const_cast<std::uint8_t*>(targetQ8));
  cv::Mat d(kProxyHeight, kProxyWidth, CV_8UC1, const_cast<std::uint8_t*>(donorQ8));
  // P-a: the output Mat MUST be empty. A same-size CV_32FC2 destination enables OpenCV's initial-flow mode
  // (use_input_flow) whatever its contents, so the caller's `field` is never passed to calc(). `flow` is library-owned
  // (C_cv class, ~8Q transient, released at scope exit); the verified result is then copied into the caller-owned field.
  cv::Mat flow;
  cv::Ptr<cv::DISOpticalFlow> dis = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_MEDIUM);
  dis->calc(t, d, flow);
  if (flow.empty() || flow.rows != kProxyHeight || flow.cols != kProxyWidth || flow.type() != CV_32FC2 || !flow.isContinuous())
    throw std::runtime_error("DIS: unexpected output");
  const float* src = reinterpret_cast<const float*>(flow.data);
  for (std::size_t k = 0; k < kFieldFloats; ++k)
    if (!std::isfinite(src[k])) throw std::runtime_error("DIS: non-finite flow");
  std::memcpy(field, src, kFieldFloats * sizeof(float));
}

void buildQ8FromNative(const NativeFrameBuffer& frame, std::uint8_t* q8, bool& nonFinite) {
  const std::int64_t w = frame.meta.format[2], h = frame.meta.format[3];
  if (w <= 0 || h <= 0 || frame.rgba.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4)
    throw GeometryError("Q8: native buffer does not match its format");
  nonFinite = false;
  std::vector<float> luma(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
  const float* p = frame.rgba.data();
  for (std::size_t k = 0; k < luma.size(); ++k) {
    const float r = p[4 * k], g = p[4 * k + 1], b = p[4 * k + 2];
    float y = lumaYf(r, g, b);
    if (!(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(y))) { nonFinite = true; y = 0.0f; }
    luma[k] = y;
  }
  std::vector<float> small(kQ);
  cv::Mat src(static_cast<int>(h), static_cast<int>(w), CV_32F, luma.data());
  cv::Mat dst(kProxyHeight, kProxyWidth, CV_32F, small.data());
  cv::resize(src, dst, dst.size(), 0.0, 0.0, cv::INTER_AREA);
  for (std::size_t k = 0; k < kQ; ++k) q8[k] = quantizeYf(small[k]);
}

std::uint64_t renderScratchBound(OptionKind kind, const SamplingGeometry& g) {
  const std::uint64_t S = checkedMul(static_cast<std::uint64_t>(g.sw), static_cast<std::uint64_t>(g.sh));
  const std::uint64_t T = checkedMul(static_cast<std::uint64_t>(g.tw), static_cast<std::uint64_t>(g.th));
  const std::uint64_t Tw = static_cast<std::uint64_t>(g.tw);
  switch (kind) {
    case OptionKind::Direct:
      return checkedAdd(checkedAdd(checkedMul(16, S), checkedMul(16, T)), checkedMul(8, Tw));
    case OptionKind::SingleWarp:
      return checkedAdd(checkedAdd(checkedMul(20, S), checkedMul(44, T)), checkedMul(10, kQ));
    case OptionKind::DoubleWarp:
      return checkedAdd(checkedAdd(checkedMul(36, S), checkedMul(68, T)), checkedMul(19, kQ));
  }
  return 0;
}

// ---- sampler ----------------------------------------------------------------------------------------------

void sampleDonorRegion(const SamplingGeometry& g, const NativeFrameBuffer& donor, const float* field,
                       const Region& region, float* out, ReconstructionCounters& counters) {
  if (region.l >= region.r || region.b >= region.t || region.l < g.tx || region.r > g.tx + g.tw ||
      region.b < g.ty || region.t > g.ty + g.th)
    throw GeometryError("sampler: region outside the Target format");
  if (donor.meta.format[0] != g.sx || donor.meta.format[1] != g.sy || donor.meta.format[2] != g.sw ||
      donor.meta.format[3] != g.sh ||
      donor.rgba.size() != static_cast<std::size_t>(g.sw) * static_cast<std::size_t>(g.sh) * 4)
    throw GeometryError("sampler: donor buffer does not match the Source format");
  const std::size_t rw = static_cast<std::size_t>(region.r - region.l);
  if (!field && g.sw == g.tw && g.sh == g.th) {
    // Direct, equal native extents, no displacement: the mapping is the integer translation d - O_S = x - O_T, so the
    // canonical definition is a native bit copy (R6 4.2 identity, Q3). No interpolation: -0, HDR, NaN payload bits and
    // neighbouring pixels cannot alter a requested sample. Rows stay bottom-to-top; the buffer is already packed RGBA32F.
    const std::size_t stride = static_cast<std::size_t>(g.sw) * 4;
    const std::size_t col = static_cast<std::size_t>(region.l - g.tx) * 4;
    for (std::int64_t y = region.b; y < region.t; ++y) {
      throwIfCancelled();
      const float* from = donor.rgba.data() + static_cast<std::size_t>(y - g.ty) * stride + col;
      std::memcpy(out + static_cast<std::size_t>(y - region.b) * rw * 4, from, rw * 4 * sizeof(float));
      ++counters.rowRemaps;
    }
    return;
  }
  cv::Mat src(static_cast<int>(g.sh), static_cast<int>(g.sw), CV_32FC4, const_cast<float*>(donor.rgba.data()));
  Hold hold(counters, checkedMul(static_cast<std::uint64_t>(rw), 8));
  std::vector<float> row(rw * 2);
  const double tw = static_cast<double>(g.tw), th = static_cast<double>(g.th);
  const double sw = static_cast<double>(g.sw), sh = static_cast<double>(g.sh);
  const int fw = kProxyWidth, fh = kProxyHeight;
  for (std::int64_t y = region.b; y < region.t; ++y) {
    throwIfCancelled();
    const double gy = static_cast<double>(y - g.ty) + 0.5;
    for (std::size_t i = 0; i < rw; ++i) {
      const double gx = static_cast<double>(region.l + static_cast<std::int64_t>(i) - g.tx) + 0.5;
      double fx = 0.0, fy = 0.0;
      if (field) {
        const double qx = gx * 640.0 / tw - 0.5, qy = gy * 360.0 / th - 0.5;
        const double fl_x = std::floor(qx), fl_y = std::floor(qy);
        const double ax = qx - fl_x, ay = qy - fl_y;
        auto cl = [](double v, int hi) { return static_cast<int>(std::min<double>(std::max<double>(v, 0.0), hi - 1)); };
        const int x0 = cl(fl_x, fw), x1 = cl(fl_x + 1.0, fw), y0 = cl(fl_y, fh), y1 = cl(fl_y + 1.0, fh);
        const float* p00 = field + (static_cast<std::size_t>(y0) * fw + x0) * 2;
        const float* p10 = field + (static_cast<std::size_t>(y0) * fw + x1) * 2;
        const float* p01 = field + (static_cast<std::size_t>(y1) * fw + x0) * 2;
        const float* p11 = field + (static_cast<std::size_t>(y1) * fw + x1) * 2;
        fx = (1.0 - ay) * ((1.0 - ax) * p00[0] + ax * p10[0]) + ay * ((1.0 - ax) * p01[0] + ax * p11[0]);
        fy = (1.0 - ay) * ((1.0 - ax) * p00[1] + ax * p10[1]) + ay * ((1.0 - ax) * p01[1] + ax * p11[1]);
      }
      const double gpx = gx + fx * tw / 640.0;
      const double gpy = gy + fy * th / 360.0;
      // d - O_S in native Source buffer coordinates (the origin cancels).
      row[2 * i] = static_cast<float>(gpx * sw / tw - 0.5);
      row[2 * i + 1] = static_cast<float>(gpy * sh / th - 0.5);
    }
    cv::Mat map(1, static_cast<int>(rw), CV_32FC2, row.data());
    cv::Mat dst(1, static_cast<int>(rw), CV_32FC4, out + static_cast<std::size_t>(y - region.b) * rw * 4);
    cv::remap(src, dst, map, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_REFLECT_101);
    ++counters.rowRemaps;
  }
}

RenderDecisionResult renderDecision(const RenderDecisionInput& in, float* out, ReconstructionCounters& counters) {
  RenderDecisionResult res;
  if (!in.targetMeta || !out) throw std::runtime_error("render: missing target metadata or output");
  const unsigned nd = in.kind == OptionKind::DoubleWarp ? 2u : 1u;
  for (unsigned k = 0; k < nd; ++k)
    if (!in.donors[k].frame) throw std::runtime_error("render: missing donor frame");
  // Q6: the output channel set follows the Source. Only "RGB"/"RGBA" exist and donors must agree before any blend.
  res.channels = in.donors[0].frame->meta.channels;
  if (res.channels != "RGB" && res.channels != "RGBA") throw std::runtime_error("render: unsupported donor channel set '" + res.channels + "'");
  for (unsigned k = 1; k < nd; ++k)
    if (in.donors[k].frame->meta.channels != res.channels) throw std::runtime_error("render: mixed RGB/RGBA donors cannot be blended");
  if (in.kind == OptionKind::DoubleWarp && !(std::isfinite(in.u) && in.u >= 0.0f && in.u <= 1.0f))
    throw std::runtime_error("render: u must be finite in [0,1]");
  applyLegacyThreadPolicy();
  SamplingGeometry geo[2];
  for (unsigned k = 0; k < nd; ++k) geo[k] = makeGeometry(*in.targetMeta, in.donors[k].frame->meta);

  cv::Mat owned[2];  // single owning field storage per donor (empty Mat for DIS, preallocated for an injected field)
  const float* fld[2] = {nullptr, nullptr};
  // RAII release constructed BEFORE any admission so every throw (non-finite injected field, DIS failure, missing Q,
  // cancellation) debits exactly what was admitted so far.
  struct Release {
    ReconstructionCounters& c;
    std::uint64_t n;
    ~Release() { holdSub(c, n); }
  } release{counters, 0};
  if (in.kind != OptionKind::Direct) {
    for (unsigned k = 0; k < nd; ++k) {
      res.fields[k].sourceIndex = in.donors[k].sourceIndex;
      res.fields[k].bytes = kFieldFloats * sizeof(float);
      if (in.donors[k].field) {
        fld[k] = in.donors[k].field;
        continue;
      }
      holdAdd(counters, kFieldFloats * sizeof(float));  // admitted (counted) before the allocation
      release.n += kFieldFloats * sizeof(float);
      if (in.injector && *in.injector) {
        owned[k].create(kProxyHeight, kProxyWidth, CV_32FC2);
        (*in.injector)(in.targetIndex, in.donors[k].sourceIndex, owned[k].ptr<float>());
        for (std::size_t q = 0; q < kFieldFloats; ++q)
          if (!std::isfinite(owned[k].ptr<float>()[q])) throw std::runtime_error("render: injected field is non-finite");
        res.fields[k].injected = true;
        ++counters.fieldsInjected;
      } else {
        if (!in.targetQ8 || !in.donors[k].q8) throw std::runtime_error("render: DIS needs target and donor Q8 planes");
        computeDisFieldMat(in.targetQ8, in.donors[k].q8, owned[k]);
        ++counters.disCalls;
      }
      counters.fieldBytes += kFieldFloats * sizeof(float);
      res.fields[k].digest = fieldDigest(owned[k].ptr<float>());
      fld[k] = owned[k].ptr<float>();
    }
    res.fieldCount = nd;
  }
  const std::size_t pixels = static_cast<std::size_t>(in.region.r - in.region.l) * static_cast<std::size_t>(in.region.t - in.region.b);
  if (in.kind == OptionKind::Direct) {
    sampleDonorRegion(geo[0], *in.donors[0].frame, nullptr, in.region, out, counters);
    ++counters.rendersDirect;
  } else if (in.kind == OptionKind::SingleWarp) {
    sampleDonorRegion(geo[0], *in.donors[0].frame, fld[0], in.region, out, counters);
    ++counters.rendersSingleWarp;
  } else {
    Hold hold(counters, checkedMul(static_cast<std::uint64_t>(pixels), 16));
    std::vector<float> tmp(pixels * 4);
    sampleDonorRegion(geo[0], *in.donors[0].frame, fld[0], in.region, out, counters);
    sampleDonorRegion(geo[1], *in.donors[1].frame, fld[1], in.region, tmp.data(), counters);
    const float u = in.u, w0 = 1.0f - in.u;
    for (std::size_t k = 0; k < pixels * 4; ++k) out[k] = w0 * out[k] + u * tmp[k];
    ++counters.rendersDoubleWarp;
  }
  if (res.channels == "RGB") {
    // Absent alpha: the packed A lane of the caller-owned output is defined +0 whatever the (possibly caller-supplied,
    // unpadded) donor A lanes were; the RGB lanes are independent of A in every sampler path.
    for (std::size_t k = 0; k < pixels; ++k) out[4 * k + 3] = 0.0f;
  }
  if (in.wantOutputDigest) {
    if (res.channels == "RGBA") {
      res.outputDigest = hashFloats(out, pixels * 4);  // unchanged domain: all four lanes as stored
    } else {
      // RGB domain: fixed prefix + the RGB lanes only (A omitted), so presence is distinct from an RGBA digest.
      Sha256 sha;
      static const char kPrefix[] = "ma-output-rgb-noalpha-1";
      sha.update(kPrefix, sizeof kPrefix);
      std::uint8_t b[3 * 4 * 1024];
      for (std::size_t at = 0; at < pixels; at += 1024) {
        const std::size_t n = std::min<std::size_t>(1024, pixels - at);
        for (std::size_t q = 0; q < n; ++q)
          for (int c = 0; c < 3; ++c) {
            std::uint32_t v;
            std::memcpy(&v, &out[4 * (at + q) + c], 4);
            b[12 * q + 4 * c + 0] = static_cast<std::uint8_t>(v);
            b[12 * q + 4 * c + 1] = static_cast<std::uint8_t>(v >> 8);
            b[12 * q + 4 * c + 2] = static_cast<std::uint8_t>(v >> 16);
            b[12 * q + 4 * c + 3] = static_cast<std::uint8_t>(v >> 24);
          }
        sha.update(b, n * 12);
      }
      res.outputDigest = sha.finish();
    }
  }
  return res;
}

// ---- candidate engine ----------------------------------------------------------------------------------------

namespace {

struct OptionSpec {
  OptionKind kind = OptionKind::Direct;
  unsigned n = 1;
  std::uint32_t donor[2] = {0, 0};
  float u = 0.0f;
  bool safe = false;
  bool accDirect = false;
};

struct RenderedOption {
  std::filesystem::path path;
  std::uint64_t bytes = 0;
  Digest digest{};
  FieldEvidence fields[2];
  bool owned = false;

  RenderedOption() = default;
  RenderedOption(const RenderedOption&) = delete;
  RenderedOption& operator=(const RenderedOption&) = delete;
  ~RenderedOption() {
    if (owned) {
      std::error_code ec;
      std::filesystem::remove(path, ec);
    }
  }

  void remove() {
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (ec) throw std::runtime_error("cannot remove render spool: " + path.u8string());
    owned = false;
  }
};

struct FineArena {
  float wL[kF], wR[kF], featT[kF], lumaO[kF], lumaA[kF], lumaB[kF];
  float scratch[3 * kF];  // t1, t2 and t3 in one span for U4
  float tCur[kF], tPrev[kF], tNext[kF];
};
constexpr std::uint64_t kArenaBytes = 12ull * kF * 4;
static_assert(sizeof(FineArena) == kArenaBytes);

inline void gauss(const float* src, float* dst, double sigma) {
  cv::Mat s(kFineHeight, kFineWidth, CV_32F, const_cast<float*>(src)), d(kFineHeight, kFineWidth, CV_32F, dst);
  cv::GaussianBlur(s, d, cv::Size(0, 0), sigma);
}

// r0/c0 are TOP-DOWN lattice offsets ([r0::2, c0::2] of the decoded top-down image); planes are stored bottom-up,
// so the first stored row on the lattice is (H-1-r0) mod 2 (top-down row t = H-1-r). Columns are unchanged.
double weightedMean(const float* val, const float* w, std::size_t r0, std::size_t c0) {
  double num = 0.0, den = 0.0;
  const std::size_t rs = (static_cast<std::size_t>(kFineHeight) - 1 - r0) % 2;
  for (std::size_t r = rs; r < static_cast<std::size_t>(kFineHeight); r += 2)
    for (std::size_t c = c0; c < static_cast<std::size_t>(kFineWidth); c += 2) {
      const std::size_t k = r * kFineWidth + c;
      num += static_cast<double>(w[k]) * static_cast<double>(val[k]);
      den += static_cast<double>(w[k]);
    }
  return num / den;
}

}  // namespace

TemporalReduction reduceTemporal(EdgeState prevState, double prev, EdgeState nextState, double next) {
  TemporalReduction r;
  if (prevState == EdgeState::ShotBoundary && nextState == EdgeState::ShotBoundary) {
    r.status = TemporalReduction::Status::NotApplicable;
    return r;
  }
  const bool pOk = prevState == EdgeState::Measured && std::isfinite(prev);
  const bool nOk = nextState == EdgeState::Measured && std::isfinite(next);
  const bool pB = prevState == EdgeState::ShotBoundary, nB = nextState == EdgeState::ShotBoundary;
  if (pOk && nOk) {
    r.m = (static_cast<double>(prev) + static_cast<double>(next)) / 2.0;
    r.status = TemporalReduction::Status::Valid;
  } else if (pOk && nB) {
    r.m = prev;
    r.status = TemporalReduction::Status::Valid;
  } else if (nOk && pB) {
    r.m = next;
    r.status = TemporalReduction::Status::Valid;
  }
  if (r.status == TemporalReduction::Status::Valid && !std::isfinite(r.m)) r.status = TemporalReduction::Status::Invalid;
  return r;
}

void fillTemporalRow(const CandidateOption& c, ResidualOptionRow& row) {
  row.prevState = c.temporalPrevState;
  row.nextState = c.temporalNextState;
  row.prev = c.temporalPrev;
  row.next = c.temporalNext;
  row.mStatus = c.temporalMStatus;
  row.m = c.temporalM;
}

struct CandidateEngine::Impl {
  const ProxySequence& target;
  const ProxySequence& source;
  const CorrespondenceResult& corr;
  CandidateEngineOptions opt;
  ReconstructionCounters ctr;

  std::uint64_t admitLimit = 0;

  struct PhaseBudget {
    Impl& engine;
    std::uint64_t& phasePeak;
    const std::uint64_t savedPeak;

    PhaseBudget(Impl& m, std::uint64_t bytes, std::uint64_t& admittedMax, std::uint64_t& peak)
        : engine(m), phasePeak(peak), savedPeak(m.ctr.peakBytes) {
      if (m.admitLimit != 0 || m.ctr.currentBytes > bytes)
        throw std::runtime_error("memory: live state exceeds the next reconstruction budget");
      m.admitLimit = bytes;
      m.ctr.peakBytes = m.ctr.currentBytes;
      admittedMax = std::max(admittedMax, bytes);
    }
    ~PhaseBudget() {
      auto& c = engine.ctr;
      phasePeak = std::max(phasePeak, c.peakBytes);
      c.peakBytes = std::max(savedPeak, c.peakBytes);
      engine.admitLimit = 0;
    }
    PhaseBudget(const PhaseBudget&) = delete;
    PhaseBudget& operator=(const PhaseBudget&) = delete;
  };

  // Reads the sealed pass-1 evidence of frame j through the caller's callback (no engine-held copy).
  Pass1FrameEvidence readP1(std::size_t j, const char* why) const {
    if (!opt.getPass1Evidence) throw std::runtime_error("temporal: pass-1 evidence source missing");
    Pass1FrameEvidence e;
    if (j >= target.frames.size() || !opt.getPass1Evidence(j, e) || !e.completed)
      throw std::runtime_error("temporal: pass 1 is incomplete for frame " + std::to_string(j) + " (" + why + "); re-run candidates");
    return e;
  }
  // Loads and verifies the frozen provisional winner of in-shot neighbour j into `dst`.
  EdgeState loadNeighbour(std::size_t j, float* dst) {
    const Pass1FrameEvidence ev = readP1(j, "neighbour");
    if (!ev.hasWinner) return EdgeState::NeighbourWithoutWinner;
    if (!opt.getWinnerLuma || !opt.getWinnerLuma(j, dst))
      throw std::runtime_error("temporal: required winner plane is missing for frame " + std::to_string(j));
    for (std::size_t k = 0; k < kF; ++k)
      if (!std::isfinite(dst[k])) throw std::runtime_error("temporal: winner plane for frame " + std::to_string(j) + " is non-finite");
    if (hashFloats(dst, kF) != ev.winnerLumaDigest)
      throw std::runtime_error("temporal: winner plane for frame " + std::to_string(j) + " is stale or corrupt (digest differs from pass 1)");
    return EdgeState::Measured;
  }

  Impl(const ProxySequence& t, const ProxySequence& s, const CorrespondenceResult& c, CandidateEngineOptions o)
      : target(t), source(s), corr(c), opt(std::move(o)) {}

  // Every counted acquisition is checked against the current option row or fine arena before allocation.
  void admit(std::uint64_t bytes, const char* what) const {
    if (admitLimit == 0 || checkedAdd(ctr.currentBytes, bytes) > admitLimit)
      throw std::runtime_error(std::string("memory: ") + what + " would exceed the admitted reconstruction bound (" +
                               std::to_string(admitLimit) + " bytes)");
  }

  void check() const {
    throwIfCancelled();
    if (opt.cancelRequested && opt.cancelRequested()) throw Cancelled{};
  }

  // Read into the tail of the same float plane. The next unread Y8 always lies beyond the current float store.
  void expandTarget(std::size_t j, float* dst) {
    check();
    auto* y8 = reinterpret_cast<std::uint8_t*>(dst) + (sizeof(float) - 1) * kF;
    target.readY8(j, ProxyGrid::F, y8);
    ++ctr.fPlaneReads;
    for (std::size_t k = 0; k < kF; ++k) dst[k] = static_cast<float>(y8[k]);
  }

  // F10: the loaded frame must be the analysed Source frame. Metadata (format/origin, bbox incl. overhang, PAR, frame,
  // range, view, time, fps, channels, proxy) is always checked; when the Source sequence carries T08 content digests the
  // FrameIdentity digest of the loaded raster (streamed in bounded spans straight from the buffer, no copy) must match.
  void verifyDonorIdentity(std::size_t j, const NativeFrameBuffer& f) {
    const FrameMeta& e = source.frames[j];
    const FrameMeta& m = f.meta;
    auto rat = [](const Rational& a, const Rational& b) { return a.num == b.num && a.den == b.den; };
    const char* what = nullptr;
    if (m.role != e.role) what = "role";
    else if (m.frame != e.frame) what = "frame number";
    else if (m.rangeFirst != e.rangeFirst || m.rangeLast != e.rangeLast) what = "frame range";
    else if (m.view != e.view) what = "view";
    else if (!rat(m.time, e.time) || !rat(m.timeOrigin, e.timeOrigin)) what = "time";
    else if (!rat(m.fps, e.fps)) what = "fps";
    else if (!rat(m.par, e.par)) what = "pixel aspect ratio";
    else if (!rat(m.proxy[0], e.proxy[0]) || !rat(m.proxy[1], e.proxy[1])) what = "proxy scale";
    else if (std::memcmp(m.format, e.format, sizeof m.format) != 0) what = "format/origin";
    else if (std::memcmp(m.bbox, e.bbox, sizeof m.bbox) != 0) what = "bounding box";
    else if (m.channels != e.channels) what = "channel set";
    if (what)
      throw std::runtime_error("native donor " + std::to_string(j) + ": loaded frame's " + what + " differs from the analysed Source frame");
    if (!source.contentDigests.empty()) {
      if (j >= source.contentDigests.size()) throw std::runtime_error("native donor " + std::to_string(j) + ": no expected content digest");
      FrameIdentity id(e);
      const std::uint64_t pixels = static_cast<std::uint64_t>(e.format[2]) * static_cast<std::uint64_t>(e.format[3]);
      constexpr std::uint64_t kSpan = 16384;  // pixels per span (256 KiB views over the existing buffer)
      const std::uint8_t* base = reinterpret_cast<const std::uint8_t*>(f.rgba.data());
      for (std::uint64_t at = 0; at < pixels; at += kSpan) {
        check();
        const std::uint64_t n = std::min<std::uint64_t>(kSpan, pixels - at);
        id.addPixels(base + at * 16, static_cast<std::size_t>(n));
      }
      if (id.finish() != source.contentDigests[j])
        throw std::runtime_error("native donor " + std::to_string(j) + ": loaded frame content differs from the analysed Source frame (identity digest mismatch)");
    }
  }

  struct NativeEntry {
    Hold hold;
    std::uint32_t index;
    NativeFrameBuffer data;

    NativeEntry(ReconstructionCounters& c, std::uint32_t j, std::uint64_t bytes) : hold(c, bytes), index(j) {}
  };

  struct FieldEntry {
    Hold hold;
    cv::Mat data;  // the single owning CV_32FC2 field
    FieldEvidence ev;

    FieldEntry(ReconstructionCounters& c, std::uint32_t j, std::uint64_t bytes) : hold(c, bytes) {
      ev.sourceIndex = j;
      ev.bytes = bytes;
    }
  };

  struct RenderState {
    std::array<std::optional<NativeEntry>, 2> natives;
    std::array<std::optional<FieldEntry>, 2> fields;
    std::optional<Hold> targetQHold, outHold;
    std::vector<std::uint8_t> targetQ;
    std::vector<float> outBuf;
  };

  const NativeFrameBuffer& donor(RenderState& state, std::uint32_t j) {
    for (const auto& entry : state.natives)
      if (entry && entry->index == j) return entry->data;
    check();
    const auto slot = std::find_if(state.natives.begin(), state.natives.end(), [](const auto& e) { return !e; });
    if (slot == state.natives.end()) throw std::runtime_error("memory: native donor cache cannot admit another donor");
    const FrameMeta& fm = source.frames[j];
    const std::uint64_t expected = nativeFrameBytes(fm.format[2], fm.format[3]);
    admit(expected, "native Source donor");
    if (expected > std::numeric_limits<std::size_t>::max()) throw GeometryError("native donor: buffer size overflow");
    auto* f = &slot->emplace(ctr, j, expected).data;
    f->rgba.assign(static_cast<std::size_t>(expected / sizeof(float)), 0.0f);
    const float* const admittedData = f->rgba.data();
    const std::size_t admittedSize = f->rgba.size(), admittedCap = f->rgba.capacity();
    opt.loadSourceNative(j, *f);  // fills `rgba` in place; must not resize, reallocate, swap or retain it
    if (f->rgba.data() != admittedData || f->rgba.size() != admittedSize || f->rgba.capacity() != admittedCap)
      throw std::runtime_error("memory: native loader reallocated the admitted buffer");
    if (static_cast<std::uint64_t>(f->rgba.size()) * 4 != expected) throw std::runtime_error("memory: loaded native donor size differs from its admitted size");
    verifyDonorIdentity(j, *f);  // F10: nothing is cached, scored or rendered from a mismatching frame
    ++ctr.nativeFramesLoaded;
    ctr.nativeBytesLoaded += expected;
    return *f;
  }

  // ---- option list (shared by both passes) ----
  // Structural option enumerator. Reads correspondence flags; it never re-derives the estimator.
  //  * Eligible donors = correspondence's ordered gated finite same-shot list (<=3 nearest exposure + valid prior),
  //    never the fallback donor. Per donor: Direct, then SingleWarp; then at most one DoubleWarp whose strict
  //    pre/post (nearest fitted exposure below/above i, ties -> lowest Source index) come ONLY from that list.
  //  * acceptedDirectRecheck needs Matched + hasMatch + matching index + isPriorMatch + non-fallback origin.
  //  * A safe/unverified fallback (fallbackDonor, safe donor, or the shot-mismatch host-frame mapping) yields exactly
  //    one Direct option flagged safe: no warp, no bracket, never acceptedDirectRecheck.
  void buildSpecs(std::size_t i, std::vector<OptionSpec>& specs, std::vector<RejectedPair>& rejected) {
    const TargetDecision& d = corr.decisions[i];
    if (d.status == MatchStatus::NonFiniteInput) return;
    const std::size_t ns = source.frames.size();
    const bool tBad = !target.nonFinite.empty() && target.nonFinite[i] != 0;
    auto bad = [&](std::size_t j) { return !source.nonFinite.empty() && source.nonFinite[j] != 0; };
    auto geomOk = [&](std::size_t j) {
      try { makeGeometry(target.frames[i], source.frames[j]); return true; } catch (const GeometryError&) { return false; }
    };
    auto reject = [&](std::size_t j, RejectedPair::Reason why, bool warpOnly) {
      rejected.push_back({static_cast<std::uint32_t>(j), why, warpOnly});
    };
    // Safe display: exactly one direct-sampled option.
    auto safeDirect = [&](std::size_t j) {
      if (j >= ns) { reject(j, RejectedPair::Reason::OutOfRange, false); return; }
      if (bad(j)) { reject(j, RejectedPair::Reason::NonFiniteProxy, false); return; }
      if (!geomOk(j)) { reject(j, RejectedPair::Reason::Geometry, false); return; }
      OptionSpec dir;
      dir.kind = OptionKind::Direct;
      dir.donor[0] = static_cast<std::uint32_t>(j);
      dir.safe = true;
      dir.accDirect = false;
      specs.push_back(dir);
    };
    bool fallbackListed = d.fallbackDonor;
    for (const DonorCandidate& c : d.donors)
      if (c.origin == DonorOrigin::NearestExposureFallback) fallbackListed = true;
    if (fallbackListed) {
      for (const DonorCandidate& c : d.donors) safeDirect(c.sourceIndex);
      ctr.rejectedPairs += rejected.size();
      return;
    }
    if (d.donors.empty()) {
      if (d.hasSafeDonor) {
        safeDirect(d.safeDonorIndex);
      } else if (!d.hasSourceShot) {
        // Shot mismatch: current host Target timeline frame -> Source frame of the same view, clamped to the Source
        // start/end, then converted to an index. A missing or invalid mapped donor leaves the fallback unavailable.
        const FrameMeta& tm = target.frames[i];
        bool any = false;
        std::int64_t first = 0, last = 0;
        for (std::size_t j = 0; j < ns; ++j) {
          if (source.frames[j].view != tm.view) continue;
          if (!any) first = last = source.frames[j].frame;
          first = std::min(first, source.frames[j].frame);
          last = std::max(last, source.frames[j].frame);
          any = true;
        }
        if (!any) { reject(ns, RejectedPair::Reason::OutOfRange, false); }
        else {
          const std::int64_t want = std::min(std::max(tm.frame, first), last);
          std::size_t found = ns;
          for (std::size_t j = 0; j < ns; ++j)
            if (source.frames[j].view == tm.view && source.frames[j].frame == want) { found = j; break; }
          safeDirect(found);
        }
      }
      ctr.rejectedPairs += rejected.size();
      return;
    }
    // Eligible list.
    struct E { std::uint32_t j; bool prior; };
    std::vector<E> elig;
    for (const DonorCandidate& c : d.donors) {
      const std::size_t j = c.sourceIndex;
      // The one legal unmatched-exposure prior: the ENTIRE analysed Target is a single frame (no exposure fit exists by
      // construction), status Matched with the retained fine-verified same-index prior, Source shot and view agree.
      // Exposure is never synthesised (exposureValid/exposureGatePassed stay false). A gate-failed prior, or a one-frame
      // shot inside a longer clip, never takes this path.
      const bool singletonPrior = target.frames.size() == 1 && !c.exposureValid && !c.exposureGatePassed && c.isPriorMatch &&
                                  c.origin != DonorOrigin::NearestExposureFallback && !d.fallbackDonor && d.status == MatchStatus::Matched &&
                                  d.hasMatch && d.matchSourceIndex == c.sourceIndex && d.hasSourceShot && c.sourceIndex < ns &&
                                  source.frames[c.sourceIndex].view == target.frames[i].view;
      if (!c.sameShot || !(c.exposureGatePassed || singletonPrior)) continue;  // structurally ineligible
      if (j >= ns) { reject(j, RejectedPair::Reason::OutOfRange, false); continue; }
      if (bad(j)) { reject(j, RejectedPair::Reason::NonFiniteProxy, false); continue; }
      if (!geomOk(j)) { reject(j, RejectedPair::Reason::Geometry, false); continue; }
      elig.push_back({static_cast<std::uint32_t>(j), c.isPriorMatch});
      OptionSpec dir;
      dir.kind = OptionKind::Direct;
      dir.donor[0] = static_cast<std::uint32_t>(j);
      dir.accDirect = d.status == MatchStatus::Matched && d.hasMatch && d.matchSourceIndex == j && c.isPriorMatch;
      specs.push_back(dir);
      if (tBad) { reject(j, RejectedPair::Reason::NonFiniteProxy, true); continue; }
      OptionSpec w = dir;
      w.kind = OptionKind::SingleWarp;
      w.accDirect = false;
      specs.push_back(w);
    }
    // One double warp: strict pre/post fitted exposure from the eligible list only.
    if (!tBad && d.hasSourceShot) {
      std::sort(elig.begin(), elig.end(), [](const E& a, const E& b) { return a.j < b.j; });
      std::int64_t pre = -1, post = -1;
      for (const E& e : elig) {
        if (!corr.sourceExposure[e.j].valid) continue;
        const double pos = corr.sourceExposure[e.j].position;
        if (pos < static_cast<double>(i)) {
          if (pre < 0 || pos > corr.sourceExposure[static_cast<std::size_t>(pre)].position) pre = e.j;
        } else if (pos > static_cast<double>(i)) {
          if (post < 0 || pos < corr.sourceExposure[static_cast<std::size_t>(post)].position) post = e.j;
        }
      }
      if (pre >= 0 && post >= 0) {
        const double ep = corr.sourceExposure[static_cast<std::size_t>(pre)].position;
        const double eq = corr.sourceExposure[static_cast<std::size_t>(post)].position;
        OptionSpec x;
        x.kind = OptionKind::DoubleWarp;
        x.n = 2;
        x.donor[0] = static_cast<std::uint32_t>(pre);
        x.donor[1] = static_cast<std::uint32_t>(post);
        x.u = static_cast<float>((static_cast<double>(i) - ep) / (eq - ep));
        specs.push_back(x);
      }
    }
    ctr.rejectedPairs += rejected.size();
  }

  const FieldEntry& getField(RenderState& state, std::size_t i, std::uint32_t j) {
    for (const auto& entry : state.fields)
      if (entry && entry->ev.sourceIndex == j) return *entry;
    const auto slot = std::find_if(state.fields.begin(), state.fields.end(), [](const auto& e) { return !e; });
    if (slot == state.fields.end()) throw std::runtime_error("memory: field cache cannot admit another displacement buffer");
    const std::uint64_t bytes = kFieldFloats * sizeof(float);
    admit(bytes, "donor displacement field");
    FieldEntry& field = slot->emplace(ctr, j, bytes);
    if (opt.injector) {
      field.data.create(kProxyHeight, kProxyWidth, CV_32FC2);
      opt.injector(i, j, field.data.ptr<float>());
      for (std::size_t q = 0; q < kFieldFloats; ++q)
        if (!std::isfinite(field.data.ptr<float>()[q])) throw std::runtime_error("injected field is non-finite");
      field.ev.injected = true;
      ++ctr.fieldsInjected;
    } else {
      if (state.targetQ.empty()) {
        admit(kQ, "Target Q8 plane");
        state.targetQHold.emplace(ctr, kQ);
        state.targetQ.resize(kQ);
        check();
        target.readY8(i, ProxyGrid::Q, state.targetQ.data());
        ++ctr.qPlaneReads;
      }
      admit(kQ, "donor Q8 plane");
      Hold hdq(ctr, kQ);
      std::vector<std::uint8_t> dq(kQ);
      check();
      source.readY8(j, ProxyGrid::Q, dq.data());
      ++ctr.qPlaneReads;
      computeDisFieldMat(state.targetQ.data(), dq.data(), field.data);
      ++ctr.disCalls;
    }
    ctr.fieldBytes += field.ev.bytes;
    field.ev.digest = fieldDigest(field.data.ptr<float>());
    return field;
  }

  void writeSpool(RenderedOption& spool, std::size_t i, std::size_t order, const float* data, std::uint64_t bytes) {
    check();
    spool.path = opt.renderSpoolDirectory / ("frame-" + std::to_string(i) + "-option-" + std::to_string(order) + ".rgba32f");
    const std::uint64_t total = checkedAdd(ctr.renderSpoolBytes, bytes);
    OsFile file;
    if (file.openWriteNew(spool.path) != OsOpen::Ok)
      throw std::runtime_error("cannot create render spool: " + spool.path.u8string());
    spool.owned = true;
    Sha256 sha;
    const auto* raw = reinterpret_cast<const unsigned char*>(data);
    for (std::uint64_t offset = 0; offset < bytes;) {
      check();
      const auto count = static_cast<std::size_t>(std::min(kIoSpan, bytes - offset));
      if (file.writeExact(raw + offset, count) != OsXfer::Ok)
        throw std::runtime_error("cannot write render spool: " + spool.path.u8string());
      sha.update(raw + offset, count);
      offset += count;
    }
    if (!file.close()) throw std::runtime_error("cannot close render spool: " + spool.path.u8string());
    spool.bytes = bytes;
    spool.digest = sha.finish();
    ctr.renderSpoolBytes = total;
  }

  // Phase R. The only state returned to the caller is the option spool and field evidence.
  void walk(std::size_t i, const std::vector<OptionSpec>& specs, std::vector<RenderedOption>& rendered) {
    const FrameMeta& tm = target.frames[i];
    const Region region{tm.format[0], tm.format[1], tm.format[0] + tm.format[2], tm.format[1] + tm.format[3]};
    const std::uint64_t outBytes = nativeFrameBytes(tm.format[2], tm.format[3]);
    if (outBytes > std::numeric_limits<std::size_t>::max()) throw GeometryError("render: Target buffer size overflow");
    if (outBytes > kMaxFileOffset) throw std::runtime_error("render spool size exceeds native file offset range");

    RenderState state;  // destroyed before the fine arena is admitted
    for (std::size_t o = 0; o < specs.size(); ++o) {
      check();
      const OptionSpec& sp = specs[o];
      const bool warped = sp.kind != OptionKind::Direct;
      const auto needed = [&](std::uint32_t j) { return j == sp.donor[0] || (sp.n == 2 && j == sp.donor[1]); };
      for (auto& f : state.natives)
        if (f && !needed(f->index)) f.reset();
      for (auto& f : state.fields)
        if (f && (!warped || !needed(f->ev.sourceIndex))) f.reset();
      if (!warped) {
        std::vector<std::uint8_t>().swap(state.targetQ);
        state.targetQHold.reset();
      }
      std::uint64_t row = 0;
      for (unsigned k = 0; k < sp.n; ++k)
        row = std::max(row, renderScratchBound(sp.kind, makeGeometry(tm, source.frames[sp.donor[k]])));
      PhaseBudget budget(*this, row, ctr.renderAdmittedMaxBytes, ctr.renderPeakBytes);

      RenderDecisionInput in;
      in.kind = sp.kind;
      in.u = sp.u;
      in.region = region;
      in.targetIndex = i;
      in.targetMeta = &tm;
      in.wantOutputDigest = false;
      if (warped) {
        for (unsigned k = 0; k < sp.n; ++k) {
          const FieldEntry& f = getField(state, i, sp.donor[k]);
          in.donors[k].field = f.data.ptr<float>();
          rendered[o].fields[k] = f.ev;
        }
      }
      for (unsigned k = 0; k < sp.n; ++k) {
        in.donors[k].sourceIndex = sp.donor[k];
        in.donors[k].frame = &donor(state, sp.donor[k]);
      }
      if (state.outBuf.empty()) {
        admit(outBytes, "Target output buffer");
        state.outHold.emplace(ctr, outBytes);
        state.outBuf.resize(static_cast<std::size_t>(outBytes / sizeof(float)));
      }
      const std::uint64_t rowMap = checkedMul(8, static_cast<std::uint64_t>(tm.format[2]));
      admit(sp.kind == OptionKind::DoubleWarp ? checkedAdd(rowMap, outBytes) : rowMap, "sampler scratch");
      renderDecision(in, state.outBuf.data(), ctr);
      if (ctr.peakBytes > row) throw std::runtime_error("memory: render exceeded the admitted option row");
      writeSpool(rendered[o], i, o, state.outBuf.data(), outBytes);
    }
  }

  bool convertSpool(const RenderedOption& spool, const FrameMeta& tm, FineArena& arena) const {
    check();
    OsFile file;
    if (file.openReadPrivate(spool.path) != OsOpen::Ok)
      throw std::runtime_error("cannot open render spool: " + spool.path.u8string());
    bool regular = false;
    std::uint64_t bytes = 0;
    if (!file.queryRegular(regular, bytes) || !regular)
      throw std::runtime_error("cannot verify regular render spool: " + spool.path.u8string());
    if (bytes != spool.bytes || bytes != nativeFrameBytes(tm.format[2], tm.format[3]))
      throw std::runtime_error("render spool length mismatch: " + spool.path.u8string());

    {
      // Include every byte in storage order, including alpha and pixels the converter may skip.
      Sha256 sha;
      for (std::uint64_t offset = 0; offset < bytes;) {
        check();
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(sizeof arena.scratch, bytes - offset));
        if (file.readExact(arena.scratch, count) != OsXfer::Ok)
          throw std::runtime_error("cannot read render spool for verification: " + spool.path.u8string());
        sha.update(arena.scratch, count);
        offset += count;
      }
      if (sha.finish() != spool.digest)
        throw std::runtime_error("render spool digest mismatch: " + spool.path.u8string());
    }

    // The caller's attempt-private directory and sole writer's checked close make the verified file immutable
    // for the converter. Every request reads that same object through this handle, regardless of request order.
    class SpoolRows final : public RowReader {
    public:
      SpoolRows(const Impl& engine, OsFile& file, const RenderedOption& spool, int w, int h)
          : engine_(engine), file_(file), spool_(spool), w_(w), h_(h) {}

      const float* read(int y, int x0, int n, float* storage) const override {
        engine_.check();
        if (!storage || y < 0 || y >= h_ || x0 < 0 || x0 >= w_ || n <= 0 || n > w_ - x0)
          throw std::runtime_error("render spool row segment out of range");
        const std::uint64_t pixel = checkedAdd(checkedMul(static_cast<std::uint64_t>(y), w_), x0);
        const std::uint64_t offset = checkedMul(pixel, 16);
        const std::uint64_t count = checkedMul(static_cast<std::uint64_t>(n), 16);
        if (offset > spool_.bytes || count > spool_.bytes - offset)
          throw std::runtime_error("render spool byte range out of bounds");
        if (file_.readExactAt(offset, storage, count) != OsXfer::Ok)
          throw std::runtime_error("cannot read render spool row segment: " + spool_.path.u8string());
        return storage;
      }

    private:
      const Impl& engine_;
      OsFile& file_;
      const RenderedOption& spool_;
      int w_, h_;
    };

    const int w = static_cast<int>(tm.format[2]), h = static_cast<int>(tm.format[3]);
    const SpoolRows rows(*this, file, spool, w, h);
    bool nonFinite = false;
    convertToFineY8Streamed(rows, w, h, arena.lumaO, arena.scratch, 3 * kF, nonFinite);
    if (!file.close()) throw std::runtime_error("cannot close render spool: " + spool.path.u8string());
    check();
    return !nonFinite;
  }

  // Target weights/features for frame i within its shot.
  void prepareTarget(std::size_t i, const ShotSpan& shot, FineArena& arena) {
    expandTarget(i, arena.tCur);
    const float* cur = arena.tCur;
    const float* prev = nullptr;
    const float* next = nullptr;
    if (i > shot.begin) { expandTarget(i - 1, arena.tPrev); prev = arena.tPrev; }
    if (i + 1 < shot.end) { expandTarget(i + 1, arena.tNext); next = arena.tNext; }
    // motion = max(|t-prev|, |next-t|) over available neighbors (0 for a one-frame shot).
    float* const m = arena.scratch;
    float* const t2 = m + kF;
    float* const t3 = t2 + kF;
    for (std::size_t k = 0; k < kF; ++k) {
      float v = 0.0f;
      if (prev) v = std::max(v, std::fabs(cur[k] - prev[k]));
      if (next) v = std::max(v, std::fabs(next[k] - cur[k]));
      m[k] = v;
    }
    gauss(m, t2, 1.6);
    for (std::size_t k = 0; k < kF; ++k) arena.wL[k] = 0.15f + std::min(std::max(t2[k], 0.0f), 15.0f);
    gauss(m, t2, 1.0);
    cv::Mat cm(kFineHeight, kFineWidth, CV_32F, arena.tCur), bm(kFineHeight, kFineWidth, CV_32F, t3),
        lm(kFineHeight, kFineWidth, CV_32F, m);
    cv::GaussianBlur(cm, bm, cv::Size(3, 3), 0.6);
    cv::Laplacian(bm, lm, CV_32F);
    for (std::size_t k = 0; k < kF; ++k)
      arena.wR[k] = 0.25f + std::min(t2[k], 20.0f) + 0.1f * std::min(std::fabs(m[k]), 20.0f);
    gauss(arena.tCur, t2, 3.0);
    for (std::size_t k = 0; k < kF; ++k) arena.featT[k] = cur[k] - 0.7f * t2[k];
  }

  void failure(FrameCandidateResult& r, const std::exception& e) {
    r.options.clear();
    r.provisionalWinner = -1;
    r.status = FrameCandidateResult::Status::Failed;
    r.message = e.what();
  }

  FrameCandidateResult frame(std::size_t i, bool temporal) {
    FrameCandidateResult res;
    res.targetIndex = static_cast<std::uint32_t>(i);
    try {
      if (i >= target.frames.size() || corr.decisions.size() != target.frames.size())
        throw std::runtime_error("candidate: frame index or correspondence mismatch");
      res.targetFrame = target.frames[i].frame;
      const TargetDecision& d = corr.decisions[i];
      const ShotSpan shot = corr.targetShots[d.targetShot];
      res.oneFrameShot = shot.end - shot.begin == 1;
      std::vector<OptionSpec> specs;
      buildSpecs(i, specs, res.rejected);
      if (opt.renderSpoolDirectory.empty()) throw std::runtime_error("render spool directory missing");
      if (specs.empty()) {
        if (temporal) (void)readP1(i, "frame");
        res.noOptions = true;
        if (!temporal) res.pass1 = Pass1FrameEvidence{true, false, Digest{}};
        res.status = FrameCandidateResult::Status::Ok;
        res.counters = ctr;
        return res;
      }
      std::vector<RenderedOption> rendered(specs.size());
      walk(i, specs, rendered);
      if (ctr.currentBytes != 0) throw std::runtime_error("memory: render state remains live before fine scoring");

      // Phase S. lumaA stores the pass-1 best or, with lumaB, the pass-2 frozen neighbours.
      check();
      PhaseBudget fineBudget(*this, kArenaBytes, ctr.fineAdmittedBytes, ctr.finePeakBytes);
      admit(kArenaBytes, "fine scoring arena");
      Hold fineHold(ctr, kArenaBytes);
      const std::unique_ptr<FineArena> arena(new FineArena);
      prepareTarget(i, shot, *arena);
      const float* cur = arena->tCur;
      const float* prevT = i > shot.begin ? arena->tPrev : nullptr;
      const float* nextT = i + 1 < shot.end ? arena->tNext : nullptr;
      const float* lumaO = arena->lumaO;
      float* const t1 = arena->scratch;
      float* const t2 = t1 + kF;
      float* const t3 = t2 + kF;
      // Edge states: a side without a within-shot neighbour is a genuine ShotBoundary; a within-shot neighbour that is
      // missing, stale or from an incomplete pass 1 throws (never degrades to ShotBoundary).
      EdgeState prevSt = EdgeState::ShotBoundary, nextSt = EdgeState::ShotBoundary;
      if (temporal) {
        check();
        (void)readP1(i, "frame");
        if (i > shot.begin) prevSt = loadNeighbour(i - 1, arena->lumaA);
        if (i + 1 < shot.end) nextSt = loadNeighbour(i + 1, arena->lumaB);
      }
      double bestScore = std::numeric_limits<double>::infinity();
      for (std::size_t o = 0; o < specs.size(); ++o) {
        check();
        const OptionSpec& sp = specs[o];
        const bool finite = convertSpool(rendered[o], target.frames[i], *arena);
        ++ctr.lumaPlanesBuilt;
        CandidateOption c;
        c.kind = sp.kind;
        c.order = static_cast<std::uint32_t>(o);
        c.donorCount = sp.n;
        c.donor[0] = sp.donor[0];
        c.donor[1] = sp.donor[1];
        c.u = sp.u;
        c.safeFallback = sp.safe;
        c.acceptedDirectRecheck = sp.accDirect;
        c.valid = finite;
        c.fieldCount = sp.kind == OptionKind::Direct ? 0u : sp.n;
        for (unsigned k = 0; k < c.fieldCount; ++k) c.fields[k] = rendered[o].fields[k];
        ++ctr.optionsBuilt;
        c.temporalPrevState = temporal ? prevSt : EdgeState::Unmeasured;
        c.temporalNextState = temporal ? nextSt : EdgeState::Unmeasured;
        if (!finite) {
          ++ctr.optionsInvalid;
          if (temporal) {
            if (c.temporalPrevState == EdgeState::Measured) c.temporalPrevState = EdgeState::Invalid;
            if (c.temporalNextState == EdgeState::Measured) c.temporalNextState = EdgeState::Invalid;
          }
        } else if (!temporal) {
          c.lumaDigest = hashFloats(lumaO, kF);
          // Ladder (contract 6): feature(im) = y - .7*G3(y); weighted mean over [::2,::2] with wL.
          gauss(lumaO, t2, 3.0);
          for (std::size_t k = 0; k < kF; ++k) t1[k] = std::fabs((lumaO[k] - 0.7f * t2[k]) - arena->featT[k]);
          c.ladderBase = weightedMean(t1, arena->wL, 0, 0);
          c.ladderScore = c.ladderBase * optionPenalty(sp.kind);
          // Spatial detail residual (contract 7.1): |r - .65*G4(r)|, [1::2,1::2], weights wR.
          for (std::size_t k = 0; k < kF; ++k) t3[k] = lumaO[k] - cur[k];
          gauss(t3, t2, 4.0);
          for (std::size_t k = 0; k < kF; ++k) t1[k] = std::fabs(t3[k] - 0.65f * t2[k]);
          c.spatial = weightedMean(t1, arena->wR, 1, 1);
          c.spatialValid = true;
          if (c.ladderScore < bestScore) {  // strict: earliest option wins ties
            bestScore = c.ladderScore;
            res.provisionalWinner = static_cast<int>(res.options.size());
            std::copy_n(lumaO, kF, arena->lumaA);
          }
        } else {
          // Same Y8-domain, top-down [1::2,1::2] lattice and frame-i Target weights for both edges.
          c.lumaDigest = hashFloats(lumaO, kF);
          c.spatialValid = false;
          c.temporalNotApplicable = res.oneFrameShot;
          if (prevSt == EdgeState::Measured) {
            for (std::size_t k = 0; k < kF; ++k)
              t1[k] = std::fabs((lumaO[k] - arena->lumaA[k]) - (cur[k] - prevT[k]));
            c.temporalPrev = weightedMean(t1, arena->wR, 1, 1);
            if (!std::isfinite(c.temporalPrev)) c.temporalPrevState = EdgeState::Invalid;
          }
          if (nextSt == EdgeState::Measured) {
            for (std::size_t k = 0; k < kF; ++k)
              t1[k] = std::fabs((arena->lumaB[k] - lumaO[k]) - (nextT[k] - cur[k]));
            c.temporalNext = weightedMean(t1, arena->wR, 1, 1);
            if (!std::isfinite(c.temporalNext)) c.temporalNextState = EdgeState::Invalid;
          }
        }
        if (temporal) {
          c.temporalNotApplicable = res.oneFrameShot;
          c.temporalPrevValid = c.temporalPrevState == EdgeState::Measured;
          c.temporalNextValid = c.temporalNextState == EdgeState::Measured;
          const TemporalReduction red = reduceTemporal(c.temporalPrevState, c.temporalPrev, c.temporalNextState, c.temporalNext);
          c.temporalMStatus = red.status;
          c.temporalM = red.status == TemporalReduction::Status::Valid ? red.m : 0.0;
        }
        res.options.push_back(c);
        rendered[o].remove();
      }
      check();
      if (!temporal && res.provisionalWinner >= 0 && opt.putWinnerLuma) opt.putWinnerLuma(i, arena->lumaA);
      if (!temporal)
        res.pass1 = Pass1FrameEvidence{true, res.provisionalWinner >= 0,
                                   res.provisionalWinner >= 0 ? res.options[static_cast<std::size_t>(res.provisionalWinner)].lumaDigest : Digest{}};
      res.status = FrameCandidateResult::Status::Ok;
    } catch (const Cancelled&) {
      res.options.clear();
      res.provisionalWinner = -1;
      res.status = FrameCandidateResult::Status::Cancelled;
      res.message = "cancelled";
    } catch (const std::exception& e) {
      failure(res, e);
    }
    res.counters = ctr;
    if (opt.progress && res.status == FrameCandidateResult::Status::Ok)
      opt.progress(temporal ? "temporal" : "provisional", i + 1, target.frames.size());
    return res;
  }
};

CandidateEngine::CandidateEngine(const ProxySequence& target, const ProxySequence& source,
                                 const CorrespondenceResult& corr, CandidateEngineOptions options)
    : impl_(new Impl(target, source, corr, std::move(options))) {
  applyLegacyThreadPolicy();
}
CandidateEngine::~CandidateEngine() { delete impl_; }
FrameCandidateResult CandidateEngine::provisionalFrame(std::size_t i) { return impl_->frame(i, false); }
FrameCandidateResult CandidateEngine::temporalFrame(std::size_t i) { return impl_->frame(i, true); }
const ReconstructionCounters& CandidateEngine::counters() const { return impl_->ctr; }

namespace {
FrameCandidateResult::Status runPass(CandidateEngine& e, std::size_t frames, bool temporal,
                                     const std::function<void(const FrameCandidateResult&)>& sink, std::string* message) {
  for (std::size_t i = 0; i < frames; ++i) {
    FrameCandidateResult r = temporal ? e.temporalFrame(i) : e.provisionalFrame(i);
    if (r.status != FrameCandidateResult::Status::Ok) {
      if (message) *message = r.message;
      return r.status;
    }
    if (sink) sink(r);
  }
  return FrameCandidateResult::Status::Ok;
}
}  // namespace

FrameCandidateResult::Status runProvisionalPass(CandidateEngine& engine, std::size_t frames,
                                                const std::function<void(const FrameCandidateResult&)>& sink, std::string* message) {
  return runPass(engine, frames, false, sink, message);
}
FrameCandidateResult::Status runTemporalPass(CandidateEngine& engine, std::size_t frames,
                                             const std::function<void(const FrameCandidateResult&)>& sink, std::string* message) {
  return runPass(engine, frames, true, sink, message);
}

}  // namespace shiftloom::ma

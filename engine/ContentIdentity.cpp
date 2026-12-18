#include "engine/ContentIdentity.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <linux/if_alg.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

// The SHA instructions of x86-64 processors, chosen at run time. Same digest, several times faster than the portable rounds.
#if defined(_M_X64) && defined(_MSC_VER)
#define SHIFTLOOM_SHA_NI
#define SHIFTLOOM_SHA_TARGET
#include <immintrin.h>
#include <intrin.h>
#elif defined(__x86_64__) && defined(__GNUC__)
#define SHIFTLOOM_SHA_NI
#define SHIFTLOOM_SHA_TARGET __attribute__((target("sha,sse4.1,ssse3")))
#include <cpuid.h>
#include <immintrin.h>
#endif

namespace shiftloom::ma {
namespace {

constexpr std::uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline std::uint32_t rotr(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

#ifdef SHIFTLOOM_SHA_NI
bool haveShaInstructions() {
  static const bool have = [] {
    unsigned leaf1c = 0, leaf7b = 0;
#if defined(_MSC_VER)
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return false;
    __cpuid(r, 1);
    leaf1c = static_cast<unsigned>(r[2]);
    __cpuidex(r, 7, 0);
    leaf7b = static_cast<unsigned>(r[1]);
#else
    unsigned a, b, c, d;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    leaf1c = c;
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d)) return false;
    leaf7b = b;
#endif
    return (leaf1c >> 9 & 1u) && (leaf1c >> 19 & 1u) && (leaf7b >> 29 & 1u);  // SSSE3, SSE4.1, SHA
  }();
  return have;
}

SHIFTLOOM_SHA_TARGET void shaBlocks(std::uint32_t* h, const std::uint8_t* p, std::size_t count) {
  const __m128i bytes = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
  // The instructions keep the state as ABEF and CDGH.
  __m128i low = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(h)), 0xB1);       // CDAB
  __m128i high = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(h + 4)), 0x1B);  // EFGH
  __m128i abef = _mm_alignr_epi8(low, high, 8), cdgh = _mm_blend_epi16(high, low, 0xF0);
  for (; count > 0; --count, p += 64) {
    const __m128i abefIn = abef, cdghIn = cdgh;
    __m128i w[4];
    for (int i = 0; i < 16; ++i) {  // four rounds each
      __m128i& now = w[i & 3];
      if (i < 4) {
        now = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 16 * i)), bytes);
      } else {
        const __m128i last = w[(i + 3) & 3];
        now = _mm_sha256msg2_epu32(
            _mm_add_epi32(_mm_sha256msg1_epu32(now, w[(i + 1) & 3]), _mm_alignr_epi8(last, w[(i + 2) & 3], 4)), last);
      }
      const __m128i k = _mm_add_epi32(now, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kK + 4 * i)));
      cdgh = _mm_sha256rnds2_epu32(cdgh, abef, k);
      abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(k, 0x0E));
    }
    abef = _mm_add_epi32(abef, abefIn);
    cdgh = _mm_add_epi32(cdgh, cdghIn);
  }
  low = _mm_shuffle_epi32(abef, 0x1B);   // FEBA
  high = _mm_shuffle_epi32(cdgh, 0xB1);  // DCHG
  _mm_storeu_si128(reinterpret_cast<__m128i*>(h), _mm_blend_epi16(low, high, 0xF0));
  _mm_storeu_si128(reinterpret_cast<__m128i*>(h + 4), _mm_alignr_epi8(high, low, 8));
}
#endif

// Canonical record writer: fixed widths, little-endian.
template <class Sink>
class Record {
public:
  explicit Record(Sink& s) : s_(s) {}
  void u8(std::uint8_t v) { s_.update(&v, 1); }
  void u32(std::uint32_t v) {
    std::uint8_t b[4];
    for (int i = 0; i < 4; ++i) b[i] = static_cast<std::uint8_t>(v >> (8 * i));
    s_.update(b, 4);
  }
  void u64(std::uint64_t v) {
    std::uint8_t b[8];
    for (int i = 0; i < 8; ++i) b[i] = static_cast<std::uint8_t>(v >> (8 * i));
    s_.update(b, 8);
  }
  void i64(std::int64_t v) { u64(static_cast<std::uint64_t>(v)); }
  void str(const std::string& v) {
    u32(static_cast<std::uint32_t>(v.size()));
    s_.update(v.data(), v.size());
  }

private:
  Sink& s_;
};

bool reducedPositive(const Rational& r) {
  return r.num > 0 && r.den > 0 && std::gcd(r.num, r.den) == 1;
}

// Signed, zero canonical as [0,1].
bool reducedSigned(const Rational& r) {
  if (r.den <= 0 || r.num == std::numeric_limits<std::int64_t>::min()) return false;
  const std::int64_t mag = r.num < 0 ? -r.num : r.num;
  return std::gcd(mag, r.den) == 1;
}

std::uint64_t mulChecked(std::uint64_t a, std::uint64_t b) {
  if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) throw std::runtime_error("identity: size overflow");
  return a * b;
}

bool validUtf8(const std::string& s) {
  std::size_t i = 0;
  while (i < s.size()) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    std::size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (n == 0 || i + n > s.size()) return false;
    for (std::size_t k = 1; k < n; ++k)
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
    if (n == 2 && c < 0xC2) return false;
    i += n;
  }
  return true;
}

}  // namespace

std::string toHex(const Digest& d) {
  static const char* hex = "0123456789abcdef";
  std::string out(64, '0');
  for (std::size_t i = 0; i < 32; ++i) {
    out[2 * i] = hex[d[i] >> 4];
    out[2 * i + 1] = hex[d[i] & 15];
  }
  return out;
}

Sha256::Sha256() : total_(0), fill_(0) {
  static const std::uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::memcpy(h_, init, sizeof h_);
  std::memset(buf_, 0, sizeof buf_);
}

void Sha256::block(const std::uint8_t* p) {
  std::uint32_t w[64];
  for (int i = 0; i < 16; ++i)
    w[i] = (std::uint32_t(p[4 * i]) << 24) | (std::uint32_t(p[4 * i + 1]) << 16) |
           (std::uint32_t(p[4 * i + 2]) << 8) | std::uint32_t(p[4 * i + 3]);
  for (int i = 16; i < 64; ++i) {
    std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  std::uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
  for (int i = 0; i < 64; ++i) {
    std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    std::uint32_t ch = (e & f) ^ (~e & g);
    std::uint32_t t1 = h + S1 + ch + kK[i] + w[i];
    std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    std::uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
    std::uint32_t t2 = S0 + mj;
    h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
}

void Sha256::blocks(const std::uint8_t* p, std::size_t count) {
#ifdef SHIFTLOOM_SHA_NI
  if (haveShaInstructions()) {
    shaBlocks(h_, p, count);
    return;
  }
#endif
  for (; count > 0; --count, p += 64) block(p);
}

void Sha256::update(const void* data, std::size_t size) {
  const auto* p = static_cast<const std::uint8_t*>(data);
  total_ += size;
  if (fill_ != 0) {
    std::size_t take = std::min<std::size_t>(64 - fill_, size);
    std::memcpy(buf_ + fill_, p, take);
    fill_ += take; p += take; size -= take;
    if (fill_ == 64) { blocks(buf_, 1); fill_ = 0; }
  }
  if (size >= 64) {
    const std::size_t whole = size / 64;
    blocks(p, whole);
    p += whole * 64;
    size -= whole * 64;
  }
  if (size != 0) { std::memcpy(buf_, p, size); fill_ = size; }
}

Digest Sha256::finish() {
  std::uint64_t bits = total_ * 8;
  std::uint8_t pad[72] = {0x80};
  std::size_t padLen = (fill_ < 56) ? (56 - fill_) : (120 - fill_);
  std::uint8_t len[8];
  for (int i = 0; i < 8; ++i) len[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
  update(pad, padLen);
  update(len, 8);
  Digest out;
  for (int i = 0; i < 8; ++i)
    for (int k = 0; k < 4; ++k) out[4 * i + k] = static_cast<std::uint8_t>(h_[i] >> (24 - 8 * k));
  return out;
}

void validateMeta(const FrameMeta& m) {
  auto bad = [](const char* what) { throw std::runtime_error(std::string("invalid frame metadata: ") + what); };
  if (m.role != "target" && m.role != "source") bad("role must be target or source");
  if (m.rangeFirst > m.rangeLast) bad("range is reversed");
  if (m.frame < m.rangeFirst || m.frame > m.rangeLast) bad("frame outside range");
  if (!reducedSigned(m.time)) bad("time must be a reduced [num,den] pair with den>0 (zero is [0,1])");
  if (!reducedSigned(m.timeOrigin)) bad("time_origin must be a reduced [num,den] pair with den>0 (zero is [0,1])");
  if (!reducedPositive(m.fps)) bad("fps must be a reduced positive [num,den] pair");
  if (!reducedPositive(m.par)) bad("par must be a reduced positive rational");
  if (m.view.empty() || !validUtf8(m.view) || m.view.find('\0') != std::string::npos) bad("view must be non-empty UTF-8");
  for (const Rational& r : m.proxy)
    if (!reducedPositive(r) || r.num != 1 || r.den != 1) bad("proxy scales must be [1,1]");
  constexpr std::int64_t kLim = std::int64_t(1) << 40;
  for (int i = 0; i < 4; ++i) {
    if (m.format[i] < -kLim || m.format[i] > kLim) bad("format out of range");
    if (m.bbox[i] < -kLim || m.bbox[i] > kLim) bad("bbox out of range");
  }
  if (m.format[2] <= 0 || m.format[3] <= 0) bad("format size must be positive");
  if (m.bbox[0] > m.bbox[2] || m.bbox[1] > m.bbox[3]) bad("bbox is reversed");  // overhang beyond the format is valid
  if (m.channels != "RGB" && m.channels != "RGBA") bad("channels must be RGB or RGBA");
}

#if defined(__linux__)
// Streaming SHA-256 on the kernel crypto API (AF_ALG "hash"/"sha256"). The backend is chosen once, in the constructor, by
// socket/bind/accept BEFORE any byte is provided; any setup failure means "no accelerator" and the caller stays scalar.
// Once this object has been handed a byte, every failure throws (never re-read, never switch backend). Input is batched in a
// fixed per-instance buffer; large spans bypass it and are sent straight from the caller's memory. All sends retry EINTR and
// short writes. Finalization: the last bytes are sent WITHOUT MSG_MORE, then exactly 32 bytes are read from the operation
// socket. File descriptors are RAII-owned; the object is neither copyable nor movable.
struct FrameIdentity::Accel {
  static constexpr std::size_t kBatch = 256 * 1024;
  int tfm = -1, op = -1;
  std::vector<std::uint8_t> buf;
  bool failed = false;
  bool finished = false;

  Accel() = default;
  Accel(const Accel&) = delete;
  Accel& operator=(const Accel&) = delete;
  ~Accel() {
    if (op >= 0) ::close(op);
    if (tfm >= 0) ::close(tfm);
  }
  bool open() {
    tfm = ::socket(AF_ALG, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (tfm < 0) return false;
    struct sockaddr_alg sa;
    std::memset(&sa, 0, sizeof sa);
    sa.salg_family = AF_ALG;
    std::memcpy(sa.salg_type, "hash", 5);
    std::memcpy(sa.salg_name, "sha256", 7);
    if (::bind(tfm, reinterpret_cast<struct sockaddr*>(&sa), sizeof sa) != 0) return false;
    op = ::accept4(tfm, nullptr, nullptr, SOCK_CLOEXEC);
    if (op < 0) return false;
    buf.reserve(kBatch);
    return true;
  }
  [[noreturn]] void die(const char* what) {
    failed = true;
    throw std::runtime_error(std::string("identity: AF_ALG sha256 ") + what);
  }
  // One hash-message part = one send() of at most kBatch bytes that must report EXACTLY the offered count (zero only for the
  // explicit zero-length final send). Any other outcome, including EINTR and a partial positive count, is terminal: the kernel
  // hash state cannot be assumed resumable, so nothing is retried and the remainder is never submitted as another operation.
  void sendOne(const std::uint8_t* p, std::size_t n, bool more) {
    if (n > kBatch) die("internal: send part exceeds the bounded batch");
    const ssize_t r = ::send(op, p, n, more ? MSG_MORE : 0);
    if (r < 0) die(errno == EINTR ? "send interrupted (state not guaranteed)" : "send failed");
    if (static_cast<std::size_t>(r) != n) die("send did not accept the full offered part");
  }
  // Splits into bounded parts; every part but a final one carries MSG_MORE.
  void sendAll(const std::uint8_t* p, std::size_t n, bool more) {
    while (n > kBatch) {
      sendOne(p, kBatch, true);
      p += kBatch;
      n -= kBatch;
    }
    sendOne(p, n, more);
  }
  void flush() {
    if (!buf.empty()) {
      sendAll(buf.data(), buf.size(), true);
      buf.clear();
    }
  }
  void update(const void* data, std::size_t size) {
    if (failed) throw std::runtime_error("identity: AF_ALG sha256 backend already failed");
    if (finished) die("used after finalization");
    const auto* p = static_cast<const std::uint8_t*>(data);
    if (size >= kBatch) {
      flush();
      sendAll(p, size, true);
      return;
    }
    if (buf.size() + size > kBatch) flush();
    buf.insert(buf.end(), p, p + size);
  }
  Digest finish() {
    if (failed) throw std::runtime_error("identity: AF_ALG sha256 backend already failed");
    if (finished) die("finalized twice");
    finished = true;
    // Last part WITHOUT MSG_MORE finalizes the hash; with nothing batched it is the explicit zero-length final send.
    sendOne(buf.data(), buf.size(), false);
    buf.clear();
    Digest d;
    // One complete recv for the whole 32-byte digest; a short or failed recv is terminal (never append another recv).
    const ssize_t r = ::recv(op, d.data(), d.size(), 0);
    if (r < 0) die(errno == EINTR ? "result recv interrupted" : "result recv failed");
    if (static_cast<std::size_t>(r) != d.size()) die("result recv returned a short digest");
    return d;
  }
};
#else
struct FrameIdentity::Accel {};
#endif

FrameIdentity::~FrameIdentity() = default;

const char* FrameIdentity::backendName() const noexcept { return accel_ ? "af_alg-sha256" : "scalar-sha256"; }

void FrameIdentity::feed(const void* data, std::size_t size) {
#if defined(__linux__)
  if (accel_) {
    accel_->update(data, size);
    return;
  }
#endif
  sha_.update(data, size);
}

FrameIdentity::FrameIdentity(const FrameMeta& m)
    : hasAlpha_(m.channels == "RGBA"), fx_(m.format[0]), fy_(m.format[1]), w_(m.format[2]), h_(m.format[3]),
      l_(m.bbox[0]), b_(m.bbox[1]), r_(m.bbox[2]), t_(m.bbox[3]) {
  validateMeta(m);
  const std::uint64_t pixels = mulChecked(static_cast<std::uint64_t>(w_), static_cast<std::uint64_t>(h_));
  expected_ = pixels;
  const std::uint64_t lanes = hasAlpha_ ? 4 : 3;
  const std::uint64_t bytes = mulChecked(mulChecked(pixels, lanes), 4);
#if defined(__linux__)
  {
    // Backend decision before ANY byte (including the MA1E metadata) is provided.
    std::unique_ptr<Accel> a(new Accel());
    if (a->open()) accel_ = std::move(a);
  }
#endif
  struct FeedSink {
    FrameIdentity* self;
    void update(const void* d, std::size_t n) { self->feed(d, n); }
  } sink{this};
  Record<FeedSink> r(sink);
  feed("MA1E", 4);
  r.u32(2);
  r.str(m.role);
  r.i64(m.frame);
  r.i64(m.rangeFirst);
  r.i64(m.rangeLast);
  r.i64(m.time.num); r.i64(m.time.den);
  r.i64(m.timeOrigin.num); r.i64(m.timeOrigin.den);
  r.i64(m.fps.num); r.i64(m.fps.den);
  r.i64(m.par.num);
  r.i64(m.par.den);
  r.str(m.view);
  for (const Rational& p : m.proxy) { r.i64(p.num); r.i64(p.den); }
  for (int i = 0; i < 4; ++i) r.i64(m.format[i]);
  for (int i = 0; i < 4; ++i) r.i64(m.bbox[i]);  // full reported bbox, overhang included
  r.u8(hasAlpha_ ? 0x0F : 0x07);  // presence mask: R=1 G=2 B=4 A=8
  r.u64(pixels);
  r.u64(bytes);
}

void FrameIdentity::zeros(std::uint64_t pixels) {
  static const std::uint8_t z[16 * 256] = {};
  const std::size_t per = hasAlpha_ ? 16 : 12;
  while (pixels > 0) {
    const std::uint64_t n = std::min<std::uint64_t>(256, pixels);
    feed(z, per * static_cast<std::size_t>(n));
    pixels -= n;
  }
}

void FrameIdentity::verbatim(const std::uint8_t* px, std::uint64_t pixels) {
  if (hasAlpha_) {
    feed(px, static_cast<std::size_t>(pixels) * 16);
    return;
  }
  std::uint8_t tmp[12 * 256];
  std::uint64_t done = 0;
  while (done < pixels) {
    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(256, pixels - done));
    for (std::size_t i = 0; i < n; ++i) std::memcpy(tmp + 12 * i, px + 16 * (done + i), 12);
    feed(tmp, 12 * n);
    done += n;
  }
}

void FrameIdentity::addPixels(const std::uint8_t* rgbaLE, std::size_t pixels) {
  if (pixels > expected_ - seen_) throw std::runtime_error("identity: more pixels than the format covers");
  seen_ += pixels;
  // Covered columns of the current row: [cl, cr) = [max(l,fx), min(r,fx+w)) in host x.
  const std::int64_t cl = std::max(l_, fx_) - fx_;
  const std::int64_t cr = std::max(cl, std::min(r_, fx_ + w_) - fx_);
  std::size_t at = 0;
  while (at < pixels) {
    const std::int64_t y = fy_ + row_;
    const bool rowCovered = y >= b_ && y < t_ && cr > cl;
    const std::int64_t room = w_ - col_;
    const std::size_t n = static_cast<std::size_t>(std::min<std::int64_t>(room, static_cast<std::int64_t>(pixels - at)));
    // split [col_, col_+n) into outside-left / covered / outside-right.
    std::int64_t c = col_;
    const std::int64_t end = col_ + static_cast<std::int64_t>(n);
    while (c < end) {
      std::int64_t seg, covered;
      if (!rowCovered) { seg = end - c; covered = 0; }
      else if (c < cl) { seg = std::min(end, cl) - c; covered = 0; }
      else if (c < cr) { seg = std::min(end, cr) - c; covered = 1; }
      else { seg = end - c; covered = 0; }
      if (covered) verbatim(rgbaLE + 16 * (at + static_cast<std::size_t>(c - col_)), static_cast<std::uint64_t>(seg));
      else zeros(static_cast<std::uint64_t>(seg));
      c += seg;
    }
    at += n;
    col_ += static_cast<std::int64_t>(n);
    if (col_ == w_) { col_ = 0; ++row_; }
  }
}

Digest FrameIdentity::finish() {
  if (seen_ != expected_) throw std::runtime_error("identity: format pixel count mismatch");
#if defined(__linux__)
  if (accel_) return accel_->finish();
#endif
  return sha_.finish();
}

Digest sequenceDigest(const std::string& role, const std::vector<Digest>& frames) {
  Sha256 s;
  Record r(s);
  s.update("MA1S", 4);
  r.u32(2);
  r.str(role);
  r.u64(frames.size());
  for (const Digest& d : frames) s.update(d.data(), d.size());
  return s.finish();
}

}  // namespace shiftloom::ma

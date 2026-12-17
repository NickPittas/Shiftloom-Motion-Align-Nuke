#include "engine/perf/Sampling.h"

#include <cstring>
#include <map>
#include <tuple>

#include "engine/perf/Images.h"

namespace shiftloom::ma::perf {
namespace {

constexpr std::uint32_t kMaxSide = 16384;
constexpr std::uint64_t kMaxMessage = 134217792;
// GIMM-VFI and BiM-VFI (T3b): 1 GiB + 64, the same bound as the Rife.cpp worker for these models.
constexpr std::uint64_t kMaxMessageVfi = 1073741824ull + 64;
constexpr std::uint64_t maxMessageFor(RifeBackend backend) {
  return backend == RifeBackend::Gimm || backend == RifeBackend::Bim ? kMaxMessageVfi : kMaxMessage;
}
constexpr std::uint32_t kColorPolicy = 2;
// The app's sampling.rs:216-241 allowance terms: the largest recipe the writer accepts (MAX_JSON) and the free
// destination reserve beyond the pictures (DISK_RESERVE).
constexpr std::uint64_t kMaxRecipe = 16ull << 20;
constexpr std::uint64_t kDiskReserve = 64ull << 20;

struct Donor {
  DonorProof proof;
  Picture picture;
};

class Keyer {
 public:
  void put(const void* data, std::size_t size) {
    std::uint8_t length[8];
    for (int i = 0; i < 8; ++i) length[i] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(size) >> (8 * i));
    sha_.update(length, 8);
    sha_.update(data, size);
  }
  void put(const std::string& s) { put(s.data(), s.size()); }
  template <class T>
  void number(T value) {
    std::uint8_t bytes[sizeof(T)];
    for (std::size_t i = 0; i < sizeof(T); ++i) bytes[i] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> (8 * i));
    put(bytes, sizeof(T));
  }
  std::string finish() { return toHex(sha_.finish()); }

 private:
  Sha256 sha_;
};

// Content identity of one synthesized picture: donors, exact fraction, colour revision and the worker that made it.
std::string slotKey(const RifeIdentity& ready, const Rate& rate, const Donor& a, const Donor& b, std::uint64_t fractionBits) {
  Keyer k;
  k.put(std::string("shiftloom-comp-motion-align-sample-v1"));
  for (const Donor* d : {&a, &b}) {
    k.number(d->proof.graph);
    k.number(d->proof.native);
    k.put(d->proof.pixelSha256);
  }
  k.number(rate.num);
  k.number(rate.den);
  k.number(a.proof.width);
  k.number(a.proof.height);
  k.number(a.proof.originX);
  k.number(a.proof.originY);
  k.number(static_cast<std::uint8_t>(a.picture.alpha == Alpha::Straight));
  k.number(kColorPolicy);
  k.number(fractionBits);
  for (const std::string* field : {&ready.protocol, &ready.adapter, &ready.backend, &ready.device, &ready.deviceName, &ready.python,
                                   &ready.torch, &ready.sourceTreeSha256, &ready.flownetSha256, &ready.runtimeLockSha256,
                                   &ready.manifestSha256, &ready.workerSha256})
    k.put(*field);
  return k.finish();
}

bool opaque(const Picture& p) {
  if (p.alpha == Alpha::None) return true;
  for (std::size_t i = 3; i < p.rgba.size(); i += 4)
    if (p.rgba[i] < 1.0f - 1.0f / 512.0f) return false;
  return true;
}

}  // namespace

std::string pixelDigest(const Picture& picture) { return sha256Hex(picture.rgba.data(), picture.rgba.size() * sizeof(float)); }

bool samePicture(const DonorProof& proof, const Picture& p) {
  return p.width == proof.width && p.height == proof.height && p.originX == proof.originX && p.originY == proof.originY &&
         pixelDigest(p) == proof.pixelSha256;
}

SamplesData stageSamples(const Inputs& inputs, const std::vector<ResolvedSample>& resolved, RifeBackend backend,
                         const RifeFactory& factory, FrameReader& reader, InputIdentity& identity, SlotStore& store,
                         const CancelFn& cancelled, const std::function<void(float)>& progress) {
  checkCancel(cancelled);
  if (resolved.size() != inputs.targetCount) refuse("the sample rows do not match the Target rows");
  const DonorTable& table = inputs.coverage;
  SamplesData out;
  out.backend = backend;
  out.veto = inputs.sourceVeto;

  struct Want {
    std::uint32_t lo, hi;
    std::uint64_t bits;
    std::size_t row;
  };
  std::vector<Want> requests;
  std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint64_t>, std::uint32_t> seen;
  for (std::size_t row = 0; row < resolved.size(); ++row) {
    const ResolvedSample& sample = resolved[row];
    SampledRow r;
    std::memcpy(&r.phaseBits, &sample.phase, sizeof r.phaseBits);
    r.reason = sample.reason;
    r.protect = sample.protect;
    r.constrained = sample.constrained;
    r.op = sample.op.kind;
    r.index = sample.op.a;
    if (sample.op.kind == SampleOpKind::Between) {
      const std::size_t a = sample.op.a, b = sample.op.b;
      if (b != a + 1 || b >= table.frames.size() || table.native[b] - table.native[a] != 1 || inputs.sourceVeto[b])
        refuse("Target row " + std::to_string(row) + " has no adjacent Source pair");
      std::uint64_t bits = 0;
      std::memcpy(&bits, &sample.op.fraction, sizeof bits);
      const auto at = seen.emplace(std::make_tuple(sample.op.a, sample.op.b, bits), static_cast<std::uint32_t>(requests.size()));
      if (at.second) requests.push_back({sample.op.a, sample.op.b, bits, row});
      r.index = at.first->second;
    }
    out.rows.push_back(r);
  }
  if (requests.empty()) return out;
  if (!factory) refuse("no qualified RIFE profile was given");

  // Bounded destination preflight, mirroring the app's sampling.rs:216-241: the deduplicated requests' actual
  // output picture bytes — each request's own pair data window, which the analysis lets vary between Source
  // frames — plus the largest recipe allowance and the free destination reserve, in checked arithmetic, before
  // the first worker opens. Only sizes accumulate; no picture is held. Empty requests never reach here; they
  // bypass RIFE above.
  struct Window {
    std::uint64_t pixels;
    std::uint32_t width, height;
    std::int64_t originX, originY;
    Alpha alpha;
  };
  std::map<std::uint32_t, Window> windows;
  std::uint64_t totalBytes = 0;
  for (const Want& want : requests) {
    checkCancel(cancelled);
    const std::string at = "Target row " + std::to_string(want.row) + ", Source pair " + std::to_string(want.lo) + "/" +
                           std::to_string(want.hi) + ": ";
    Window w[2];
    for (std::size_t i = 0; i < 2; ++i) {
      const std::uint32_t index = i == 0 ? want.lo : want.hi;
      const auto known = windows.find(index);
      if (known != windows.end()) {
        w[i] = known->second;
        continue;
      }
      checkCancel(cancelled);
      const Picture p = readFrame(reader, Role::Source, table.frames[index]);
      // The analysis staged this frame's identity; only pixels that still match it may be sized here.
      if (!identity.verify(Role::Source, table.frames[index], p))
        refuse(at + "the Source frame changed since the analysis staged it");
      const std::uint64_t pixels = static_cast<std::uint64_t>(p.width) * p.height;
      if (p.width < 1 || p.width > kMaxSide || p.height < 1 || p.height > kMaxSide ||
          17 + 24 * pixels > maxMessageFor(backend) || 9 + 12 * pixels > maxMessageFor(backend))
        refuse("the Source size " + std::to_string(p.width) + "x" + std::to_string(p.height) + " is too large for RIFE");
      w[i] = Window{pixels, p.width, p.height, p.originX, p.originY, p.alpha};
      windows.emplace(index, w[i]);
    }
    if (w[0].width != w[1].width || w[0].height != w[1].height || w[0].originX != w[1].originX ||
        w[0].originY != w[1].originY || w[0].alpha != w[1].alpha)
      refuse(at + "the two Source frames differ in geometry or alpha");
    const std::uint64_t perPicture = w[0].pixels * 16;
    if (perPicture > ~std::uint64_t(0) - totalBytes) refuse("the synthesized pictures are too large");
    totalBytes += perPicture;
  }
  if (totalBytes > ~std::uint64_t(0) - kMaxRecipe - kDiskReserve) refuse("the synthesized pictures are too large");
  const std::uint64_t needed = totalBytes + kMaxRecipe + kDiskReserve;
  std::string reserveError;
  if (!store.reserve(needed, reserveError))
    refuse("the sample destination is " + reserveError + " for " + std::to_string(requests.size()) + " synthesized pictures");
  std::unique_ptr<RifeSampler> session = factory(backend, cancelled, reserveError);
  checkCancel(cancelled);
  if (!session) refuse(reserveError.empty() ? std::string("no qualified RIFE profile was given") : reserveError);
  const RifeIdentity ready = session->identity();

  std::map<std::uint32_t, DonorProof> proofs;
  std::vector<Donor> held;  // at most the two donors of the current request
  for (std::size_t slot = 0; slot < requests.size(); ++slot) {
    const Want& want = requests[slot];
    const std::string at = "Target row " + std::to_string(want.row) + ", Source pair " + std::to_string(want.lo) + "/" +
                           std::to_string(want.hi) + ": ";
    for (std::size_t i = held.size(); i-- > 0;)
      if (held[i].proof.index != want.lo && held[i].proof.index != want.hi) held.erase(held.begin() + static_cast<std::ptrdiff_t>(i));
    for (const std::uint32_t index : {want.lo, want.hi}) {
      bool have = false;
      for (const Donor& d : held) have = have || d.proof.index == index;
      if (have) continue;
      checkCancel(cancelled);
      Donor d;
      d.picture = readFrame(reader, Role::Source, table.frames[index]);
      // The analysis staged this frame's identity; only pixels that still match it may be synthesized. A change
      // caught here refuses even if it were changed back before publication.
      if (!identity.verify(Role::Source, table.frames[index], d.picture))
        refuse(at + "the Source frame changed since the analysis staged it");
      d.proof.index = index;
      d.proof.graph = table.frames[index];
      d.proof.native = table.native[index];
      d.proof.pixelSha256 = pixelDigest(d.picture);
      d.proof.width = d.picture.width;
      d.proof.height = d.picture.height;
      d.proof.originX = d.picture.originX;
      d.proof.originY = d.picture.originY;
      proofs[index] = d.proof;
      held.push_back(std::move(d));
    }
    const Donor *a = nullptr, *b = nullptr;
    for (const Donor& d : held) {
      if (d.proof.index == want.lo) a = &d;
      if (d.proof.index == want.hi) b = &d;
    }
    if (!a || !b) broke(at + "the donors were not loaded");
    if (a->proof.width != b->proof.width || a->proof.height != b->proof.height || a->proof.originX != b->proof.originX ||
        a->proof.originY != b->proof.originY || a->picture.alpha != b->picture.alpha)
      refuse(at + "the two Source frames differ in geometry or alpha");
    if (a->picture.alpha == Alpha::Straight && (!opaque(a->picture) || !opaque(b->picture)))
      refuse(at + "RIFE needs opaque Source frames");
    const std::uint32_t width = a->proof.width, height = a->proof.height;
    const std::uint64_t pixels = static_cast<std::uint64_t>(width) * height;
    if (width < 1 || width > kMaxSide || height < 1 || height > kMaxSide || 17 + 24 * pixels > maxMessageFor(backend) ||
        9 + 12 * pixels > maxMessageFor(backend))
      refuse("the Source size " + std::to_string(width) + "x" + std::to_string(height) + " is too large for RIFE");
    std::string error;
    checkCancel(cancelled);
    double fraction = 0.0;
    std::memcpy(&fraction, &want.bits, sizeof fraction);
    Picture image;
    const bool ok = session->interpolate(a->picture, b->picture, fraction, image, error);
    checkCancel(cancelled);
    if (!ok) broke(at + error);
    if (image.width != width || image.height != height || image.rgba.size() != pixels * 4)
      broke(at + "the synthesized picture has another size");
    // The worker returns RGB only, so alpha is blended from the two donors at the fraction. Donors without an alpha
    // channel give opaque output. Premultiplied donors give premultiplied RGB, stored un-premultiplied because the slot is Straight.
    const bool hasAlpha = a->picture.alpha != Alpha::None;
    const bool premultiplied = a->picture.alpha == Alpha::Premultiplied;
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) {
      const float al = hasAlpha ? static_cast<float>((1.0 - fraction) * a->picture.rgba[i] + fraction * b->picture.rgba[i])
                                : 1.0f;
      image.rgba[i] = al;
      if (premultiplied) {
        for (std::size_t c = i - 3; c < i; ++c) image.rgba[c] = al > 0.0f ? image.rgba[c] / al : 0.0f;
      }
    }
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(image.rgba.data());
    const std::size_t size = image.rgba.size() * sizeof(float);
    Slot s;
    s.key = slotKey(ready, table.rate, *a, *b, want.bits);
    s.payloadSha256 = sha256Hex(bytes, size);
    s.bytes = size;
    s.width = width;
    s.height = height;
    s.originX = a->proof.originX;
    s.originY = a->proof.originY;
    s.alpha = a->picture.alpha == Alpha::None ? Alpha::None : Alpha::Straight;
    s.lo = want.lo;
    s.hi = want.hi;
    s.fractionBits = want.bits;
    s.proof[0] = a->proof;
    s.proof[1] = b->proof;
    if (!store.put(static_cast<std::uint32_t>(slot), bytes, size, error)) broke(at + "cannot save the sample: " + error);
    out.slots.push_back(std::move(s));
    progress(static_cast<float>(slot + 1) / static_cast<float>(requests.size()));
  }
  std::string error;
  if (session && !session->finish(error)) {
    checkCancel(cancelled);
    broke(error);
  }
  checkCancel(cancelled);
  out.ready = ready;
  for (const auto& p : proofs) out.donors.push_back(p.second);
  return out;
}

}  // namespace shiftloom::ma::perf

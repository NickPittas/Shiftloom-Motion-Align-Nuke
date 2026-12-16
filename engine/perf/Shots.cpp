#include "engine/perf/Follow.h"
#include "framerepair/Memory.h"
#include "engine/perf/Shots.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "engine/perf/Images.h"

namespace shiftloom::ma::perf {
namespace {

constexpr int kW = 640, kH = 360;
constexpr std::size_t kCells = static_cast<std::size_t>(kW) * kH;
constexpr std::int64_t kCutSum = 20 * static_cast<std::int64_t>(kCells);
constexpr std::uint64_t kMaxPixels = 16777216;

constexpr std::uint64_t kSlack = 64ull << 20;
constexpr std::uint64_t kMaxPairs = 2000000;

std::uint64_t checkedPixels(std::uint32_t w, std::uint32_t h, const std::string& what) {
  const std::uint64_t pixels = static_cast<std::uint64_t>(w) * h;
  if (pixels == 0 || pixels > kMaxPixels)
    refuse("the " + what + " size " + std::to_string(w) + "x" + std::to_string(h) + " is unusable for analysis");
  return pixels;
}

std::int64_t planeSad(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
  std::int64_t sum = 0;
  for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
  return sum;
}

// The app's cut proxy: exact-footprint area average of the placed premultiplied linear picture, Rec.709 luma, ties even.
void proxyPlane(const Picture& p, std::vector<std::uint8_t>& out, const CancelFn& cancelled) {
  const double fw = p.formatWidth, fh = p.formatHeight;
  const bool straight = p.alpha == Alpha::Straight;
  std::vector<float> acc(kCells * 3, 0.0f);
  const double cellArea = (fw * fh) / static_cast<double>(kCells);
  const auto clampIndex = [](double v, int n) { return static_cast<int>(std::min(std::max(v, 0.0), static_cast<double>(n) - 1.0)); };
  for (std::int64_t y = 0; y < p.height; ++y) {
    if (y % 32 == 0) checkCancel(cancelled);
    const std::int64_t ty = y + p.originY;
    if (ty < 0 || ty >= static_cast<std::int64_t>(p.formatHeight)) continue;
    const int cy0 = clampIndex(std::floor(static_cast<double>(ty) * kH / fh), kH);
    const int cy1 = clampIndex(std::ceil(static_cast<double>(ty + 1) * kH / fh), kH);
    for (std::int64_t x = 0; x < p.width; ++x) {
      const std::int64_t tx = x + p.originX;
      if (tx < 0 || tx >= static_cast<std::int64_t>(p.formatWidth)) continue;
      const float* px = &p.rgba[static_cast<std::size_t>(y * p.width + x) * 4];
      const float k = straight ? px[3] : 1.0f;
      const float r = px[0] * k, g = px[1] * k, b = px[2] * k;
      if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) continue;
      const int cx0 = clampIndex(std::floor(static_cast<double>(tx) * kW / fw), kW);
      const int cx1 = clampIndex(std::ceil(static_cast<double>(tx + 1) * kW / fw), kW);
      for (int cx = cx0; cx <= cx1; ++cx) {
        const double ox = std::min(static_cast<double>(tx + 1), static_cast<double>(cx + 1) * fw / kW) -
                          std::max(static_cast<double>(tx), static_cast<double>(cx) * fw / kW);
        if (ox <= 0.0) continue;
        for (int cy = cy0; cy <= cy1; ++cy) {
          const double oy = std::min(static_cast<double>(ty + 1), static_cast<double>(cy + 1) * fh / kH) -
                            std::max(static_cast<double>(ty), static_cast<double>(cy) * fh / kH);
          if (oy <= 0.0) continue;
          const float w = static_cast<float>(ox * oy);
          const std::size_t at = static_cast<std::size_t>(cy * kW + cx) * 3;
          acc[at] += r * w;
          acc[at + 1] += g * w;
          acc[at + 2] += b * w;
        }
      }
    }
  }
  out.assign(kCells, 0);
  const float area = static_cast<float>(cellArea);
  for (std::size_t i = 0; i < kCells; ++i) {
    const float yf = (0.2126f * acc[i * 3] + 0.7152f * acc[i * 3 + 1] + 0.0722f * acc[i * 3 + 2]) * 255.0f / area;
    // Default rounding mode: ties to even.
    out[i] = std::isfinite(yf) ? static_cast<std::uint8_t>(std::nearbyint(std::fmin(std::fmax(yf, 0.0f), 255.0f))) : 0;
  }
}

std::vector<std::pair<std::size_t, std::size_t>> spans(const std::vector<std::size_t>& cuts, std::size_t length) {
  std::vector<std::pair<std::size_t, std::size_t>> out;
  std::size_t begin = 0;
  for (const std::size_t cut : cuts) {
    out.emplace_back(begin, cut);
    begin = cut;
  }
  out.emplace_back(begin, length);
  return out;
}

}  // namespace

Inputs collectShots(const Timeline& target, const Timeline& source, bool mask, bool detectCuts, bool veto,
                    std::uint64_t budget,const FaceProvision& face, FrameReader& reader, InputIdentity& identity, const CancelFn& cancelled,
                    const std::function<void(float)>& progress) {
  const auto ram=fr::availableRam();
  if (!ram.measured || !budget) refuse("Follow requires a measured memory budget");
  const auto kBudget=std::min<std::uint64_t>({2ull<<30,ram.bytes/4,budget});
  Inputs in;
  in.coverage = performanceTable(source);
  const auto rows = targetRows(target);
  const std::size_t n = rows.size(), m = in.coverage.frames.size();
  if (n == 0) refuse("the Target range has no active rows");
  in.targetStart = target.start;
  in.targetCount = n;
  in.targetFps = target.fps;
  in.mask = mask;
  if (target.fps.num <= 0 || target.fps.den <= 0) refuse("the Target rate is not positive");

  std::uint64_t largest = std::max(checkedPixels(target.formatWidth, target.formatHeight, "Target format"),
                                   checkedPixels(source.formatWidth, source.formatHeight, "Source format"));
  const std::uint64_t rowBytes = 65536ull * (n + m);
  const auto admit = [&](const Picture& p, const std::string& what) {
    largest = std::max(largest, checkedPixels(p.formatWidth, p.formatHeight, what + " format"));
    largest = std::max(largest, checkedPixels(p.width, p.height, what + " data window"));
    const std::uint64_t needed = 96 * largest + rowBytes + kSlack;
    if (needed > kBudget)
      refuse("the analysis needs " + std::to_string(needed) + " bytes of analysis buffers; the limit is " + std::to_string(kBudget));
  };
  {
    const std::uint64_t needed = 96 * largest + rowBytes + kSlack;
    if (needed > kBudget)
      refuse("the analysis needs " + std::to_string(needed) + " bytes of analysis buffers; the limit is " + std::to_string(kBudget));
  }
  const auto record = [&](Role role, std::int64_t frame, const Picture& p) {
    std::string error;
    if (!identity.record(role, frame, p, error)) broke("the analysed input cannot be identified: " + error);
  };

  in.follow={new Follow(in,target,source,cancelled), +[](Follow* f){delete f;}};
  FaceSession session(face, cancelled);
  const float total = static_cast<float>(n + m);
  std::uint64_t seq = 0;
  std::vector<std::uint8_t> previous, current;
  std::vector<std::size_t> targetCuts, sourceCuts, vetoHits;
  bool havePrevious = false;

  try {
    for (std::size_t i = 0; i < n; ++i) {
      checkCancel(cancelled);
      const std::int64_t g = target.start + static_cast<std::int64_t>(i);
      // Held, absent and repeated rows keep their slot without measurement, but render still verifies them.
      const Picture frame = readFrame(reader, Role::Target, g);
      admit(frame, "Target");
      if (frame.formatWidth != target.formatWidth || frame.formatHeight != target.formatHeight)
        refuse("Target: the format changes inside the analysed range");
      record(Role::Target, g, frame);
      Picture maskFrame;
      if (mask) {
        maskFrame = readFrame(reader, Role::Mask, g);
        admit(maskFrame, "Match mask");
        if (maskFrame.formatWidth != target.formatWidth || maskFrame.formatHeight != target.formatHeight)
          refuse("The Match mask must have the Target's size and frames");
        record(Role::Mask, g, maskFrame);
      }
      const FaceKey key{seq++, Stream::Target, g};
      if (!rows[i]) {
        in.follow->push(key,i,nullptr,nullptr);
      } else {
        const Measurement measurement = session.detect(key, frame);
        std::vector<float> plane;
        if (mask) {
          if (maskFrame.alpha == Alpha::None && !maskFrame.scalarMask) refuse("the Match mask carries no coverage");
          plane = maskPlane(maskFrame);
        }
        in.follow->push(measurement.key,i,&measurement,mask ? &plane : nullptr);
        if (detectCuts) {
          proxyPlane(frame, current, cancelled);
          if (havePrevious && planeSad(previous, current) > kCutSum) targetCuts.push_back(i);
          previous.swap(current);
          havePrevious = true;
        }
      }
      progress(static_cast<float>(i + 1) / total);
    }

    havePrevious = false;
    for (std::size_t index = 0; index < m; ++index) {
      checkCancel(cancelled);
      const std::int64_t g = in.coverage.frames[index];
      const Picture frame = readFrame(reader, Role::Source, g);
      admit(frame, "Source");
      if (frame.formatWidth != source.formatWidth || frame.formatHeight != source.formatHeight)
        refuse("Source: the format changes inside the analysed range");
      record(Role::Source, g, frame);
      const Measurement measurement = session.detect(FaceKey{seq++, Stream::Source, g}, frame);
      in.follow->push(measurement.key,index,&measurement,nullptr);
      if (detectCuts || veto) {
        proxyPlane(frame, current, cancelled);
        if (havePrevious && planeSad(previous, current) > kCutSum) {
          if (detectCuts) sourceCuts.push_back(index);
          vetoHits.push_back(index);
        }
        previous.swap(current);
        havePrevious = true;
      }
      progress(static_cast<float>(n + index + 1) / total);
    }
    session.finish();
  } catch (...) {
    session.stop();
    throw;
  }

  in.sourceVeto.assign(m, 0);
  for (const std::size_t j : vetoHits) in.sourceVeto[j] = 1;
  in.targetAdjacent.assign(n, 0);
  for (std::size_t i = 1; i < n; ++i) {
    const bool pair = rows[i] && rows[i - 1] && *rows[i] - *rows[i - 1] == 1;
    in.targetAdjacent[i] = pair ? 1 : 0;

  }

  const auto targetSpans = detectCuts ? spans(targetCuts, n) : spans({}, n);
  const auto sourceSpans = detectCuts ? spans(sourceCuts, m) : spans({}, m);
  if (targetSpans.size() != sourceSpans.size())
    refuse("shot count mismatch: Target " + std::to_string(targetSpans.size()) + " vs Source " + std::to_string(sourceSpans.size()));
  for (std::size_t s = 0; s < targetSpans.size(); ++s) {
    checkCancel(cancelled);
    const auto t = targetSpans[s], src = sourceSpans[s];
    const std::uint64_t q = static_cast<std::uint64_t>(t.second - t.first) * (src.second - src.first);
    if (q > kMaxPairs)
      refuse("a shot pairs " + std::to_string(t.second - t.first) + " Target rows with " + std::to_string(src.second - src.first) +
             " Source rows; the limit is " + std::to_string(kMaxPairs) + " pairs");
    const std::uint64_t needed = rowBytes + 128 * q + kSlack;
    if (needed > kBudget)
      refuse("the shot analysis needs " + std::to_string(needed) + " bytes; the limit is " + std::to_string(kBudget));
    in.shots.push_back(Shot{static_cast<std::uint32_t>(t.first), static_cast<std::uint32_t>(t.second),
                            static_cast<std::uint32_t>(src.first), static_cast<std::uint32_t>(src.second)});
  }
  return in;
}

}  // namespace shiftloom::ma::perf

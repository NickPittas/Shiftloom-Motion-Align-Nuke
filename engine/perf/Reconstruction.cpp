#include "engine/perf/Reconstruction.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "engine/Decision.h"
#include "engine/FastSolve.h"
#include "engine/perf/Images.h"

namespace shiftloom::ma::perf {
namespace {

[[noreturn]] void stale(std::int64_t frame, const char* reason) {
  refuse("Shiftloom Motion Align: Target frame " + std::to_string(frame) + " no longer matches the analysis (" + reason +
         "). Press Analyse again.");
}

Picture verified(RenderSources& s, Role role, std::int64_t frame, std::int64_t targetFrame) {
  const char* reason = role == Role::Target ? "Target changed" : role == Role::Source ? "Source changed" : "mask changed";
  Picture p;
  std::string error;
  if (!s.reader->read(role, frame, p, error) || !p.wellFormed() || !s.identity->verify(role, frame, p)) stale(targetFrame, reason);
  return p;
}

// The app's align to the format grid followed by association: premultiplied, zero outside the data window.
Picture associatedOnFormat(const Picture& p) {
  Picture out;
  out.width = out.formatWidth = p.formatWidth;
  out.height = out.formatHeight = p.formatHeight;
  out.alpha = Alpha::Premultiplied;
  out.rgba.assign(static_cast<std::size_t>(out.width) * out.height * 4, 0.0f);
  const std::int64_t x0 = -p.originX, y0 = -p.originY;
  for (std::int64_t y = 0; y < out.height; ++y) {
    const std::int64_t sy = y + y0;
    if (sy < 0 || sy >= p.height) continue;
    for (std::int64_t x = 0; x < out.width; ++x) {
      const std::int64_t sx = x + x0;
      if (sx < 0 || sx >= p.width) continue;
      const float* px = &p.rgba[static_cast<std::size_t>(sy * p.width + sx) * 4];
      float* o = &out.rgba[static_cast<std::size_t>(y * out.width + x) * 4];
      if (p.alpha == Alpha::None) {
        o[0] = px[0];
        o[1] = px[1];
        o[2] = px[2];
        o[3] = 1.0f;
      } else {
        const float k = p.alpha == Alpha::Straight ? px[3] : 1.0f;
        o[0] = px[0] * k;
        o[1] = px[1] * k;
        o[2] = px[2] * k;
        o[3] = px[3];
      }
    }
  }
  return out;
}

std::size_t reflect101(std::int64_t i, std::int64_t n) {
  if (n <= 1) return 0;
  const std::int64_t period = 2 * (n - 1);
  std::int64_t m = i % period;
  if (m < 0) m += period;
  return static_cast<std::size_t>(m >= n ? period - m : m);
}

// `field`: 640x360 top-down (fx, fy) in field pixels, or null for a plain resize.
std::vector<float> flowWarp(const Picture& donor, const float* field, std::uint32_t w, std::uint32_t h, const CancelFn& cancelled) {
  std::vector<float> out(static_cast<std::size_t>(w) * h * 4);
  const double tw = w, th = h, dw = donor.width, dh = donor.height;
  const std::int64_t sw = donor.width, sh = donor.height;
  constexpr double fw = kProxyWidth, fh = kProxyHeight;
  for (std::uint32_t y = 0; y < h; ++y) {
    if (y % 32 == 0) checkCancel(cancelled);
    for (std::uint32_t x = 0; x < w; ++x) {
      const double gx = static_cast<double>(x) + 0.5, gy = static_cast<double>(y) + 0.5;
      double fx = 0.0, fy = 0.0, scaleX = 1.0, scaleY = 1.0;
      if (field) {
        scaleX = tw / fw;
        scaleY = th / fh;
        const double qx = gx * fw / tw - 0.5, qy = gy * fh / th - 0.5;
        const double flx = std::floor(qx), fly = std::floor(qy);
        const double ax = qx - flx, ay = qy - fly;
        const auto clamp = [](double v, int n) { return static_cast<std::size_t>(std::min(std::max(v, 0.0), static_cast<double>(n - 1))); };
        const std::size_t x0 = clamp(flx, kProxyWidth), x1 = clamp(flx + 1.0, kProxyWidth), y0 = clamp(fly, kProxyHeight),
                          y1 = clamp(fly + 1.0, kProxyHeight);
        const auto mix = [&](std::size_t c) {
          const auto at = [&](std::size_t px, std::size_t py) { return static_cast<double>(field[(py * kProxyWidth + px) * 2 + c]); };
          return (1.0 - ay) * ((1.0 - ax) * at(x0, y0) + ax * at(x1, y0)) + ay * ((1.0 - ax) * at(x0, y1) + ax * at(x1, y1));
        };
        fx = mix(0);
        fy = mix(1);
      }
      const double gpx = gx + fx * scaleX, gpy = gy + fy * scaleY;
      const double dx = gpx * dw / tw - 0.5, dy = gpy * dh / th - 0.5;
      const double flx = std::floor(dx), fly = std::floor(dy);
      const float ax = static_cast<float>(dx - flx), ay = static_cast<float>(dy - fly);
      const std::int64_t x0 = static_cast<std::int64_t>(flx), y0 = static_cast<std::int64_t>(fly);
      const std::size_t xa = reflect101(x0, sw), xb = reflect101(x0 + 1, sw), ya = reflect101(y0, sh), yb = reflect101(y0 + 1, sh);
      float* o = &out[(static_cast<std::size_t>(y) * w + x) * 4];
      for (std::size_t c = 0; c < 4; ++c) {
        const auto at = [&](std::size_t px, std::size_t py) { return donor.rgba[(py * donor.width + px) * 4 + c]; };
        o[c] = (1.0f - ay) * ((1.0f - ax) * at(xa, ya) + ax * at(xb, ya)) + ay * ((1.0f - ax) * at(xa, yb) + ax * at(xb, yb));
      }
    }
  }
  return out;
}

Picture renderRow(const Analysis& a, std::size_t row, RenderSources& s) {
  const Recipe& recipe = a.recipes[row];
  const std::int64_t frame = recipe.targetFrame;
  const Picture target = verified(s, Role::Target, frame, frame);
  if (a.settings.matchMask && s.verifyMask) verified(s, Role::Mask, frame, frame);

  // The donor picture(s) of this row. A held row renders its active row's sample.
  std::size_t donorRow = row;
  std::optional<std::uint32_t> direct;  // sampled: a donor table entry
  Picture synthesized;
  bool synth = false;
  if (a.sampled) {
    SampledRow sample = a.samples.rows[row];
    if (sample.op == SampleOpKind::Hold) {
      donorRow = sample.index;
      sample = a.samples.rows[donorRow];
    }
    if (sample.op == SampleOpKind::Direct) {
      direct = sample.index;
    } else if (sample.op == SampleOpKind::Between) {
      const Slot& slot = a.samples.slots[sample.index];
      for (const DonorProof& proof : slot.proof)
        if (!samePicture(proof, verified(s, Role::Source, proof.graph, frame))) stale(frame, "Source changed");
      std::vector<std::uint8_t> bytes;
      std::string error;
      if (!s.slots || !s.slots->get(sample.index, bytes, error)) stale(frame, "saved sample missing");
      if (bytes.size() != slot.bytes || sha256Hex(bytes.data(), bytes.size()) != slot.payloadSha256)
        stale(frame, "saved sample damaged");
      synthesized.width = slot.width;
      synthesized.height = slot.height;
      synthesized.originX = slot.originX;
      synthesized.originY = slot.originY;
      synthesized.formatWidth = a.sourceWidth;
      synthesized.formatHeight = a.sourceHeight;
      synthesized.alpha = slot.alpha;
      synthesized.rgba.resize(bytes.size() / sizeof(float));
      std::memcpy(synthesized.rgba.data(), bytes.data(), bytes.size());
      synth = true;
    } else {
      stale(frame, "saved sample damaged");
    }
  }

  const int donors = recipe.method >= 2 ? 2 : 1;
  Picture donor[2];
  for (int k = 0; k < donors; ++k) {
    if (synth) {
      donor[k] = std::move(synthesized);
    } else {
      const std::uint32_t index = direct.value_or(recipe.donorIndex[k]);
      donor[k] = verified(s, Role::Source, a.donorFrames[index], frame);
    }
  }

  const std::uint32_t w = s.sourceFormat ? a.sourceWidth : a.targetWidth, h = s.sourceFormat ? a.sourceHeight : a.targetHeight;
  if (recipe.method == 0 && donor[0].isFormatGrid() && donor[0].width == w && donor[0].height == h) {
    Picture out = std::move(donor[0]);
    out.originX = a.originX;
    out.originY = a.originY;
    return out;
  }

  std::vector<std::uint8_t> targetQ;
  std::vector<float> field;
  if (recipe.method != 0) {
    FastPolicyRequest policy;
    policy.expectedLibraryDir = s.expectedOpenCvDir;
    FastPolicyIdentity identity;
    std::string error;
    if (!initializeFastPolicy(policy, identity, error)) broke("OpenCV binding refused: " + error);
    targetQ = analysisQ(target, "Target frame " + std::to_string(frame));
    field.resize(kFieldFloats);
  }
  std::vector<float> warped[2];
  for (int k = 0; k < donors; ++k) {
    if (recipe.method != 0) {
      const std::vector<std::uint8_t> donorQ = analysisQ(donor[k], "Source frame");
      std::string error;
      if (!regenerateFastHostField(targetQ.data(), donorQ.data(), recipe.fieldDigest[k], field.data(), s.cancelled, error)) {
        checkCancel(s.cancelled);
        stale(frame, "Source changed");
      }
      fastFieldToHost(field.data());  // back to top-down
    }
    const Picture image = associatedOnFormat(donor[k]);
    warped[k] = flowWarp(image, recipe.method != 0 ? field.data() : nullptr, w, h, s.cancelled);
  }
  if (donors == 2) {
    const float t = static_cast<float>(std::min(std::max(recipe.weight, 0.0), 1.0));
    for (std::size_t i = 0; i < warped[0].size(); ++i) warped[0][i] = warped[1][i] + (warped[0][i] - warped[1][i]) * t;
  }
  Picture out;
  out.rgba = std::move(warped[0]);
  out.width = out.formatWidth = w;
  out.height = out.formatHeight = h;
  out.originX = a.originX;
  out.originY = a.originY;
  out.alpha = Alpha::Premultiplied;
  return out;
}

}  // namespace

Status render(const Analysis& a, std::int64_t frame, RenderSources& s, Picture& out, Failure& failure) {
  failure = Failure();
  try {
    if (!s.reader || !s.identity) refuse("the host supplied no inputs");
    checkCancel(s.cancelled);
    const std::int64_t row = frame - a.targetStart;
    if (row < 0 || static_cast<std::size_t>(row) >= a.recipes.size())
      out = readFrame(*s.reader, Role::Source, frame);
    else
      out = renderRow(a, static_cast<std::size_t>(row), s);
    return Status::Ok;
  } catch (const Error& e) {
    failure = {isCancelled(s.cancelled) ? Status::Cancelled : e.status, e.what()};
  } catch (const std::bad_alloc&) {
    failure = {Status::Failed, "Motion Align ran out of memory"};
  } catch (const std::exception& e) {
    failure = {Status::Failed, e.what()};
  }
  return failure.status;
}

}  // namespace shiftloom::ma::perf

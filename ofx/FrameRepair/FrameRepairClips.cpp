// Shiftloom Frame Repair OFX bundle (R3.1 T18): Source clip access, identity and the store reader.
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numeric>
#include <string>
#include <vector>

#include "FrameRepairOfx.h"

namespace shiftloom::ofxfr {
namespace {

using ofx::OfxCommon;

// Releases one clip image handle when the read that obtained it ends.
class ImageGuard {
 public:
  ImageGuard(const OfxCommon& common, OfxPropertySetHandle handle) : common_(common), handle_(handle) {}
  ~ImageGuard() {
    if (handle_ != nullptr) common_.suites().imageEffect->clipReleaseImage(handle_);
  }
  ImageGuard(const ImageGuard&) = delete;
  ImageGuard& operator=(const ImageGuard&) = delete;
  OfxPropertySetHandle get() const { return handle_; }

 private:
  const OfxCommon& common_;
  OfxPropertySetHandle handle_;
};

double propDouble(const OfxCommon& common, OfxPropertySetHandle props, const char* name, int index) {
  double value = 0.0;
  check(common.suites().property->propGetDouble(props, name, index, &value), name);
  return value;
}

int propInt(const OfxCommon& common, OfxPropertySetHandle props, const char* name, int index) {
  int value = 0;
  check(common.suites().property->propGetInt(props, name, index, &value), name);
  return value;
}

std::string propString(const OfxCommon& common, OfxPropertySetHandle props, const char* name) {
  std::string value;
  check(ofx::getPropString(common, props, name, value), name);
  return value;
}

// Native frame numbers are whole numbers; anything else is unsupported timing.
bool wholeNumber(double value, std::int64_t* out) {
  if (!std::isfinite(value) || value != std::floor(value)) return false;
  if (std::fabs(value) > 9.0e15) return false;
  *out = static_cast<std::int64_t>(value);
  return true;
}

// Reduced rational num/den with den > 0.
store::Rational reduced(std::int64_t num, std::int64_t den) {
  if (den < 0) {
    num = -num;
    den = -den;
  }
  const std::int64_t g = std::gcd(num < 0 ? -num : num, den);
  store::Rational r;
  r.num = g == 0 ? num : num / g;
  r.den = g == 0 ? den : den / g;
  return r;
}

// A frames-per-second double as a reduced rational (three decimal places are kept).
store::Rational rationalRate(double rate) {
  return reduced(static_cast<std::int64_t>(std::llround(rate * 1000.0)), 1000);
}

}  // namespace

SourceClip::SourceClip(const OfxCommon& common, void* effect) : common_(common), effect_(effect) {
  check(ofx::getClipHandle(common_, effect_, kSourceClip, &clip_), "Source clip handle");
  OfxPropertySetHandle clipProps = nullptr;
  check(common_.suites().imageEffect->clipGetPropertySet(clip_, &clipProps), "Source clip properties");

  const double lo = propDouble(common_, clipProps, kOfxImageEffectPropFrameRange, 0);
  const double hi = propDouble(common_, clipProps, kOfxImageEffectPropFrameRange, 1);
  std::int64_t firstFrame = 0;
  std::int64_t lastFrame = 0;
  if (!wholeNumber(lo, &firstFrame) || !wholeNumber(hi, &lastFrame)) {
    throw fr::Error(fr::ErrorKind::Input,
                    "Source clip frame range is not whole native frames (unsupported timing)");
  }
  if (lastFrame < firstFrame) {
    throw fr::Error(fr::ErrorKind::Input, "Source clip has no frames");
  }
  const double rate = propDouble(common_, clipProps, kOfxImageEffectPropFrameRate, 0);
  if (!std::isfinite(rate) || rate <= 0.0) {
    throw fr::Error(fr::ErrorKind::Input, "Source clip has no positive frame rate");
  }
  first_ = firstFrame;
  count_ = static_cast<std::size_t>(lastFrame - firstFrame + 1);
  fps_ = rationalRate(rate);
}

bool SourceClip::sameTimeline(const SourceClip& other) const {
  return first_ == other.first_ && count_ == other.count_ && fps_.num == other.fps_.num &&
         fps_.den == other.fps_.den;
}

fr::Frame SourceClip::read(std::int64_t frameNumber) const {
  if (frameNumber < first_ || frameNumber - first_ >= static_cast<std::int64_t>(count_)) {
    throw fr::Error(fr::ErrorKind::Input,
                    "frame " + std::to_string(frameNumber) + " is outside the Source clip range");
  }
  const double time = static_cast<double>(frameNumber);
  OfxRectD rod{};
  check(common_.suites().imageEffect->clipGetRegionOfDefinition(clip_, time, &rod),
        "Source region of definition");
  std::int64_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
  if (!wholeNumber(rod.x1, &x1) || !wholeNumber(rod.y1, &y1) || !wholeNumber(rod.x2, &x2) ||
      !wholeNumber(rod.y2, &y2) || x2 <= x1 || y2 <= y1) {
    throw fr::Error(fr::ErrorKind::Input,
                    "frame " + std::to_string(frameNumber) + " has no usable whole region of definition");
  }

  OfxRectD region = rod;
  OfxPropertySetHandle imageHandle = nullptr;
  check(common_.suites().imageEffect->clipGetImage(clip_, time, &region, &imageHandle), "Source image");
  ImageGuard guard(common_, imageHandle);
  const OfxPropertySetHandle props = guard.get();

  const int bx1 = propInt(common_, props, kOfxImagePropBounds, 0);
  const int by1 = propInt(common_, props, kOfxImagePropBounds, 1);
  const int bx2 = propInt(common_, props, kOfxImagePropBounds, 2);
  const int by2 = propInt(common_, props, kOfxImagePropBounds, 3);
  if (bx1 != x1 || by1 != y1 || bx2 != x2 || by2 != y2) {
    throw fr::Error(fr::ErrorKind::Input,
                    "frame " + std::to_string(frameNumber) +
                        " is only partly available (partial read); Frame Repair needs the whole region");
  }

  const std::string depth = propString(common_, props, kOfxImageEffectPropPixelDepth);
  if (depth != kOfxBitDepthFloat) {
    throw fr::Error(fr::ErrorKind::Input, "Source pixel depth must be float (unsupported depth)");
  }
  const std::string components = propString(common_, props, kOfxImageEffectPropComponents);
  int channels = 0;
  if (components == kOfxImageComponentRGBA) {
    channels = 4;
  } else if (components == kOfxImageComponentRGB) {
    channels = 3;
  } else {
    throw fr::Error(fr::ErrorKind::Input, "Source components must be RGBA or RGB (unsupported components)");
  }
  if (propDouble(common_, props, kOfxImagePropPixelAspectRatio, 0) != 1.0) {
    throw fr::Error(fr::ErrorKind::Input, "Source pixel aspect ratio must be 1 (non-square pixels unsupported)");
  }

  fr::Frame frame;
  frame.placement.formatWidth = static_cast<std::uint32_t>(x2 - x1);
  frame.placement.formatHeight = static_cast<std::uint32_t>(y2 - y1);
  frame.placement.originX = x1;
  frame.placement.originY = y1;
  if (channels == 4) {
    const std::string premult = propString(common_, props, kOfxImageEffectPropPreMultiplication);
    frame.alpha = premult == kOfxImagePreMultiplied ? fr::AlphaState::Premultiplied : fr::AlphaState::Straight;
  } else {
    frame.alpha = fr::AlphaState::None;
  }

  const std::uint32_t w = frame.placement.formatWidth;
  const std::uint32_t h = frame.placement.formatHeight;
  frame.image = fr::Image(w, h);

  const int rowBytes = propInt(common_, props, kOfxImagePropRowBytes, 0);
  void* base = nullptr;
  check(common_.suites().property->propGetPointer(props, kOfxImagePropData, 0, &base), "Source pixel data");
  if (base == nullptr) throw fr::Error(fr::ErrorKind::Input, "Source pixel data is missing");

  // Host rows run bottom-up from the bounds origin; row r is at base + r * rowBytes (rowBytes may be negative).
  for (std::uint32_t r = 0; r < h; ++r) {
    const char* rowPtr = static_cast<const char*>(base) + static_cast<std::ptrdiff_t>(r) * rowBytes;
    const float* px = reinterpret_cast<const float*>(rowPtr);
    const std::uint32_t topRow = h - 1 - r;
    for (std::uint32_t c = 0; c < w; ++c) {
      std::array<float, 4>& dst = frame.image.data[static_cast<std::size_t>(topRow) * w + c];
      const float* s = px + static_cast<std::size_t>(c) * channels;
      dst[0] = s[0];
      dst[1] = s[1];
      dst[2] = s[2];
      dst[3] = channels == 4 ? s[3] : 1.0f;
    }
  }
  return frame;
}

store::FrameMeta SourceClip::meta(std::int64_t frameNumber, const fr::Frame& frame) const {
  store::FrameMeta m;
  m.role = "source";
  m.frame = frameNumber;
  m.rangeFirst = first_;
  m.rangeLast = first_ + static_cast<std::int64_t>(count_) - 1;
  // Seconds of the native frame: frame / fps.
  m.time = reduced(frameNumber * fps_.den, fps_.num);
  m.timeOrigin = store::Rational{0, 1};
  m.fps = fps_;
  m.par = store::Rational{1, 1};
  m.view = kViewId;
  m.proxy[0] = store::Rational{1, 1};
  m.proxy[1] = store::Rational{1, 1};
  const std::int64_t x = frame.placement.originX;
  const std::int64_t y = frame.placement.originY;
  const std::int64_t w = frame.placement.formatWidth;
  const std::int64_t h = frame.placement.formatHeight;
  m.format[0] = x;
  m.format[1] = y;
  m.format[2] = w;
  m.format[3] = h;
  m.bbox[0] = x;
  m.bbox[1] = y;
  m.bbox[2] = x + w;
  m.bbox[3] = y + h;
  m.channels = frame.alpha == fr::AlphaState::None ? "RGB" : "RGBA";
  return m;
}

std::vector<std::uint8_t> SourceClip::identityPixels(const fr::Frame& frame) {
  const std::size_t w = frame.image.width;
  const std::size_t h = frame.image.height;
  const std::size_t rowBytes = w * sizeof(std::array<float, 4>);
  std::vector<std::uint8_t> out(rowBytes * h);
  for (std::size_t y = 0; y < h; ++y) {
    // Bottom-to-top output row y comes from top-first picture row h-1-y.
    std::memcpy(out.data() + y * rowBytes, frame.image.data.data() + (h - 1 - y) * w, rowBytes);
  }
  return out;
}

store::InputReader makeInputReader(const SourceClip& clip) {
  return [&clip](const store::InputKey& key, store::FrameConsumer& consumer) {
    if (key.role != store::Role::Source || key.view != kViewId) {
      throw fr::Error(fr::ErrorKind::Input, "Frame Repair reads only the Source input");
    }
    const fr::Frame frame = clip.read(key.frame);
    consumer.image(clip.meta(key.frame, frame));
    const std::vector<std::uint8_t> pixels = SourceClip::identityPixels(frame);
    consumer.pixels(pixels.data(), static_cast<std::size_t>(frame.image.width) * frame.image.height);
  };
}

std::size_t SourceAdapter::count() { return clip_.count(); }

fr::Frame SourceAdapter::read(std::size_t ordinal) {
  const fr::Frame frame = clip_.read(clip_.first() + static_cast<std::int64_t>(ordinal));
  if (frame.alpha == fr::AlphaState::Premultiplied) {
    throw fr::Error(fr::ErrorKind::Input,
                    "premultiplied Source is unsupported for Frame Repair (use an unpremultiplied Source)");
  }
  return frame;
}

fr::Digest SourceAdapter::digest(std::size_t ordinal, const fr::Frame& frame) {
  ma::FrameIdentity identity(clip_.meta(clip_.first() + static_cast<std::int64_t>(ordinal), frame));
  const std::vector<std::uint8_t> pixels = SourceClip::identityPixels(frame);
  identity.addPixels(pixels.data(), static_cast<std::size_t>(frame.image.width) * frame.image.height);
  return identity.finish();
}

}  // namespace shiftloom::ofxfr

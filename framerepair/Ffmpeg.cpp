#include "framerepair/Ffmpeg.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>

#include "framerepair/Process.h"

namespace shiftloom::fr::ffmpeg {
namespace {

constexpr std::uint32_t kMaxSide = 8192;
constexpr std::uint64_t kMaxPixels = 16ull * 1024 * 1024;
constexpr std::size_t kMaxReturnedFrames = 64;
constexpr std::uint64_t kMaxReturnBytes = 512ull * 1024 * 1024;

constexpr float kKr = 0.2126f, kKg = 0.7152f, kKb = 0.0722f;
constexpr float kUScale = 2.0f * (1.0f - kKb);
constexpr float kVScale = 2.0f * (1.0f - kKr);

float linearToSrgb(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }
float srgbToLinear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float unit(float v) { return std::fmin(std::fmax(v, 0.0f), 1.0f); }  // NaN -> 0

Error engine(const std::string& message) { return Error(ErrorKind::Engine, message); }
Error cancelledError() { return Error(ErrorKind::Cancelled, "cancelled"); }

std::unique_ptr<ChildProcess> start(const std::vector<std::string>& args, bool wantInput) {
  ChildProcess::Options options;
  options.wantStdin = wantInput;
  try {
    return ChildProcess::spawn("ffmpeg", args, options);
  } catch (const SpawnError& e) {
    if (e.notFound()) throw engine("FFmpeg was not found on this system's PATH; install FFmpeg to repair duplicates");
    throw engine(std::string("FFmpeg could not be started: ") + e.what());
  }
}

std::vector<std::uint8_t> rgbToYuv444(const Image& img) {
  const std::size_t n = static_cast<std::size_t>(img.width) * img.height;
  std::vector<std::uint8_t> out(3 * n);
  for (std::size_t i = 0; i < n; ++i) {
    const float r = linearToSrgb(unit(img.data[i][0]));
    const float g = linearToSrgb(unit(img.data[i][1]));
    const float b = linearToSrgb(unit(img.data[i][2]));
    const float luma = kKr * r + kKg * g + kKb * b;
    auto code = [](float v, float hi) {
      return static_cast<std::uint8_t>(std::clamp(std::round(v), 16.0f, hi));
    };
    out[i] = code(16.0f + 219.0f * luma, 235.0f);
    out[n + i] = code(128.0f + 224.0f * ((b - luma) / kUScale), 240.0f);
    out[2 * n + i] = code(128.0f + 224.0f * ((r - luma) / kVScale), 240.0f);
  }
  return out;
}

Image yuv444ToRgb(const std::vector<std::uint8_t>& data, std::uint32_t w, std::uint32_t h) {
  const std::size_t n = static_cast<std::size_t>(w) * h;
  Image img(w, h);
  for (std::size_t i = 0; i < n; ++i) {
    const float yy = (static_cast<float>(data[i]) - 16.0f) / 219.0f;
    const float uu = (static_cast<float>(data[n + i]) - 128.0f) / 224.0f;
    const float vv = (static_cast<float>(data[2 * n + i]) - 128.0f) / 224.0f;
    const float r = yy + kVScale * vv;
    const float b = yy + kUScale * uu;
    const float g = (yy - kKr * r - kKb * b) / kKg;
    img.data[i] = {unit(srgbToLinear(r)), unit(srgbToLinear(g)), unit(srgbToLinear(b)), 1.0f};
  }
  return img;
}

// Every exit reaps the owned child, then settles its pipe threads.
struct Settle {
  ChildProcess& child;
  std::thread &writer, &reader, &drain;
  bool exited = false;
  ~Settle() {
    if (!exited) child.killAndWait();
    for (std::thread* t : {&writer, &reader, &drain})
      if (t->joinable()) t->join();
  }
};

// One ffmpeg run: writes `input`, keeps output frames 1..q-1 of `frameBytes`.
std::vector<std::vector<std::uint8_t>> interpolate(const std::vector<std::uint8_t>& input, std::uint32_t w,
                                                   std::uint32_t h, std::size_t q, std::size_t frameBytes,
                                                   const CancelFn& cancel) {
  const std::vector<std::string> args = {
      "ffmpeg", "-hide_banner", "-loglevel", "error",
      "-f", "rawvideo", "-pix_fmt", "yuv444p",
      "-video_size", std::to_string(w) + "x" + std::to_string(h),
      "-framerate", "1",
      "-i", "pipe:0",
      "-vf", "minterpolate=fps=" + std::to_string(q) + ":mi_mode=mci:me_mode=bidir:scd=none",
      "-f", "rawvideo", "-pix_fmt", "yuv444p", "-"};
  if (cancel()) throw cancelledError();
  std::unique_ptr<ChildProcess> child = start(args, true);

  std::vector<std::vector<std::uint8_t>> kept;
  std::string readError, tail;
  std::thread writer, reader, drain;
  Settle settle{*child, writer, reader, drain};

  writer = std::thread([&] {
    child->writeAll(input.data(), input.size());  // a broken pipe is left to the exit status
    child->closeStdin();
  });
  reader = std::thread([&] {
    try {
      std::size_t index = 0;
      std::vector<std::uint8_t> frame(frameBytes);
      for (;;) {
        std::size_t filled = 0;
        while (filled < frameBytes) {
          const long got = child->readStdout(frame.data() + filled, frameBytes - filled);
          if (got < 0) {
            readError = "reading the FFmpeg output failed";
            return;
          }
          if (got == 0) break;
          filled += static_cast<std::size_t>(got);
        }
        if (filled == 0) return;
        if (filled != frameBytes) {
          readError = "the FFmpeg output ended mid-frame";
          return;
        }
        if (index >= 1 && index < q) kept.push_back(frame);
        ++index;
      }
    } catch (const std::exception& e) {
      readError = std::string("reading the FFmpeg output: ") + e.what();
    }
  });
  drain = std::thread([&] {
    char buffer[8192];
    for (;;) {
      const long got = child->readStderr(buffer, sizeof buffer);
      if (got <= 0) return;
      tail.append(buffer, static_cast<std::size_t>(got));
      if (tail.size() > 4096) tail.erase(0, tail.size() - 4096);
    }
  });

  ExitStatus status;
  for (;;) {
    if (cancel()) throw cancelledError();
    try {
      if (child->tryWait(status)) break;
    } catch (const std::runtime_error& e) {
      throw engine(std::string("lost the FFmpeg process: ") + e.what());
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  settle.exited = true;
  writer.join();
  reader.join();
  drain.join();
  if (!readError.empty()) throw engine(readError);
  if (!status.success) {
    std::string last;
    std::size_t end = tail.size();
    for (int lines = 0; lines < 3 && end > 0;) {
      const std::size_t nl = tail.rfind('\n', end - 1);
      const std::size_t begin = nl == std::string::npos ? 0 : nl + 1;
      if (begin < end) {
        last += (lines++ ? " · " : "") + tail.substr(begin, end - begin);
      }
      end = nl == std::string::npos ? 0 : nl;
    }
    if (last.empty()) throw engine("FFmpeg interpolation failed (" + status.text + ")");
    throw engine("FFmpeg interpolation failed: " + last);
  }
  if (kept.size() != q - 1)
    throw engine("FFmpeg returned " + std::to_string(kept.size()) + " interpolated frames; " + std::to_string(q - 1) +
                 " were expected");
  return kept;
}

}  // namespace

void ready(const CancelFn& cancel) {
  static std::atomic<bool> confirmed{false};
  if (cancel()) throw cancelledError();
  if (confirmed.load(std::memory_order_acquire)) return;
  // Allocate on the owner thread. Keep draining on overflow so the child
  // cannot block on stdout while the host is waiting for its exit.
  std::string listing(1024 * 1024, '\0');
  std::size_t used = 0;
  bool invalid = false;
  auto child = start({"ffmpeg", "-hide_banner", "-filters"}, false);
  std::thread writer, reader, drain;
  Settle settle{*child, writer, reader, drain};
  drain = std::thread([&] {
    char buffer[4096];
    while (child->readStderr(buffer, sizeof buffer) > 0) {}
  });
  reader = std::thread([&] {
    char buffer[4096];
    for (;;) {
      const long got = child->readStdout(buffer, sizeof buffer);
      if (got < 0) invalid = true;
      if (got <= 0) return;
      const auto count = static_cast<std::size_t>(got);
      if (count > listing.size() - used) {
        invalid = true;
        continue;
      }
      std::copy_n(buffer, count, listing.data() + used);
      used += count;
    }
  });
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  ExitStatus status;
  while (!child->tryWait(status)) {
    if (cancel()) throw cancelledError();
    if (std::chrono::steady_clock::now() >= deadline)
      throw engine("FFmpeg did not list its filters within ten seconds");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  settle.exited = true;
  reader.join();
  drain.join();
  if (cancel()) throw cancelledError();
  if (invalid) throw engine("FFmpeg returned an unreadable or oversized filter list");
  listing.resize(used);
  if (!status.success) throw engine("FFmpeg could not list its filters; repair duplicates is unavailable");
  if (listing.find("minterpolate") == std::string::npos)
    throw engine("this FFmpeg build has no minterpolate filter; repair duplicates is unavailable");
  confirmed.store(true, std::memory_order_release);
}

std::size_t checkedInterpolationSize(std::uint32_t width, std::uint32_t height, std::size_t span) {
  if (width > kMaxSide || height > kMaxSide)
    throw engine("the anchors exceed the 8192 px side limit for in-memory interpolation");
  const std::uint64_t pixels = static_cast<std::uint64_t>(width) * height;
  if (pixels > kMaxPixels) throw engine("the anchors exceed the 16777216 pixel limit for in-memory interpolation");
  if (span < 2) throw engine("the interpolation span must be at least two frames; there are no interior frames");
  const std::size_t returned = span - 1;
  if (returned > kMaxReturnedFrames)
    throw engine("the interpolation span returns " + std::to_string(returned) + " frames; the limit is 64");
  const std::uint64_t bytes = pixels * 3 * returned;
  if (bytes > kMaxReturnBytes)
    throw engine("the interpolated output would buffer " + std::to_string(bytes) + " bytes; the limit is 536870912");
  return returned;
}

std::vector<Image> interpolateAnchors(const Image& a, const Image& b, std::size_t span, const CancelFn& cancel) {
  if (a.empty() || b.empty()) throw engine("an anchor picture is empty");
  if (a.width != b.width || a.height != b.height) throw engine("the anchors differ in geometry");
  const std::size_t returned = checkedInterpolationSize(a.width, a.height, span);
  ready(cancel);
  if (cancel()) throw cancelledError();
  std::vector<std::uint8_t> input = rgbToYuv444(a);
  if (cancel()) throw cancelledError();
  const std::vector<std::uint8_t> second = rgbToYuv444(b);
  const std::size_t frameBytes = input.size();
  input.reserve(3 * frameBytes);  // A, B, B
  input.insert(input.end(), second.begin(), second.end());
  input.insert(input.end(), second.begin(), second.end());
  const auto raw = interpolate(input, a.width, a.height, span, frameBytes, cancel);
  std::vector<Image> out;
  out.reserve(returned);
  for (const auto& frame : raw) {
    if (cancel()) throw cancelledError();
    out.push_back(yuv444ToRgb(frame, a.width, a.height));
  }
  return out;
}

}  // namespace shiftloom::fr::ffmpeg

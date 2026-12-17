#include "engine/perf/Worker.h"

#include <cerrno>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace shiftloom::ma::perf {
namespace {

constexpr float kAlphaFloor = 1e-6f;

float linearToSrgb(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }

}  // namespace

void workerNotProvisioned(const std::string& subject, const std::string& what) {
  broke("Motion Align " + subject + " measurements are not provisioned: missing " + what);
}

std::string readFile(const std::string& path, const std::string& what, std::size_t limit, const std::string& prefix) {
  const auto file = std::filesystem::u8path(path);
  const auto fail = [&](const char* action, int code) {
    const auto detail = code ? " (errno " + std::to_string(code) + ")" : std::string();
    broke(prefix + ": " + std::string(action) + " " + what + detail + ": " + path);
  };
  errno = 0;
  std::ifstream in(file, std::ios::binary);
  const int openError = errno;
  if (!in) fail("cannot open", openError);
  std::string out;
  char buffer[65536];
  while (in) {
    errno = 0;
    in.read(buffer, sizeof buffer);
    const int readError = errno;
    if (in.bad() || (in.fail() && !in.eof())) fail("cannot read", readError);
    const auto bytes = static_cast<std::size_t>(in.gcount());
    if (bytes > limit - out.size()) fail("oversized", 0);
    out.append(buffer, bytes);
  }
  if (!in.eof()) fail("incomplete read of", 0);
  return out;
}

void toRgb8(const Picture& p, std::vector<std::uint8_t>& rgb, std::vector<std::uint8_t>* valid) {
  const std::size_t w = p.formatWidth, h = p.formatHeight;
  rgb.assign(w * h * 3, 0);
  if (valid) valid->assign(w * h, 0);
  for (std::int64_t y = 0; y < p.height; ++y) {
    const std::int64_t ty = y + p.originY;
    if (ty < 0 || ty >= static_cast<std::int64_t>(h)) continue;
    for (std::int64_t x = 0; x < p.width; ++x) {
      const std::int64_t tx = x + p.originX;
      if (tx < 0 || tx >= static_cast<std::int64_t>(w)) continue;
      const float* px = &p.rgba[(static_cast<std::size_t>(y) * p.width + static_cast<std::size_t>(x)) * 4];
      float v[3] = {px[0], px[1], px[2]};
      if (p.alpha != Alpha::None) {
        const float a = px[3];
        if (!std::isfinite(a) || a <= kAlphaFloor) continue;
        if (p.alpha == Alpha::Premultiplied)
          for (float& c : v) c /= a;
      }
      if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) continue;
      const std::size_t at = static_cast<std::size_t>(ty) * w + static_cast<std::size_t>(tx);
      for (int c = 0; c < 3; ++c) {
        const float clamped = std::fmin(std::fmax(v[c], 0.0f), 1.0f);
        rgb[at * 3 + c] = static_cast<std::uint8_t>(linearToSrgb(clamped) * 255.0f + 0.5f);
      }
      if (valid) (*valid)[at] = 1;
    }
  }
}

float finiteFloat(const Json& v, double scale, const char* what, const std::string& who) {
  const auto invalid = [&]() { broke(who + "'s reply is invalid: " + what); };
  if (v.type != Json::Type::Number || !std::isfinite(v.number)) invalid();
  const float out = static_cast<float>(v.number * scale);
  if (!std::isfinite(out)) invalid();
  return out;
}

std::string workerPython(const std::string& root) {
  const std::filesystem::path base = std::filesystem::u8path(root);
#ifdef _WIN32
  return (base / "venv" / "Scripts" / "python.exe").u8string();
#else
  return (base / "venv" / "bin" / "python").u8string();
#endif
}

void verifyReceipt(const ReceiptSpec& s) {
  namespace fs = std::filesystem;
  const auto notProvisioned = [&](const std::string& what) { workerNotProvisioned(s.subject, what); };
#ifdef _WIN32
  const char* platform = "windows-x86_64";
#else
  const char* platform = "linux-x86_64";
#endif
  const fs::path root = fs::u8path(s.root);
  Json receipt;
  if (!Json::parse(readFile((root / "ready.json").u8string(), "the readiness receipt", 65536, s.prefix), receipt))
    notProvisioned("the readiness receipt is unreadable");
  const Json* v = receipt.get("python");
  if (!v || !v->isString(s.pythonVersion)) notProvisioned("the receipt names another Python than " + s.pythonVersion);
  v = receipt.get("platform");
  if (!v || !v->isString(platform)) notProvisioned(std::string("the receipt is for another platform than ") + platform);
  v = receipt.get("protocol");
  if (!v || !v->isNumber(s.protocol))
    notProvisioned("the receipt names another protocol than " + std::to_string(s.protocol));
  v = receipt.get("model_sha256");
  if (!v || !v->isString(s.modelSha256)) notProvisioned("the receipt names another " + s.subject + " model");
  const std::string lock = readFile(s.lock, "the wheel lock", 65536, s.prefix);
  v = receipt.get("lock_sha256");
  if (!v || !v->isString(sha256Hex(lock.data(), lock.size())))
    notProvisioned("the installed wheel lock does not match the receipt");
  const std::string model = readFile(s.model, "the " + s.subject + " model", s.modelBytes, s.prefix);
  if (model.size() != s.modelBytes || sha256Hex(model.data(), model.size()) != s.modelSha256)
    notProvisioned("the " + s.subject + " model does not match its pinned digest");
  std::error_code ec;
  if (!fs::is_regular_file(fs::u8path(workerPython(s.root)), ec)) notProvisioned("the " + s.subject + " Python environment");
}

std::string exchange(Process& process, const std::vector<std::uint8_t>& request, std::size_t replyLimit,
                     const CancelFn& cancelled, const std::string& who) {
  std::string reply, error;
  const Status status = process.exchange(request, replyLimit, reply, cancelled, error);
  if (status == Status::Cancelled) cancelledError();
  if (status != Status::Ok) broke(who + " stopped: " + error);
  return reply;
}

void stopWorker(Process& process, const std::string& who) {
  if (!process.terminate()) throw WorkerExitUnconfirmed("could not confirm exit of " + who);
}

void finishWorker(Process& process, const CancelFn& cancelled, const std::string& who) {
  std::string error;
  const Status status = process.finish(cancelled, error);
  if (status == Status::Cancelled) cancelledError();
  if (status != Status::Ok) broke(error.empty() ? who + " failed" : who + " failed: " + error);
}

}  // namespace shiftloom::ma::perf

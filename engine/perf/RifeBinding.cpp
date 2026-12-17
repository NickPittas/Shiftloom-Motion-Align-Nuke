#include "engine/perf/RifeBinding.h"

#include <cstring>
#include <filesystem>

#include "framerepair/Rife.h"
#include "framerepair/Ffmpeg.h"

namespace shiftloom::ma::perf {
namespace {

fr::Image toImage(const Picture& p) {
  fr::Image out(p.width, p.height);
  std::memcpy(out.data.data(), p.rgba.data(), p.rgba.size() * sizeof(float));
  return out;
}

class DraftSampler final : public RifeSampler {
 public:
  explicit DraftSampler(CancelFn cancel) : cancel_(std::move(cancel)) {}
  RifeIdentity identity() override {
    RifeIdentity id;
    id.protocol = "rawvideo-yuv444p";
    id.adapter = "minterpolate-v1";
    id.backend = "ffmpeg";
    return id;
  }
  bool interpolate(const Picture& a, const Picture& b, double fraction, Picture& out, std::string& error) override {
    try {
      auto image = fr::ffmpeg::interpolateAt(toImage(a), toImage(b), fraction, [&] { return isCancelled(cancel_); });
      out.width = image.width;
      out.height = image.height;
      out.rgba.resize(image.data.size() * 4);
      std::memcpy(out.rgba.data(), image.data.data(), out.rgba.size() * sizeof(float));
      return true;
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }
  bool finish(std::string&) override { return true; }
 private:
  CancelFn cancel_;
};

class SharedSampler : public RifeSampler {
 public:
  SharedSampler(std::unique_ptr<fr::RifeSession> session, RifeBackend backend, CancelFn cancelled)
      : session_(std::move(session)), backend_(backend), cancelled_(std::move(cancelled)) {}

  // The client checks protocol, adapter and device against its own pinned constants at open and does not expose
  // them; a successful strict open therefore proves them, so the binding persists the verified values. The pinned
  // worker and manifest digests identify that build.
  RifeIdentity identity() override {
    const fr::RifeIdentity& id = session_->identity();
    RifeIdentity out;
    out.protocol = kRifeProtocol;
    out.adapter = kRifeAdapter;
    out.backend = out.device = backend_ == RifeBackend::Cpu ? "cpu" : "cuda";
    out.deviceName = id.deviceName;
    out.python = id.python;
    out.torch = id.torch;
    out.sourceTreeSha256 = toHex(id.sourceTreeSha256);
    out.flownetSha256 = toHex(id.flownetSha256);
    out.runtimeLockSha256 = toHex(id.runtimeLockSha256);
    out.manifestSha256 = toHex(id.manifestSha256);
    out.workerSha256 = toHex(id.workerSha256);
    return out;
  }

  bool interpolate(const Picture& a, const Picture& b, double fraction, Picture& out, std::string& error) override {
    try {
      const fr::Image image = session_->interpolate(toImage(a), toImage(b), fraction, cancel());
      out = Picture();
      out.width = image.width;
      out.height = image.height;
      out.rgba.resize(image.data.size() * 4);
      std::memcpy(out.rgba.data(), image.data.data(), out.rgba.size() * sizeof(float));
      return true;
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }

  bool finish(std::string& error) override {
    try {
      session_->shutdownChecked(cancel());
      return true;
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }

 private:
  fr::CancelFn cancel() const {
    const CancelFn cancelled = cancelled_;
    return [cancelled] { return isCancelled(cancelled); };
  }

  std::unique_ptr<fr::RifeSession> session_;
  RifeBackend backend_;
  CancelFn cancelled_;
};

}  // namespace

RifeFactory makeRifeFactory(const std::string& dataDir, const std::string& workerScript) {
  fr::RifeConfig config;
  config.dataDir = std::filesystem::u8path(dataDir);
  config.workerScript = std::filesystem::u8path(workerScript);
  return [config](RifeBackend backend, const CancelFn& cancelled, std::string& error) -> std::unique_ptr<RifeSampler> {
    try {
      if (backend == RifeBackend::Ffmpeg) return std::make_unique<DraftSampler>(cancelled);
      fr::RifeConfig use = config;
      use.model = backend == RifeBackend::Gimm ? fr::Model::Gimm : backend == RifeBackend::Bim ? fr::Model::Bim : fr::Model::Rife;
      const bool cuda = backend == RifeBackend::Cuda || backend == RifeBackend::Gimm || backend == RifeBackend::Bim;
      auto session = fr::RifeSession::open(use, cuda ? fr::Backend::Cuda : fr::Backend::Cpu,
                                           [cancelled] { return isCancelled(cancelled); });
      return std::make_unique<SharedSampler>(std::move(session), backend, cancelled);
    } catch (const std::exception& e) {
      error = e.what();
      return nullptr;
    }
  };
}

}  // namespace shiftloom::ma::perf

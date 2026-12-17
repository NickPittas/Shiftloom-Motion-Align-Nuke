// Port of src/comp/motion_align/face.rs: the pinned face worker, protocol 1 (tools/motion_align_face.py).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "engine/perf/Common.h"
#include "engine/perf/Process.h"
#include "engine/perf/Worker.h"

namespace shiftloom::ma::perf {

// Host-resolved locations of the app's provisioned face runtime (all UTF-8 paths). Nothing is installed or downloaded.
struct FaceProvision {
  std::string root;       // <data dir>/python/motion-align-face/1.4.0 (holds ready.json and venv/)
  std::string worker;     // tools/motion_align_face.py
  std::string lock;       // tools/motion-align-face-lock.txt
  std::string model;      // <data dir>/models/motion-align-face/float16-1/face_landmarker.task
  std::string scratch;    // optional folder for the child's TMP/TEMP/TMPDIR
};
FaceProvision appFaceProvision(const std::string& dataDir, const std::string& toolsDir, const std::string& scratchDir);

enum class Stream : std::uint8_t { Target = 0, Source = 1 };

struct FaceKey {
  std::uint64_t seq = 0;
  Stream stream = Stream::Target;
  std::int64_t graph = 0;
};

struct FaceObservation {
  std::vector<std::array<float, 3>> xyz;  // 478 format-edge coordinates
  std::map<std::string, float> scores;    // 52
  std::array<std::array<float, 4>, 4> matrix{};
};

// The format picture the worker saw (sRGB bytes, top row first), one support byte per pixel, and its observations.
struct Measurement {
  FaceKey key;
  std::uint32_t width = 0, height = 0;
  std::vector<std::uint8_t> rgb, valid;
  std::vector<FaceObservation> faces;
};

struct FaceWorkerExitUnconfirmed final : WorkerExitUnconfirmed {
  FaceWorkerExitUnconfirmed() : WorkerExitUnconfirmed("could not confirm exit of the face worker") {}
};

class FaceSession {
 public:
  // Verifies the provisioning (receipt, platform, lock, model) and starts the worker.
  FaceSession(const FaceProvision& provision, const CancelFn& cancelled);
  Measurement detect(const FaceKey& key, const Picture& picture);
  void finish();
  void stop();

 private:
  CancelFn cancelled_;
  Process process_;
};

}  // namespace shiftloom::ma::perf

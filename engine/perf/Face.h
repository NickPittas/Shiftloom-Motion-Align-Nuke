// Port of src/comp/motion_align/face.rs: the pinned face worker, protocol 1 (tools/motion_align_face.py).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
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

// Verifies the provisioning (script, lock, receipt, platform, model) with the errors the FaceSession constructor gives.
void verifyFaceProvision(const FaceProvision& provision);

class FaceSession {
 public:
  // Verifies the provisioning (receipt, platform, lock, model) and starts the worker.
  FaceSession(const FaceProvision& provision, const CancelFn& cancelled);
  Measurement detect(const FaceKey& key, const Picture& picture);  // prepare() then ask()
  // Converts the picture only (no worker needed): key, size, rgb, valid.
  static Measurement prepare(const FaceKey& key, const Picture& picture);
  // Asks the worker about m.rgb and fills m.faces.
  void ask(Measurement& m);
  void finish();
  void stop();

 private:
  CancelFn cancelled_;
  Process process_;
};

// One picture's answer. The pool thread fills `measurement`, then sets `ready` (release); the caller reads after it.
struct FaceResult {
  Measurement measurement;
  std::atomic<bool> ready{false};
};

// Several face workers side by side with kept answers (plan R4 D10, D11). Calling thread only. A worker starts only for a
// picture without a kept answer. The faces of a picture do not depend on the worker or on the pictures before it.
class FaceTracker {
 public:
  FaceTracker(const FaceProvision& provision, std::size_t workers, CancelFn cancelled, std::function<void()> pump);
  ~FaceTracker();
  // Queues one picture; its conversion, digest and worker call run on a pool thread. Waits (pump) while the queue is full.
  void submit(const FaceKey& key, std::shared_ptr<const Picture> picture, std::shared_ptr<FaceResult> result);
  // As submit, for a picture that is already the 8-bit RGB bytes the worker sees (top row first, width * height * 3). The answer
  // keeps only the faces: its rgb and valid are dropped before it is ready.
  void submitPlaced(const FaceKey& key, std::vector<std::uint8_t> rgb, std::uint32_t width, std::uint32_t height,
                    std::shared_ptr<FaceResult> result);
  // Waits for every picture and ends the workers. Throws on failure or cancel.
  void finish();
  // Stops and joins every worker; throws the unconfirmed worker exit if there was one. Safe after any error.
  void stop();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace shiftloom::ma::perf

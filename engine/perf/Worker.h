// Helpers shared by the Face and pose workers (plan R4 C6). T10a moves the Face helpers here unchanged in behaviour:
// every message keeps its Face text. Each helper names its worker through a parameter:
//   `who`     - the noun phrase used in reply/exit errors, e.g. "the face worker"
//   `prefix`  - the bare prefix used by readFile errors, e.g. "Face"
//   `subject` - the word in "Motion Align <subject> measurements are not provisioned", e.g. "face"
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/perf/Common.h"
#include "engine/perf/Json.h"
#include "engine/perf/Process.h"

namespace shiftloom::ma::perf {

// Base of every worker's "could not confirm exit" error. FaceWorkerExitUnconfirmed (Face.h) derives from it.
struct WorkerExitUnconfirmed : Error {
  explicit WorkerExitUnconfirmed(const std::string& what) : Error(Status::Failed, what) {}
};

[[noreturn]] void workerNotProvisioned(const std::string& subject, const std::string& what);

// Bounded whole-file read; refuses oversized or unreadable files with "<prefix>: ..." text.
std::string readFile(const std::string& path, const std::string& what, std::size_t limit, const std::string& prefix);

// The canvas-sized picture (formatWidth x formatHeight) as top-down straight sRGB u8 (`w * h * 3`); unsupported pixels
// are black. When `valid` is given it receives one support byte per pixel.
void toRgb8(const Picture& picture, std::vector<std::uint8_t>& rgb, std::vector<std::uint8_t>* valid);

// Finite number of `value` times `scale`, else broke("<who>'s reply is invalid: <what>").
float finiteFloat(const Json& value, double scale, const char* what, const std::string& who);

// The provisioned runtime a worker checks before it starts. Its receipt is <root>/ready.json.
struct ReceiptSpec {
  std::string subject;      // "face"
  std::string prefix;       // "Face"
  std::string pythonVersion;  // "3.12.9"
  int protocol = 1;
  std::string root;         // holds ready.json and venv/
  std::string lock;         // wheel lock file (hashed into the receipt)
  std::string model;        // model file
  std::size_t modelBytes = 0;
  std::string modelSha256;  // pinned model digest
};
// <root>/venv/bin/python, or venv\Scripts\python.exe on Windows.
std::string workerPython(const std::string& root);
// Verifies the receipt (Python, platform, protocol, lock hash, model SHA-256) and the interpreter file exactly as Face does.
void verifyReceipt(const ReceiptSpec& spec);

// One framed exchange. Cancelled -> cancelledError(); failed -> broke("<who> stopped: ...").
std::string exchange(Process& process, const std::vector<std::uint8_t>& request, std::size_t replyLimit,
                     const CancelFn& cancelled, const std::string& who);
// Terminates the child; an unconfirmed exit throws WorkerExitUnconfirmed("could not confirm exit of <who>").
void stopWorker(Process& process, const std::string& who);
// Closes stdin and requires a clean exit (cancelled -> cancelledError(); failed -> broke("<who> failed: ...")).
void finishWorker(Process& process, const CancelFn& cancelled, const std::string& who);

}  // namespace shiftloom::ma::perf

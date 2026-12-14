// One owned worker process with piped stdin/stdout/stderr (the face worker's transport). The last 16 KiB of stderr are
// kept. The calling thread transfers bounded chunks through nonblocking parent pipe ends,
// and a dead child never raises SIGPIPE in the host.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "engine/perf/Common.h"

namespace shiftloom::ma::perf {

class Process {
 public:
  Process() = default;
  ~Process() { terminate(); }
  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;

  // argv[0] is the program path (UTF-8, never a PATH lookup); `environment` overrides the inherited variables.
  bool start(const std::vector<std::string>& argv, const std::vector<std::pair<std::string, std::string>>& environment,
             std::string& error);
  // Writes `request`, then reads one big-endian u32 length and that many bytes (at most `replyLimit`). Returns Ok,
  // Cancelled (child terminated) or Failed (including unconfirmed worker exit, `error` filled).
  Status exchange(const std::vector<std::uint8_t>& request, std::size_t replyLimit, std::string& reply,
                  const CancelFn& cancelled, std::string& error);
  // Closes stdin and requires a clean exit. Unconfirmed exit takes precedence over cancellation.
  Status finish(const CancelFn& cancelled, std::string& error);
  bool terminate() noexcept;
  std::string errorTail();

 private:
  struct State;
  State* state_ = nullptr;
  bool settled_ = true;
};

}  // namespace shiftloom::ma::perf

// One owned child process with piped stdio (POSIX and Win32). Only this child
// is ever signalled. writeAll/closeStdin belong to one thread at a time, as do
// each of the two readers; wait/kill belong to the owner.
#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace shiftloom::fr {

class SpawnError : public std::runtime_error {
public:
  SpawnError(bool notFound, const std::string& message) : std::runtime_error(message), notFound_(notFound) {}
  bool notFound() const { return notFound_; }

private:
  bool notFound_;
};

struct ExitStatus {
  bool success = false;  // exited with code 0
  std::string text;      // "exit code 2", "signal 9"
};

class ChildProcess {
public:
  struct Options {
    bool wantStdin = true;
    bool dropPythonPath = false;
  };
  // `program` without a directory part is searched on PATH. args[0] is the
  // program name; all args are UTF-8.
  static std::unique_ptr<ChildProcess> spawn(const std::filesystem::path& program,
                                             const std::vector<std::string>& args, const Options& options);
  ~ChildProcess();  // kills and reaps a still-running child
  ChildProcess(const ChildProcess&) = delete;
  ChildProcess& operator=(const ChildProcess&) = delete;

  bool writeAll(const void* data, std::size_t size);  // false on a broken pipe
  void closeStdin();
  long readStdout(void* data, std::size_t size);  // bytes, 0 at end, -1 on error
  long readStderr(void* data, std::size_t size);
  // Single reader only. Returns bytes ready now, zero if idle or closed, -1 on error.
  long readAvailable(bool stderrPipe, void* data, std::size_t size);
  bool tryWait(ExitStatus& status);  // true once the exit is observed (reaped)
  ExitStatus wait();
  void killAndWait();

private:
  struct Impl;
  explicit ChildProcess(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace shiftloom::fr

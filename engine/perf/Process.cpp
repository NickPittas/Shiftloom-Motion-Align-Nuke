#include "engine/perf/Process.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <cwchar>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace shiftloom::ma::perf {
namespace {
constexpr std::size_t kStderrTail = 16 * 1024;
// Finite budget for the post-stop drain: covers any plausible buffered snapshot,
// but a continuous writer can never hold up the join past it.
constexpr std::size_t kStderrDrainBudget = 256 * 1024;
// Finite elapsed bound for the same drain, so a trickling writer cannot hold the join
// even while it stays under the byte budget.
constexpr std::chrono::milliseconds kStderrDrainTime{1000};
#ifdef _WIN32
// Bounded cleanup wait: terminate never blocks indefinitely, even when TerminateProcess fails.
constexpr DWORD kCleanupWaitMs = 5000;
#endif

#ifdef _WIN32
using Handle = HANDLE;
const Handle kNone = nullptr;
void closeHandle(Handle& h) {
  if (h != nullptr) CloseHandle(h);
  h = nullptr;
}
std::wstring wide(const std::string& s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], n);
  return out;
}
std::wstring quoted(const std::wstring& a) {
  std::wstring out = L"\"";
  std::size_t slashes = 0;
  for (const wchar_t c : a) {
    if (c == L'\\') {
      ++slashes;
    } else {
      if (c == L'"') out.append(slashes + 1, L'\\');
      slashes = 0;
    }
    out += c;
  }
  out.append(slashes, L'\\');
  return out + L"\"";
}
#else
using Handle = int;
const Handle kNone = -1;
void closeHandle(Handle& h) {
  if (h >= 0) close(h);
  h = -1;
}
#endif

bool writeAll(Handle h, const std::uint8_t* data, std::size_t size) {
  while (size > 0) {
#ifdef _WIN32
    DWORD done = 0;
    if (!WriteFile(h, data, static_cast<DWORD>(std::min<std::size_t>(size, 1u << 20)), &done, nullptr) || done == 0) return false;
    const std::size_t n = done;
#else
    const ssize_t r = write(h, data, size);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return false;
    const std::size_t n = static_cast<std::size_t>(r);
#endif
    data += n;
    size -= n;
  }
  return true;
}

// 0 = end of stream or error.
std::size_t readSome(Handle h, std::uint8_t* data, std::size_t size) {
#ifdef _WIN32
  DWORD done = 0;
  if (!ReadFile(h, data, static_cast<DWORD>(std::min<std::size_t>(size, 1u << 20)), &done, nullptr)) return 0;
  return done;
#else
  for (;;) {
    const ssize_t r = read(h, data, size);
    if (r < 0 && errno == EINTR) continue;
    return r > 0 ? static_cast<std::size_t>(r) : 0;
  }
#endif
}

bool readAll(Handle h, std::uint8_t* data, std::size_t size) {
  while (size > 0) {
    const std::size_t n = readSome(h, data, size);
    if (n == 0) return false;
    data += n;
    size -= n;
  }
  return true;
}

#ifndef _WIN32
void blockSigpipe() {
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGPIPE);
  pthread_sigmask(SIG_BLOCK, &set, nullptr);
}
#endif
}  // namespace

struct Process::State {
#ifdef _WIN32
  HANDLE process = nullptr;
#else
  pid_t pid = -1;
  bool reaped = false;
  int status = 0;
#endif
  Handle in = kNone, out = kNone, err = kNone;
  std::thread drain;
  std::atomic<bool> stopDrain{false};
  std::mutex tailMutex;
  std::deque<char> tail;

  // Requests termination of the owned child only. Returns false when TerminateProcess failed;
  // the bounded wait in wait() still limits cleanup in that case.
  bool kill() {
#ifdef _WIN32
    if (process == nullptr) return false;
    return TerminateProcess(process, 1) != 0;
#else
    // An invalidated PID (the host reaped the child) is never signalled.
    if (pid > 0 && !reaped) ::kill(pid, SIGKILL);
    return true;
#endif
  }
  // Waits for the exit and reaps once; true for a clean zero exit. Cleanup never blocks
  // indefinitely: the Windows wait is bounded, and an invalidated PID is never waited on.
  bool wait() {
#ifdef _WIN32
    if (process == nullptr) return false;
    // WAIT_TIMEOUT and WAIT_FAILED both count as not exited cleanly.
    if (WaitForSingleObject(process, kCleanupWaitMs) != WAIT_OBJECT_0) return false;
    DWORD code = 1;
    GetExitCodeProcess(process, &code);
    return code == 0;
#else
    if (pid <= 0) return false;
    while (!reaped) {
      if (waitpid(pid, &status, 0) == pid) {
        reaped = true;
      } else if (errno == EINTR) {
        continue;
      } else {
        if (errno == ECHILD) pid = -1;  // the host reaped it: this PID is no longer ours
        return false;
      }
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
  }
  // Non-blocking exit check; once the child has exited and been reaped, returns true and
  // sets `clean` for a zero exit. The caller polls this so cancellation can interrupt shutdown.
  bool exited(bool& clean) {
#ifdef _WIN32
    if (process == nullptr) return true;
    const DWORD r = WaitForSingleObject(process, 0);
    if (r == WAIT_OBJECT_0) {
      DWORD code = 1;
      GetExitCodeProcess(process, &code);
      clean = code == 0;
      return true;
    }
    if (r == WAIT_TIMEOUT) return false;
    // WAIT_FAILED: the handle is unusable; stop polling instead of retrying forever.
    clean = false;
    return true;
#else
    if (pid <= 0) {
      clean = false;
      return true;
    }
    if (reaped) {
      clean = WIFEXITED(status) && WEXITSTATUS(status) == 0;
      return true;
    }
    for (;;) {
      const int r = waitpid(pid, &status, WNOHANG);
      if (r == pid) {
        reaped = true;
        clean = WIFEXITED(status) && WEXITSTATUS(status) == 0;
        return true;
      }
      if (r == 0) return false;  // still running
      if (errno == EINTR) continue;  // interrupted; the child may still be running
      // ECHILD: the host reaped the child, so this PID may be reused. Invalidate ownership
      // before cleanup so the PID is never signalled or waited on again.
      if (errno == ECHILD) pid = -1;
      // Any other error keeps ownership: the child may still be live, so terminate() kills
      // and reaps it. Either way this reports a terminal failure, never "still running".
      clean = false;
      return true;
    }
#endif
  }
  void drainLoop() {
    std::uint8_t buffer[4096];
    for (;;) {
      // Once stopped, drain the already-buffered snapshot within a finite byte budget,
      // then finish: inherited pipe handles in other processes can keep stderr open, so
      // EOF alone must not gate the join and a continuous writer must not delay it.
      if (stopDrain.load()) {
        // Both the byte budget and the elapsed deadline bound this drain, so a trickling
        // inherited writer cannot hold the join.
        const auto deadline = std::chrono::steady_clock::now() + kStderrDrainTime;
        std::size_t budget = kStderrDrainBudget;
        while (budget > 0 && std::chrono::steady_clock::now() < deadline) {
          std::size_t n = 0;
#ifdef _WIN32
          DWORD available = 0;
          if (!PeekNamedPipe(err, nullptr, 0, nullptr, &available, nullptr) || available == 0) break;
          const DWORD want = static_cast<DWORD>(std::min<std::size_t>(std::min<std::size_t>(available, budget), sizeof buffer));
          DWORD done = 0;
          if (!ReadFile(err, buffer, want, &done, nullptr) || done == 0) break;
          n = done;
#else
          pollfd fd{err, POLLIN, 0};
          const int r = poll(&fd, 1, 20);
          if (r < 0) {
            if (errno == EINTR) continue;  // interrupted: retry within the deadline
            break;
          }
          if (r == 0) break;  // nothing readable: snapshot exhausted
          // Never request more than the remaining budget, so the final read cannot overshoot it.
          const std::size_t want = std::min<std::size_t>(sizeof buffer, budget);
          const ssize_t got = read(err, buffer, want);
          if (got < 0 && errno == EINTR) continue;  // interrupted: retry within the deadline
          if (got <= 0) break;  // EOF or error: no EOF dependency beyond this point
          n = static_cast<std::size_t>(got);
#endif
          {
            std::lock_guard<std::mutex> lock(tailMutex);
            tail.insert(tail.end(), buffer, buffer + n);
            while (tail.size() > kStderrTail) tail.pop_front();
          }
          budget = n >= budget ? 0 : budget - n;
        }
        break;
      }
#ifdef _WIN32
      DWORD available = 0;
      if (!PeekNamedPipe(err, nullptr, 0, nullptr, &available, nullptr)) break;
      if (available == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        continue;
      }
#else
      pollfd fd{err, POLLIN, 0};
      const int r = poll(&fd, 1, 20);
      if (r == 0) continue;
      if (r < 0) {
        if (errno == EINTR) continue;
        break;
      }
#endif
      const std::size_t n = readSome(err, buffer, sizeof buffer);
      if (n == 0) break;
      std::lock_guard<std::mutex> lock(tailMutex);
      tail.insert(tail.end(), buffer, buffer + n);
      while (tail.size() > kStderrTail) tail.pop_front();
    }
  }
};

bool Process::start(const std::vector<std::string>& argv, const std::vector<std::pair<std::string, std::string>>& environment,
                    std::string& error) {
  terminate();
  if (argv.empty()) {
    error = "no program";
    return false;
  }
  State* s = new State();
  Handle childIn = kNone, childOut = kNone, childErr = kNone;
  const auto abandon = [&](const std::string& why) {
    closeHandle(childIn);
    closeHandle(childOut);
    closeHandle(childErr);
    closeHandle(s->in);
    closeHandle(s->out);
    closeHandle(s->err);
    delete s;
    error = why;
    return false;
  };
#ifdef _WIN32
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
  if (!CreatePipe(&childIn, &s->in, &sa, 0) || !CreatePipe(&s->out, &childOut, &sa, 0) || !CreatePipe(&s->err, &childErr, &sa, 0))
    return abandon("cannot create pipes");
  SetHandleInformation(s->in, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(s->out, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(s->err, HANDLE_FLAG_INHERIT, 0);
  std::wstring command;
  for (const std::string& a : argv) command += (command.empty() ? L"" : L" ") + quoted(wide(a));
  std::vector<std::wstring> variables;
  if (wchar_t* block = GetEnvironmentStringsW()) {
    for (const wchar_t* v = block; *v != L'\0'; v += std::wcslen(v) + 1) {
      const std::wstring entry(v);
      const std::size_t eq = entry.find(L'=', 1);
      bool replaced = false;
      for (const auto& e : environment) replaced = replaced || _wcsicmp(entry.substr(0, eq).c_str(), wide(e.first).c_str()) == 0;
      if (!replaced) variables.push_back(entry);
    }
    FreeEnvironmentStringsW(block);
  }
  for (const auto& e : environment) variables.push_back(wide(e.first) + L"=" + wide(e.second));
  std::wstring env;
  for (const std::wstring& v : variables) env += v + L'\0';
  env += L'\0';
  // Only the three child pipe ends are inherited, whatever other handles the host holds.
  HANDLE inherit[3] = {childIn, childOut, childErr};
  SIZE_T bytes = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
  std::vector<std::uint8_t> attributes(bytes);
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof startup;
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = childIn;
  startup.StartupInfo.hStdOutput = childOut;
  startup.StartupInfo.hStdError = childErr;
  startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
  if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) return abandon("cannot prepare the process");
  UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr);
  PROCESS_INFORMATION info{};
  const BOOL ok = CreateProcessW(wide(argv[0]).c_str(), &command[0], nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, &env[0], nullptr,
                                 &startup.StartupInfo, &info);
  const DWORD code = GetLastError();
  DeleteProcThreadAttributeList(startup.lpAttributeList);
  if (!ok) return abandon("error " + std::to_string(code));
  CloseHandle(info.hThread);
  s->process = info.hProcess;
#else
  int in[2], out[2], err[2];
  if (pipe2(in, O_CLOEXEC) != 0) return abandon("cannot create pipes");
  childIn = in[0];
  s->in = in[1];
  if (pipe2(out, O_CLOEXEC) != 0) return abandon("cannot create pipes");
  s->out = out[0];
  childOut = out[1];
  if (pipe2(err, O_CLOEXEC) != 0) return abandon("cannot create pipes");
  s->err = err[0];
  childErr = err[1];
  std::vector<std::string> variables;
  for (char** v = environ; v != nullptr && *v != nullptr; ++v) {
    const std::string entry(*v);
    const std::string name = entry.substr(0, entry.find('='));
    bool replaced = false;
    for (const auto& e : environment) replaced = replaced || e.first == name;
    if (!replaced) variables.push_back(entry);
  }
  for (const auto& e : environment) variables.push_back(e.first + "=" + e.second);
  std::vector<char*> envp, args;
  for (std::string& v : variables) envp.push_back(&v[0]);
  envp.push_back(nullptr);
  std::vector<std::string> owned = argv;
  for (std::string& a : owned) args.push_back(&a[0]);
  args.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, childIn, 0);
  posix_spawn_file_actions_adddup2(&actions, childOut, 1);
  posix_spawn_file_actions_adddup2(&actions, childErr, 2);
  const int rc = posix_spawn(&s->pid, owned[0].c_str(), &actions, nullptr, args.data(), envp.data());
  posix_spawn_file_actions_destroy(&actions);
  if (rc != 0) return abandon(std::strerror(rc));
#endif
  closeHandle(childIn);
  closeHandle(childOut);
  closeHandle(childErr);
  state_ = s;
  s->drain = std::thread([s] { s->drainLoop(); });
  return true;
}

Status Process::exchange(const std::vector<std::uint8_t>& request, std::size_t replyLimit, std::string& reply,
                         const CancelFn& cancelled, std::string& error) {
  if (state_ == nullptr) {
    error = "the worker is not running";
    return Status::Failed;
  }
  if (isCancelled(cancelled)) {
    terminate();
    return Status::Cancelled;
  }
  State* s = state_;
  std::mutex mutex;
  std::condition_variable done;
  bool finished = false;
  std::string failure;
  std::thread io([&] {
#ifndef _WIN32
    blockSigpipe();
#endif
    std::uint8_t head[4];
    if (!writeAll(s->in, request.data(), request.size()) || !readAll(s->out, head, 4)) {
      failure = "ended its reply";
    } else {
      const std::size_t size = (std::size_t(head[0]) << 24) | (std::size_t(head[1]) << 16) | (std::size_t(head[2]) << 8) | head[3];
      if (size > replyLimit) {
        failure = "reply is too large";
      } else {
        reply.assign(size, '\0');
        if (size > 0 && !readAll(s->out, reinterpret_cast<std::uint8_t*>(&reply[0]), size)) failure = "ended its reply";
      }
    }
    std::lock_guard<std::mutex> lock(mutex);
    finished = true;
    done.notify_all();
  });
  bool cancel = false;
  {
    std::unique_lock<std::mutex> lock(mutex);
    while (!finished) {
      done.wait_for(lock, std::chrono::milliseconds(20));
      if (!finished && !cancel) {
        lock.unlock();
        cancel = isCancelled(cancelled);
        if (cancel) s->kill();  // breaks the pipes the I/O thread is blocked on
        lock.lock();
      }
    }
  }
  io.join();
  if (cancel || isCancelled(cancelled)) {
    terminate();
    return Status::Cancelled;
  }
  if (!failure.empty()) {
    const std::string tail = errorTail();
    error = tail.empty() ? failure : failure + ": " + tail;
    terminate();
    return Status::Failed;
  }
  return Status::Ok;
}

Status Process::finish(const CancelFn& cancelled, std::string& error) {
  if (state_ == nullptr) {
    error = "the worker is not running";
    return Status::Failed;
  }
  State* s = state_;
  closeHandle(s->in);
  bool clean = false;
  for (;;) {
    if (isCancelled(cancelled)) {
      terminate();  // kills and reaps only the owned worker, then finishes the drain
      return Status::Cancelled;
    }
    // exited() reports WAIT_TIMEOUT as "still running" and WAIT_FAILED / a failed
    // waitpid as terminal with clean=false, so this loop never spins on a broken handle
    // and the failure propagates through the cleanup below into Status::Failed.
    if (s->exited(clean)) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  s->stopDrain = true;  // finish the drain even when inherited handles keep stderr open
  if (s->drain.joinable()) s->drain.join();
  if (!clean) error = errorTail();
  terminate();
  return clean ? Status::Ok : Status::Failed;
}

void Process::terminate() {
  State* s = state_;
  if (s == nullptr) return;
  state_ = nullptr;
  // Owned child only: kill and wait are bounded and skip an invalidated PID. The drain is
  // joined before any handle is closed, and each handle is released exactly once.
  s->kill();
  s->wait();
  s->stopDrain = true;
  if (s->drain.joinable()) s->drain.join();
  closeHandle(s->in);
  closeHandle(s->out);
  closeHandle(s->err);
#ifdef _WIN32
  closeHandle(s->process);
#endif
  delete s;
}

std::string Process::errorTail() {
  if (state_ == nullptr) return std::string();
  std::lock_guard<std::mutex> lock(state_->tailMutex);
  std::string text(state_->tail.begin(), state_->tail.end());
  const std::size_t a = text.find_first_not_of(" \r\n\t");
  if (a == std::string::npos) return std::string();
  return text.substr(a, text.find_last_not_of(" \r\n\t") - a + 1);
}

}  // namespace shiftloom::ma::perf

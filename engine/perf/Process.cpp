#include "engine/perf/Process.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <utility>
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
#if __GLIBC_PREREQ(2, 39)
#include <sys/pidfd.h>
#else
#include <sys/syscall.h>
// Linux x86-64 ABI constants missing from the EL8 build headers.
constexpr auto kWaitPidfd = static_cast<idtype_t>(3);
constexpr long kPidfdSendSignal = 424;
constexpr unsigned long kClonePidfd = 0x1000;
#endif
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
using Clock = std::chrono::steady_clock;
constexpr auto kOperation = std::chrono::seconds(15);
constexpr auto kCleanup = std::chrono::seconds(5);
constexpr auto kUnsettled = "could not confirm exit of the face worker";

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

#ifdef _WIN32
// The parent alone uses nonblocking byte mode. Python inherits ordinary blocking handles.
bool channel(Handle& parent, Handle& child, bool writing, SECURITY_ATTRIBUTES& inherit) {
  static std::atomic<unsigned long long> serial{0};
  wchar_t name[128];
  std::swprintf(name, 128, L"\\\\.\\pipe\\ShiftloomFace-%lu-%llu", GetCurrentProcessId(), ++serial);
  parent = CreateNamedPipeW(name, FILE_FLAG_FIRST_PIPE_INSTANCE |
                            (writing ? PIPE_ACCESS_OUTBOUND : PIPE_ACCESS_INBOUND),
                            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
                            1, 262144, 262144, 0, nullptr);
  if (parent == INVALID_HANDLE_VALUE) {
    parent = nullptr;
    return false;
  }
  child = CreateFileW(name, writing ? GENERIC_READ : GENERIC_WRITE, 0, &inherit, OPEN_EXISTING, 0, nullptr);
  if (child == INVALID_HANDLE_VALUE) {
    child = nullptr;
    return false;
  }
  ULONG client = 0;
  return GetNamedPipeClientProcessId(parent, &client) && client == GetCurrentProcessId();
}
#else
bool nonblocking(int fd) {
  const int flags = fcntl(fd, F_GETFL);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// As in Frame Repair, never change the host's SIGPIPE disposition. Restore the
// calling thread's mask before every cancellation callback and poll.
ssize_t sendChunk(int fd, const void* data, std::size_t count) {
  sigset_t set, prior, pending;
  sigemptyset(&set);
  sigaddset(&set, SIGPIPE);
  const int err = pthread_sigmask(SIG_BLOCK, &set, &prior);
  if (err) { errno = err; return -1; }
  ssize_t n = -1;
  if (sigpending(&pending) == 0) {
    n = write(fd, data, count);
    if (n < 0 && errno == EPIPE && !sigismember(&pending, SIGPIPE)) {
      const timespec zero{};
      while (sigtimedwait(&set, nullptr, &zero) < 0 && errno == EINTR) {}
      errno = EPIPE;
    }
  }
  const int saved = errno;
  pthread_sigmask(SIG_SETMASK, &prior, nullptr);
  errno = saved;
  return n;
}
#endif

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

}  // namespace

struct Process::State {
#ifdef _WIN32
  HANDLE process = nullptr;
#else
  int process = -1;  // Bound atomically at child creation on both Linux paths.
#endif
  Handle in = kNone, out = kNone, err = kNone;
  std::thread drain;
  std::atomic<bool> stopDrain{false};
  std::mutex tailMutex;
  std::deque<char> tail;
  bool settled = false, clean = false;

  bool exited() {
    if (settled) return true;
#ifdef _WIN32
    if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) return false;
    DWORD code = 1;
    clean = GetExitCodeProcess(process, &code) && code == 0;
#else
    siginfo_t info{};
#if __GLIBC_PREREQ(2, 39)
    constexpr auto kWaitPidfd = P_PIDFD;
#endif
    if (waitid(kWaitPidfd, process, &info, WEXITED | WNOHANG) == 0) {
      if (!info.si_pid) return false;
      clean = info.si_code == CLD_EXITED && info.si_status == 0;
    } else {
      // A host reaper can consume the status. Require independent exit
      // confirmation from the pidfd, and never infer a successful exit.
      if (errno != ECHILD) return false;
      pollfd fd{process, POLLIN, 0};
      if (poll(&fd, 1, 0) != 1 || !(fd.revents & POLLIN)) return false;
    }
#endif
    settled = true;
    return true;
  }

  bool stop() {
    if (exited()) return true;
    // Even a successful termination request is not confirmation of exit.
#ifdef _WIN32
    if (!TerminateProcess(process, 1) && exited()) return true;
#else
#if __GLIBC_PREREQ(2, 39)
    if (pidfd_send_signal(process, SIGKILL, nullptr, 0) != 0 && exited()) return true;
#else
    if (syscall(kPidfdSendSignal, process, SIGKILL, nullptr, 0) != 0 && exited()) return true;
#endif
#endif
    const auto deadline = Clock::now() + kCleanup;
    while (!exited() && Clock::now() < deadline)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return settled;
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
  if (!terminate()) { error = kUnsettled; return false; }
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
  if (!channel(s->in, childIn, true, sa) || !channel(s->out, childOut, false, sa) ||
      !CreatePipe(&s->err, &childErr, &sa, 0) || !SetHandleInformation(s->err, HANDLE_FLAG_INHERIT, 0))
    return abandon("cannot create face worker pipes");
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
  if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr)) {
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    return abandon("cannot restrict face worker handles");
  }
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
  if (!nonblocking(s->in) || !nonblocking(s->out) || !nonblocking(s->err))
    return abandon("cannot configure nonblocking face worker pipes");
#if __GLIBC_PREREQ(2, 39)
  posix_spawn_file_actions_t actions;
  int rc = posix_spawn_file_actions_init(&actions);
  if (rc) return abandon(std::strerror(rc));
  rc = posix_spawn_file_actions_adddup2(&actions, childIn, 0);
  if (!rc) rc = posix_spawn_file_actions_adddup2(&actions, childOut, 1);
  if (!rc) rc = posix_spawn_file_actions_adddup2(&actions, childErr, 2);
  if (!rc) rc = pidfd_spawn(&s->process, owned[0].c_str(), &actions, nullptr, args.data(), envp.data());
  posix_spawn_file_actions_destroy(&actions);
  if (rc != 0) return abandon(std::strerror(rc));
#else
  // Older libc lacks pidfd_spawn. Use fork-style clone with an atomic
  // pidfd instead of looking up a potentially reaped child by numeric PID.
  if (childIn < 3 || childOut < 3 || childErr < 3)
    return abandon("face worker requires standard descriptors");
  char** const av = args.data();
  char** const env = envp.data();
  const long child = syscall(SYS_clone, kClonePidfd | SIGCHLD, nullptr, &s->process, nullptr, 0);
  if (child < 0) return abandon(std::strerror(errno));
  if (!child) {
    // No host callbacks, locks or allocations between clone and exec.
    if (dup2(childIn, 0) >= 0 && dup2(childOut, 1) >= 0 && dup2(childErr, 2) >= 0)
      execve(av[0], av, env);
    _exit(127);
  }
#endif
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
  State* s = state_;
  const auto deadline = Clock::now() + kOperation;
  const char* why = "ended its reply";
  auto transfer = [&](const std::uint8_t* src, std::uint8_t* dst, std::size_t count) {
    const bool writing = src != nullptr;
    const Handle h = writing ? s->in : s->out;
    while (count) {
      if (isCancelled(cancelled)) return Status::Cancelled;
      if (Clock::now() >= deadline) {
        why = "face worker exchange timed out";
        return Status::Failed;
      }
      const auto chunk = std::min<std::size_t>(count, 262144);
#ifdef _WIN32
      DWORD n = 0;
      const BOOL ok = writing ? WriteFile(h, src, static_cast<DWORD>(chunk), &n, nullptr)
                              : ReadFile(h, dst, static_cast<DWORD>(chunk), &n, nullptr);
      if (!ok && (writing || GetLastError() != ERROR_NO_DATA)) return Status::Failed;
      if (!ok || !n) {
        if (s->exited()) return Status::Failed;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
#else
      const ssize_t n = writing ? sendChunk(h, src, chunk) : read(h, dst, chunk);
      if (n == 0) return Status::Failed;
      if (n < 0) {
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return Status::Failed;
        if (s->exited()) return Status::Failed;
        pollfd fd{h, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
        if (poll(&fd, 1, 20) < 0 && errno != EINTR) return Status::Failed;
        continue;
      }
#endif
      if (writing) src += n;
      else dst += n;
      count -= n;
    }
    return Status::Ok;
  };
  std::uint8_t head[4];
  Status result = transfer(request.data(), nullptr, request.size());
  if (result == Status::Ok) result = transfer(nullptr, head, sizeof head);
  if (result == Status::Ok) {
    const auto size = (std::size_t(head[0]) << 24) | (std::size_t(head[1]) << 16) | (std::size_t(head[2]) << 8) | head[3];
    if (size > replyLimit) {
      why = "reply is too large";
      result = Status::Failed;
    } else {
      reply.resize(size);
      result = transfer(nullptr, reinterpret_cast<std::uint8_t*>(reply.data()), size);
    }
  }
  if (isCancelled(cancelled)) result = Status::Cancelled;
  if (result == Status::Ok) return result;
  const std::string tail = errorTail();
  if (!terminate()) { error = kUnsettled; return Status::Failed; }
  if (result == Status::Failed) error = tail.empty() ? why : std::string(why) + ": " + tail;
  return result;
}

Status Process::finish(const CancelFn& cancelled, std::string& error) {
  State* s = state_;
  if (!s) {
    error = "the worker is not running";
    return Status::Failed;
  }
  closeHandle(s->in);
  const auto deadline = Clock::now() + kOperation;
  Status result = Status::Failed;
  for (;;) {
    if (isCancelled(cancelled)) {
      result = Status::Cancelled;
      break;
    }
    if (s->exited()) {
      if (s->clean) result = Status::Ok;
      else error = errorTail();
      break;
    }
    if (Clock::now() >= deadline) {
      error = "face worker shutdown timed out";
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  if (!terminate()) { error = kUnsettled; return Status::Failed; }
  return result;
}

bool Process::terminate() noexcept {
  State* s = std::exchange(state_, nullptr);
  if (!s) return settled_;
  closeHandle(s->in);
  closeHandle(s->out);
  s->stopDrain = true;
  settled_ = s->stop();
  if (s->drain.joinable()) s->drain.join();
  closeHandle(s->err);
  closeHandle(s->process);
  delete s;
  return settled_;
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

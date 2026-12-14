#include "framerepair/Process.h"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cwchar>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
extern char** environ;
#endif

namespace shiftloom::fr {

#ifdef _WIN32

namespace {

std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], n);
  return out;
}

// The quoting rules of the Microsoft C runtime argument parser.
void appendQuoted(std::wstring& out, const std::wstring& arg) {
  if (!out.empty()) out += L' ';
  if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
    out += arg;
    return;
  }
  out += L'"';
  std::size_t slashes = 0;
  for (wchar_t c : arg) {
    if (c == L'\\') {
      ++slashes;
      continue;
    }
    if (c == L'"')
      out.append(slashes * 2 + 1, L'\\');
    else
      out.append(slashes, L'\\');
    slashes = 0;
    out += c;
  }
  out.append(slashes * 2, L'\\');
  out += L'"';
}

std::filesystem::path searchPath(const std::filesystem::path& program) {
  const wchar_t* path = _wgetenv(L"PATH");
  std::wstring list = path ? path : L"";
  std::size_t begin = 0;
  while (begin <= list.size()) {
    std::size_t end = list.find(L';', begin);
    if (end == std::wstring::npos) end = list.size();
    std::wstring dir = list.substr(begin, end - begin);
    dir.erase(std::remove(dir.begin(), dir.end(), L'"'), dir.end());
    begin = end + 1;
    if (dir.empty()) continue;
    std::filesystem::path candidate = std::filesystem::path(dir) / program;
    candidate += L".exe";
    std::error_code ec;
    if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
  }
  return {};
}

std::vector<wchar_t> environmentWithoutPythonPath() {
  std::vector<wchar_t> block;
  wchar_t* all = GetEnvironmentStringsW();
  if (all) {
    for (const wchar_t* p = all; *p; p += std::wcslen(p) + 1) {
      if (_wcsnicmp(p, L"PYTHONPATH=", 11) == 0) continue;
      block.insert(block.end(), p, p + std::wcslen(p) + 1);
    }
    FreeEnvironmentStringsW(all);
  }
  block.push_back(L'\0');
  return block;
}

struct Handle {
  HANDLE h = nullptr;
  ~Handle() { reset(); }
  void reset() {
    if (h) CloseHandle(h);
    h = nullptr;
  }
  HANDLE release() {
    HANDLE out = h;
    h = nullptr;
    return out;
  }
};

void makePipe(Handle& read, Handle& write, bool childReads) {
  SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  if (!CreatePipe(&read.h, &write.h, &sa, 0)) throw SpawnError(false, "a pipe could not be created");
  SetHandleInformation(childReads ? write.h : read.h, HANDLE_FLAG_INHERIT, 0);
}

long readPipe(HANDLE h, void* data, std::size_t size) {
  DWORD got = 0;
  const DWORD want = static_cast<DWORD>(std::min<std::size_t>(size, 1u << 20));
  if (!ReadFile(h, data, want, &got, nullptr)) return GetLastError() == ERROR_BROKEN_PIPE ? 0 : -1;
  return static_cast<long>(got);
}

}  // namespace

struct ChildProcess::Impl {
  Handle process, in, out, err;
  bool reaped = false;
  ExitStatus status;

  void observe() {
    DWORD code = 1;
    GetExitCodeProcess(process.h, &code);
    status.success = code == 0;
    status.text = "exit code " + std::to_string(code);
    reaped = true;
  }
};

std::unique_ptr<ChildProcess> ChildProcess::spawn(const std::filesystem::path& program,
                                                  const std::vector<std::string>& args, const Options& options) {
  std::filesystem::path exe = program;
  if (!program.has_parent_path()) exe = searchPath(program);
  std::error_code ec;
  if (exe.empty() || !std::filesystem::is_regular_file(exe, ec)) throw SpawnError(true, "the program was not found");
  std::wstring command;
  for (const std::string& a : args) appendQuoted(command, widen(a));

  auto impl = std::make_unique<Impl>();
  Handle childIn, childOut, childErr;
  makePipe(childIn, impl->in, true);
  makePipe(impl->out, childOut, false);
  makePipe(impl->err, childErr, false);

  HANDLE inherit[3] = {childIn.h, childOut.h, childErr.h};
  SIZE_T bytes = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
  std::vector<unsigned char> storage(bytes);
  auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes) ||
      !UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr))
    throw SpawnError(false, "the process attributes could not be prepared");
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof si;
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = childIn.h;
  si.StartupInfo.hStdOutput = childOut.h;
  si.StartupInfo.hStdError = childErr.h;
  si.lpAttributeList = list;
  std::vector<wchar_t> environment;
  if (options.dropPythonPath) environment = environmentWithoutPythonPath();
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> mutableCommand(command.begin(), command.end());
  mutableCommand.push_back(L'\0');
  const BOOL ok = CreateProcessW(exe.c_str(), mutableCommand.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                 options.dropPythonPath ? environment.data() : nullptr, nullptr, &si.StartupInfo, &pi);
  const DWORD failure = ok ? 0 : GetLastError();
  DeleteProcThreadAttributeList(list);
  if (!ok)
    throw SpawnError(failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND,
                     "Windows error " + std::to_string(failure));
  CloseHandle(pi.hThread);
  impl->process.h = pi.hProcess;
  if (!options.wantStdin) impl->in.reset();
  return std::unique_ptr<ChildProcess>(new ChildProcess(std::move(impl)));
}

bool ChildProcess::writeAll(const void* data, std::size_t size) {
  const auto* p = static_cast<const unsigned char*>(data);
  while (size > 0) {
    DWORD put = 0;
    if (!impl_->in.h ||
        !WriteFile(impl_->in.h, p, static_cast<DWORD>(std::min<std::size_t>(size, 1u << 20)), &put, nullptr))
      return false;
    p += put;
    size -= put;
  }
  return true;
}

void ChildProcess::closeStdin() { impl_->in.reset(); }
long ChildProcess::readAvailable(bool stderrPipe, void* data, std::size_t size) {
  const HANDLE h = stderrPipe ? impl_->err.h : impl_->out.h;
  DWORD available = 0;
  if (!PeekNamedPipe(h, nullptr, 0, nullptr, &available, nullptr))
    return GetLastError() == ERROR_BROKEN_PIPE ? 0 : -1;
  return available ? readPipe(h, data, std::min<std::size_t>(available, size)) : 0;
}

long ChildProcess::readStdout(void* data, std::size_t size) { return readPipe(impl_->out.h, data, size); }
long ChildProcess::readStderr(void* data, std::size_t size) { return readPipe(impl_->err.h, data, size); }

bool ChildProcess::tryWait(ExitStatus& status) {
  if (!impl_->reaped) {
    const DWORD r = WaitForSingleObject(impl_->process.h, 0);
    if (r == WAIT_TIMEOUT) return false;
    if (r != WAIT_OBJECT_0) throw std::runtime_error("the child process could not be observed");
    impl_->observe();
  }
  status = impl_->status;
  return true;
}

ExitStatus ChildProcess::wait() {
  if (!impl_->reaped) {
    if (WaitForSingleObject(impl_->process.h, INFINITE) != WAIT_OBJECT_0) return {false, "unobservable"};
    impl_->observe();
  }
  return impl_->status;
}

void ChildProcess::killAndWait() {
  if (!impl_->reaped) TerminateProcess(impl_->process.h, 1);
  wait();
}

#else  // POSIX

namespace {

struct Fd {
  int fd = -1;
  ~Fd() { reset(); }
  void reset() {
    if (fd >= 0) ::close(fd);
    fd = -1;
  }
};

// Both ends close-on-exec, and above the standard descriptors.
void makePipe(Fd& read, Fd& write) {
  int fds[2];
  if (::pipe2(fds, O_CLOEXEC) != 0) throw SpawnError(false, std::strerror(errno));
  read.fd = fds[0];
  write.fd = fds[1];
  for (Fd* end : {&read, &write}) {
    if (end->fd > 2) continue;
    const int moved = ::fcntl(end->fd, F_DUPFD_CLOEXEC, 3);
    if (moved < 0) throw SpawnError(false, std::strerror(errno));
    ::close(end->fd);
    end->fd = moved;
  }
}

long readFd(int fd, void* data, std::size_t size) {
  for (;;) {
    const ssize_t got = ::read(fd, data, size);
    if (got >= 0) return static_cast<long>(got);
    if (errno != EINTR) return -1;
  }
}

}  // namespace

struct ChildProcess::Impl {
  pid_t pid = -1;
  Fd in, out, err;
  bool reaped = false;
  ExitStatus status;

  void observe(int raw) {
    if (WIFEXITED(raw)) {
      status.success = WEXITSTATUS(raw) == 0;
      status.text = "exit code " + std::to_string(WEXITSTATUS(raw));
    } else {
      status.success = false;
      status.text = "signal " + std::to_string(WIFSIGNALED(raw) ? WTERMSIG(raw) : 0);
    }
    reaped = true;
  }
};

std::unique_ptr<ChildProcess> ChildProcess::spawn(const std::filesystem::path& program,
                                                  const std::vector<std::string>& args, const Options& options) {
  auto impl = std::make_unique<Impl>();
  Fd childIn, childOut, childErr;
  makePipe(childIn, impl->in);
  makePipe(impl->out, childOut);
  makePipe(impl->err, childErr);

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, childIn.fd, 0);
  posix_spawn_file_actions_adddup2(&actions, childOut.fd, 1);
  posix_spawn_file_actions_adddup2(&actions, childErr.fd, 2);
  // The child gets default SIGPIPE and no blocked signals, whatever the host set.
  posix_spawnattr_t attributes;
  posix_spawnattr_init(&attributes);
  sigset_t defaults, mask;
  sigemptyset(&defaults);
  sigaddset(&defaults, SIGPIPE);
  sigemptyset(&mask);
  posix_spawnattr_setsigdefault(&attributes, &defaults);
  posix_spawnattr_setsigmask(&attributes, &mask);
  posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);

  std::vector<char*> argv;
  for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  std::vector<char*> envp;
  for (char** e = environ; e && *e; ++e)
    if (!options.dropPythonPath || std::strncmp(*e, "PYTHONPATH=", 11) != 0) envp.push_back(*e);
  envp.push_back(nullptr);

  const int rc = ::posix_spawnp(&impl->pid, program.c_str(), &actions, &attributes, argv.data(), envp.data());
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attributes);
  if (rc != 0) throw SpawnError(rc == ENOENT, std::strerror(rc));
  if (!options.wantStdin) impl->in.reset();
  return std::unique_ptr<ChildProcess>(new ChildProcess(std::move(impl)));
}

// A write to a dead child must not raise SIGPIPE in the host process.
bool ChildProcess::writeAll(const void* data, std::size_t size) {
  sigset_t pipeSet, previous, pending;
  sigemptyset(&pipeSet);
  sigaddset(&pipeSet, SIGPIPE);
  pthread_sigmask(SIG_BLOCK, &pipeSet, &previous);
  sigpending(&pending);
  const bool alreadyPending = sigismember(&pending, SIGPIPE) == 1;
  const auto* p = static_cast<const unsigned char*>(data);
  bool ok = impl_->in.fd >= 0;
  while (ok && size > 0) {
    const ssize_t put = ::write(impl_->in.fd, p, size);
    if (put < 0) {
      if (errno == EINTR) continue;
      ok = false;
      if (errno == EPIPE && !alreadyPending) {
        const timespec none{0, 0};
        sigtimedwait(&pipeSet, nullptr, &none);
      }
      break;
    }
    p += put;
    size -= static_cast<std::size_t>(put);
  }
  pthread_sigmask(SIG_SETMASK, &previous, nullptr);
  return ok;
}

void ChildProcess::closeStdin() { impl_->in.reset(); }
long ChildProcess::readAvailable(bool stderrPipe, void* data, std::size_t size) {
  pollfd pipe{stderrPipe ? impl_->err.fd : impl_->out.fd, POLLIN, 0};
  const int result = ::poll(&pipe, 1, 0);
  if (result < 0) return errno == EINTR ? 0 : -1;
  if (pipe.revents & (POLLERR | POLLNVAL)) return -1;
  return (pipe.revents & POLLIN) ? readFd(pipe.fd, data, size) : 0;
}

long ChildProcess::readStdout(void* data, std::size_t size) { return readFd(impl_->out.fd, data, size); }
long ChildProcess::readStderr(void* data, std::size_t size) { return readFd(impl_->err.fd, data, size); }

bool ChildProcess::tryWait(ExitStatus& status) {
  if (!impl_->reaped) {
    int raw = 0;
    const pid_t r = ::waitpid(impl_->pid, &raw, WNOHANG);
    if (r == 0) return false;
    if (r < 0) {
      if (errno == EINTR) return false;
      throw std::runtime_error("the child process could not be observed");
    }
    impl_->observe(raw);
  }
  status = impl_->status;
  return true;
}

ExitStatus ChildProcess::wait() {
  if (!impl_->reaped) {
    int raw = 0;
    pid_t r;
    do r = ::waitpid(impl_->pid, &raw, 0);
    while (r < 0 && errno == EINTR);
    if (r < 0) return {false, "unobservable"};
    impl_->observe(raw);
  }
  return impl_->status;
}

void ChildProcess::killAndWait() {
  if (!impl_->reaped) ::kill(impl_->pid, SIGKILL);
  wait();
}

#endif

ChildProcess::ChildProcess(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

ChildProcess::~ChildProcess() {
  if (!impl_->reaped) killAndWait();
}

}  // namespace shiftloom::fr

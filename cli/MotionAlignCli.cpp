// shiftloom_motion_align: import / import-float / identity-native (T08), candidates / residuals (T09).
//
// Source = generated, Target = original reference. Explicit paths only; no
// discovery. NO reconstruction API is called from here.
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <limits>
#include <chrono>
#include <csignal>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/core/version.hpp>

#include "cli/RawManifest.h"
#include "engine/ContentIdentity.h"
#include "engine/Decision.h"
#include "engine/FastSolve.h"
#include "engine/MotionAlignment.h"
#include "engine/NativeInput.h"
#include "engine/Proxy.h"
#include "engine/perf/Json.h"
#include "engine/twopass/Run.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <aclapi.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

using namespace shiftloom::ma;
namespace fs = std::filesystem;

namespace {

constexpr const char* kToolName = "shiftloom_motion_align";
constexpr const char* kToolVersion = "0.2-T09-import-environment-v1";
#ifndef SHIFTLOOM_MA_BUILD_CONFIG
#error "SHIFTLOOM_MA_BUILD_CONFIG must be defined by CMake (CMake configuration name)"
#endif

fs::path P(const std::string& utf8) { return fs::u8path(utf8); }

[[noreturn]] void die(const std::string& m) { throw std::runtime_error(m); }

// Explicit status codes for the candidate/residual commands (existing commands keep rc 1):
//   0 ok, 2 usage/arguments, 3 bad or mismatching input (legacy manifest, hash/identity mismatch, stale record),
//   4 I/O or disk error, 130 cancelled (no complete artifact is published), 1 anything else.
struct CliError : std::runtime_error {
  CliError(int c, const std::string& m) : std::runtime_error(m), rc(c) {}
  int rc;
};
[[noreturn]] void fail(int rc, const std::string& m) { throw CliError(rc, m); }

bool littleEndianHost() {
  const std::uint16_t v = 1;
  std::uint8_t b;
  std::memcpy(&b, &v, 1);
  return b == 1;
}

// ------------------------------------------------------------ child process

#ifdef _WIN32

std::wstring widen(const std::string& s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) die("invalid UTF-8 argument");
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), &w[0], n);
  return w;
}

std::string narrow(const wchar_t* w) {
  int len = static_cast<int>(wcslen(w));
  if (len == 0) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<std::size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
  return s;
}

std::wstring quoteArg(const std::wstring& a) {
  if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
  std::wstring r = L"\"";
  for (std::size_t i = 0;; ++i) {
    std::size_t bs = 0;
    while (i < a.size() && a[i] == L'\\') { ++i; ++bs; }
    if (i == a.size()) { r.append(bs * 2, L'\\'); break; }
    if (a[i] == L'"') { r.append(bs * 2 + 1, L'\\'); r += L'"'; }
    else { r.append(bs, L'\\'); r += a[i]; }
  }
  r += L'"';
  return r;
}

class Child {
public:
  Child(const fs::path& exe, const std::vector<std::string>& args) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE wr = nullptr;
    if (!CreatePipe(&rd_, &wr, &sa, 1 << 20)) die("cannot create pipe");
    SetHandleInformation(rd_, HANDLE_FLAG_INHERIT, 0);
    std::wstring cmd = quoteArg(exe.wstring());
    for (const auto& a : args) cmd += L" " + quoteArg(widen(a));
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = wr;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd_); rd_ = nullptr; die("cannot start " + exe.u8string()); }
    CloseHandle(pi.hThread);
    proc_ = pi.hProcess;
  }
  ~Child() {
    if (proc_ != nullptr && !waited_) { TerminateProcess(proc_, 1); WaitForSingleObject(proc_, 5000); }
    if (proc_ != nullptr) CloseHandle(proc_);
    if (rd_ != nullptr) CloseHandle(rd_);
  }
  Child(const Child&) = delete;
  Child& operator=(const Child&) = delete;
  std::size_t read(std::uint8_t* buf, std::size_t n) {
    DWORD got = 0;
    if (!ReadFile(rd_, buf, static_cast<DWORD>(std::min<std::size_t>(n, 1u << 24)), &got, nullptr)) {
      if (GetLastError() == ERROR_BROKEN_PIPE) return 0;
      die("read from child failed");
    }
    return got;
  }
  int wait() {
    WaitForSingleObject(proc_, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(proc_, &code);
    waited_ = true;
    return static_cast<int>(code);
  }
  void kill() { if (proc_ != nullptr && !waited_) TerminateProcess(proc_, 1); }

private:
  HANDLE rd_ = nullptr;
  HANDLE proc_ = nullptr;
  bool waited_ = false;
};

#else

class Child {
public:
  Child(const fs::path& exe, const std::vector<std::string>& args) {
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) die("cannot create pipe");
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    std::vector<std::string> store;
    store.push_back(exe.string());
    for (const auto& a : args) store.push_back(a);
    std::vector<char*> argv;
    for (auto& s : store) argv.push_back(&s[0]);
    argv.push_back(nullptr);
    int rc = posix_spawn(&pid_, store[0].c_str(), &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(fds[1]);
    if (rc != 0) { ::close(fds[0]); die("cannot start " + exe.u8string()); }
    rd_ = fds[0];
  }
  ~Child() {
    if (rd_ >= 0) ::close(rd_);
    if (pid_ > 0 && !waited_) { ::kill(pid_, SIGKILL); int st; waitpid(pid_, &st, 0); }
  }
  Child(const Child&) = delete;
  Child& operator=(const Child&) = delete;
  std::size_t read(std::uint8_t* buf, std::size_t n) {
    for (;;) {
      ssize_t r = ::read(rd_, buf, n);
      if (r >= 0) return static_cast<std::size_t>(r);
      if (errno != EINTR) die("read from child failed");
    }
  }
  int wait() {
    int st = 0;
    while (waitpid(pid_, &st, 0) < 0 && errno == EINTR) {}
    waited_ = true;
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    return 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
  }
  void kill() { if (pid_ > 0 && !waited_) ::kill(pid_, SIGKILL); }

private:
  pid_t pid_ = 0;
  int rd_ = -1;
  bool waited_ = false;
};

#endif

void readExact(Child& c, std::uint8_t* dst, std::size_t n, const char* what) {
  std::size_t done = 0;
  while (done < n) {
    throwIfCancelled();
    std::size_t r = c.read(dst + done, n - done);
    if (r == 0) die(std::string("decoder output ended early (") + what + ")");
    done += r;
  }
}

std::string runCapture(const fs::path& exe, const std::vector<std::string>& args) {
  Child c(exe, args);
  std::string out;
  std::vector<std::uint8_t> buf(1 << 16);
  for (;;) {
    throwIfCancelled();
    std::size_t r = c.read(buf.data(), buf.size());
    if (r == 0) break;
    out.append(reinterpret_cast<const char*>(buf.data()), r);
  }
  int rc = c.wait();
  if (rc != 0) die(exe.u8string() + " exited with status " + std::to_string(rc));
  return out;
}

// --------------------------------------------------------------- helpers

std::int64_t parseInt(const std::string& s, const char* what) {
  std::int64_t v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) die(std::string("invalid integer for ") + what + ": " + s);
  return v;
}

Rational reduced(std::int64_t n, std::int64_t d, const char* what) {
  if (n <= 0 || d <= 0) die(std::string(what) + " must be a positive rational");
  std::int64_t g = std::gcd(n, d);
  return {n / g, d / g};
}

std::int64_t checkedI64Mul(std::int64_t a, std::int64_t b) {
  constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
  if (a == kMin || b == kMin) die("timing arithmetic overflow");
  if (a != 0 && (b > std::numeric_limits<std::int64_t>::max() / (a < 0 ? -a : a) ||
                 b < -(std::numeric_limits<std::int64_t>::max() / (a < 0 ? -a : a))))
    die("timing arithmetic overflow");
  return a * b;
}

std::int64_t checkedI64Add(std::int64_t a, std::int64_t b) {
  if ((b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) || (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b))
    die("timing arithmetic overflow");
  return a + b;
}

// Signed rational n/d, d>0, reduced; zero is [0,1].
Rational reduceSigned(std::int64_t n, std::int64_t d) {
  if (d <= 0 || n == std::numeric_limits<std::int64_t>::min()) die("invalid timing rational");
  if (n == 0) return {0, 1};
  const std::int64_t g = std::gcd(n < 0 ? -n : n, d);
  return {n / g, d / g};
}


Json dig(const Digest& d) { return Json::string(toHex(d)); }

Digest writeFileHashed(const fs::path& file, const void* data, std::size_t bytes) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  if (!out) die("cannot create " + file.u8string());
  out.write(static_cast<const char*>(data), static_cast<std::streamsize>(bytes));
  out.flush();
  if (!out) die("write failed (disk full?): " + file.u8string());
  out.close();
  if (out.fail()) die("close failed: " + file.u8string());
  Sha256 s;
  s.update(data, bytes);
  return s.finish();
}

std::string frameName(std::int64_t i) {
  std::string n = std::to_string(i);
  if (n.size() < 6) n.insert(0, 6 - n.size(), '0');
  return n;
}

// ------------------------------------------------------------ frame sources

struct FrameSource {
  virtual ~FrameSource() = default;
  // Fills w*h RGBA32F (rows bottom-to-top).
  virtual void next(std::vector<float>& out) = 0;
  virtual void finish() = 0;
};

class FloatSource : public FrameSource {
public:
  // Ordered files, each holding fileFrames[i] whole frames; streamed one frame at a time.
  FloatSource(std::vector<fs::path> files, std::vector<std::int64_t> fileFrames, std::int64_t w, std::int64_t h)
      : files_(std::move(files)), fileFrames_(std::move(fileFrames)), w_(w), h_(h) {
    if (files_.empty() || files_.size() != fileFrames_.size()) die("internal: bad float source list");
    openFile(0);
  }
  void next(std::vector<float>& out) override {
    throwIfCancelled();
    while (left_ == 0) {
      if (index_ + 1 >= files_.size()) die("raw float input has fewer frames than expected");
      openFile(index_ + 1);
    }
    --left_;
    const std::size_t floats = static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_) * 4;
    out.resize(floats);
    in_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(floats * sizeof(float)));
    if (!in_ || static_cast<std::size_t>(in_.gcount()) != floats * sizeof(float)) die("raw float input is truncated");
  }
  void finish() override {
    if (left_ != 0 || index_ + 1 != files_.size()) die("raw float input was not fully consumed");
  }

private:
  void openFile(std::size_t i) {
    index_ = i;
    left_ = fileFrames_[i];
    in_.close();
    in_.clear();
    in_.open(files_[i], std::ios::binary);
    if (!in_) die("cannot open " + files_[i].u8string());
  }
  std::vector<fs::path> files_;
  std::vector<std::int64_t> fileFrames_;
  std::size_t index_ = 0;
  std::int64_t left_ = 0;
  std::ifstream in_;
  std::int64_t w_, h_;
};

class MovieSource : public FrameSource {
public:
  MovieSource(const fs::path& ffmpeg, const fs::path& movie, std::int64_t w, std::int64_t h, bool alpha)
      : w_(w), h_(h), alpha_(alpha),
        child_(ffmpeg, {"-nostdin", "-v", "error", "-noautorotate", "-i", movie.u8string(), "-map", "0:v:0", "-an",
                        "-pix_fmt", "rgba", "-fps_mode", "passthrough", "-f", "rawvideo", "pipe:1"}) {
    for (int i = 0; i < 256; ++i) lut_[i] = static_cast<float>(i) / 255.0f;
    raw_.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
  }
  void next(std::vector<float>& out) override {
    readExact(child_, raw_.data(), raw_.size(), "frame");
    const std::size_t rowPx = static_cast<std::size_t>(w_) * 4;
    out.resize(raw_.size());
    for (std::int64_t a = 0; a < h_; ++a) {
      // native row a (bottom-to-top) = decoded row h-1-a
      const std::uint8_t* s = raw_.data() + static_cast<std::size_t>(h_ - 1 - a) * rowPx;
      float* d = out.data() + static_cast<std::size_t>(a) * rowPx;
      for (std::size_t k = 0; k < rowPx; ++k) d[k] = lut_[s[k]];
      // Decoder-expanded alpha of an RGB-only stream is not source data: +0 lane.
      if (!alpha_)
        for (std::size_t k = 3; k < rowPx; k += 4) d[k] = 0.0f;
    }
  }
  void finish() override {
    std::uint8_t extra;
    if (child_.read(&extra, 1) != 0) die("decoder produced more frames than ffprobe reported");
    int rc = child_.wait();
    if (rc != 0) die("ffmpeg decode failed with status " + std::to_string(rc));
  }

private:
  std::int64_t w_, h_;
  bool alpha_;
  Child child_;
  std::vector<std::uint8_t> raw_;
  float lut_[256];
};

// -------------------------------------------------------------- import plan

struct RoleSpec {
  std::string role;
  std::string kind;  // "movie" | "float"
  fs::path input;
  std::vector<fs::path> extra;               // float: ordered additional files after `input`
  std::vector<std::int64_t> fileFrames;      // float: whole frames in input, then each extra
  std::int64_t width = 0, height = 0, frames = 0;
  std::int64_t originX = 0, originY = 0;
  Rational par;
  Rational fpsRational;
  std::int64_t firstFrame = 0;  // timeline frame of index 0
  std::vector<Rational> times;  // movie: exact pts * time_base
  bool alpha = true;            // movie: pix_fmt alpha capability (ffprobe); float: real RGBA
  Json probe;                   // movie: recorded stream facts
};

double fpsValue(const Rational& r) { return static_cast<double>(r.num) / static_cast<double>(r.den); }

FrameMeta metaFor(const RoleSpec& s, std::int64_t i) {
  FrameMeta m;
  m.role = s.role;
  m.view = "main";
  m.par = s.par;
  m.fps = s.fpsRational;
  m.proxy[0] = {1, 1};
  m.proxy[1] = {1, 1};
  m.format[0] = s.originX; m.format[1] = s.originY; m.format[2] = s.width; m.format[3] = s.height;
  m.bbox[0] = s.originX; m.bbox[1] = s.originY; m.bbox[2] = s.originX + s.width; m.bbox[3] = s.originY + s.height;
  m.channels = s.alpha ? "RGBA" : "RGB";
  m.frame = checkedI64Add(s.firstFrame, i);
  m.rangeFirst = s.firstFrame;
  m.rangeLast = checkedI64Add(s.firstFrame, s.frames - 1);
  if (s.kind == "movie") {
    m.time = s.times[static_cast<std::size_t>(i)];
    m.timeOrigin = {0, 1};
  } else {
    // seconds = frame * D / N, exact and reduced; K = first frame.
    m.time = reduceSigned(checkedI64Mul(m.frame, s.fpsRational.den), s.fpsRational.num);
    m.timeOrigin = reduceSigned(checkedI64Mul(s.firstFrame, s.fpsRational.den), s.fpsRational.num);
  }
  return m;
}

struct ProxyFile {
  std::string rel;  // outDir-relative
  Digest sha;
  std::uint64_t bytes = 0;
};

struct FrameRec {
  DescriptorEntry entry;  // raw is outDir-relative here
  Digest identity;
  Digest nativeSha;
  std::uint64_t nativeBytes = 0;
  ProxyFile proxy[2][3];  // [q,f][rgba32f, yf32, y8]
  bool nonFinite[2] = {false, false};
};

struct Plan {
  std::string command;
  std::vector<std::string> argv;
  fs::path outDir, manifest;
  RoleSpec roles[2];
  Json tools = Json::object();
  std::function<std::unique_ptr<FrameSource>(const RoleSpec&)> makeSource;
  // Movie import only: recorded by cmdImport BEFORE any ffprobe/ffmpeg execution and reused by the manifest/environment.
  std::string startedUtc;
  fs::path producerPath, ffmpegPath, ffprobePath;  // canonical
  Digest producerSha{}, ffmpegSha{}, ffprobeSha{};
  std::map<std::string, std::pair<Digest, std::uint64_t>> inputInfo;  // canonical path -> {sha, bytes}
};

struct StagingGuard {
  fs::path dir;
  std::vector<fs::path> temps;
  // Removes only artifacts this import created (its own generation dir and temp
  // files). A cleanup failure is reported with the remaining state.
  ~StagingGuard() {
    for (const auto& t : temps) {
      std::error_code ec;
      fs::remove(t, ec);
      if (ec) std::fprintf(stderr, "warning: could not remove owned temp file %s: %s\n", t.u8string().c_str(), ec.message().c_str());
    }
    if (!dir.empty()) {
      std::error_code ec;
      fs::remove_all(dir, ec);
      if (ec) std::fprintf(stderr, "warning: incomplete cleanup of owned generation %s (%s); it is unreferenced and may be removed manually\n", dir.u8string().c_str(), ec.message().c_str());
    }
  }
};

bool isInside(const fs::path& inner, const fs::path& outer) {
  auto o = outer.begin();
  auto i = inner.begin();
  for (; o != outer.end(); ++o, ++i)
    if (i == inner.end() || *i != *o) return false;
  return true;
}

// ------------------------------------------------- import environment record (P-A)

constexpr const char* kEnvSchema = "shiftloom.motion_alignment.import_environment";

std::string utcNowRfc3339() {  // fixed format YYYY-MM-DDTHH:MM:SSZ
  const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[32];
  if (std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm) == 0) die("cannot format UTC time");
  return buf;
}

// Absolute path of the running image (not argv[0], not PATH).
fs::path runningExecutablePath() {
#ifdef _WIN32
  std::wstring buf(512, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, &buf[0], static_cast<DWORD>(buf.size()));
    if (n == 0) die("cannot resolve the running executable (GetModuleFileNameW)");
    if (n < buf.size()) { buf.resize(n); return fs::path(buf); }
    buf.resize(buf.size() * 2);
  }
#else
  std::error_code ec;
  fs::path p = fs::read_symlink("/proc/self/exe", ec);
  if (ec || p.empty()) die("cannot resolve the running executable (/proc/self/exe)");
  return p;
#endif
}

Json osRecord() {
  Json o = Json::object();
#ifdef _WIN32
  o.set("family", Json::string("windows"));
  using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
  RTL_OSVERSIONINFOW v{};
  v.dwOSVersionInfoSize = sizeof v;
  HMODULE nt = GetModuleHandleW(L"ntdll.dll");
  auto fn = nt ? reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion"))) : nullptr;
  if (fn == nullptr || fn(&v) != 0) die("cannot query the Windows version");
  o.set("release", Json::string(std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + " build " + std::to_string(v.dwBuildNumber)));
  SYSTEM_INFO si{};
  GetNativeSystemInfo(&si);
  const char* arch = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x86_64"
                     : si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64" : nullptr;
  if (arch == nullptr) die("unsupported processor architecture");
  o.set("architecture", Json::string(arch));
#else
  struct utsname u;
  if (uname(&u) != 0) die("cannot query the operating system (uname)");
  o.set("family", Json::string("linux"));
  o.set("release", Json::string(std::string(u.release) + " " + u.version));
  o.set("architecture", Json::string(u.machine));
#endif
  return o;
}

Json buildRecord(const Digest& producerSha) {
  Json b = Json::object();
  b.set("configuration", Json::string(SHIFTLOOM_MA_BUILD_CONFIG));
  Json c = Json::object();
#if defined(_MSC_VER)
  c.set("id", Json::string("MSVC"));
  c.set("version", Json::string(std::to_string(_MSC_FULL_VER)));
#elif defined(__clang__)
  c.set("id", Json::string("Clang"));
  c.set("version", Json::string(__clang_version__));
#elif defined(__GNUC__)
  c.set("id", Json::string("GNU"));
  c.set("version", Json::string(__VERSION__));
#else
#error "unsupported compiler for the import environment record"
#endif
  b.set("compiler", c);
  b.set("opencv_version", Json::string(CV_VERSION));
  b.set("producer_sha256", Json::string(toHex(producerSha)));  // key to the T10 build record
  return b;
}

Json toolRecord(const char* name, const fs::path& path, const std::string& version, const Digest& sha) {
  Json t = Json::object();
  t.set("name", Json::string(name));
  t.set("path", Json::string(path.u8string()));
  t.set("version", Json::string(version));
  t.set("sha256", Json::string(toHex(sha)));
  return t;
}

Json notUsed(const char* why) {
  Json n = Json::object();
  n.set("status", Json::string("not_used"));
  n.set("reason", Json::string(why));
  return n;
}

// True only for a regular (non-symlink) file that is an import-environment record written by this tool.
bool isOwnedEnvironmentFile(const fs::path& p) {
  try {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(p, ec);
    if (ec || st.type() != fs::file_type::regular) return false;
    const Json j = Json::parse(readTextFile(p));
    return j.at("schema").asString() == kEnvSchema && j.at("version").asInt() == 1;
  } catch (...) {
    return false;
  }
}

// Generation recorded by a regular, non-symlink import-environment file written by this tool (nullopt otherwise).
std::optional<std::string> ownedEnvironmentGeneration(const fs::path& p) {
  try {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(p, ec);
    if (ec || st.type() != fs::file_type::regular) return std::nullopt;
    const Json j = Json::parse(readTextFile(p));
    if (j.at("schema").asString() != kEnvSchema || j.at("version").asInt() != 1) return std::nullopt;
    return j.at("generation").asString();
  } catch (...) {
    return std::nullopt;
  }
}

// After a committed movie import whose alias refresh failed: make `alias` either the record of the committed generation
// or absent (only a proven owned stale alias is ever touched). Returns the resulting state for the error report.
std::string reconcileEnvironmentAlias(const fs::path& alias, const std::string& gen, const std::string& envText, const std::string& tok) {
  std::error_code ec;
  const bool exists = fs::symlink_status(alias, ec).type() != fs::file_type::not_found;
  const std::optional<std::string> cur = ownedEnvironmentGeneration(alias);
  if (exists && !cur) return "environment.json is not a record written by this tool and was left untouched";
  if (cur && *cur == gen) return "environment.json already describes the committed generation";
  const fs::path tmp = alias.parent_path() / (alias.filename().u8string() + ".tmp-r-" + tok);
  try {
    writeTextFile(tmp, envText);
    std::error_code e1;
    fs::rename(tmp, alias, e1);
    if (!e1) return "environment.json was restored from the committed generation";
  } catch (...) {
  }
  std::error_code e2;
  fs::remove(tmp, e2);
  if (!exists) return "environment.json is absent (it could not be created)";
  fs::remove(alias, e2);
  if (!e2 && fs::symlink_status(alias, e2).type() == fs::file_type::not_found)
    return "the stale owned environment.json was removed (it is now absent)";
  return "STALE OWNED environment.json REMAINS and describes the previous generation " + *cur + ": " + alias.u8string() + " (remove it manually)";
}

int runImport(Plan& plan) {
  if (!littleEndianHost()) die("big-endian hosts are not supported");
  const bool isMovie = plan.command == "import";
  const std::string startedUtc = isMovie ? plan.startedUtc : utcNowRfc3339();
  if (isMovie && startedUtc.empty()) die("internal: movie import has no recorded start time");
  std::error_code ec;
  const fs::path outDirIn = fs::absolute(plan.outDir);
  const fs::path manifest = fs::absolute(plan.manifest);
  if (manifest.filename().empty()) die("--manifest must name a file");
  const fs::path manifestDir = manifest.parent_path();
  fs::create_directories(outDirIn, ec);
  if (ec) die("cannot create --out-dir: " + outDirIn.u8string());
  fs::create_directories(manifestDir, ec);
  if (ec) die("cannot create manifest directory: " + manifestDir.u8string());
  const fs::path outDir = fs::weakly_canonical(outDirIn);
  const fs::path manifestDirC = fs::weakly_canonical(manifestDir);
  if (!isInside(outDir, manifestDirC)) die("--out-dir must equal or lie beneath the manifest's directory");
  std::string prefix = fs::relative(outDir, manifestDirC).generic_u8string();
  prefix = (prefix == ".") ? std::string() : prefix + "/";
  const fs::path descriptorPath = manifestDirC / "native-frames.json";
  const fs::path contentPath = manifestDirC / "content.json";
  const fs::path manifestPath = manifestDirC / manifest.filename();
  const fs::path envAlias = manifestDirC / "environment.json";
  if (manifestPath == descriptorPath || manifestPath == contentPath || manifestPath == envAlias) die("--manifest name is reserved");
  // Exclusive for the whole acquisition + publication lifetime; never auto-broken.
  ImportLock lock(manifestDirC / ".ma-import.lock");
  {  // A foreign environment.json is never replaced.
    std::error_code e0;
    const fs::file_status st = fs::symlink_status(envAlias, e0);
    if (isMovie && st.type() != fs::file_type::not_found && !isOwnedEnvironmentFile(envAlias))
      die("environment.json beside the manifest is not an import-environment record written by this tool; refusing to replace it: " + envAlias.u8string());
  }
  // Ownership-proven previous generation at this manifest path (kept unless the new import fully commits).
  const std::optional<PreviousGeneration> prevGen = findOwnedPreviousGeneration(manifestPath, manifestDirC);
  const std::string gen = "gen-" + uniqueToken();  // owned, unique, immutable once committed
  const std::string genPrefix = prefix + gen + "/";

  // Original media is never replaced: refuse inputs inside replaced output trees.
  std::map<std::string, std::pair<Digest, std::uint64_t>> inputInfo = plan.inputInfo;  // movie: hashed before any probe
  for (const RoleSpec& r : plan.roles) {
    std::vector<fs::path> ins = {r.input};
    ins.insert(ins.end(), r.extra.begin(), r.extra.end());
    for (const fs::path& orig : ins) {
      const fs::path in = fs::weakly_canonical(orig);
      if (!fs::is_regular_file(in, ec)) die("input is not a regular file: " + orig.u8string());
      bool inGeneration = false;
      if (isInside(in, outDir)) {
        const fs::path rel = in.lexically_relative(outDir);
        inGeneration = !rel.empty() && rel.begin()->u8string().rfind("gen-", 0) == 0;
      }
      if (inGeneration || in == manifestPath || in == descriptorPath || in == contentPath)
        die("input file lies inside the import output set: " + orig.u8string());
      if (!inputInfo.count(in.u8string())) {
        std::fprintf(stderr, "hashing input %s\n", r.role.c_str());
        inputInfo[in.u8string()] = {hashFile(in), static_cast<std::uint64_t>(fs::file_size(in, ec))};
      }
    }
  }

  // Movie import: bind the exact executables (producer image, ffmpeg, ffprobe) BEFORE any decode.
  fs::path producerPath, ffmpegPath, ffprobePath;
  Digest producerSha{}, ffmpegSha{}, ffprobeSha{};
  std::string ffmpegVersion, ffprobeVersion;
  if (isMovie) {
    producerPath = plan.producerPath;
    ffmpegPath = plan.ffmpegPath;
    ffprobePath = plan.ffprobePath;
    producerSha = plan.producerSha;
    ffmpegSha = plan.ffmpegSha;
    ffprobeSha = plan.ffprobeSha;
    ffmpegVersion = plan.tools.at("ffmpeg").at("version").asString();
    ffprobeVersion = plan.tools.at("ffprobe").at("version").asString();
    for (const fs::path* tp : {&producerPath, &ffmpegPath, &ffprobePath}) {
      bool inGen = false;
      if (isInside(*tp, outDir)) {
        const fs::path rel = tp->lexically_relative(outDir);
        inGen = !rel.empty() && rel.begin()->u8string().rfind("gen-", 0) == 0;
      }
      if (inGen || *tp == manifestPath || *tp == descriptorPath || *tp == contentPath || *tp == envAlias)
        die("executable lies inside the import output set: " + tp->u8string());
    }
  }

  // Disk admission: 16(S*Ns + T*Nt) native plus proxy planes (rgba32f+yf32+y8).
  {
    std::uint64_t need = 0;
    const std::uint64_t proxyPer =
        (static_cast<std::uint64_t>(kProxyWidth) * kProxyHeight + static_cast<std::uint64_t>(kFineWidth) * kFineHeight) *
        (16 + 4 + 1);  // Q and F, rgba32f+yf32+y8
    for (const RoleSpec& r : plan.roles) {
      need = checkedAdd(need, checkedMul(static_cast<std::uint64_t>(r.frames), nativeFrameBytes(r.width, r.height)));
      need = checkedAdd(need, checkedMul(static_cast<std::uint64_t>(r.frames), proxyPer));
    }
    const std::uint64_t avail = fs::space(outDir, ec).available;
    if (ec) die("cannot determine free space for --out-dir");
    if (avail < need) die("insufficient disk space: need " + std::to_string(need) + " bytes, have " + std::to_string(avail));
  }

  StagingGuard guard;
  guard.dir = outDir / gen;
  for (const char* role : {"target", "source"}) {
    fs::create_directories(guard.dir / "input" / "native" / role);
    fs::create_directories(guard.dir / "proxy" / role / "q");
    fs::create_directories(guard.dir / "proxy" / role / "f");
  }

  std::vector<FrameRec> recs;
  ProxyPlanes planes;
  std::vector<float> buf;
  for (const RoleSpec& r : plan.roles) {
    std::unique_ptr<FrameSource> src = plan.makeSource(r);
    for (std::int64_t i = 0; i < r.frames; ++i) {
      throwIfCancelled();
      std::fprintf(stderr, "%s %lld/%lld\n", r.role.c_str(), static_cast<long long>(i + 1), static_cast<long long>(r.frames));
      src->next(buf);
      FrameRec rec;
      rec.entry.meta = metaFor(r, i);
      const FrameMeta& m = rec.entry.meta;
      validateMeta(m);
      const auto* bytes = reinterpret_cast<const std::uint8_t*>(buf.data());
      // Acquisition-stream identity over the presented float bits.
      {
        FrameIdentity id(m);
        const std::size_t rowBytes = static_cast<std::size_t>(r.width) * kBytesPerNativePixel;
        for (std::int64_t y = 0; y < r.height; ++y)  // whole format rows (record v2)
          id.addPixels(bytes + static_cast<std::size_t>(y) * rowBytes, static_cast<std::size_t>(r.width));
        rec.identity = id.finish();
      }
      const std::string name = frameName(i);
      rec.entry.raw = "input/native/" + r.role + "/" + name + ".rgba32f";
      rec.nativeBytes = nativeFrameBytes(r.width, r.height);
      rec.nativeSha = writeFileHashed(guard.dir / P(rec.entry.raw), bytes, static_cast<std::size_t>(rec.nativeBytes));
      if (r.width > std::numeric_limits<int>::max() || r.height > std::numeric_limits<int>::max())
        die("frame dimensions exceed the proxy converter's supported range");
      // Both levels come directly from the native buffer (F is never derived from Q).
      const char* levelDir[2] = {"q", "f"};
      const int levelW[2] = {kProxyWidth, kFineWidth};
      const int levelH[2] = {kProxyHeight, kFineHeight};
      for (int lv = 0; lv < 2; ++lv) {
        buildProxy(buf.data(), static_cast<int>(r.width), static_cast<int>(r.height), levelW[lv], levelH[lv], planes);
        rec.nonFinite[lv] = planes.nonFinite;
        const char* ext[3] = {".rgba32f", ".yf32", ".y8"};
        const void* data[3] = {planes.rgba.data(), planes.yf.data(), planes.y8.data()};
        const std::size_t size[3] = {planes.rgba.size() * 4, planes.yf.size() * 4, planes.y8.size()};
        for (int k = 0; k < 3; ++k) {
          rec.proxy[lv][k].rel = std::string("proxy/") + r.role + "/" + levelDir[lv] + "/" + name + ext[k];
          rec.proxy[lv][k].bytes = size[k];
          rec.proxy[lv][k].sha = writeFileHashed(guard.dir / P(rec.proxy[lv][k].rel), data[k], size[k]);
        }
      }
      recs.push_back(std::move(rec));
    }
    src->finish();
  }

  // Close-and-reopen verification through NativeInput's bounded reads.
  std::vector<DescriptorEntry> verifyEntries;
  std::vector<Digest> streamed;
  for (const FrameRec& rec : recs) { verifyEntries.push_back(rec.entry); streamed.push_back(rec.identity); }
  ContentReport reopened = digestDescriptor(verifyEntries, guard.dir);
  for (std::size_t i = 0; i < recs.size(); ++i) {
    throwIfCancelled();
    if (reopened.frames[i].digest != recs[i].identity) die("reopened native frame digest disagrees with the acquisition stream");
    if (hashFile(guard.dir / P(recs[i].entry.raw)) != recs[i].nativeSha) die("native frame file hash mismatch on reopen");
    for (int lv = 0; lv < 2; ++lv)
      for (const ProxyFile& p : recs[i].proxy[lv])
        if (hashFile(guard.dir / P(p.rel)) != p.sha) die("proxy file hash mismatch on reopen");
  }
  ContentReport report = makeReport(verifyEntries, streamed);
  if (report.target != reopened.target || report.source != reopened.source) die("sequence digest disagreement");

  // Publication documents (paths relative to the manifest directory).
  std::vector<DescriptorEntry> finalEntries = verifyEntries;
  for (auto& e : finalEntries) e.raw = genPrefix + e.raw;
  const std::string descriptorText = writeNativeDescriptor(finalEntries);  // compat entry point (manifest-dir relative)
  const std::string genDescriptorText = writeNativeDescriptor(verifyEntries);  // immutable, generation-relative
  const std::string contentText = contentReportToJson(report);

  Json root = Json::object();
  root.set("schema", Json::string("shiftloom.motion_alignment.raw_manifest"));
  root.set("version", Json::integer(2));
  Json producer = Json::object();
  producer.set("tool", Json::string(kToolName));
  producer.set("tool_version", Json::string(kToolVersion));
  producer.set("command", Json::string(plan.command));
  producer.set("opencv", Json::string(CV_VERSION));
  Json argv = Json::array();
  for (const auto& a : plan.argv) argv.push(Json::string(a));
  producer.set("argv", argv);
  root.set("producer", producer);
  root.set("tools", plan.tools);
  Json policy = Json::object();
  Json proxyPolicy = Json::object();
  Json qd = Json::object();
  qd.set("width", Json::integer(kProxyWidth));
  qd.set("height", Json::integer(kProxyHeight));
  Json fd = Json::object();
  fd.set("width", Json::integer(kFineWidth));
  fd.set("height", Json::integer(kFineHeight));
  proxyPolicy.set("q", qd);
  proxyPolicy.set("f", fd);
  proxyPolicy.set("resample", Json::string("cv::INTER_AREA on float32 RGBA"));
  proxyPolicy.set("yf", Json::string("((0.2126f*R + 0.7152f*G) + 0.0722f*B) * 255.0f, float32"));
  proxyPolicy.set("y8", Json::string("clamp[0,255], saturate_cast<uchar>(cvRound); non-finite cell => 0 and frame flagged"));
  proxyPolicy.set("levels", Json::string("every role has both Q (640x360) and F (960x540) sets, each resampled directly from the native full-format frame; F is never derived from Q"));
  proxyPolicy.set("row_order", Json::string("proxy rows are bottom-to-top, like native storage (row 0 = lowest host y)"));
  policy.set("proxy", proxyPolicy);
  policy.set("native_layout", Json::string("full-format interleaved little-endian RGBA32F, rows bottom-to-top, 16*w*h bytes"));
  policy.set("identity", Json::string("MA1E: SHA-256 over versioned canonical record (see engine/ContentIdentity.h)"));
  root.set("policy", policy);
  Json desc = Json::object();
  auto sha = [](const std::string& t) { Sha256 s; s.update(t.data(), t.size()); return s.finish(); };
  root.set("generation", Json::string(gen));
  desc.set("path", Json::string(genPrefix + "native-frames.json"));
  desc.set("sha256", dig(sha(genDescriptorText)));
  root.set("descriptor", desc);
  Json content = Json::object();
  content.set("path", Json::string(genPrefix + "content.json"));
  content.set("sha256", dig(sha(contentText)));
  root.set("content", content);
  Json compatJ = Json::object();
  Json cd = Json::object();
  cd.set("path", Json::string("native-frames.json"));
  cd.set("sha256", dig(sha(descriptorText)));
  Json cc = Json::object();
  cc.set("path", Json::string("content.json"));
  cc.set("sha256", dig(sha(contentText)));
  compatJ.set("descriptor", cd);
  compatJ.set("content", cc);
  root.set("compat_entry_points", compatJ);
  Json roles = Json::object();
  for (const RoleSpec& r : plan.roles) {
    Json o = Json::object();
    o.set("kind", Json::string(r.kind));
    const fs::path in = fs::weakly_canonical(r.input);
    Json input = Json::object();
    input.set("path", Json::string(in.u8string()));
    input.set("sha256", dig(inputInfo[in.u8string()].first));
    input.set("bytes", Json::integer(static_cast<std::int64_t>(inputInfo[in.u8string()].second)));
    o.set("input", input);
    if (!r.extra.empty()) {
      // Ordered provenance of every consumed file (first = "input").
      Json list = Json::array();
      std::vector<fs::path> ins = {r.input};
      ins.insert(ins.end(), r.extra.begin(), r.extra.end());
      for (std::size_t i = 0; i < ins.size(); ++i) {
        const fs::path c = fs::weakly_canonical(ins[i]);
        Json e = Json::object();
        e.set("path", Json::string(c.u8string()));
        e.set("sha256", dig(inputInfo[c.u8string()].first));
        e.set("bytes", Json::integer(static_cast<std::int64_t>(inputInfo[c.u8string()].second)));
        e.set("frames", Json::integer(r.fileFrames[i]));
        list.push(e);
      }
      o.set("inputs", list);
    }
    o.set("width", Json::integer(r.width));
    o.set("height", Json::integer(r.height));
    o.set("frame_count", Json::integer(r.frames));
    Json origin = Json::array(); origin.push(Json::integer(r.originX)); origin.push(Json::integer(r.originY));
    o.set("origin", origin);
    Json par = Json::array(); par.push(Json::integer(r.par.num)); par.push(Json::integer(r.par.den));
    o.set("par", par);
    Json fps = Json::object();
    fps.set("num", Json::integer(r.fpsRational.num));
    fps.set("den", Json::integer(r.fpsRational.den));
    fps.set("value", Json::number(fpsValue(r.fpsRational)));
    o.set("fps", fps);
    o.set("first_frame", Json::integer(r.firstFrame));
    if (!r.probe.find("none")) o.set("probe", r.probe);
    Json frames = Json::array();
    for (const FrameRec& rec : recs) {
      if (rec.entry.meta.role != r.role) continue;
      Json f = Json::object();
      f.set("index", Json::integer(rec.entry.meta.frame - r.firstFrame));
      f.set("frame", Json::integer(rec.entry.meta.frame));
      Json tp = Json::array();
      tp.push(Json::integer(rec.entry.meta.time.num));
      tp.push(Json::integer(rec.entry.meta.time.den));
      f.set("time", tp);
      f.set("identity_sha256", dig(rec.identity));
      Json nat = Json::object();
      nat.set("path", Json::string(genPrefix + rec.entry.raw));
      nat.set("sha256", dig(rec.nativeSha));
      nat.set("bytes", Json::integer(static_cast<std::int64_t>(rec.nativeBytes)));
      f.set("native", nat);
      Json px = Json::object();
      const char* names[3] = {"rgba32f", "yf32", "y8"};
      const char* levelKey[2] = {"q", "f"};
      for (int lv = 0; lv < 2; ++lv) {
        Json level = Json::object();
        for (int k = 0; k < 3; ++k) {
          Json p = Json::object();
          p.set("path", Json::string(genPrefix + rec.proxy[lv][k].rel));
          p.set("sha256", dig(rec.proxy[lv][k].sha));
          p.set("bytes", Json::integer(static_cast<std::int64_t>(rec.proxy[lv][k].bytes)));
          level.set(names[k], p);
        }
        level.set("non_finite", Json::boolean(rec.nonFinite[lv]));
        px.set(levelKey[lv], level);
      }
      f.set("proxy", px);
      frames.push(f);
    }
    o.set("frames", frames);
    o.set("sequence_sha256", dig(r.role == "target" ? report.target : report.source));
    roles.set(r.role, o);
  }
  root.set("roles", roles);
  const std::string manifestText = root.dump(2) + "\n";  // final authoritative bytes (hashed first)

  // Environment record: bound to the manifest bytes above, so the manifest cannot embed its hash (acyclic).
  std::string envText;
  if (isMovie) {
    const std::string finishedUtc = utcNowRfc3339();  // after the successful native reread, before publication
    Sha256 ms;
    ms.update(manifestText.data(), manifestText.size());
    const Digest manifestSha = ms.finish();
    Json env = Json::object();
    env.set("schema", Json::string(kEnvSchema));
    env.set("version", Json::integer(1));
    env.set("generation", Json::string(gen));
    Json producerJ = toolRecord(kToolName, producerPath, kToolVersion, producerSha);
    env.set("producer", producerJ);
    Json toolsJ = Json::object();
    toolsJ.set("ffmpeg", toolRecord("ffmpeg", ffmpegPath, ffmpegVersion, ffmpegSha));
    toolsJ.set("ffprobe", toolRecord("ffprobe", ffprobePath, ffprobeVersion, ffprobeSha));
    env.set("tools", toolsJ);
    env.set("build", buildRecord(producerSha));
    env.set("os", osRecord());
    env.set("nuke", notUsed("CPU offline import; no Nuke process is involved"));
    env.set("gpu_driver", notUsed("CPU offline import; no GPU or driver is used"));
    Json inputsJ = Json::object();
    for (const RoleSpec& r : plan.roles) {
      const fs::path in = fs::weakly_canonical(r.input);
      Json e = Json::object();
      e.set("path", Json::string(in.u8string()));
      e.set("sha256", dig(inputInfo[in.u8string()].first));
      inputsJ.set(r.role, e);
    }
    env.set("inputs", inputsJ);
    env.set("target_sequence_sha256", dig(report.target));
    env.set("source_sequence_sha256", dig(report.source));
    Json mj = Json::object();
    mj.set("file", Json::string(manifestPath.filename().u8string()));
    mj.set("generation_path", Json::string(genPrefix));
    env.set("raw_manifest", mj);
    env.set("raw_manifest_sha256", dig(manifestSha));
    env.set("import_started_utc", Json::string(startedUtc));
    env.set("import_finished_utc", Json::string(finishedUtc));
    envText = env.dump(2) + "\n";
  }

  // Immutable generation documents live inside the owned generation directory.
  writeTextFile(guard.dir / "native-frames.json", genDescriptorText);
  writeTextFile(guard.dir / "content.json", contentText);
  if (isMovie) writeTextFile(guard.dir / "environment.json", envText);  // immutable copy inside the generation
  const std::string tok = uniqueToken();
  auto tmpFor = [&](const fs::path& f) { fs::path t = f; t += ".tmp-" + tok; return t; };
  const fs::path manifestTmp = tmpFor(manifestPath);
  std::vector<JsonPublish> compat = {{tmpFor(contentPath), contentPath}, {tmpFor(descriptorPath), descriptorPath}};
  writeTextFile(compat[0].temp, contentText);
  guard.temps.push_back(compat[0].temp);
  writeTextFile(compat[1].temp, descriptorText);
  guard.temps.push_back(compat[1].temp);
  if (isMovie) {  // fixed-name alias; replaced after the manifest commit, bound to it by generation + raw_manifest_sha256
    compat.push_back({tmpFor(envAlias), envAlias});
    writeTextFile(compat.back().temp, envText);
    guard.temps.push_back(compat.back().temp);
  }
  writeTextFile(manifestTmp, manifestText);
  guard.temps.push_back(manifestTmp);
  throwIfCancelled();  // last cancellation point before the commit
  // Commit: after the manifest rename the generation is referenced and must stay.
  try {
    publishImport(manifestTmp, manifestPath, compat);
  } catch (...) {
    std::error_code e2;
    if (fs::exists(manifestTmp, e2)) throw;  // manifest not committed: guard removes owned artifacts
    guard.dir.clear();                       // committed: keep the generation and report the state
    guard.temps.clear();
    if (!isMovie) throw;
    std::string what = "import COMMITTED but the compatibility entry points were not all updated";
    try {
      throw;
    } catch (const std::exception& ex) {
      what = ex.what();
    } catch (...) {
    }
    throw std::runtime_error(what + "; environment alias: " + reconcileEnvironmentAlias(envAlias, gen, envText, tok));
  }
  const fs::path committedGen = guard.dir;
  guard.dir.clear();
  guard.temps.clear();

  // A non-movie producer must not leave an old movie environment advertised as current: drop only our own record.
  if (!isMovie) {
    std::error_code e0;
    if (fs::symlink_status(envAlias, e0).type() != fs::file_type::not_found && isOwnedEnvironmentFile(envAlias)) {
      fs::remove(envAlias, e0);
      if (e0 || fs::symlink_status(envAlias, e0).type() != fs::file_type::not_found)
        throw std::runtime_error("import COMMITTED (manifest " + manifestPath.u8string() +
                                 " is complete) but the old movie environment.json could not be removed and still describes a previous import; the previous generation was kept: " +
                                 envAlias.u8string() + " (remove it manually)");
    }
  }

  // Manifest and ALL aliases now reference the new generation: retire only the proven previous one.
  if (prevGen && prevGen->token != gen) {
    std::vector<fs::path> protectedPaths;  // original inputs
    for (const RoleSpec& r : plan.roles) {
      protectedPaths.push_back(r.input);
      protectedPaths.insert(protectedPaths.end(), r.extra.begin(), r.extra.end());
    }
    if (isMovie) { protectedPaths.push_back(producerPath); protectedPaths.push_back(ffmpegPath); protectedPaths.push_back(ffprobePath); }
    const std::string left = retirePreviousGeneration(*prevGen, committedGen, protectedPaths);
    if (!left.empty()) std::fprintf(stderr, "warning: import committed; %s\n", left.c_str());
  }

  std::printf("import complete\nmanifest: %s\ntarget_sequence_sha256: %s\nsource_sequence_sha256: %s\n",
              manifestPath.u8string().c_str(), toHex(report.target).c_str(), toHex(report.source).c_str());
  return 0;
}

// ---------------------------------------------------------- argument parsing

using ArgMap = std::map<std::string, std::vector<std::string>>;

// `repeatable`: optional single-value options that may occur many times; their
// values are collected in occurrence order.
ArgMap parseArgs(const std::vector<std::string>& args, const std::map<std::string, std::size_t>& spec,
                 const std::set<std::string>& repeatable = {}, const std::set<std::string>& optional = {}) {
  ArgMap out;
  for (std::size_t i = 0; i < args.size();) {
    if (repeatable.count(args[i])) {
      if (i + 1 >= args.size()) die("missing value for " + args[i]);
      out[args[i]].push_back(args[i + 1]);
      i += 2;
      continue;
    }
    auto it = spec.find(args[i]);
    if (it == spec.end()) die("unknown option: " + args[i]);
    if (out.count(args[i])) die("duplicate option: " + args[i]);
    if (i + it->second >= args.size()) die("missing value for " + args[i]);
    std::vector<std::string> vals(args.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                                  args.begin() + static_cast<std::ptrdiff_t>(i + 1 + it->second));
    out[args[i]] = vals;
    i += 1 + it->second;
  }
  for (const auto& s : spec)
    if (!out.count(s.first) && !optional.count(s.first)) die("missing required option: " + s.first);
  return out;
}

std::string parseRatioText(const Json& j, const char* key) {
  const Json* v = j.find(key);
  return (v != nullptr && v->type() == Json::Type::String) ? v->asString() : std::string();
}

bool parseSlashRatio(const std::string& s, char sep, std::int64_t& n, std::int64_t& d) {
  std::size_t p = s.find(sep);
  if (p == std::string::npos) return false;
  auto r1 = std::from_chars(s.data(), s.data() + p, n);
  auto r2 = std::from_chars(s.data() + p + 1, s.data() + s.size(), d);
  return r1.ec == std::errc() && r1.ptr == s.data() + p && r2.ec == std::errc() && r2.ptr == s.data() + s.size();
}

// Alpha capability of every pixel format known to the supplied ffprobe
// (`-show_pixel_formats`): name -> {alpha, palette}.
std::map<std::string, std::pair<bool, bool>> queryPixelFormats(const fs::path& ffprobe) {
  const std::string text = runCapture(ffprobe, {"-v", "error", "-show_pixel_formats", "-of", "json"});
  Json j = Json::parse(text);
  const Json* list = j.find("pixel_formats");
  if (list == nullptr || list->size() == 0) die("ffprobe -show_pixel_formats returned no pixel formats; cannot determine alpha presence");
  std::map<std::string, std::pair<bool, bool>> out;
  for (const Json& f : list->items()) {
    const Json* name = f.find("name");
    const Json* flags = f.find("flags");
    if (name == nullptr || flags == nullptr || flags->find("alpha") == nullptr || flags->find("palette") == nullptr)
      die("ffprobe pixel-format metadata lacks name/flags.alpha/flags.palette; cannot determine alpha presence");
    out[name->asString()] = {flags->at("alpha").asNumber() != 0.0, flags->at("palette").asNumber() != 0.0};
  }
  return out;
}

void probeMovie(const fs::path& ffprobe, RoleSpec& spec, const std::map<std::string, std::pair<bool, bool>>& formats) {
  const std::string text = runCapture(
      ffprobe, {"-v", "error", "-select_streams", "v:0", "-show_entries",
                "stream=codec_name,pix_fmt,width,height,time_base,r_frame_rate,avg_frame_rate,sample_aspect_ratio:"
                "frame=pts,best_effort_timestamp,pts_time,best_effort_timestamp_time",
                "-of", "json", spec.input.u8string()});
  Json j = Json::parse(text);
  const Json* streams = j.find("streams");
  if (streams == nullptr || streams->size() != 1) die("ffprobe found no video stream in " + spec.input.u8string());
  const Json& s = streams->items()[0];
  spec.width = s.at("width").asInt();
  spec.height = s.at("height").asInt();
  if (spec.width <= 0 || spec.height <= 0) die("ffprobe reported invalid dimensions");
  std::int64_t n = 0, d = 0;
  std::string r = parseRatioText(s, "r_frame_rate");
  if (!parseSlashRatio(r, '/', n, d) || n <= 0 || d <= 0) {
    r = parseRatioText(s, "avg_frame_rate");
    if (!parseSlashRatio(r, '/', n, d) || n <= 0 || d <= 0) die("ffprobe reported no usable frame rate");
  }
  spec.fpsRational = reduced(n, d, "fps");
  spec.par = {1, 1};
  const std::string sar = parseRatioText(s, "sample_aspect_ratio");
  if (parseSlashRatio(sar, ':', n, d) && n > 0 && d > 0) spec.par = reduced(n, d, "par");
  const Json* frames = j.find("frames");
  if (frames == nullptr || frames->size() == 0) die("ffprobe reported no frames in " + spec.input.u8string());
  // Exact timing: integer pts (or best_effort_timestamp when pts is absent) times
  // the stream time_base. The decimal *_time strings are provenance only.
  std::int64_t tbN = 0, tbD = 0;
  const std::string tbText = parseRatioText(s, "time_base");
  if (!parseSlashRatio(tbText, '/', tbN, tbD) || tbN <= 0 || tbD <= 0) die("ffprobe reported no usable stream time_base");
  Json times = Json::array();
  for (const Json& f : frames->items()) {
    const Json* tick = f.find("pts");
    if (tick == nullptr || tick->type() != Json::Type::Int) tick = f.find("best_effort_timestamp");
    if (tick == nullptr || tick->type() != Json::Type::Int) die("ffprobe frame has no integer pts or best_effort_timestamp");
    spec.times.push_back(reduceSigned(checkedI64Mul(tick->asInt(), tbN), tbD));
    std::string t = parseRatioText(f, "pts_time");
    if (t.empty() || t == "N/A") t = parseRatioText(f, "best_effort_timestamp_time");
    times.push(Json::string(t));  // provenance only
  }
  spec.frames = static_cast<std::int64_t>(spec.times.size());
  spec.firstFrame = 0;
  spec.kind = "movie";
  const std::string pixFmt = parseRatioText(s, "pix_fmt");
  if (pixFmt.empty()) die("ffprobe reported no pix_fmt for " + spec.input.u8string() + "; cannot determine alpha presence");
  auto fmt = formats.find(pixFmt);
  if (fmt == formats.end()) die("pix_fmt '" + pixFmt + "' is unknown to the supplied ffprobe; cannot determine alpha presence");
  if (fmt->second.second)
    die("pix_fmt '" + pixFmt + "' is palette-based; alpha presence is content-dependent and ambiguous, refusing to guess");
  spec.alpha = fmt->second.first;
  Json probe = Json::object();
  probe.set("codec", Json::string(parseRatioText(s, "codec_name")));
  probe.set("pix_fmt", Json::string(pixFmt));
  probe.set("alpha_present", Json::boolean(spec.alpha));
  probe.set("r_frame_rate", Json::string(parseRatioText(s, "r_frame_rate")));
  probe.set("avg_frame_rate", Json::string(parseRatioText(s, "avg_frame_rate")));
  probe.set("sample_aspect_ratio", Json::string(sar));
  probe.set("pts_time", times);
  probe.set("time_base", Json::string(tbText));
  spec.probe = probe;
}

std::string firstLine(const std::string& s) {
  std::size_t p = s.find_first_of("\r\n");
  return p == std::string::npos ? s : s.substr(0, p);
}

fs::path requireFile(const std::string& utf8, const char* what) {
  fs::path p = fs::absolute(P(utf8));
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) die(std::string(what) + " is not an existing file: " + utf8);
  return p;
}

int cmdImport(const std::vector<std::string>& args) {
  ArgMap a = parseArgs(args, {{"--ffmpeg", 1}, {"--ffprobe", 1}, {"--target", 1}, {"--source", 1}, {"--out-dir", 1}, {"--manifest", 1}});
  const fs::path ffmpeg = requireFile(a["--ffmpeg"][0], "--ffmpeg");
  const fs::path ffprobe = requireFile(a["--ffprobe"][0], "--ffprobe");
  Plan plan;
  plan.command = "import";
  plan.argv = args;
  plan.outDir = P(a["--out-dir"][0]);
  plan.manifest = P(a["--manifest"][0]);
  plan.roles[0].role = "target";
  plan.roles[0].input = requireFile(a["--target"][0], "--target");
  plan.roles[1].role = "source";
  plan.roles[1].input = requireFile(a["--source"][0], "--source");
  // Before ANY probe, version query or decode: record the start time and hash both movies and the exact executables.
  plan.startedUtc = utcNowRfc3339();
  plan.producerPath = fs::weakly_canonical(runningExecutablePath());
  plan.ffmpegPath = fs::weakly_canonical(ffmpeg);
  plan.ffprobePath = fs::weakly_canonical(ffprobe);
  for (RoleSpec& r : plan.roles) {
    const fs::path in = fs::weakly_canonical(r.input);
    std::error_code ec0;
    if (!fs::is_regular_file(in, ec0)) die("input is not a regular file: " + r.input.u8string());
    if (!plan.inputInfo.count(in.u8string())) {
      std::fprintf(stderr, "hashing input %s\n", r.role.c_str());
      plan.inputInfo[in.u8string()] = {hashFile(in), static_cast<std::uint64_t>(fs::file_size(in, ec0))};
    }
  }
  plan.producerSha = hashFile(plan.producerPath);
  plan.ffmpegSha = hashFile(plan.ffmpegPath);
  plan.ffprobeSha = hashFile(plan.ffprobePath);
  const auto formats = queryPixelFormats(ffprobe);
  for (RoleSpec& r : plan.roles) probeMovie(ffprobe, r, formats);
  Json tools = Json::object();
  Json fm = Json::object();
  fm.set("path", Json::string(ffmpeg.u8string()));
  fm.set("version", Json::string(firstLine(runCapture(ffmpeg, {"-version"}))));
  fm.set("decode_args", Json::string("-nostdin -v error -noautorotate -i <movie> -map 0:v:0 -an -pix_fmt rgba -fps_mode passthrough -f rawvideo pipe:1"));
  Json fp = Json::object();
  fp.set("path", Json::string(ffprobe.u8string()));
  fp.set("version", Json::string(firstLine(runCapture(ffprobe, {"-version"}))));
  tools.set("ffmpeg", fm);
  fp.set("alpha_query", Json::string("-v error -show_pixel_formats -of json (flags.alpha / flags.palette of the probed stream pix_fmt; palette formats refused)"));
  tools.set("ffprobe", fp);
  plan.tools = tools;
  plan.makeSource = [ffmpeg](const RoleSpec& r) -> std::unique_ptr<FrameSource> {
    return std::make_unique<MovieSource>(ffmpeg, r.input, r.width, r.height, r.alpha);
  };
  return runImport(plan);
}

int cmdImportFloat(const std::vector<std::string>& args) {
  ArgMap a = parseArgs(args, {{"--target-raw", 1}, {"--source-raw", 1}, {"--target-width", 1}, {"--target-height", 1},
                              {"--target-frames", 1}, {"--source-width", 1}, {"--source-height", 1}, {"--source-frames", 1},
                              {"--target-origin", 2}, {"--source-origin", 2}, {"--target-par", 2}, {"--source-par", 2},
                              {"--fps", 2}, {"--time-origin", 1}, {"--out-dir", 1}, {"--manifest", 1}},
                        {"--additional-source"}, {"--target-par", "--source-par", "--fps", "--time-origin"});
  Plan plan;
  plan.command = "import-float";
  plan.argv = args;
  plan.outDir = P(a["--out-dir"][0]);
  plan.manifest = P(a["--manifest"][0]);
  // Optional shared timing: --fps defaults to 25/1, --time-origin (first integer frame K) to 0.
  const Rational fps = a.count("--fps") ? reduced(parseInt(a["--fps"][0], "--fps NUM"), parseInt(a["--fps"][1], "--fps DEN"), "--fps")
                                        : Rational{25, 1};
  const std::int64_t timeOrigin = a.count("--time-origin") ? parseInt(a["--time-origin"][0], "--time-origin") : 0;
  for (int k = 0; k < 2; ++k) {
    const std::string p = k == 0 ? "--target-" : "--source-";
    RoleSpec& r = plan.roles[k];
    r.role = k == 0 ? "target" : "source";
    r.kind = "float";
    r.input = requireFile(a[p + "raw"][0], (p + "raw").c_str());
    r.width = parseInt(a[p + "width"][0], (p + "width").c_str());
    r.height = parseInt(a[p + "height"][0], (p + "height").c_str());
    r.frames = parseInt(a[p + "frames"][0], (p + "frames").c_str());
    if (r.width <= 0 || r.height <= 0 || r.frames <= 0) die(p + "width/height/frames must be positive");
    r.originX = parseInt(a[p + "origin"][0], (p + "origin X").c_str());
    r.originY = parseInt(a[p + "origin"][1], (p + "origin Y").c_str());
    r.par = a.count(p + "par")
                ? reduced(parseInt(a[p + "par"][0], (p + "par NUM").c_str()), parseInt(a[p + "par"][1], (p + "par DEN").c_str()), (p + "par").c_str())
                : Rational{1, 1};
    r.fpsRational = fps;
    r.firstFrame = timeOrigin;
    r.probe = Json::object();
    r.probe.set("none", Json::boolean(true));
    if (k == 1)
      for (const std::string& f : a["--additional-source"]) r.extra.push_back(requireFile(f, "--additional-source"));
    // Every file holds whole frames; the ordered total must equal the declared count.
    const std::uint64_t frameBytes = nativeFrameBytes(r.width, r.height);
    std::uint64_t totalFrames = 0;
    {
      std::vector<fs::path> ins = {r.input};
      ins.insert(ins.end(), r.extra.begin(), r.extra.end());
      for (const fs::path& f : ins) {
        std::error_code ec;
        const std::uint64_t sz = fs::file_size(f, ec);
        if (ec) die("cannot stat " + f.u8string());
        if (sz == 0 || sz % frameBytes != 0)
          die(p + "raw file is not a whole number of frames (truncated or wrong size): " + f.u8string());
        r.fileFrames.push_back(static_cast<std::int64_t>(sz / frameBytes));
        totalFrames = checkedAdd(totalFrames, sz / frameBytes);
      }
    }
    if (totalFrames != static_cast<std::uint64_t>(r.frames))
      die(p + "raw files hold " + std::to_string(totalFrames) + " frames but " + p + "frames is " + std::to_string(r.frames));
    if (r.originX < -(std::int64_t(1) << 40) || r.originX > (std::int64_t(1) << 40) ||
        r.originY < -(std::int64_t(1) << 40) || r.originY > (std::int64_t(1) << 40))
      die(p + "origin is out of range");
  }
  plan.makeSource = [](const RoleSpec& r) -> std::unique_ptr<FrameSource> {
    std::vector<fs::path> files = {r.input};
    files.insert(files.end(), r.extra.begin(), r.extra.end());
    return std::make_unique<FloatSource>(std::move(files), r.fileFrames, r.width, r.height);
  };
  return runImport(plan);
}

int cmdIdentityNative(const std::vector<std::string>& args) {
  ArgMap a = parseArgs(args, {{"--frames", 1}, {"--out", 1}});
  const fs::path frames = fs::absolute(P(a["--frames"][0]));
  const fs::path out = fs::absolute(P(a["--out"][0]));
  std::error_code ec;
  if (!fs::is_regular_file(frames, ec)) die("--frames is not an existing file");
  if (fs::exists(out, ec) && fs::equivalent(out, frames, ec)) die("--out must differ from --frames");
  const std::vector<DescriptorEntry> entries = parseNativeDescriptor(readTextFile(frames));
  const ContentReport rep = digestDescriptor(entries, frames.parent_path());
  writeTextFileAtomic(out, contentReportToJson(rep));
  return 0;
}


// ------------------------------------------------ T09: candidates / residuals (shared production API callers)

constexpr const char* kCandidateToolVersion = "0.1-T09-candidates";

Digest hexDigest(const std::string& s, const char* what) {
  if (s.size() != 64) fail(3, std::string("manifest: bad SHA-256 for ") + what);
  Digest d{};
  auto hv = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1); };
  for (std::size_t i = 0; i < 32; ++i) {
    const int a = hv(s[2 * i]), b = hv(s[2 * i + 1]);
    if (a < 0 || b < 0) fail(3, std::string("manifest: bad SHA-256 for ") + what);
    d[i] = static_cast<std::uint8_t>(a * 16 + b);
  }
  return d;
}

std::string readTextOrFail(const fs::path& f, const char* what) {
  try {
    return readTextFile(f);
  } catch (const std::exception& e) {
    fail(4, std::string("cannot read ") + what + ": " + e.what());
  }
}

Digest sha256Text(const std::string& t) {
  Sha256 s;
  s.update(t.data(), t.size());
  return s.finish();
}

struct PlaneRef {
  fs::path path;
  Digest sha{};
  std::uint64_t bytes = 0;
};

struct LoadedRole {
  std::vector<FrameMeta> meta;
  std::vector<Digest> identity;
  std::vector<fs::path> nativePath;
  std::vector<Digest> nativeSha;
  std::vector<PlaneRef> y8[2];  // [q,f]
  std::vector<PlaneRef> yf[2];  // [q,f] pre-quantization float32 Yf (dump-proxy only)
  std::vector<std::uint8_t> levelNonFinite[2];
  std::vector<std::uint8_t> nonFinite;
  mutable std::vector<std::uint8_t> y8Ok[2], nativeOk;
};

struct LoadedManifest {
  fs::path dir;
  std::string manifestSha, generation;
  LoadedRole role[2];  // [0] target, [1] source
  RoleIdentity identity[2];
};

// Strict raw-manifest v2 loader. Legacy (v1 / numeric timing) manifests must be re-imported; no file is discovered:
// every path is a manifest-relative path that must resolve inside the manifest directory.
void loadManifest(const fs::path& manifestFile, LoadedManifest& out) {
  const std::string text = readTextOrFail(manifestFile, "--manifest");
  out.dir = fs::weakly_canonical(manifestFile).parent_path();
  out.manifestSha = toHex(sha256Text(text));
  const std::string reimport = " (re-run `import` or `import-float` with this build to create a current v2 manifest)";
  try {
    Json root = Json::parse(text);
    const Json* schema = root.find("schema");
    if (!schema || schema->type() != Json::Type::String || schema->asString() != "shiftloom.motion_alignment.raw_manifest")
      fail(3, "not a shiftloom raw manifest" + reimport);
    const Json* ver = root.find("version");
    if (!ver || ver->type() != Json::Type::Int || ver->asInt() != 2)
      fail(3, "raw manifest version is not 2 (legacy manifest)" + reimport);
    out.generation = root.at("generation").asString();
    if (out.generation.size() != 20 || out.generation.compare(0, 4, "gen-") != 0) fail(3, "manifest generation token is malformed");
    for (std::size_t i = 4; i < 20; ++i) {
      const char c = out.generation[i];
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) fail(3, "manifest generation token is malformed");
    }
    // Immutable generation documents.
    const Json& dj = root.at("descriptor");
    const Json& cj = root.at("content");
    const std::string descRel = requireSafeRelativePath(dj.at("path").asString());
    const std::string contRel = requireSafeRelativePath(cj.at("path").asString());
    const std::string tail = out.generation + "/native-frames.json";
    if (descRel.size() < tail.size() || descRel.compare(descRel.size() - tail.size(), tail.size(), tail) != 0 ||
        (descRel.size() > tail.size() && descRel[descRel.size() - tail.size() - 1] != '/'))
      fail(3, "manifest descriptor path is not inside its generation directory");
    const std::string genPrefix = descRel.substr(0, descRel.size() - std::string("native-frames.json").size());
    if (contRel != genPrefix + "content.json") fail(3, "manifest content path is not inside its generation directory");
    const std::string descText = readTextOrFail(resolveInside(out.dir, descRel), "descriptor");
    if (toHex(sha256Text(descText)) != dj.at("sha256").asString()) fail(3, "descriptor SHA-256 differs from the manifest");
    const std::string contText = readTextOrFail(resolveInside(out.dir, contRel), "content report");
    if (toHex(sha256Text(contText)) != cj.at("sha256").asString()) fail(3, "content report SHA-256 differs from the manifest");
    const std::vector<DescriptorEntry> entries = parseNativeDescriptor(descText);
    Json content = Json::parse(contText);
    const std::vector<Json>& cframes = content.at("frames").items();
    if (cframes.size() != entries.size()) fail(3, "content report frame count differs from the descriptor");
    const char* roleNames[2] = {"target", "source"};
    std::size_t cursor = 0;
    const Json& roles = root.at("roles");
    for (int r = 0; r < 2; ++r) {
      const Json& rj = roles.at(roleNames[r]);
      const std::vector<Json>& frames = rj.at("frames").items();
      LoadedRole& lr = out.role[r];
      RoleIdentity& id = out.identity[r];
      id.role = roleNames[r];
      if (frames.empty()) fail(3, std::string(roleNames[r]) + " role has no frames");
      id.firstFrame = rj.at("first_frame").asInt();
      id.sequence = hexDigest(rj.at("sequence_sha256").asString(), "sequence");
      if (id.sequence != hexDigest(content.at("sequences").at(roleNames[r]).asString(), "content sequence"))
        fail(3, std::string(roleNames[r]) + " sequence digest differs between manifest and content report");
      for (std::size_t k = 0; k < frames.size(); ++k) {
        throwIfCancelled();
        if (cursor >= entries.size()) fail(3, "descriptor has fewer frames than the manifest");
        const DescriptorEntry& e = entries[cursor];
        const Json& fj = frames[k];
        if (e.meta.role != roleNames[r]) fail(3, "descriptor role order differs from the manifest");
        if (fj.at("index").asInt() != static_cast<std::int64_t>(k) || fj.at("frame").asInt() != e.meta.frame)
          fail(3, "manifest frame index/number differs from the descriptor");
        if (k > 0 && e.meta.frame <= lr.meta.back().frame) fail(3, "multi-view or non-ascending frames are not supported");
        const std::vector<Json>& tj = fj.at("time").items();
        if (tj.size() != 2 || tj[0].asInt() != e.meta.time.num || tj[1].asInt() != e.meta.time.den)
          fail(3, "manifest frame time differs from the descriptor");
        const Json& cf = cframes[cursor];
        if (cf.at("meta").at("role").asString() != roleNames[r] || cf.at("meta").at("frame").asInt() != e.meta.frame)
          fail(3, "content report frame order differs from the descriptor");
        const Digest ident = hexDigest(fj.at("identity_sha256").asString(), "frame identity");
        if (ident != hexDigest(cf.at("sha256").asString(), "content frame")) fail(3, "frame identity differs from the content report");
        const Json& nj = fj.at("native");
        if (nj.at("path").asString() != genPrefix + e.raw) fail(3, "native frame path is not the generation-owned descriptor path");
        if (static_cast<std::uint64_t>(nj.at("bytes").asInt()) != nativeFrameBytes(e.meta.format[2], e.meta.format[3]))
          fail(3, "native frame byte count differs from its format");
        lr.meta.push_back(e.meta);
        lr.identity.push_back(ident);
        lr.nativePath.push_back(resolveInside(out.dir, nj.at("path").asString()));
        lr.nativeSha.push_back(hexDigest(nj.at("sha256").asString(), "native frame"));
        const char* levelKey[2] = {"q", "f"};
        bool nf = false;
        for (int lv = 0; lv < 2; ++lv) {
          const Json& lj = fj.at("proxy").at(levelKey[lv]);
          const Json& yj = lj.at("y8");
          const std::string rel = yj.at("path").asString();
          const std::string want = genPrefix + "proxy/" + roleNames[r] + "/" + levelKey[lv] + "/";
          if (rel.compare(0, want.size(), want) != 0) fail(3, "proxy plane path is not generation-owned");
          PlaneRef pr;
          pr.path = resolveInside(out.dir, rel);
          pr.sha = hexDigest(yj.at("sha256").asString(), "proxy plane");
          pr.bytes = static_cast<std::uint64_t>(yj.at("bytes").asInt());
          if (pr.bytes != proxyGridPixels(lv == 0 ? ProxyGrid::Q : ProxyGrid::F)) fail(3, "proxy plane byte count is not the proxy grid size");
          std::error_code ec;
          if (!fs::is_regular_file(pr.path, ec) || fs::file_size(pr.path, ec) != pr.bytes) fail(3, "proxy plane file missing or wrong size");
          lr.y8[lv].push_back(pr);
          const Json& fj32 = lj.at("yf32");
          const std::string yrel = fj32.at("path").asString();
          if (yrel.compare(0, want.size(), want) != 0) fail(3, "Yf plane path is not generation-owned");
          PlaneRef yr;
          yr.path = resolveInside(out.dir, yrel);
          yr.sha = hexDigest(fj32.at("sha256").asString(), "Yf plane");
          yr.bytes = static_cast<std::uint64_t>(fj32.at("bytes").asInt());
          if (yr.bytes != static_cast<std::uint64_t>(proxyGridPixels(lv == 0 ? ProxyGrid::Q : ProxyGrid::F)) * 4) fail(3, "Yf plane byte count is not the proxy grid size");
          if (!fs::is_regular_file(yr.path, ec) || fs::file_size(yr.path, ec) != yr.bytes) fail(3, "Yf plane file missing or wrong size");
          lr.yf[lv].push_back(yr);
          lr.levelNonFinite[lv].push_back(lj.at("non_finite").asBool() ? 1 : 0);
          nf = nf || lj.at("non_finite").asBool();
        }
        lr.nonFinite.push_back(nf ? 1 : 0);
        id.frameNumbers.push_back(e.meta.frame);
        id.frameIdentity.push_back(ident);
        id.time.push_back(e.meta.time);
        ++cursor;
      }
      for (int lv = 0; lv < 2; ++lv) lr.y8Ok[lv].assign(frames.size(), 0);
      lr.nativeOk.assign(frames.size(), 0);
    }
    if (cursor != entries.size()) fail(3, "descriptor has more frames than the manifest");
  } catch (const CliError&) {
    throw;
  } catch (const Cancelled&) {
    throw;
  } catch (const std::exception& e) {
    fail(3, std::string("invalid or legacy manifest: ") + e.what() + reimport);
  }
}

// Bounded ProxySequence over the stored Y8 planes (each file hash-checked once on first read).
ProxySequence makeSequence(const LoadedManifest& m, int r) {
  ProxySequence p;
  p.role = r == 0 ? "target" : "source";
  p.frames = m.role[r].meta;
  p.contentDigests = m.role[r].identity;
  p.nonFinite = m.role[r].nonFinite;
  const LoadedRole* lr = &m.role[r];
  p.readY8 = [lr](std::size_t index, ProxyGrid grid, std::uint8_t* out) {
    const int lv = grid == ProxyGrid::Q ? 0 : 1;
    if (index >= lr->y8[lv].size()) throw std::runtime_error("proxy frame index out of range");
    const PlaneRef& pr = lr->y8[lv][index];
    {  // one owned OS handle; the plane is read straight into the caller's span (size/type were admitted at manifest load)
      OsFile f;
      if (f.openRead(pr.path) != OsOpen::Ok) throw std::runtime_error("cannot read proxy plane: " + pr.path.u8string());
      if (f.readExact(out, pr.bytes) != OsXfer::Ok) throw std::runtime_error("cannot read proxy plane (truncated): " + pr.path.u8string());
      if (!f.close()) throw std::runtime_error("cannot read proxy plane: " + pr.path.u8string());
    }
    if (!lr->y8Ok[lv][index]) {
      Sha256 s;
      s.update(out, static_cast<std::size_t>(pr.bytes));
      if (s.finish() != pr.sha) throw std::runtime_error("stored hash mismatch for proxy plane " + pr.path.u8string());
      lr->y8Ok[lv][index] = 1;
    }
  };
  return p;
}

void loadSourceNativeVerified(const LoadedManifest& m, std::size_t index, NativeFrameBuffer& out) {
  const LoadedRole& lr = m.role[1];
  if (index >= lr.meta.size()) throw std::runtime_error("source frame index out of range");
  // `out.rgba` is the engine's admitted exact-size buffer. The file is read on one OS handle straight into it, the first-use SHA is
  // taken over those raw bytes, then the frame is canonicalised in place; `nativeOk` is set only after all of that succeeded.
  loadNativeFrameInPlace(lr.nativePath[index], lr.meta[index], out, lr.nativeOk[index] ? nullptr : &lr.nativeSha[index]);
  lr.nativeOk[index] = 1;
}

int rcForMessage(const std::string& m) {
  if (m.find("hash mismatch") != std::string::npos) return 3;
  if (m.find("cannot") != std::string::npos || m.find("write failed") != std::string::npos || m.find("flush failed") != std::string::npos ||
      m.find("spool") != std::string::npos || m.find("truncated") != std::string::npos)
    return 4;
  if (m.find("admission") != std::string::npos || m.find("invalid") != std::string::npos) return 3;
  return 1;
}

class ProgressPrinter {
public:
  void operator()(const char* stage, std::uint64_t done, std::uint64_t total) {
    if (total == 0) return;
    const std::uint64_t bucket = done * 20 / total;
    if (stage != last_ || bucket != lastBucket_ || done == total) {
      std::fprintf(stderr, "[%s] %llu/%llu\n", stage, static_cast<unsigned long long>(done), static_cast<unsigned long long>(total));
      last_ = stage;
      lastBucket_ = bucket;
    }
  }

private:
  const char* last_ = nullptr;
  std::uint64_t lastBucket_ = ~0ull;
};

struct DirCleanup {
  fs::path dir;
  bool recursive = true;
  ~DirCleanup() {
    if (!dir.empty()) {
      std::error_code ec;
      if (recursive) fs::remove_all(dir, ec);
      else fs::remove(dir, ec);
    }
  }
};

void createRenderSpool(fs::path dir, DirCleanup& guard) {
  const std::string context = "private render spool directory: " + dir.u8string();
#ifdef _WIN32
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    fail(4, "cannot obtain the owner for the " + context);
  alignas(TOKEN_USER) BYTE tokenUser[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
  DWORD tokenBytes = 0;
  const BOOL haveUser = GetTokenInformation(token, TokenUser, tokenUser, sizeof tokenUser, &tokenBytes);
  CloseHandle(token);
  if (!haveUser) fail(4, "cannot obtain the owner for the " + context);
  const PSID owner = reinterpret_cast<const TOKEN_USER*>(tokenUser)->User.Sid;
  alignas(ACL) BYTE aclBytes[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + SECURITY_MAX_SID_SIZE];
  auto* acl = reinterpret_cast<PACL>(aclBytes);
  constexpr DWORD inherit = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
  SECURITY_DESCRIPTOR descriptor{};
  if (!InitializeAcl(acl, sizeof aclBytes, ACL_REVISION) ||
      !AddAccessAllowedAceEx(acl, ACL_REVISION, inherit, FILE_ALL_ACCESS, owner) ||
      !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
      !SetSecurityDescriptorOwner(&descriptor, owner, FALSE) ||
      !SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) ||
      !SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
    fail(4, "cannot construct owner-only permissions for the " + context);
  SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
  if (!CreateDirectoryW(dir.c_str(), &security))
    fail(4, "cannot exclusively create the " + context);
  guard.dir.swap(dir);  // arm cleanup only after exclusive creation
  HANDLE handle = CreateFileW(guard.dir.c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (handle == INVALID_HANDLE_VALUE) fail(4, "cannot inspect the " + context);
  BY_HANDLE_FILE_INFORMATION info{};
  DWORD volumeFlags = 0;
  PSID actualOwner = nullptr;
  PACL actualAcl = nullptr;
  PSECURITY_DESCRIPTOR actualDescriptor = nullptr;
  SECURITY_DESCRIPTOR_CONTROL control{};
  DWORD revision = 0;
  void* entry = nullptr;
  bool isPrivate = GetFileInformationByHandle(handle, &info) &&
      (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY &&
      GetVolumeInformationByHandleW(handle, nullptr, 0, nullptr, nullptr, &volumeFlags, nullptr, 0) &&
      (volumeFlags & FILE_PERSISTENT_ACLS) != 0 &&
      GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                      &actualOwner, nullptr, &actualAcl, nullptr, &actualDescriptor) == ERROR_SUCCESS &&
      actualOwner && EqualSid(actualOwner, owner) && actualAcl && actualAcl->AceCount == 1 &&
      GetSecurityDescriptorControl(actualDescriptor, &control, &revision) && (control & SE_DACL_PROTECTED) != 0 &&
      GetAce(actualAcl, 0, &entry);
  if (isPrivate) {
    auto* ace = static_cast<ACCESS_ALLOWED_ACE*>(entry);
    isPrivate = ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE && ace->Header.AceFlags == inherit &&
                ace->Mask == FILE_ALL_ACCESS && EqualSid(&ace->SidStart, owner);
  }
  if (actualDescriptor) LocalFree(actualDescriptor);
  const BOOL closed = CloseHandle(handle);
  if (!isPrivate || !closed) fail(4, "cannot enforce owner-only permissions for the " + context);
#else
  constexpr mode_t ownerOnly = S_IRWXU;
  if (::mkdir(dir.c_str(), ownerOnly) != 0)
    fail(4, "cannot exclusively create the " + context);
  guard.dir.swap(dir);  // arm cleanup only after exclusive creation
  struct stat info{};
  if (::lstat(guard.dir.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != ::geteuid() ||
      (info.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO)) != ownerOnly)
    fail(4, "cannot enforce owner-only permissions for the " + context);
#endif
}

void removeRenderSpool(DirCleanup& guard) {
  std::error_code ec;
  if (!fs::remove(guard.dir, ec) || ec)
    fail(4, "cannot remove the render spool directory: " + guard.dir.u8string());
  guard.dir.clear();
}

void requireSpoolSpace(const fs::path& dir, std::uint64_t need) {
  std::error_code ec;
  const auto avail = fs::space(dir, ec).available;
  if (ec || avail == std::numeric_limits<std::uintmax_t>::max())
    fail(4, "cannot determine free space for spools in " + dir.u8string());
  if (avail < need)
    fail(4, "insufficient disk space for spools: need " + std::to_string(need) + " bytes, have " + std::to_string(avail));
}

std::uint64_t renderSpoolNeed(const std::vector<FrameMeta>& target, const CorrespondenceResult& corr,
                              std::uint64_t existingNeed = 0) {
  if (corr.decisions.size() != target.size()) fail(3, "candidate: frame count or correspondence mismatch");
  try {
    std::uint64_t peak = 0;
    for (std::size_t i = 0; i < target.size(); ++i) {
      throwIfCancelled();
      const auto& fmt = target[i].format;
      const auto options = checkedAdd(checkedMul(2, corr.decisions[i].donors.size()), 1);
      peak = std::max(peak, checkedMul(options, nativeFrameBytes(fmt[2], fmt[3])));
    }
    return checkedAdd(existingNeed, peak);
  } catch (const std::runtime_error& e) {
    fail(4, std::string("cannot calculate render spool disk requirement: ") + e.what());
  }
}

struct FileCleanup {
  std::vector<fs::path> files;
  ~FileCleanup() {
    for (const auto& f : files) {
      std::error_code ec;
      fs::remove(f, ec);
    }
  }
};

ArgMap parseArgsRc(const std::vector<std::string>& args, const std::map<std::string, std::size_t>& spec) {
  try {
    return parseArgs(args, spec);
  } catch (const std::exception& e) {
    fail(2, e.what());
  }
}

std::string cleanToken(const std::string& tok) {  // candidate directory tokens: cand-<16 hex>
  if (tok.size() != 21 || tok.compare(0, 5, "cand-") != 0) return {};
  for (std::size_t i = 5; i < tok.size(); ++i) {
    const char c = tok[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return {};
  }
  return tok;
}

int cmdCandidates(const std::vector<std::string>& args) {
  ArgMap a = parseArgsRc(args, {{"--manifest", 1}, {"--out-dir", 1}, {"--record", 1}});
  if (!littleEndianHost()) fail(1, "big-endian hosts are not supported");
  std::error_code ec;
  const fs::path manifestPath = fs::absolute(P(a["--manifest"][0]));
  const fs::path outDir = fs::absolute(P(a["--out-dir"][0]));
  const fs::path recordPath = fs::absolute(P(a["--record"][0]));
  if (recordPath.filename().empty() || fs::is_directory(recordPath, ec)) fail(2, "--record must name a file");
  LoadedManifest m;
  loadManifest(manifestPath, m);
  fs::create_directories(outDir, ec);
  if (ec) fail(4, "cannot create --out-dir: " + outDir.u8string());
  fs::create_directories(recordPath.parent_path(), ec);
  if (ec) fail(4, "cannot create the --record directory");
  const std::size_t nt = m.role[0].meta.size(), ns = m.role[1].meta.size();
  std::uint64_t existingNeed = 0;  // winner planes + score spool
  try {
    existingNeed = checkedAdd(checkedMul(nt, checkedMul(proxyGridPixels(ProxyGrid::F), sizeof(float))),
                              checkedMul(checkedMul(nt, ns), 8));
  } catch (const std::runtime_error& e) {
    fail(4, std::string("cannot calculate candidate disk requirement: ") + e.what());
  }
  requireSpoolSpace(outDir, existingNeed);
  // Previous generation (read-only peek) so a successful retry retires it; any failure leaves it untouched.
  std::string prevToken;
  if (fs::is_regular_file(recordPath, ec)) {
    try {
      const std::string old = readTextFile(recordPath);
      const std::size_t at = old.find("\ncandidate_token ");
      if (at != std::string::npos) prevToken = cleanToken(old.substr(at + 17, 21));
    } catch (...) {
    }
  }
  const std::string token = "cand-" + uniqueToken();
  if (cleanToken(token).empty()) fail(1, "unexpected unique token shape");
  const fs::path stage = outDir / (".stage-" + token);
  if (!fs::create_directory(stage, ec) || ec) fail(4, "cannot create staging directory (already exists?): " + stage.u8string());
  // A refused render spool creation must leave a pre-existing entry alone.
  DirCleanup stageGuard{stage, false};
  DirCleanup renderSpoolGuard;
  createRenderSpool(stage / "render-spool", renderSpoolGuard);
  stageGuard.recursive = true;
  fs::create_directory(stage / "winner", ec);
  const fs::path spool = stage / "spool";  // private per call
  fs::create_directory(spool, ec);
  if (ec) fail(4, "cannot create the private spool directory");

  ProxySequence target = makeSequence(m, 0), source = makeSequence(m, 1);
  ProgressPrinter progress;
  AnalysisOptions ao;
  ao.spoolDirectory = spool;
  ao.cancelRequested = [] { return cancelFlag().load(); };
  ao.progress = [&](const char* s, std::uint64_t d, std::uint64_t t) { progress(s, d, t); };
  std::fprintf(stderr, "analyzing %zu Target x %zu Source frames (all pairs)\n", nt, ns);
  CorrespondenceResult corr = analyzeCorrespondence(target, source, ao);
  {
    std::error_code e2;
    fs::remove_all(spool, e2);
  }
  if (corr.status == CorrespondenceResult::Status::Cancelled) throw Cancelled{};
  if (corr.status != CorrespondenceResult::Status::Ok)
    fail(corr.status == CorrespondenceResult::Status::InvalidInput ? 3 : rcForMessage(corr.message), "analysis failed: " + corr.message);
  requireSpoolSpace(renderSpoolGuard.dir, renderSpoolNeed(m.role[0].meta, corr, existingNeed));

  const fs::path recordTmp = recordPath.parent_path() / (recordPath.filename().u8string() + ".tmp-" + token);
  FileCleanup tmpGuard;
  tmpGuard.files.push_back(recordTmp);
  Digest recordSha{};
  std::uint64_t winners = 0;
  {
    CandidateRecordWriter writer(stage);
    writer.writeHead(m.identity, corr, m.manifestSha, m.generation, token);

    struct Pending { bool has = false; std::size_t index = 0; std::string rel; Digest sha{}; std::uint64_t bytes = 0; } pending;
    CandidateEngineOptions eo;
    eo.renderSpoolDirectory = renderSpoolGuard.dir;
    eo.cancelRequested = ao.cancelRequested;
    eo.progress = ao.progress;
    eo.loadSourceNative = [&](std::size_t j, NativeFrameBuffer& out) { loadSourceNativeVerified(m, j, out); };
    eo.putWinnerLuma = [&](std::size_t i, const float* luma) {
      char name[64];
      std::snprintf(name, sizeof name, "frame-%06zu.f32", i);
      const std::string rel = token + "/winner/" + name;
      const std::size_t bytes = proxyGridPixels(ProxyGrid::F) * sizeof(float);
      const fs::path file = stage / "winner" / name;
      {  // one owned OS handle, written straight from the engine's borrowed luma span; checked close before any metadata
        OsFile f;
        if (f.openWrite(file) != OsOpen::Ok) throw std::runtime_error("cannot create winner plane: " + file.u8string());
        if (f.writeExact(luma, bytes) != OsXfer::Ok) throw std::runtime_error("write failed (disk full?): " + file.u8string());
        if (!f.close()) throw std::runtime_error("write failed (disk full?): " + file.u8string());
      }
      Sha256 s;
      s.update(luma, bytes);
      pending = Pending{true, i, rel, s.finish(), bytes};
    };
    CandidateEngine engine(target, source, corr, eo);
    std::string message;
    const auto status = runProvisionalPass(engine, nt, [&](const FrameCandidateResult& r) {
      CandidateFrameRecord f;
      f.noOptions = r.noOptions;
      f.oneFrameShot = r.oneFrameShot;
      f.pass1Complete = r.pass1.completed;  // set by the engine only for an Ok frame; the writer refuses incomplete frames
      f.provisionalWinner = r.provisionalWinner;
      f.options = r.options;
      f.rejected = r.rejected;
      if (r.provisionalWinner >= 0) {
        if (!pending.has || pending.index != r.targetIndex) throw std::runtime_error("internal: winner plane missing for frame " + std::to_string(r.targetIndex));
        f.hasWinnerFile = true;
        f.winnerRel = pending.rel;
        f.winnerSha = pending.sha;
        f.winnerBytes = pending.bytes;
        ++winners;
      }
      pending.has = false;
      writer.addFrame(r.targetIndex, f);
    }, &message);
    if (status == FrameCandidateResult::Status::Cancelled) throw Cancelled{};
    if (status != FrameCandidateResult::Status::Ok) fail(rcForMessage(message), "candidate generation failed: " + message);
    recordSha = writer.finish(engine.counters(), recordTmp);
  }  // writer removes its part files here
  removeRenderSpool(renderSpoolGuard);
  throwIfCancelled();  // last cancellation point before publication

  // Publish: generation directory first, the record rename is the single commit point.
  const fs::path finalGen = outDir / token;
  fs::rename(stage, finalGen, ec);  // stage now holds only winner/ (parts and spool are gone)
  if (ec) fail(4, "cannot publish the candidate directory: " + ec.message());
  stageGuard.dir.clear();
  fs::rename(recordTmp, recordPath, ec);
  if (ec) {
    std::error_code e2;
    fs::remove_all(finalGen, e2);
    fail(4, "cannot publish the candidate record: " + ec.message());
  }
  tmpGuard.files.clear();
  if (!prevToken.empty() && prevToken != token) {
    const fs::path prev = outDir / prevToken;
    std::error_code e2;
    if (fs::is_directory(prev, e2) && !fs::is_symlink(prev, e2)) {
      fs::remove_all(prev, e2);
      if (e2) std::fprintf(stderr, "warning: could not retire the previous candidate directory %s\n", prevToken.c_str());
    }
  }
  std::printf("candidates complete\nrecord: %s\nrecord_sha256: %s\ncandidate_directory: %s\nframes: %zu\nwinners: %llu\npairs: %llu\n",
              recordPath.u8string().c_str(), toHex(recordSha).c_str(), token.c_str(), nt, static_cast<unsigned long long>(winners),
              static_cast<unsigned long long>(corr.counters.pairsCompared));
  return 0;
}

std::uint32_t floatBits(float v) {
  std::uint32_t b;
  std::memcpy(&b, &v, 4);
  return b;
}

// Exact option key (incl. the float32 weight bits) and every flag.
bool sameStructure(const CandidateOption& a, const CandidateOption& b) {
  return a.kind == b.kind && a.order == b.order && a.donorCount == b.donorCount && a.donor[0] == b.donor[0] &&
         (a.donorCount < 2 || a.donor[1] == b.donor[1]) && floatBits(a.u) == floatBits(b.u) && a.safeFallback == b.safeFallback &&
         a.acceptedDirectRecheck == b.acceptedDirectRecheck && a.valid == b.valid && a.fieldCount == b.fieldCount;
}

// Recomputed per-donor field evidence and output luma identity must equal the pass-1 record.
bool sameEvidence(const CandidateOption& a, const CandidateOption& b) {
  if (a.lumaDigest != b.lumaDigest) return false;
  for (unsigned k = 0; k < a.fieldCount && k < 2; ++k)
    if (a.fields[k].sourceIndex != b.fields[k].sourceIndex || a.fields[k].digest != b.fields[k].digest ||
        a.fields[k].bytes != b.fields[k].bytes || a.fields[k].injected != b.fields[k].injected)
      return false;
  return true;
}

int cmdResiduals(const std::vector<std::string>& args) {
  ArgMap a = parseArgsRc(args, {{"--manifest", 1}, {"--candidates", 1}, {"--candidate-dir", 1}, {"--out-dir", 1}, {"--table", 1}});
  if (!littleEndianHost()) fail(1, "big-endian hosts are not supported");
  std::error_code ec;
  const fs::path manifestPath = fs::absolute(P(a["--manifest"][0]));
  const fs::path candPath = fs::absolute(P(a["--candidates"][0]));
  const fs::path candDir = fs::absolute(P(a["--candidate-dir"][0]));
  const fs::path outDir = fs::absolute(P(a["--out-dir"][0]));
  const fs::path tablePath = fs::absolute(P(a["--table"][0]));
  if (tablePath.filename().empty() || fs::is_directory(tablePath, ec)) fail(2, "--table must name a file");
  LoadedManifest m;
  loadManifest(manifestPath, m);
  CandidateRecord rec;
  try {
    rec = parseCandidateRecord(readTextOrFail(candPath, "--candidates"));
  } catch (const CliError&) {
    throw;
  } catch (const std::exception& e) {
    fail(3, std::string("candidate record rejected: ") + e.what() + " (re-run `candidates`)");
  }
  if (rec.configId != candidateConfigId()) fail(3, "candidate record was produced with a different configuration; re-run `candidates`");
  for (int r = 0; r < 2; ++r) {
    const RoleIdentity& x = rec.roles[r];
    const RoleIdentity& y = m.identity[r];
    if (x.sequence != y.sequence || x.frameNumbers != y.frameNumbers || x.frameIdentity != y.frameIdentity || x.firstFrame != y.firstFrame)
      fail(3, std::string("candidate record does not match the manifest's ") + y.role + " content identity; re-run `candidates` or use the matching manifest");
    for (std::size_t i = 0; i < x.time.size(); ++i)
      if (x.time[i].num != y.time[i].num || x.time[i].den != y.time[i].den)
        fail(3, std::string("candidate record timing differs from the manifest's ") + y.role + " timing");
  }
  const std::size_t nt = m.role[0].meta.size();
  if (rec.frames.size() != nt) fail(3, "candidate record frame count differs from the manifest");
  // Pass-1 evidence bound to this record: every frame completed; a missing winner is a calibration FAIL (R6 5.2).
  for (std::size_t i = 0; i < nt; ++i) {
    if (!rec.frames[i].pass1Complete) fail(3, "candidate record: pass 1 is incomplete for frame " + std::to_string(i) + "; re-run `candidates`");
    if (!rec.frames[i].hasWinnerFile)
      fail(3, "frame " + std::to_string(i) + " has no provisional winner (non-finite input or no valid option); R6 5.2 treats this as a calibration FAIL, so no residual table is produced");
  }
  // Winner planes: present, inside --candidate-dir, exact size (validated once here; the path is re-resolved from the recorded
  // relative name inside --candidate-dir for every read, and the hash is checked on every read).
  for (std::size_t i = 0; i < nt; ++i) {
    const CandidateFrameRecord& f = rec.frames[i];
    if (!f.hasWinnerFile) continue;
    fs::path wp;
    try {
      wp = resolveInside(candDir, f.winnerRel);
    } catch (const std::exception& e) {
      fail(3, std::string("winner plane path rejected: ") + e.what());
    }
    if (f.winnerBytes != proxyGridPixels(ProxyGrid::F) * sizeof(float) || !fs::is_regular_file(wp, ec) ||
        fs::file_size(wp, ec) != f.winnerBytes)
      fail(3, "winner plane missing or wrong size for frame " + std::to_string(i) + " (is --candidate-dir the directory used by `candidates`?)");
  }
  fs::create_directories(outDir, ec);
  if (ec) fail(4, "cannot create --out-dir: " + outDir.u8string());
  fs::create_directories(tablePath.parent_path(), ec);
  if (ec) fail(4, "cannot create the --table directory");
  const std::string tok = uniqueToken();
  DirCleanup renderSpoolGuard;
  createRenderSpool(outDir / (".render-spool-" + tok), renderSpoolGuard);
  requireSpoolSpace(renderSpoolGuard.dir, renderSpoolNeed(m.role[0].meta, rec.corr));
  const fs::path recTmp = outDir / ("residuals.ma1.tmp-" + tok), recFinal = outDir / "residuals.ma1";
  const fs::path tabTmp = tablePath.parent_path() / (tablePath.filename().u8string() + ".tmp-" + tok);
  FileCleanup tmpGuard;
  tmpGuard.files = {recTmp, tabTmp};

  ProxySequence target = makeSequence(m, 0), source = makeSequence(m, 1);
  ProgressPrinter progress;
  CandidateEngineOptions eo;
  eo.renderSpoolDirectory = renderSpoolGuard.dir;
  eo.cancelRequested = [] { return cancelFlag().load(); };
  eo.progress = [&](const char* s, std::uint64_t d, std::uint64_t t) { progress(s, d, t); };
  eo.loadSourceNative = [&](std::size_t j, NativeFrameBuffer& out) { loadSourceNativeVerified(m, j, out); };
  eo.getWinnerLuma = [&](std::size_t j, float* luma) {
    if (j >= nt || !rec.frames[j].hasWinnerFile) return false;
    const std::size_t bytes = static_cast<std::size_t>(rec.frames[j].winnerBytes);
    const fs::path winnerFile = resolveInside(candDir, rec.frames[j].winnerRel);
    {  // one owned OS handle, read straight into the engine's destination span (record load already checked type and length)
      OsFile f;
      if (f.openRead(winnerFile) != OsOpen::Ok) throw std::runtime_error("cannot read winner plane: " + winnerFile.u8string());
      if (f.readExact(luma, bytes) != OsXfer::Ok) throw std::runtime_error("cannot read winner plane (truncated): " + winnerFile.u8string());
      if (!f.close()) throw std::runtime_error("cannot read winner plane: " + winnerFile.u8string());
    }
    Sha256 s;
    s.update(luma, bytes);
    if (s.finish() != rec.frames[j].winnerSha) throw std::runtime_error("stored hash mismatch for winner plane " + winnerFile.u8string());
    return true;
  };
  // Pass-1 evidence is read on demand from the parsed record (the single authoritative copy); no engine-side vector exists.
  eo.getPass1Evidence = [&](std::size_t j, Pass1FrameEvidence& out) {
    if (j >= nt) return false;
    out = Pass1FrameEvidence{rec.frames[j].pass1Complete, rec.frames[j].hasWinnerFile, rec.frames[j].winnerSha};
    return true;
  };
  CandidateEngine engine(target, source, rec.corr, eo);
  Digest resSha{}, tableSha{};
  TemporalStatusCounts cnt;
  std::uint64_t rows = 0, naRows = 0;
  {
    ResidualRecordWriter rw(recTmp, rec);
    ProvisionalTableWriter tw(tabTmp, rec);
    std::string message;
    const auto status = runTemporalPass(engine, nt, [&](const FrameCandidateResult& r) {
      const CandidateFrameRecord& f = rec.frames[r.targetIndex];
      if (r.noOptions != f.noOptions || r.options.size() != f.options.size())
        throw CliError(3, "re-derived options differ from the candidate record at frame " + std::to_string(r.targetIndex) + "; re-run `candidates`");
      std::vector<ResidualOptionRow> out(r.options.size());
      for (std::size_t o = 0; o < r.options.size(); ++o) {
        if (!sameStructure(r.options[o], f.options[o]))
          throw CliError(3, "re-derived option " + std::to_string(o) + " differs from the candidate record at frame " + std::to_string(r.targetIndex));
        if (!sameEvidence(r.options[o], f.options[o]))
          throw CliError(3, "re-derived field/luma evidence of option " + std::to_string(o) + " differs from the candidate record at frame " + std::to_string(r.targetIndex) + "; re-run `candidates`");
        ResidualOptionRow& x = out[o];
        x.order = static_cast<std::uint32_t>(o);
        x.spatialValid = f.options[o].spatialValid;
        x.spatial = f.options[o].spatial;
        fillTemporalRow(r.options[o], x);
        x.winner = static_cast<int>(o) == f.provisionalWinner;
      }
      rw.addFrame(r.targetIndex, out);
      if (f.provisionalWinner >= 0) {
        const TargetDecision& d = rec.corr.decisions[r.targetIndex];
        const ShotSpan sh = rec.corr.targetShots[d.targetShot];
        const std::size_t w = static_cast<std::size_t>(f.provisionalWinner);
        bool fbDonor = false, priorDonor = false;  // provenance of donor_a in the Target's ordered donor list
        if (f.options[w].kind != OptionKind::DoubleWarp)
          for (const DonorCandidate& c : d.donors)
            if (c.sourceIndex == f.options[w].donor[0]) {
              fbDonor = c.origin == DonorOrigin::NearestExposureFallback;
              priorDonor = c.isPriorMatch;
            }
        if (out[w].mStatus == TemporalReduction::Status::Invalid)
          throw CliError(3, "provisional winner of frame " + std::to_string(r.targetIndex) +
                                " has a missing, stale or non-finite required temporal measurement; no calibration-ready table is published");
        tw.addWinner(r.targetIndex, d.targetFrame, d.targetShot, sh.end - sh.begin, f.options[w], out[w], fbDonor, priorDonor);
        ++rows;
        if (out[w].mStatus == TemporalReduction::Status::NotApplicable) ++naRows;
      }
    }, &message);
    if (status == FrameCandidateResult::Status::Cancelled) throw Cancelled{};
    if (status != FrameCandidateResult::Status::Ok) fail(rcForMessage(message), "residual measurement failed: " + message);
    throwIfCancelled();
    resSha = rw.finish();
    tableSha = tw.finish(resSha);  // refuses when the four status counts do not sum to the rows
    cnt = tw.statusCounts();
  }
  removeRenderSpool(renderSpoolGuard);
  throwIfCancelled();
  fs::rename(recTmp, recFinal, ec);
  if (ec) fail(4, "cannot publish the residual record: " + ec.message());
  fs::rename(tabTmp, tablePath, ec);
  if (ec) fail(4, "cannot publish the table (residual record already published): " + ec.message());
  tmpGuard.files.clear();
  std::printf("residuals complete\nresidual_record: %s\nresidual_record_sha256: %s\ntable: %s\ntable_sha256: %s\nrows: %llu\ntemporal_not_applicable_rows: %llu\ntemporal_status_both: %llu\ntemporal_status_prev_only: %llu\ntemporal_status_next_only: %llu\ntemporal_status_not_applicable: %llu\n",
              recFinal.u8string().c_str(), toHex(resSha).c_str(), tablePath.u8string().c_str(), toHex(tableSha).c_str(),
              static_cast<unsigned long long>(rows), static_cast<unsigned long long>(naRows),
              static_cast<unsigned long long>(cnt.both), static_cast<unsigned long long>(cnt.prevOnly),
              static_cast<unsigned long long>(cnt.nextOnly), static_cast<unsigned long long>(cnt.notApplicable));
  return 0;
}

// ------------------------------------------------- import_environment v1 consumer (C1)

bool isLowerHex64(const std::string& t) {
  if (t.size() != 64) return false;
  for (char c : t)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

const Json& envField(const Json& o, const char* key, Json::Type type, const char* where) {
  if (o.type() != Json::Type::Object) fail(3, std::string("environment.json ") + where + " must be an object");
  const Json* v = o.find(key);
  if (v == nullptr) fail(3, std::string("environment.json is missing ") + where + "." + key);
  if (v->type() != type) fail(3, std::string("environment.json ") + where + "." + key + " has the wrong type");
  return *v;
}
const std::string& envStr(const Json& o, const char* key, const char* where) {
  const std::string& v = envField(o, key, Json::Type::String, where).asString();
  if (v.empty()) fail(3, std::string("environment.json ") + where + "." + key + " is empty");
  return v;
}
const std::string& envHex(const Json& o, const char* key, const char* where) {
  const std::string& v = envField(o, key, Json::Type::String, where).asString();
  if (!isLowerHex64(v)) fail(3, std::string("environment.json ") + where + "." + key + " is not a lower-case 64-hex SHA-256");
  return v;
}

// Fixed form YYYY-MM-DDTHH:MM:SSZ with valid calendar ranges.
bool validUtcStamp(const std::string& t) {
  if (t.size() != 20 || t[4] != '-' || t[7] != '-' || t[10] != 'T' || t[13] != ':' || t[16] != ':' || t[19] != 'Z') return false;
  auto num = [&](std::size_t at, std::size_t n, int& out) {
    out = 0;
    for (std::size_t i = at; i < at + n; ++i) {
      if (t[i] < '0' || t[i] > '9') return false;
      out = out * 10 + (t[i] - '0');
    }
    return true;
  };
  int Y, M, D, h, m, sec;
  if (!num(0, 4, Y) || !num(5, 2, M) || !num(8, 2, D) || !num(11, 2, h) || !num(14, 2, m) || !num(17, 2, sec)) return false;
  static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (M < 1 || M > 12 || D < 1) return false;
  const bool leap = (Y % 4 == 0 && Y % 100 != 0) || Y % 400 == 0;
  if (D > dim[M - 1] + (M == 2 && leap ? 1 : 0)) return false;
  return h <= 23 && m <= 59 && sec <= 59;
}

void validateEnvTool(const Json& t, const char* name, const char* where) {
  if (envStr(t, "name", where) != name) fail(3, std::string("environment.json ") + where + ".name is not " + name);
  envStr(t, "path", where);
  envStr(t, "version", where);
  envHex(t, "sha256", where);
}

// Full import_environment v1 check (no third file, no recorded path is reopened). `bindings` receives the two required
// sequence digests; the running CLI binary/build/OpenCV identities must equal the producer record.
void validateImportEnvironment(const Json& j, std::map<std::string, std::string>& bindings) {
  if (j.type() != Json::Type::Object) fail(3, "environment.json must be a JSON object");
  if (envStr(j, "schema", "environment") != kEnvSchema) fail(3, "environment.json is not an import_environment record");
  if (envField(j, "version", Json::Type::Int, "environment").asInt() != 1) fail(3, "environment.json version is not 1");
  const std::string& gen = envStr(j, "generation", "environment");
  if (gen.size() != 20 || gen.compare(0, 4, "gen-") != 0) fail(3, "environment.json generation is malformed");
  for (std::size_t i = 4; i < gen.size(); ++i)
    if (!((gen[i] >= '0' && gen[i] <= '9') || (gen[i] >= 'a' && gen[i] <= 'f'))) fail(3, "environment.json generation is malformed");

  const Json& producer = envField(j, "producer", Json::Type::Object, "environment");
  validateEnvTool(producer, kToolName, "producer");
  const Json& tools = envField(j, "tools", Json::Type::Object, "environment");
  validateEnvTool(envField(tools, "ffmpeg", Json::Type::Object, "tools"), "ffmpeg", "tools.ffmpeg");
  validateEnvTool(envField(tools, "ffprobe", Json::Type::Object, "tools"), "ffprobe", "tools.ffprobe");

  const Json& build = envField(j, "build", Json::Type::Object, "environment");
  envStr(build, "configuration", "build");
  const Json& comp = envField(build, "compiler", Json::Type::Object, "build");
  envStr(comp, "id", "build.compiler");
  envStr(comp, "version", "build.compiler");
  envStr(build, "opencv_version", "build");
  envHex(build, "producer_sha256", "build");

  const Json& os = envField(j, "os", Json::Type::Object, "environment");
  envStr(os, "family", "os");
  envStr(os, "release", "os");
  envStr(os, "architecture", "os");
  for (const char* k : {"nuke", "gpu_driver"}) {
    const Json& n = envField(j, k, Json::Type::Object, "environment");
    if (envStr(n, "status", k) != "not_used") fail(3, std::string("environment.json ") + k + ".status must be not_used");
    envStr(n, "reason", k);
  }
  const Json& inputs = envField(j, "inputs", Json::Type::Object, "environment");
  for (const char* r : {"target", "source"}) {
    const Json& e = envField(inputs, r, Json::Type::Object, "inputs");
    envStr(e, "path", r);
    envHex(e, "sha256", r);
  }
  const Json& rm = envField(j, "raw_manifest", Json::Type::Object, "environment");
  envStr(rm, "file", "raw_manifest");
  envStr(rm, "generation_path", "raw_manifest");
  envHex(j, "raw_manifest_sha256", "environment");
  const std::string& tseq = envHex(j, "target_sequence_sha256", "environment");
  const std::string& sseq = envHex(j, "source_sequence_sha256", "environment");
  const std::string& t0 = envStr(j, "import_started_utc", "environment");
  const std::string& t1 = envStr(j, "import_finished_utc", "environment");
  if (!validUtcStamp(t0) || !validUtcStamp(t1)) fail(3, "environment.json timestamps are not valid RFC3339 UTC (YYYY-MM-DDTHH:MM:SSZ)");
  if (t1 < t0) fail(3, "environment.json import_finished_utc precedes import_started_utc");

  // Directly comparable identities of the running CLI (the recorded movie/tool paths are never reopened).
  const std::string runSha = toHex(hashFile(runningExecutablePath()));
  if (envStr(producer, "version", "producer") != kToolVersion) fail(3, "environment producer version differs from the running CLI");
  if (envHex(producer, "sha256", "producer") != runSha) fail(3, "environment producer executable differs from the running CLI binary");
  if (envHex(build, "producer_sha256", "build") != runSha) fail(3, "environment build record is not keyed to the running CLI binary");
  const Json expect = buildRecord(Digest{});  // configuration, compiler, OpenCV come from this build
  if (envStr(build, "configuration", "build") != expect.at("configuration").asString() ||
      envStr(comp, "id", "build.compiler") != expect.at("compiler").at("id").asString() ||
      envStr(comp, "version", "build.compiler") != expect.at("compiler").at("version").asString() ||
      envStr(build, "opencv_version", "build") != expect.at("opencv_version").asString())
    fail(3, "environment build/compiler/OpenCV identity differs from the running CLI");
  bindings["target_sequence_sha256"] = tseq;
  bindings["source_sequence_sha256"] = sseq;
}

int cmdCalibrate(const std::vector<std::string>& args) {
  ArgMap a = parseArgsRc(args, {{"--residuals", 1}, {"--environment", 1}, {"--out", 1}});
  std::error_code ec;
  const fs::path resPath = fs::absolute(P(a["--residuals"][0]));
  const fs::path envPath = fs::absolute(P(a["--environment"][0]));
  const fs::path outPath = fs::absolute(P(a["--out"][0]));
  if (outPath.filename().empty() || fs::is_directory(outPath, ec)) fail(2, "--out must name a file");
  if (fs::equivalent(outPath, resPath, ec) || fs::equivalent(outPath, envPath, ec)) fail(2, "--out must not be an input file");
  const std::string tableText = readTextOrFail(resPath, "--residuals");
  const std::string envText = readTextOrFail(envPath, "--environment");
  CalibrationEnvironment env;
  env.sha = sha256Text(envText);  // exact bytes, kept in the bundle provenance
  try {
    const Json j = Json::parse(envText);  // strict: duplicate keys and malformed JSON throw
    validateImportEnvironment(j, env.bindings);
  } catch (const CliError&) {
    throw;
  } catch (const std::exception& e) {
    fail(3, std::string("environment.json rejected: ") + e.what());
  }
  CalibrationBundle bundle;
  std::string message;
  const CalibrationStatus st = calibrateProvisionalTable(tableText, env, bundle, message);
  if (st == CalibrationStatus::InvalidInput) fail(3, "residual table rejected: " + message);
  if (st == CalibrationStatus::Blocked) fail(5, message);
  const std::string text = calibrationBundleJson(bundle);
  fs::create_directories(outPath.parent_path(), ec);
  if (ec) fail(4, "cannot create the --out directory");
  const fs::path tmp = outPath.parent_path() / (outPath.filename().u8string() + ".tmp-" + uniqueToken());
  FileCleanup guard;
  guard.files.push_back(tmp);
  try {
    writeTextFile(tmp, text);
  } catch (const std::exception& e) {
    fail(4, std::string("cannot write the bundle: ") + e.what());
  }
  throwIfCancelled();  // last cancellation point; a preexisting bundle is untouched until the rename
  fs::rename(tmp, outPath, ec);
  if (ec) fail(4, "cannot publish the calibration bundle: " + ec.message());
  guard.files.clear();
  std::printf("calibration complete\nbundle: %s\nbundle_sha256: %s\nspatial_comparisons: %llu\ntemporal_comparisons: %llu\n",
              outPath.u8string().c_str(), toHex(sha256Text(text)).c_str(), static_cast<unsigned long long>(bundle.spatial.count),
              static_cast<unsigned long long>(bundle.temporal.count));
  return 0;
}

bool validDumpToken(const std::string& t) {
  bool ok = t.size() == 21 && t.compare(0, 5, "dump-") == 0;
  for (std::size_t i = 5; ok && i < t.size(); ++i) ok = (t[i] >= '0' && t[i] <= '9') || (t[i] >= 'a' && t[i] <= 'f');
  return ok;
}

bool isPlainDirectory(const fs::path& p) {
  std::error_code ec;
  const fs::file_status st = fs::symlink_status(p, ec);
  return !ec && st.type() == fs::file_type::directory;  // symlinks/junctions/reparse points are not plain
}

// Ownership proof for a previous dump: the existing index must be a regular file with the proxy_dump schema, version 1,
// a valid dump-<16 hex> token, and EVERY recorded plane must be exactly the path this tool writes for that role, frame
// ordinal, grid and plane kind, rooted in that one generation. The directories up to the planes must be plain
// (non-symlink) directories. Anything else (foreign, malformed, hand-made) yields nullopt: nothing is deleted.
std::optional<std::string> findOwnedPreviousDump(const fs::path& indexPath, const fs::path& outDir) {
  try {
    std::error_code ec;
    const fs::file_status ist = fs::symlink_status(indexPath, ec);
    if (ec || ist.type() != fs::file_type::regular) return std::nullopt;
    const Json old = Json::parse(readTextFile(indexPath));
    if (old.at("schema").asString() != "shiftloom.motion_alignment.proxy_dump" || old.at("version").asInt() != 1) return std::nullopt;
    const std::string token = old.at("generation").asString();
    if (!validDumpToken(token)) return std::nullopt;
    const char* roleNames[2] = {"target", "source"};
    const char* levelKey[2] = {"q", "f"};
    const int levelW[2] = {kProxyWidth, kFineWidth}, levelH[2] = {kProxyHeight, kFineHeight};
    const Json& roles = old.at("roles");
    for (int r = 0; r < 2; ++r) {
      const Json& frames = roles.at(roleNames[r]).at("frames");
      if (frames.size() == 0) return std::nullopt;
      for (std::size_t k = 0; k < frames.size(); ++k) {
        const Json& f = frames.items()[k];
        if (f.at("ordinal").asInt() != static_cast<std::int64_t>(k)) return std::nullopt;
        for (int lv = 0; lv < 2; ++lv) {
          const Json& lj = f.at(levelKey[lv]);
          if (lj.at("width").asInt() != levelW[lv] || lj.at("height").asInt() != levelH[lv]) return std::nullopt;
          for (int pk = 0; pk < 2; ++pk) {
            char name[48];
            std::snprintf(name, sizeof name, "frame-%06zu.%s", k, pk == 0 ? "y8" : "yf32");
            const std::string want = token + "/proxy/" + roleNames[r] + "/" + levelKey[lv] + "/" + name;
            if (lj.at(pk == 0 ? "y8" : "yf32").at("path").asString() != want) return std::nullopt;
          }
        }
      }
    }
    const fs::path dir = outDir / token;
    if (!isPlainDirectory(dir) || !isPlainDirectory(dir / "proxy")) return std::nullopt;
    for (int r = 0; r < 2; ++r) {
      if (!isPlainDirectory(dir / "proxy" / roleNames[r])) return std::nullopt;
      for (int lv = 0; lv < 2; ++lv)
        if (!isPlainDirectory(dir / "proxy" / roleNames[r] / levelKey[lv])) return std::nullopt;
    }
    return token;
  } catch (...) {
    return std::nullopt;
  }
}

// P-1 diagnostic (R6 8.5, parity-protocol C11): byte-exact copies of the stored Q/F Y8 and Yf32 proxy planes.
// Layout: <out-dir>/dump-proxy.json (index + headers, the single commit point) and <out-dir>/dump-<token>/proxy/
// <role>/<q|f>/frame-<ordinal:6>.{y8,yf32} (pure payload bytes; no header, no identity inside the pixel data).
int cmdDumpProxy(const std::vector<std::string>& args) {
  ArgMap a = parseArgsRc(args, {{"--manifest", 1}, {"--out-dir", 1}});
  if (!littleEndianHost()) fail(1, "big-endian hosts are not supported");
  std::error_code ec;
  const fs::path manifestPath = fs::absolute(P(a["--manifest"][0]));
  const fs::path outDir = fs::absolute(P(a["--out-dir"][0]));
  LoadedManifest m;
  loadManifest(manifestPath, m);
  const char* levelKey[2] = {"q", "f"};
  const int levelW[2] = {kProxyWidth, kFineWidth}, levelH[2] = {kProxyHeight, kFineHeight};
  std::uint64_t need = 0;
  for (int r = 0; r < 2; ++r)
    for (int lv = 0; lv < 2; ++lv) {
      const std::uint64_t per = checkedMul(proxyGridPixels(lv == 0 ? ProxyGrid::Q : ProxyGrid::F), 5);  // y8 (1) + yf32 (4)
      need = checkedAdd(need, checkedMul(m.role[r].meta.size(), per));
    }
  fs::create_directories(outDir, ec);
  if (ec) fail(4, "cannot create --out-dir: " + outDir.u8string());
  {
    const std::uint64_t avail = fs::space(outDir, ec).available;
    if (ec) fail(4, "cannot determine free space for --out-dir");
    if (avail < need) fail(4, "insufficient disk space: need " + std::to_string(need) + " bytes, have " + std::to_string(avail));
  }
  const fs::path indexPath = outDir / "dump-proxy.json";
  if (fs::is_directory(indexPath, ec)) fail(2, "dump-proxy.json in --out-dir is a directory");
  // Inputs that must never be overwritten or deleted: the manifest and every file it references.
  std::vector<fs::path> protectedFiles;
  protectedFiles.push_back(fs::weakly_canonical(manifestPath, ec));
  for (int r = 0; r < 2; ++r) {
    const LoadedRole& lr = m.role[r];
    for (const fs::path& np : lr.nativePath) protectedFiles.push_back(fs::weakly_canonical(np, ec));
    for (int lv = 0; lv < 2; ++lv) {
      for (const PlaneRef& pr : lr.y8[lv]) protectedFiles.push_back(fs::weakly_canonical(pr.path, ec));
      for (const PlaneRef& pr : lr.yf[lv]) protectedFiles.push_back(fs::weakly_canonical(pr.path, ec));
    }
  }
  {
    const fs::path idxCanon = fs::weakly_canonical(indexPath, ec);
    for (const fs::path& pf : protectedFiles)
      if (pf == idxCanon) fail(2, "dump-proxy.json in --out-dir would overwrite an input of --manifest (manifest or a referenced file)");
    std::error_code e1;
    if (fs::exists(indexPath, e1) && fs::equivalent(indexPath, manifestPath, e1) && !e1)
      fail(2, "dump-proxy.json in --out-dir is the same file as --manifest");
  }
  // Read-only ownership proof; a failed run leaves the old index and directory untouched.
  const std::optional<std::string> prevGen = findOwnedPreviousDump(indexPath, outDir);
  const std::string gen = "dump-" + uniqueToken();
  const fs::path stage = outDir / (".stage-" + gen);
  if (!fs::create_directory(stage, ec) || ec) fail(4, "cannot create staging directory (already exists?): " + stage.u8string());
  DirCleanup stageGuard{stage};
  const fs::path indexTmp = outDir / ("dump-proxy.json.tmp-" + gen);
  FileCleanup tmpGuard;
  tmpGuard.files.push_back(indexTmp);

  Json root = Json::object();
  root.set("schema", Json::string("shiftloom.motion_alignment.proxy_dump"));
  root.set("version", Json::integer(1));
  root.set("generation", Json::string(gen));
  root.set("purpose", Json::string("P-1 / C11 localisation: stored proxy planes copied byte-for-byte; no conversion, resampling or flip"));
  root.set("layout", Json::string("payload files are raw planes: row-major, one channel, rows bottom-to-top (row 0 = lowest host y), no header; "
                                  "y8 = uint8, yf32 = IEEE-754 binary32 little-endian (bytes preserved incl. non-finites and signed zero)"));
  Json roles = Json::object();
  std::vector<char> buf;
  std::uint64_t planes = 0;
  const char* roleNames[2] = {"target", "source"};
  for (int r = 0; r < 2; ++r) {
    const LoadedRole& lr = m.role[r];
    Json rj = Json::object();
    rj.set("first_frame", Json::integer(m.identity[r].firstFrame));
    rj.set("sequence_sha256", dig(m.identity[r].sequence));
    Json frames = Json::array();
    for (std::size_t k = 0; k < lr.meta.size(); ++k) {
      Json f = Json::object();
      f.set("ordinal", Json::integer(static_cast<std::int64_t>(k)));
      f.set("host_frame", Json::integer(lr.meta[k].frame));
      f.set("view", Json::string(lr.meta[k].view));
      f.set("identity_sha256", dig(m.identity[r].frameIdentity[k]));
      for (int lv = 0; lv < 2; ++lv) {
        Json lj = Json::object();
        lj.set("width", Json::integer(levelW[lv]));
        lj.set("height", Json::integer(levelH[lv]));
        lj.set("non_finite", Json::boolean(lr.levelNonFinite[lv][k] != 0));
        for (int pk = 0; pk < 2; ++pk) {  // 0 = y8, 1 = yf32
          throwIfCancelled();
          const PlaneRef& pr = pk == 0 ? lr.y8[lv][k] : lr.yf[lv][k];
          buf.resize(static_cast<std::size_t>(pr.bytes));
          {
            std::ifstream in(pr.path, std::ios::binary);
            if (!in) fail(4, "cannot read proxy plane: " + pr.path.u8string());
            in.read(buf.data(), static_cast<std::streamsize>(pr.bytes));
            if (!in || static_cast<std::uint64_t>(in.gcount()) != pr.bytes) fail(4, "cannot read proxy plane (truncated): " + pr.path.u8string());
            char extra;
            if (in.read(&extra, 1) || in.gcount() != 0) fail(3, "proxy plane is longer than its manifest size: " + pr.path.u8string());
          }
          Sha256 s;
          s.update(buf.data(), buf.size());
          if (s.finish() != pr.sha) fail(3, "stored hash mismatch for proxy plane " + pr.path.u8string());
          char name[48];
          std::snprintf(name, sizeof name, "frame-%06zu.%s", k, pk == 0 ? "y8" : "yf32");
          const std::string rel = std::string("proxy/") + roleNames[r] + "/" + levelKey[lv] + "/" + name;
          const fs::path dest = stage / P(rel);
          fs::create_directories(dest.parent_path(), ec);
          if (ec) fail(4, "cannot create the staging subdirectory");
          std::ofstream out(dest, std::ios::binary | std::ios::trunc);
          if (!out) fail(4, "cannot create " + dest.u8string());
          out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
          out.flush();
          if (!out) fail(4, "write failed (disk full?): " + dest.u8string());
          out.close();
          if (fs::file_size(dest, ec) != pr.bytes || ec) fail(4, "written plane has the wrong size: " + dest.u8string());
          Json pj = Json::object();
          pj.set("path", Json::string(gen + "/" + rel));
          pj.set("dtype", Json::string(pk == 0 ? "uint8" : "float32"));
          pj.set("byte_order", Json::string(pk == 0 ? "not_applicable" : "little"));
          pj.set("bytes", Json::integer(static_cast<std::int64_t>(pr.bytes)));
          pj.set("sha256", dig(pr.sha));
          lj.set(pk == 0 ? "y8" : "yf32", pj);
          ++planes;
        }
        f.set(levelKey[lv], lj);
      }
      frames.push(f);
    }
    rj.set("frames", frames);
    roles.set(roleNames[r], rj);
  }
  root.set("roles", roles);
  writeTextFile(indexTmp, root.dump(2) + "\n");
  throwIfCancelled();  // last cancellation point before publication
  fs::rename(stage, outDir / gen, ec);  // generation directory first; the index rename is the single commit point
  if (ec) fail(4, "cannot publish the dump directory: " + ec.message());
  stageGuard.dir.clear();
  fs::rename(indexTmp, indexPath, ec);
  if (ec) {
    std::error_code e2;
    fs::remove_all(outDir / gen, e2);
    fail(4, "cannot publish dump-proxy.json: " + ec.message());
  }
  tmpGuard.files.clear();
  if (prevGen && *prevGen != gen) {
    // Index and new generation are committed: retire only the ownership-proven previous dump.
    const fs::path prev = outDir / *prevGen;
    std::error_code e2;
    const fs::path prevCanon = fs::weakly_canonical(prev, e2);
    const fs::path newCanon = fs::weakly_canonical(outDir / gen, e2);
    std::string keep;
    if (e2) keep = "cannot resolve";
    else if (prevCanon == newCanon || isInside(newCanon, prevCanon)) keep = "overlaps the new generation";
    else if (!isPlainDirectory(prev)) keep = "no longer a plain directory";
    else
      for (const fs::path& pf : protectedFiles)
        if (isInside(pf, prevCanon)) { keep = "contains an input or referenced file: " + pf.u8string(); break; }
    if (!keep.empty()) {
      std::fprintf(stderr, "warning: dump committed; previous dump directory kept (%s): %s\n", keep.c_str(), prev.u8string().c_str());
    } else {
      std::error_code e3;
      fs::remove_all(prev, e3);  // does not follow symlinks
      if (e3) std::fprintf(stderr, "warning: dump committed; previous dump directory could not be fully removed (%s); remaining: %s\n", e3.message().c_str(), prev.u8string().c_str());
    }
  }
  std::printf("dump-proxy complete\nindex: %s\ndirectory: %s\nplanes: %llu\n", indexPath.u8string().c_str(), gen.c_str(),
              static_cast<unsigned long long>(planes));
  return 0;
}


// ---------------------------------------------------------------------------------------------------------------
// fast-solve (fast-host-r3 T2): FFmpeg 640x360 area-scaled top-down gray planes of both movies -> shared fast solver.
// Isolated from every legacy command: it never runs initializeProxyBackend and uses only the fixed fast OpenCV policy.

constexpr std::size_t kFastPlaneBytes = static_cast<std::size_t>(kProxyWidth) * kProxyHeight;

struct FastDecoded {
  std::vector<std::uint8_t> q;
  std::size_t frames = 0;
  double seconds = 0.0;
};

// Both children are fully read and reaped before this returns (no process outlives the call). Exact 230,400-byte frame
// reads; a partial frame, a non-zero exit or zero frames is an error.
FastDecoded decodeGray(const fs::path& ffmpeg, const std::string& movie, const char* role) {
  const auto t0 = std::chrono::steady_clock::now();
  FastDecoded d;
  Child c(ffmpeg, {"-v", "error", "-i", movie, "-map", "0:v:0", "-an", "-vf", "scale=640:360:flags=area,format=gray", "-fps_mode",
                   "passthrough", "-f", "rawvideo", "-"});
  for (;;) {
    throwIfCancelled();
    const std::size_t old = d.q.size();
    d.q.resize(old + kFastPlaneBytes);
    std::size_t got = 0;
    while (got < kFastPlaneBytes) {
      throwIfCancelled();
      const std::size_t r = c.read(d.q.data() + old + got, kFastPlaneBytes - got);
      if (r == 0) break;
      got += r;
    }
    if (got == 0) {
      d.q.resize(old);
      break;
    }
    if (got < kFastPlaneBytes) die(std::string("decoder output truncated inside frame ") + std::to_string(d.frames) + " (" + role + ")");
    ++d.frames;
  }
  const int rc = c.wait();
  if (rc != 0) die(std::string("ffmpeg exited with status ") + std::to_string(rc) + " (" + role + ")");
  if (d.frames == 0) die(std::string("ffmpeg produced no frames (") + role + ")");
  d.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  return d;
}

std::vector<FrameMeta> fastFrameMetas(const char* role, std::size_t n) {
  std::vector<FrameMeta> v(n);
  for (std::size_t i = 0; i < n; ++i) {
    FrameMeta& m = v[i];
    m.role = role;
    m.frame = static_cast<std::int64_t>(i);
    m.rangeFirst = 0;
    m.rangeLast = static_cast<std::int64_t>(n) - 1;
    m.view = "main";
    m.proxy[0] = {1, 1};
    m.proxy[1] = {1, 1};
    m.format[2] = m.bbox[2] = kProxyWidth;
    m.format[3] = m.bbox[3] = kProxyHeight;
    m.channels = "Y";
  }
  return v;
}

Json u64(std::uint64_t v) { return Json::integer(static_cast<std::int64_t>(v)); }

int cmdFastSolve(const std::vector<std::string>& args) {
  ArgMap a;
  try {
    a = parseArgs(args, {{"--ffmpeg", 1}, {"--target", 1}, {"--source", 1}, {"--out", 1}, {"--opencv-lib-dir", 1}}, {}, {"--opencv-lib-dir"});
  } catch (const std::exception& e) {
    fail(2, e.what());
  }
  if (!littleEndianHost()) fail(1, "big-endian hosts are not supported");
  const fs::path ffmpeg = requireFile(a["--ffmpeg"][0], "--ffmpeg");
  const std::string targetPath = requireFile(a["--target"][0], "--target").u8string();
  const std::string sourcePath = requireFile(a["--source"][0], "--source").u8string();
  const fs::path out = fs::absolute(P(a["--out"][0]));
  FastPolicyRequest req;
  if (a.count("--opencv-lib-dir")) req.expectedLibraryDir = a["--opencv-lib-dir"][0];
  FastPolicyIdentity pol;
  std::string perr;
  if (!initializeFastPolicy(req, pol, perr)) fail(5, "fast computation policy refused (no OpenCV setting was changed): " + perr);

  // Q ingestion (reported separately from the solve clock). Both decoders are reaped before the solve starts.
  FastDecoded dt = decodeGray(ffmpeg, targetPath, "target");
  FastDecoded ds = decodeGray(ffmpeg, sourcePath, "source");

  FastRoleInput ti, si;
  ti.frames = fastFrameMetas("target", dt.frames);
  si.frames = fastFrameMetas("source", ds.frames);
  ti.q = dt.q.data();
  si.q = ds.q.data();
  ti.analysisIdentity = "ffmpeg-gray-area-640x360-top-down";
  si.analysisIdentity = "ffmpeg-gray-area-640x360-top-down";
  FastSolveOptions opt;
  opt.cancelRequested = [] { return cancelFlag().load(); };
  FastSolveResult r = fastSolve(ti, si, opt);
  if (r.status != FastSolveResult::Status::Ok) {
    switch (r.status) {
      case FastSolveResult::Status::Cancelled: throw Cancelled{};
      case FastSolveResult::Status::Refused: fail(3, "refused (prior result preserved): " + r.message);
      case FastSolveResult::Status::InvalidInput: fail(2, r.message);
      default: fail(1, r.message);
    }
  }

  Json j = Json::object();
  j.set("format", Json::string("shiftloom.motion_alignment.fast_solve"));
  j.set("version", Json::integer(1));
  j.set("tool", Json::string(kToolName));
  j.set("tool_version", Json::string(kToolVersion));
  j.set("configuration", Json::string(SHIFTLOOM_MA_BUILD_CONFIG));
#if defined(_MSC_VER)
  j.set("compiler", Json::string("MSVC " + std::to_string(_MSC_FULL_VER)));
#else
  j.set("compiler", Json::string(__VERSION__));
#endif
  Json pj = Json::object();
  pj.set("version", Json::string(r.policy.version));
  pj.set("opencv_version", Json::string(r.policy.opencvVersion));
  pj.set("build_fingerprint_sha256", Json::string(r.policy.buildFingerprint));
  pj.set("parallel_framework", Json::string(r.policy.parallelFramework));
  pj.set("lanes", Json::integer(r.policy.lanes));
  pj.set("get_num_threads_at_solve", Json::integer(cv::getNumThreads()));
  pj.set("dis_preset", Json::string(r.policy.disPreset));
  pj.set("dis_spatial_propagation", Json::boolean(r.policy.disSpatialPropagation));
  pj.set("binding", Json::string(r.policy.binding));
  pj.set("binding_source", Json::string(r.policy.bindingSource));
  pj.set("library_dir", Json::string(r.policy.libraryDir));
  pj.set("core", Json::string(r.policy.coreLib));
  pj.set("imgproc", Json::string(r.policy.imgprocLib));
  pj.set("video", Json::string(r.policy.videoLib));
  j.set("policy", pj);
  Json in = Json::object();
  in.set("target", Json::string(targetPath));
  in.set("source", Json::string(sourcePath));
  in.set("decode", Json::string("-v error -i MOVIE -map 0:v:0 -an -vf scale=640:360:flags=area,format=gray -fps_mode passthrough -f rawvideo -"));
  in.set("target_frames", u64(dt.frames));
  in.set("source_frames", u64(ds.frames));
  in.set("plane_bytes", u64(kFastPlaneBytes));
  in.set("analysis_identity", Json::string(ti.analysisIdentity));
  j.set("inputs", in);
  Json ing = Json::object();
  ing.set("target_seconds", Json::number(dt.seconds));
  ing.set("source_seconds", Json::number(ds.seconds));
  ing.set("note", Json::string("Q ingestion (ffmpeg decode, both children reaped) is outside the solve clock"));
  j.set("ingestion", ing);
  Json tm = Json::object();
  tm.set("t0_descriptor_start_to_t1_match_flags_seconds", Json::number(r.times.t0ToT1));
  tm.set("t0_to_t2_total_solve_seconds", Json::number(r.times.t0ToT2));
  tm.set("descriptors_seconds", Json::number(r.times.descriptors));
  tm.set("correlation_seconds", Json::number(r.times.correlation));
  tm.set("matching_and_flags_seconds", Json::number(r.times.matching));
  tm.set("exposure_fit_seconds", Json::number(r.times.exposure));
  tm.set("repair_and_recipes_seconds", Json::number(r.times.repair));
  tm.set("clock", Json::string("std::chrono::steady_clock; t0 immediately before descriptor construction; t1 after match, chain, sweeps and repair flags; t2 after all phase fitting, flagged repair, recipes and selected field digests"));
  j.set("timing", tm);
  const FastCounters& c = r.counters;
  Json cj = Json::object();
  cj.set("target_frames", u64(c.targetFrames));
  cj.set("source_frames", u64(c.sourceFrames));
  cj.set("descriptor_builds", u64(c.descriptorBuilds));
  cj.set("pairs", u64(c.pairs));
  cj.set("score_tiles_32x32", u64(c.tiles));
  cj.set("appearance_tiles_32x32", u64(c.appearanceTiles));
  cj.set("seeds", u64(c.seeds));
  cj.set("anchors", u64(c.anchors));
  cj.set("bidirectional", u64(c.bidirectional));
  cj.set("target_cuts_gt17", u64(c.targetCuts17));
  cj.set("source_cuts_gt17", u64(c.sourceCuts17));
  cj.set("target_cuts_gt20", u64(c.targetCuts20));
  cj.set("source_cuts_gt20", u64(c.sourceCuts20));
  cj.set("flagged", u64(c.flagged));
  cj.set("flagged_unresolved", u64(c.flaggedUnresolved));
  cj.set("flagged_cross_shot", u64(c.flaggedCrossShot));
  cj.set("exposure_fits", u64(c.exposureFits));
  cj.set("dis_evaluations", u64(c.disEvaluations));
  cj.set("options_scored", u64(c.optionsScored));
  cj.set("admitted_peak_bytes", u64(c.admittedPeakBytes));
  Json mj = Json::object();
  mj.set("direct", u64(c.methodDirect));
  mj.set("single_warp", u64(c.methodSingleWarp));
  mj.set("double_warp", u64(c.methodDoubleWarp));
  cj.set("methods", mj);
  j.set("counters", cj);
  Json shots = Json::object();
  for (int role = 0; role < 2; ++role) {
    Json s = Json::array();
    for (const ShotSpan& sp : role == 0 ? r.targetShots : r.sourceShots) {
      Json e = Json::array();
      e.push(Json::integer(sp.begin));
      e.push(Json::integer(sp.end));
      s.push(e);
    }
    shots.set(role == 0 ? "target" : "source", s);
  }
  j.set("shots", shots);
  // Per-index evidence stays in the file: [target, frame, flagged, matchKind(0 none,1 reciprocal,2 bidirectional), match,
  // display, method(0 direct,1 single,2 double), donor0, donor1, blendWeight, margin, matchScore, selectedScore, targetShot,
  // sourceShot, candidates, digest0, digest1].
  j.set("target_row_layout", Json::string("[target,frame,flagged,matchKind,match,display,method,donor0,donor1,blendWeight,margin,matchScore,selectedScore,targetShot,sourceShot,candidates,digest0,digest1]"));
  Json rows = Json::array();
  for (const FastRecipe& f : r.recipes) {
    Json e = Json::array();
    e.push(Json::integer(f.targetIndex));
    e.push(Json::integer(f.targetFrame));
    e.push(Json::integer(f.flagged ? 1 : 0));
    e.push(Json::integer(static_cast<int>(f.matchKind)));
    e.push(Json::integer(f.matchIndex));
    e.push(Json::integer(f.displayDonor));
    e.push(Json::integer(static_cast<int>(f.method)));
    e.push(Json::integer(f.donorIndex[0]));
    e.push(Json::integer(f.donorIndex[1]));
    e.push(Json::number(f.blendWeight));
    e.push(Json::number(static_cast<double>(f.matchMargin)));
    e.push(Json::number(static_cast<double>(f.matchScore)));
    e.push(Json::number(f.selectedScore));
    e.push(Json::integer(f.targetShot));
    e.push(Json::integer(f.sourceShot));
    e.push(Json::integer(f.candidateCount));
    e.push(Json::string(f.method == FastMethod::Direct ? std::string() : toHex(f.fieldDigest[0])));
    e.push(Json::string(f.method == FastMethod::DoubleWarp ? toHex(f.fieldDigest[1]) : std::string()));
    rows.push(e);
  }
  j.set("targets", rows);
  Json ex = Json::array();
  for (double v : r.sourceExposure) ex.push(Json::number(v));
  j.set("source_exposure", ex);
  j.set("recipe_text", Json::string(serializeFastRecipe(r)));
  // One atomic replacement; any earlier failure leaves a previous output untouched.
  throwIfCancelled();
  writeTextFileAtomic(out, j.dump(1));

  std::printf("fast-solve ok\nout: %s\nframes: target %zu source %zu\n", out.u8string().c_str(), dt.frames, ds.frames);
  std::printf("q_ingestion_seconds: target %.3f source %.3f\n", dt.seconds, ds.seconds);
  std::printf("t0_to_t1_match_flags_seconds: %.3f\nt0_to_t2_total_solve_seconds: %.3f\n", r.times.t0ToT1, r.times.t0ToT2);
  std::printf("stages_seconds: descriptors %.3f correlation %.3f matching %.3f exposure %.3f repair %.3f\n", r.times.descriptors, r.times.correlation,
              r.times.matching, r.times.exposure, r.times.repair);
  std::printf("flagged: %llu dis_evaluations: %llu methods: direct %llu single_warp %llu double_warp %llu\n", static_cast<unsigned long long>(c.flagged),
              static_cast<unsigned long long>(c.disEvaluations), static_cast<unsigned long long>(c.methodDirect),
              static_cast<unsigned long long>(c.methodSingleWarp), static_cast<unsigned long long>(c.methodDoubleWarp));
  std::printf("policy: opencv %s backend %s lanes %d binding %s fingerprint %s\n", pol.opencvVersion.c_str(), pol.parallelFramework.c_str(), pol.lanes,
              pol.binding.c_str(), pol.buildFingerprint.c_str());
  return 0;
}

// ------------------------------------------------------------------- two-pass (MA2 reference command, plan r4 D8, T11)

namespace tp = shiftloom::ma::twopass;

// Python's round(value, 4) as repr prints it: shortest form, at most 4 decimals, whole numbers with ".0".
std::string py4(double v) {
  char b[64];
  std::snprintf(b, sizeof b, "%.4f", v);
  std::string s = b;
  if (s.find('.') == std::string::npos) return s;
  while (s.size() > 1 && s.back() == '0') s.pop_back();
  if (s.back() == '.') s.push_back('0');
  return s;
}

double parseDouble(const std::string& s, const char* what) {
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (s.empty() || end != s.c_str() + s.size() || !std::isfinite(v)) fail(2, std::string("invalid number for ") + what + ": " + s);
  return v;
}

int parsePositiveInt(const std::string& s, const char* what) {
  std::int64_t v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size() || v <= 0 || v > 1000000)
    fail(2, std::string("invalid positive integer for ") + what + ": " + s);
  return static_cast<int>(v);
}

// The tool as given, or the first match on PATH (posix_spawn does not search).
fs::path findTool(const std::map<std::string, std::vector<std::string>>& a, const char* opt, const char* name) {
  auto it = a.find(opt);
  if (it != a.end()) return requireFile(it->second[0], opt);
  const char* path = std::getenv("PATH");
  std::string list = path != nullptr ? path : "";
#ifdef _WIN32
  const char sep = ';';
  const std::string file = std::string(name) + ".exe";
#else
  const char sep = ':';
  const std::string file = name;
#endif
  for (std::size_t from = 0; from <= list.size();) {
    std::size_t to = list.find(sep, from);
    if (to == std::string::npos) to = list.size();
    if (to > from) {
      const fs::path cand = P(list.substr(from, to - from)) / file;
      std::error_code ec;
      if (fs::is_regular_file(cand, ec)) return fs::absolute(cand);
    }
    from = to + 1;
  }
  fail(2, std::string(name) + " was not found on PATH; give " + opt + " PATH");
}

struct VideoInfo {
  int width = 0, height = 0, frames = 0;
};

// ma2lib.probe arguments; the frame count from nb_frames, or counted when the file has none.
VideoInfo probeVideo(const fs::path& ffprobe, const fs::path& file) {
  const std::string text = runCapture(ffprobe, {"-v", "error", "-select_streams", "v:0", "-show_entries",
                                                "stream=width,height,nb_frames,r_frame_rate", "-of", "json", file.u8string()});
  Json j = Json::parse(text);
  const Json* streams = j.find("streams");
  if (streams == nullptr || streams->size() != 1) fail(3, "no video stream in " + file.u8string());
  const Json& s = streams->items()[0];
  VideoInfo v;
  v.width = static_cast<int>(s.at("width").asInt());
  v.height = static_cast<int>(s.at("height").asInt());
  if (v.width < 16 || v.height < 16) fail(3, "invalid picture size in " + file.u8string());
  auto number = [](const Json& st, const char* key) -> std::int64_t {
    const Json* f = st.find(key);
    if (f == nullptr || f->type() != Json::Type::String) return 0;
    const std::string t = f->asString();
    std::int64_t n = 0;
    auto r = std::from_chars(t.data(), t.data() + t.size(), n);
    return (t.empty() || r.ec != std::errc() || r.ptr != t.data() + t.size()) ? 0 : n;
  };
  std::int64_t n = number(s, "nb_frames");
  if (n <= 0) {
    const std::string t2 = runCapture(ffprobe, {"-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                                                "stream=nb_read_frames", "-of", "json", file.u8string()});
    Json j2 = Json::parse(t2);
    const Json* s2 = j2.find("streams");
    if (s2 != nullptr && s2->size() == 1) n = number(s2->items()[0], "nb_read_frames");
  }
  if (n <= 0 || n > 10000000) fail(3, "cannot count the frames of " + file.u8string());
  v.frames = static_cast<int>(n);
  return v;
}

// ma2lib.decode arguments (Rec.709 limited range to full range RGB 8 bit), read frame by frame from the pipe.
class Decoder {
public:
  Decoder(const fs::path& ffmpeg, const fs::path& file, int w, int h, int maxFrames)
      : w_(w), h_(h), child_(ffmpeg, args(file, maxFrames)) {}
  cv::Mat next() {
    cv::Mat m(h_, w_, CV_8UC3);
    readExact(child_, m.data, static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_) * 3, "frame");
    return m;
  }
  void finish() {
    std::uint8_t extra;
    if (child_.read(&extra, 1) != 0) die("decoder produced more frames than ffprobe reported");
    const int rc = child_.wait();
    if (rc != 0) die("ffmpeg decode failed with status " + std::to_string(rc));
  }

private:
  static std::vector<std::string> args(const fs::path& file, int maxFrames) {
    std::vector<std::string> a = {"-v", "error", "-threads", "8", "-i", file.u8string(), "-vf",
                                  "scale=in_color_matrix=bt709:in_range=tv:out_range=pc:flags=accurate_rnd+full_chroma_int+bicubic,format=rgb24"};
    if (maxFrames > 0) {
      a.push_back("-frames:v");
      a.push_back(std::to_string(maxFrames));
    }
    for (const char* x : {"-f", "rawvideo", "-pix_fmt", "rgb24", "-"}) a.push_back(x);
    return a;
  }
  int w_, h_;
  Child child_;
};

// ---- poses file: {"size":[H,W],"T":[per plate frame [person..]],"A":[per AI file [person..]]}; a person has "points" (18 x [x,y],
// canvas pixels, index 0 = point 5) and "used" (18 flags). engine/perf/Json.h reads at most a few thousand values per document, so the
// top level is cut by hand and every frame is parsed on its own.

std::size_t skipSpace(const std::string& s, std::size_t i) {
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
  return i;
}

// End of the value that starts at i (exclusive): the position of the next ',' or closing bracket at depth 0.
std::size_t valueEnd(const std::string& s, std::size_t i) {
  int depth = 0;
  bool str = false;
  for (; i < s.size(); ++i) {
    const char c = s[i];
    if (str) {
      if (c == '\\') ++i;
      else if (c == '"') str = false;
    } else if (c == '"') {
      str = true;
    } else if (c == '[' || c == '{') {
      ++depth;
    } else if (c == ']' || c == '}') {
      if (depth == 0) return i;
      --depth;
    } else if (c == ',' && depth == 0) {
      return i;
    }
  }
  return s.size();
}

std::string trimmed(const std::string& s) {
  std::size_t a = skipSpace(s, 0), b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) --b;
  return s.substr(a, b - a);
}

std::map<std::string, std::string> splitObject(const std::string& s) {
  std::map<std::string, std::string> out;
  std::size_t i = skipSpace(s, 0);
  if (i >= s.size() || s[i] != '{') fail(3, "the poses file is not a JSON object");
  ++i;
  for (;;) {
    i = skipSpace(s, i);
    if (i < s.size() && s[i] == ',') {
      i = skipSpace(s, i + 1);
    }
    if (i >= s.size() || s[i] == '}') break;
    if (s[i] != '"') fail(3, "the poses file has a bad key");
    const std::size_t k0 = ++i;
    while (i < s.size() && s[i] != '"') i += s[i] == '\\' ? 2 : 1;
    const std::string key = s.substr(k0, i - k0);
    i = skipSpace(s, i + 1);
    if (i >= s.size() || s[i] != ':') fail(3, "the poses file has a bad key");
    i = skipSpace(s, i + 1);
    const std::size_t e = valueEnd(s, i);
    out[key] = trimmed(s.substr(i, e - i));
    i = e;
  }
  return out;
}

std::vector<std::string> splitArray(const std::string& s) {
  std::vector<std::string> out;
  std::size_t i = skipSpace(s, 0);
  if (i >= s.size() || s[i] != '[') fail(3, "the poses file has a list that is not a JSON array");
  i = skipSpace(s, i + 1);
  while (i < s.size() && s[i] != ']') {
    const std::size_t e = valueEnd(s, i);
    out.push_back(trimmed(s.substr(i, e - i)));
    i = e;
    if (i < s.size() && s[i] == ',') i = skipSpace(s, i + 1);
  }
  return out;
}

perf::TrackedPeople parsePeople(const std::string& text) {
  perf::Json j;
  if (!perf::Json::parse(text, j) || j.type != perf::Json::Type::Array) fail(3, "the poses file has a bad frame entry");
  perf::TrackedPeople people;
  for (const perf::Json& pj : j.items) {
    const perf::Json* pts = pj.get("points");
    const perf::Json* used = pj.get("used");
    if (pts == nullptr || used == nullptr || pts->type != perf::Json::Type::Array || used->type != perf::Json::Type::Array ||
        pts->items.size() != perf::kTrackPoints || used->items.size() != perf::kTrackPoints)
      fail(3, "a person in the poses file needs 18 points and 18 used flags");
    perf::TrackedPerson p;
    bool any = false;
    for (std::size_t k = 0; k < perf::kTrackPoints; ++k) {
      const perf::Json& pt = pts->items[k];
      if (pt.type != perf::Json::Type::Array || pt.items.size() < 2 || pt.items[0].type != perf::Json::Type::Number ||
          pt.items[1].type != perf::Json::Type::Number || used->items[k].type != perf::Json::Type::Bool)
        fail(3, "a point in the poses file is malformed");
      p.x[k] = static_cast<float>(pt.items[0].number);
      p.y[k] = static_cast<float>(pt.items[1].number);
      p.visible[k] = used->items[k].boolean;
      if (!p.visible[k]) continue;
      if (!any) {
        p.x0 = p.x1 = p.x[k];
        p.y0 = p.y1 = p.y[k];
        any = true;
      } else {
        p.x0 = std::min(p.x0, p.x[k]);
        p.x1 = std::max(p.x1, p.x[k]);
        p.y0 = std::min(p.y0, p.y[k]);
        p.y1 = std::max(p.y1, p.y[k]);
      }
    }
    if (any) people.push_back(p);
  }
  return people;
}

void loadPoses(const fs::path& file, int canvasW, int canvasH, int plateRows, int aiFiles, tp::RunInput& in) {
  std::ifstream f(file, std::ios::binary);
  if (!f) fail(4, "cannot open " + file.u8string());
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  const auto top = splitObject(text);
  for (const char* k : {"size", "T", "A"})
    if (top.find(k) == top.end()) fail(3, std::string("the poses file has no \"") + k + "\"");
  perf::Json sz;
  if (!perf::Json::parse(top.at("size"), sz) || sz.type != perf::Json::Type::Array || sz.items.size() != 2 ||
      !sz.items[0].isNumber(canvasH) || !sz.items[1].isNumber(canvasW))
    fail(3, "the poses file size [H,W] does not match --comp");
  const std::vector<std::string> t = splitArray(top.at("T")), a = splitArray(top.at("A"));
  if (static_cast<int>(t.size()) < plateRows) fail(3, "the poses file has fewer plate frames than --rows");
  if (static_cast<int>(a.size()) != aiFiles) fail(3, "the poses file does not have one entry per AI frame");
  for (int i = 0; i < plateRows; ++i) in.platePeople.push_back(parsePeople(t[static_cast<std::size_t>(i)]));
  for (const std::string& e : a) in.aiPeople.push_back(parsePeople(e));
}

const char* actionName(tp::FirstAction a) {
  switch (a) {
    case tp::FirstAction::Keep: return "KEEP";
    case tp::FirstAction::Move: return "MOVE";
    case tp::FirstAction::Slip: return "SLIP";
    case tp::FirstAction::Flag: return "FLAG";
    case tp::FirstAction::BackNew: return "BACK-NEW";
    case tp::FirstAction::BackCut: return "BACK-CUT";
    case tp::FirstAction::NoAiFrame: return "NO-AI-FRAME";
    case tp::FirstAction::Frozen: break;
  }
  return "FROZEN";
}

void writeText(const fs::path& file, const std::string& text) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  if (!out) fail(4, "cannot create " + file.u8string());
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  out.flush();
  if (!out) fail(4, "write failed (disk full?): " + file.u8string());
}

// The directory or one of its parents holds a git repository: results never go there.
bool insideRepo(const fs::path& dir) {
  std::error_code ec;
  fs::path p = fs::weakly_canonical(dir, ec);
  if (ec) p = dir;
  for (; !p.empty(); p = p.parent_path()) {
    if (fs::exists(p / ".git", ec)) return true;
    if (p == p.parent_path()) break;
  }
  return false;
}

const char* partEText(tp::PartEState s) { return s == tp::PartEState::Pass ? "Pass" : s == tp::PartEState::Fail ? "Fail" : "NA"; }

void twoPassUsage() {
  std::fputs(
      "usage:\n"
      "  shiftloom_motion_align two-pass --plate FILE --ai FILE --comp W H --rows N --plate-fps F --ai-fps F --scale PERCENT\n"
      "      --anchor X Y --pos X Y --out DIR --name NAME [--people | --line-up] [--poses FILE] [--live] [--cache-mb N]\n"
      "      [--ffmpeg PATH] [--ffprobe PATH]\n"
      "  Runs the MA2 two-pass timing on two video files and writes NAME_first.csv, NAME_keys.csv, NAME_retimer_time.csv,\n"
      "  NAME_clean_keys.csv and NAME_pass2.txt into DIR (never inside a git repository), and prints the seconds per stage.\n"
      "  --rows N      plate frames used (at most the frames in the file)\n"
      "  --scale/--anchor/--pos  layer transform of the AI video on the comp (plate: identity)\n"
      "  --people      person area for the first pass, line-up only when the mismatch test says so (needs --poses)\n"
      "  --line-up     line up the AI video by body tracking whenever a clear person is found (needs --poses)\n"
      "  --poses FILE  tracked points {\"size\":[H,W],\"T\":[...],\"A\":[...]} in comp pixels\n"
      "  --live        takes the live Difference pictures and prints their count; nothing is written\n"
      "  --cache-mb N  budget of derived pictures in MB (default 8192)\n"
      "  ffmpeg/ffprobe are found on PATH unless given. rc: 0 ok, 2 usage, 3 bad input, 4 I/O, 130 cancelled, 1 other.\n",
      stdout);
}

int cmdTwoPass(const std::vector<std::string>& args) {
  for (const auto& x : args)
    if (x == "--help" || x == "-h") {
      twoPassUsage();
      return 0;
    }
  ArgMap a;
  try {
    a = parseArgs(args,
                  {{"--plate", 1}, {"--ai", 1}, {"--comp", 2}, {"--rows", 1}, {"--plate-fps", 1}, {"--ai-fps", 1}, {"--scale", 1},
                   {"--anchor", 2}, {"--pos", 2}, {"--out", 1}, {"--name", 1}, {"--people", 0}, {"--line-up", 0}, {"--poses", 1},
                   {"--live", 0}, {"--cache-mb", 1}, {"--ffmpeg", 1}, {"--ffprobe", 1}},
                  {}, {"--people", "--line-up", "--poses", "--live", "--cache-mb", "--ffmpeg", "--ffprobe"});
  } catch (const std::exception& e) {
    fail(2, e.what());
  }
  if (!littleEndianHost()) fail(1, "big-endian hosts are not supported");
  const bool people = a.count("--people") != 0, lineUp = a.count("--line-up") != 0, live = a.count("--live") != 0;
  if (people && lineUp) fail(2, "--people and --line-up cannot be used together");
  if ((people || lineUp) && !a.count("--poses")) fail(2, "--people and --line-up need --poses");
  const int W = parsePositiveInt(a["--comp"][0], "--comp W"), H = parsePositiveInt(a["--comp"][1], "--comp H");
  if (W < 16 || H < 16) fail(2, "--comp must be at least 16 x 16");
  const int rows = parsePositiveInt(a["--rows"][0], "--rows");
  const double plateFps = parseDouble(a["--plate-fps"][0], "--plate-fps"), aiFps = parseDouble(a["--ai-fps"][0], "--ai-fps");
  const double scale = parseDouble(a["--scale"][0], "--scale");
  if (!(plateFps > 0) || !(aiFps > 0) || !(scale > 0)) fail(2, "--plate-fps, --ai-fps and --scale must be above zero");
  const double ax = parseDouble(a["--anchor"][0], "--anchor X"), ay = parseDouble(a["--anchor"][1], "--anchor Y");
  const double px = parseDouble(a["--pos"][0], "--pos X"), py = parseDouble(a["--pos"][1], "--pos Y");
  const int cacheMb = a.count("--cache-mb") ? parsePositiveInt(a["--cache-mb"][0], "--cache-mb") : 8192;
  const std::string name = a["--name"][0];
  if (name.empty() || name.find_first_of("/\\") != std::string::npos) fail(2, "--name must be a plain file name prefix");
  const fs::path plateFile = requireFile(a["--plate"][0], "--plate"), aiFile = requireFile(a["--ai"][0], "--ai");
  const fs::path outDir = fs::absolute(P(a["--out"][0]));
  if (insideRepo(outDir)) fail(2, "--out is inside a git repository; results are not written there");
  const fs::path ffmpeg = findTool(a, "--ffmpeg", "ffmpeg"), ffprobe = findTool(a, "--ffprobe", "ffprobe");

  const auto tStart = std::chrono::steady_clock::now();
  auto since = [](std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
  };
  const VideoInfo pi = probeVideo(ffprobe, plateFile), ai = probeVideo(ffprobe, aiFile);
  if (rows > pi.frames) fail(2, "--rows is larger than the " + std::to_string(pi.frames) + " frames of the plate");

  tp::RunInput in;
  in.canvas = cv::Size(W, H);
  in.plateRows = rows;
  in.aiFiles = ai.frames;
  in.filesPerRow = aiFps / plateFps;
  in.rowName = [](int t) { return std::to_string(t); };
  in.lineUp = people ? tp::LineUpMode::People : lineUp ? tp::LineUpMode::Option : tp::LineUpMode::Off;
  if (people || lineUp) loadPoses(requireFile(a["--poses"][0], "--poses"), W, H, rows, ai.frames, in);

  // Layer transform of the AI video. Affine2 is canvas = [a b; c d] p + t with pixel centres at +0.5; Frames::indexMatrix adds
  // 0.5 * (a + b - 1) and 0.5 * (c + d - 1) to t. ma2lib.place_matrix has the index form [s 0 px - s*ax + 0.5*(s-1); ...], so
  // a = d = s, b = c = 0, tx = px - s*ax, ty = py - s*ay. Scale 100 with anchor = position is the identity (pixel exact).
  const double s = scale / 100.0;
  perf::Affine2 aiPlace;
  aiPlace.a = s;
  aiPlace.b = 0;
  aiPlace.c = 0;
  aiPlace.d = s;
  aiPlace.tx = px - s * ax;
  aiPlace.ty = py - s * ay;
  const perf::Affine2 platePlace;
  const perf::ClipPoly noClip;

  const perf::CancelFn cancel = [] { return cancelFlag().load(); };
  tp::RowPool pool(cancel);
  tp::LookSink sink;
  std::atomic<double> fraction{0.0};
  tp::LookHooks hooks;
  hooks.look = &sink;
  hooks.fraction = &fraction;
  std::size_t liveCount = 0;
  if (live)
    pool.setPump([&] {
      tp::LookPicture pic;
      if (sink.take(pic)) ++liveCount;
    });
  tp::Frames frames(W, H, rows, ai.frames, static_cast<std::size_t>(cacheMb) * 1024u * 1024u, pool, cancel);

  tp::RunResult res;
  double secondsDecode = 0;
  try {
    const auto tDecode = std::chrono::steady_clock::now();
    Decoder pd(ffmpeg, plateFile, pi.width, pi.height, rows), ad(ffmpeg, aiFile, ai.width, ai.height, 0);
    for (int i = 0, j = 0; i < rows || j < ai.frames;) {
      if (i < rows) {
        frames.addPlate(i, pd.next(), platePlace, noClip);
        ++i;
      }
      if (j < ai.frames) {
        frames.addAi(j, ad.next(), aiPlace, noClip);
        ++j;
      }
    }
    pd.finish();
    ad.finish();
    secondsDecode = since(tDecode);
    res = tp::run(frames, in, pool, live ? &hooks : nullptr);
  } catch (const perf::Error& e) {
    if (e.status == perf::Status::Cancelled) throw Cancelled{};
    fail(e.status == perf::Status::InvalidInput ? 3 : 1, e.what());
  }
  if (live) {
    tp::LookPicture pic;
    if (sink.take(pic)) ++liveCount;
  }

  // ---- result tables. Nothing is written with --live.
  if (!live) {
    std::error_code ec;
    fs::create_directories(outDir, ec);
    if (ec || !fs::is_directory(outDir)) fail(4, "cannot create " + outDir.u8string());
    const int n = rows;
    std::string first = "t,status,B_file,B_action,B_shift\n", keys = "t,source,decision,ai_file\n",
                curve = "t,ai_time,has_key\n", clean = "t,ai_time\n";
    for (int t = 0; t < n; ++t) {
      const tp::FirstRow& fr = res.first.rows[static_cast<std::size_t>(t)];
      if (fr.action == tp::FirstAction::Frozen) {
        first += std::to_string(t) + ",FROZEN,,,\n";
        continue;
      }
      first += std::to_string(t) + ",real," + (fr.file >= 0 ? std::to_string(fr.file) : std::string()) + "," +
               actionName(fr.action) + "," +
               (fr.slot >= 0 ? std::to_string(fr.slot - (t - res.first.slotOffset)) : std::string()) + "\n";
    }
    int lastWithAi = -1;
    for (int t = 0; t < n; ++t) {
      const tp::RowKind k = res.rows[static_cast<std::size_t>(t)].kind;
      if (k != tp::RowKind::Frozen && k != tp::RowKind::NoAi) lastWithAi = t;
    }
    for (int t = 0; t < n; ++t) {
      const tp::RunRow& r = res.rows[static_cast<std::size_t>(t)];
      if (r.kind == tp::RowKind::Frozen) continue;
      const tp::SecondPassRow& sp = res.second.rows[static_cast<std::size_t>(t)];
      const char* src = sp.source == tp::RowSource::Manual ? "manual"
                        : (sp.source == tp::RowSource::SecondPass && !sp.candidates.empty()) ? "second_pass" : "first_pass";
      const bool keep = r.kind == tp::RowKind::Keep;
      keys += std::to_string(t) + "," + src + "," + (keep ? "KEEP" : "INTERPOLATE") + "," +
              (keep ? std::to_string(static_cast<long long>(std::llround(r.aiTime))) : std::string()) + "\n";
      if (t > lastWithAi) continue;  // after the last usable AI picture
      curve += std::to_string(t) + "," + py4(r.aiTime) + "," + (r.fullKey ? "1" : "0") + "\n";
      if (r.key) clean += std::to_string(t) + "," + py4(r.aiTime) + "\n";
    }

    // pass2.txt: every check, every tested row, the line-up and the notices.
    auto certainFile = [&](int r) {
      auto m = in.manual.find(r);
      if (m != in.manual.end() && res.rows[static_cast<std::size_t>(r)].kind != tp::RowKind::Frozen) return m->second;
      const tp::FirstRow& fr = res.checked.rows[static_cast<std::size_t>(r)];
      return fr.certain() ? fr.file : -1;
    };
    std::string p2 = "# check of certain rows: row, file, block share, failed\n";
    for (const tp::CertainCheck& c : res.checks)
      p2 += "check row " + std::to_string(c.row) + " file " + std::to_string(c.file) + " share " + py4(c.share) + " failed " +
            (c.failed ? "yes" : "no") + "\n";
    p2 += "# tested rows\n";
    for (int t = 0; t < n; ++t) {
      const tp::SecondPassRow& sp = res.second.rows[static_cast<std::size_t>(t)];
      if (sp.source != tp::RowSource::SecondPass) continue;
      int tl = -1, tr = -1;
      for (int q = t - 1; q >= 0 && tl < 0; --q)
        if (certainFile(q) >= 0) tl = q;
      for (int q = t + 1; q < n && tr < 0; ++q)
        if (certainFile(q) >= 0) tr = q;
      p2 += "row " + std::to_string(t) + " left " + (tl >= 0 ? std::to_string(tl) + ":" + std::to_string(certainFile(tl)) : "-") +
            " right " + (tr >= 0 ? std::to_string(tr) + ":" + std::to_string(certainFile(tr)) : "-") + "\n";
      for (const tp::CandidateResult& c : sp.candidates)
        p2 += "  file " + std::to_string(c.file) + " timing " + std::to_string(c.timingTiles) + " usable " +
              std::to_string(c.usableTa) + " usableShare " + py4(c.usableShare) + " silence " + (c.silence ? "Y" : "N") + " lag " +
              (c.lag ? "Y" : "N") + " medAlongPx " + py4(c.medAlongPx) + " medAlongFrac " + py4(c.medAlongFrac) + " block " +
              py4(c.blockShare) + " E " + partEText(c.partE) + " side " + c.partESide + " broken " + c.partEBroken + " score " +
              py4(c.partEScore) + " ref " + py4(c.partERef) + " ratio " + py4(c.partERatio) + " ratioL " + py4(c.partERatioL) +
              " ratioR " + py4(c.partERatioR) + " passed " + (c.passed ? "Y" : "N") + "\n";
      p2 += "  decision " + (sp.file >= 0 ? "file " + std::to_string(sp.file) : std::string("none")) + " reason " + sp.reason + "\n";
    }
    p2 += "# line-up\nused " + std::string(res.lineUp.used ? "yes" : "no") + " found " + (res.lineUp.found ? "yes" : "no") + " offset " +
          std::to_string(res.lineUp.offset) + " size " + py4(res.lineUp.size) + " shift " + py4(res.lineUp.shift.x) + " " +
          py4(res.lineUp.shift.y) + " usable " + py4(res.lineUp.usableShare) + " jointChanges " + std::to_string(res.joint.size()) +
          "\n# notices\n";
    for (const std::string& note : res.notices) p2 += note + "\n";

    writeText(outDir / (name + "_first.csv"), first);
    writeText(outDir / (name + "_keys.csv"), keys);
    writeText(outDir / (name + "_retimer_time.csv"), curve);
    writeText(outDir / (name + "_clean_keys.csv"), clean);
    writeText(outDir / (name + "_pass2.txt"), p2);
  }

  std::printf("two-pass ok\nseconds: decode+place %.3f finish %.3f line-up %.3f first-pass %.3f check %.3f second-pass %.3f total %.3f\n",
              secondsDecode, res.secondsFinish, res.secondsLineUp, res.secondsFirst, res.secondsCheck, res.secondsSecond, since(tStart));
  std::printf("%d kept, %d filled in\n", res.kept, res.filled);
  for (const std::string& note : res.notices) std::printf("%s\n", note.c_str());
  if (live) std::printf("live pictures taken: %zu\n", liveCount);
  return 0;
}

void usage() {
  std::fputs(
      "usage:\n"
      "  shiftloom_motion_align import --ffmpeg PATH --ffprobe PATH --target MOVIE --source MOVIE --out-dir DIR --manifest FILE\n"
      "  shiftloom_motion_align import-float --target-raw FILE --source-raw FILE [--additional-source FILE]...\n"
      "      --target-width W --target-height H --target-frames N --source-width W --source-height H --source-frames N\n"
      "      --target-origin X Y --source-origin X Y [--target-par NUM DEN] [--source-par NUM DEN]\n"
      "      [--fps NUM DEN] [--time-origin I] --out-dir DIR --manifest FILE\n"
      "      (defaults: par 1 1 per role, fps 25 1, time-origin 0)\n"
      "  shiftloom_motion_align identity-native --frames FILE --out FILE\n"
      "  shiftloom_motion_align candidates --manifest FILE --out-dir DIR --record FILE\n"
      "  shiftloom_motion_align residuals --manifest FILE --candidates FILE --candidate-dir DIR --out-dir DIR --table FILE\n"
      "  shiftloom_motion_align fast-solve --ffmpeg PATH --target MOVIE --source MOVIE --out FILE.json [--opencv-lib-dir DIR]\n"
      "      (shared fast CPU solver: 640x360 area-gray planes via ffmpeg -> one native render recipe per Target frame; rc 5 = OpenCV\n"
      "       binding/policy refused, 3 = refused input such as unequal shot counts, prior output preserved)\n"
      "  shiftloom_motion_align two-pass --plate FILE --ai FILE --comp W H --rows N --plate-fps F --ai-fps F --scale PERCENT\n"
      "      --anchor X Y --pos X Y --out DIR --name NAME [--people | --line-up] [--poses FILE] [--live] [--cache-mb N]\n"
      "      [--ffmpeg PATH] [--ffprobe PATH]   (MA2 two-pass timing reference; `two-pass --help` lists the outputs)\n"
      "  shiftloom_motion_align dump-proxy --manifest FILE --out-dir DIR\n"
      "      (diagnostic: byte-exact stored Q/F Y8 + Yf32 planes per frame and role, dump-proxy.json index)\n"
      "  shiftloom_motion_align calibrate --residuals FILE --environment FILE --out FILE\n"
      "      (aggregate-only B3: schema-2 winner table + environment.json -> calibration-bundle.json; rc 5 = BLOCKED, no M population)\n"
      "      (candidates/residuals need a current raw-manifest v2 from this build's import; rc: 0 ok, 2 usage,\n"
      "       3 bad/mismatching input, 4 I/O or disk, 130 cancelled, 1 other)\n"
      "Source = generated, Target = original reference. Explicit paths only.\n",
      stderr);
}

extern "C" void onSignal(int) { cancelFlag().store(true); }

int realMain(const std::vector<std::string>& argv) {
  // fast-solve is isolated from the legacy backend: it never sets per-call thread counts (fixed fast policy only).
  if (!(argv.size() >= 2 && argv[1] == "fast-solve")) initializeProxyBackend();  // cv::setNumThreads(1) before any OpenCV use
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);
  if (argv.size() < 2 || argv[1] == "--help" || argv[1] == "-h" || argv[1] == "help") {
    usage();
    return argv.size() < 2 ? 2 : 0;
  }
  const std::vector<std::string> rest(argv.begin() + 2, argv.end());
  try {
    if (argv[1] == "import") return cmdImport(rest);
    if (argv[1] == "import-float") return cmdImportFloat(rest);
    if (argv[1] == "identity-native") return cmdIdentityNative(rest);
    if (argv[1] == "candidates") return cmdCandidates(rest);
    if (argv[1] == "residuals") return cmdResiduals(rest);
    if (argv[1] == "calibrate") return cmdCalibrate(rest);
    if (argv[1] == "dump-proxy") return cmdDumpProxy(rest);
    if (argv[1] == "fast-solve") return cmdFastSolve(rest);
    if (argv[1] == "two-pass") return cmdTwoPass(rest);
    std::fprintf(stderr, "unknown command: %s\n", argv[1].c_str());
    usage();
    return 2;
  } catch (const CliError& e) {
    std::fprintf(stderr, "error: %s\n", e.what());
    return e.rc;
  } catch (const Cancelled&) {
    std::fputs("cancelled; previous complete output (if any) preserved\n", stderr);
    return 130;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "error: %s\n", e.what());
    return 1;
  }
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** wargv) {
  std::vector<std::string> args;
  for (int i = 0; i < argc; ++i) args.push_back(narrow(wargv[i]));
  return realMain(args);
}
#else
int main(int argc, char** argv) {
  return realMain(std::vector<std::string>(argv, argv + argc));
}
#endif

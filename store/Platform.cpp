// Durable file operations: Linux fsync + rename, Windows FlushFileBuffers + MoveFileExW(write-through). T12.
#include "store/Internal.h"

#include <algorithm>
#include <cstdlib>
#include <random>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace shiftloom::store {
namespace detail {

namespace fs = std::filesystem;

namespace {

[[noreturn]] void ioFail(const char* what, const fs::path& path) {
#if defined(_WIN32)
  const std::string why = "Windows error " + std::to_string(::GetLastError());
#else
  const std::string why = std::strerror(errno);
#endif
  throw StoreError(Code::Io, std::string("result store: ") + what + " '" + path.u8string() + "': " + why);
}

}  // namespace

std::string newUuid() {
  std::random_device rd;
  std::uint8_t b[16];
  for (int i = 0; i < 16; i += 4) {
    const std::uint32_t v = rd();
    for (int k = 0; k < 4; ++k) b[i + k] = static_cast<std::uint8_t>(v >> (8 * k));
  }
  b[6] = static_cast<std::uint8_t>((b[6] & 0x0F) | 0x40);
  b[8] = static_cast<std::uint8_t>((b[8] & 0x3F) | 0x80);
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (int i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
    out += hex[b[i] >> 4];
    out += hex[b[i] & 15];
  }
  return out;
}

#if defined(_WIN32)

void flushDirectory(const fs::path&) {}  // NTFS: the write-through move below carries the durability requirement.

void writeFileDurable(const fs::path& file, const void* data, std::size_t size) {
  HANDLE h = ::CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) ioFail("cannot create", file);
  const auto* p = static_cast<const std::uint8_t*>(data);
  while (size > 0) {
    const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(size, std::size_t(1) << 30));
    DWORD written = 0;
    if (!::WriteFile(h, p, chunk, &written, nullptr) || written == 0) {
      ::CloseHandle(h);
      ioFail("cannot write", file);
    }
    p += written;
    size -= written;
  }
  if (!::FlushFileBuffers(h)) {
    ::CloseHandle(h);
    ioFail("cannot flush", file);
  }
  if (!::CloseHandle(h)) ioFail("cannot close", file);
}

void renameDurable(const fs::path& from, const fs::path& to, bool& renamed) {
  if (!::MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) ioFail("cannot publish", to);
  renamed = true;
}

#else

void flushDirectory(const fs::path& dir) {
  const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) ioFail("cannot open directory", dir);
  const int rc = ::fsync(fd);
  ::close(fd);
  if (rc != 0) ioFail("cannot flush directory", dir);
}

void writeFileDurable(const fs::path& file, const void* data, std::size_t size) {
  const int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd < 0) ioFail("cannot create", file);
  const auto* p = static_cast<const std::uint8_t*>(data);
  while (size > 0) {
    const ssize_t n = ::write(fd, p, size);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) {
      ::close(fd);
      ioFail("cannot write", file);
    }
    p += n;
    size -= static_cast<std::size_t>(n);
  }
  if (::fsync(fd) != 0) {
    ::close(fd);
    ioFail("cannot flush", file);
  }
  if (::close(fd) != 0) ioFail("cannot close", file);
}

void renameDurable(const fs::path& from, const fs::path& to, bool& renamed) {
  if (::rename(from.c_str(), to.c_str()) != 0) ioFail("cannot publish", to);
  renamed = true;
  flushDirectory(to.parent_path());
}

#endif

void createDirectoriesDurable(const fs::path& dir) {
  std::vector<fs::path> missing;
  std::error_code ec;
  for (fs::path p = dir; !p.empty() && !fs::exists(p, ec); p = p.parent_path()) {
    missing.push_back(p);
    if (p == p.parent_path()) break;
  }
  for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
    fs::create_directory(*it, ec);
    if (ec) throw StoreError(Code::Io, "result store: cannot create '" + it->u8string() + "': " + ec.message());
    flushDirectory(it->parent_path());
  }
  if (!fs::is_directory(dir, ec)) throw StoreError(Code::Io, "result store: not a directory: '" + dir.u8string() + "'");
}

}  // namespace detail

std::string defaultResultsRoot() {
  namespace fs = std::filesystem;
  fs::path base;
#if defined(_WIN32)
  if (const wchar_t* v = ::_wgetenv(L"LOCALAPPDATA")) base = v;
#else
  if (const char* v = std::getenv("XDG_DATA_HOME"); v && *v && fs::path(v).is_absolute()) {
    base = v;
  } else if (const char* home = std::getenv("HOME"); home && *home) {
    base = fs::path(home) / ".local" / "share";
  }
#endif
  if (base.empty() || !base.is_absolute())
    throw StoreError(Code::Io, "result store: no per-user data folder (LOCALAPPDATA / XDG_DATA_HOME / HOME)");
  return (base / "ShiftloomPlugins" / "results").u8string();
}

}  // namespace shiftloom::store

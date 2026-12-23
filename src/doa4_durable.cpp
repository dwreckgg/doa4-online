// Writing files that survive a power cut. See doa4_durable.h.

#include "doa4_durable.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#endif

#include <atomic>
#include <cstdint>

#include "doa4_utf8.h"

namespace fs = std::filesystem;

namespace doa4::durable {

namespace {

std::atomic<TraceFn> g_trace{nullptr};

void Trace(const char* step, const fs::path& path) {
  if (const TraceFn fn = g_trace.load(std::memory_order_acquire)) fn(step, path);
}

std::string Why(const char* what, const fs::path& path, uint32_t error) {
  return std::string(what) + " " + Utf8(path) + " (error " + std::to_string(error) + ")";
}

#if !defined(_WIN32)
bool WriteAll(int fd, std::string_view bytes) {
  while (!bytes.empty()) {
    const ssize_t n = write(fd, bytes.data(), bytes.size());
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    bytes.remove_prefix(size_t(n));
  }
  return true;
}

// The folder's own entries: a rename is on the disk only once its folder is.
void FlushDir(const fs::path& dir) {
  const int fd = open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return;
  if (fsync(fd) == 0) Trace("flush-dir", dir);
  close(fd);
}
#endif

}  // namespace

TraceFn SetTraceForTest(TraceFn fn) { return g_trace.exchange(fn, std::memory_order_acq_rel); }

#if defined(_WIN32)
std::string WriteFile(const fs::path& path, std::string_view bytes) {
  fs::path tmp = path;
  tmp += ".tmp";
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return Why("cannot create", tmp, GetLastError());
  bool ok = bytes.size() <= MAXDWORD;
  DWORD error = ok ? 0 : ERROR_FILE_TOO_LARGE;
  if (ok) {
    DWORD wrote = 0;
    ok = ::WriteFile(h, bytes.data(), DWORD(bytes.size()), &wrote, nullptr) && wrote == bytes.size();
    if (ok) {
      Trace("write", tmp);
      ok = FlushFileBuffers(h) != 0;
      if (ok) Trace("flush", tmp);
    }
    if (!ok) error = GetLastError();
  }
  CloseHandle(h);
  if (!ok) {
    DeleteFileW(tmp.c_str());
    return Why("cannot write", tmp, error);
  }
  if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    error = GetLastError();
    DeleteFileW(tmp.c_str());
    return Why("cannot replace", path, error);
  }
  Trace("rename", path);
  return {};
}
#else
std::string WriteFile(const fs::path& path, std::string_view bytes) {
  fs::path tmp = path;
  tmp += ".tmp";
  const int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);  // less the umask, as a stream would
  if (fd < 0) return Why("cannot create", tmp, uint32_t(errno));
  bool ok = WriteAll(fd, bytes);
  if (ok) {
    Trace("write", tmp);
    ok = fsync(fd) == 0;
    if (ok) Trace("flush", tmp);
  }
  const int write_error = ok ? 0 : errno;
  close(fd);
  if (!ok) {
    unlink(tmp.c_str());
    return Why("cannot write", tmp, uint32_t(write_error));
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    const int e = errno;
    unlink(tmp.c_str());
    return Why("cannot replace", path, uint32_t(e));
  }
  Trace("rename", path);
  FlushDir(path.parent_path());
  return {};
}
#endif

}  // namespace doa4::durable

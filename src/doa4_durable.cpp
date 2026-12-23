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

#include <algorithm>
#include <atomic>
#include <cstdint>

#include "doa4_utf8.h"

namespace fs = std::filesystem;

namespace doa4::durable {

namespace {

std::atomic<TraceFn> g_trace{nullptr};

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
#endif

}  // namespace

TraceFn SetTraceForTest(TraceFn fn) { return g_trace.exchange(fn, std::memory_order_acq_rel); }

void Step(const char* step, const fs::path& path) {
  if (const TraceFn fn = g_trace.load(std::memory_order_acquire)) fn(step, path);
}

#if defined(_WIN32)
namespace {

// A virus scanner or the search index often holds a file that was just written (or one in the folder) for a moment, and
// `act` (true = done, else GetLastError says why) is then refused. So it is tried again while the patience lasts.
template <class Act>
bool WithPatience(Patience* patience, DWORD* error, Act act) {
  const ULONGLONG start = GetTickCount64();
  const ULONGLONG most = std::min(patience->left_ms, Patience::kOneFileMs);
  for (;;) {
    const bool done = act();
    if (!done) *error = GetLastError();
    const bool held = !done && (*error == ERROR_ACCESS_DENIED || *error == ERROR_SHARING_VIOLATION);
    const ULONGLONG waited = GetTickCount64() - start;
    if (held && waited < most) {
      Sleep(20);
      continue;
    }
    patience->left_ms -= uint32_t(std::min<ULONGLONG>(patience->left_ms, waited));
    return done;
  }
}

bool MoveWithPatience(const fs::path& from, const fs::path& to, DWORD flags, uint32_t patience_ms, DWORD* error) {
  Patience patience{patience_ms};
  return WithPatience(&patience, error, [&] {
    return MoveFileExW(from.c_str(), to.c_str(), flags | MOVEFILE_WRITE_THROUGH) != 0;
  });
}

}  // namespace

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
      Step("write", tmp);
      ok = FlushFileBuffers(h) != 0;
      if (ok) Step("flush", tmp);
    }
    if (!ok) error = GetLastError();
  }
  CloseHandle(h);
  if (!ok) {
    DeleteFileW(tmp.c_str());
    return Why("cannot write", tmp, error);
  }
  if (!MoveWithPatience(tmp, path, MOVEFILE_REPLACE_EXISTING, 200, &error)) {
    DeleteFileW(tmp.c_str());
    return Why("cannot replace", path, error);
  }
  Step("rename", path);
  return {};
}

std::string FlushFile(const fs::path& path, Patience* patience) {
  Patience own;
  HANDLE h = INVALID_HANDLE_VALUE;
  DWORD error = 0;
  if (!WithPatience(patience ? patience : &own, &error, [&] {
        h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return h != INVALID_HANDLE_VALUE;
      })) {
    return Why("cannot open", path, error);
  }
  const bool ok = FlushFileBuffers(h) != 0;
  if (!ok) error = GetLastError();
  CloseHandle(h);
  if (!ok) return Why("cannot flush", path, error);
  Step("flush", path);
  return {};
}

void FlushDir(const fs::path&) {}

std::string Rename(const fs::path& from, const fs::path& to) {
  DWORD error = 0;
  if (!MoveWithPatience(from, to, 0, Patience::kOneFileMs, &error)) return Why("cannot rename", from, error);
  Step("rename", to);
  return {};
}

std::string Remove(const fs::path& path) {
  Patience patience;
  DWORD error = 0;
  if (!WithPatience(&patience, &error, [&] { return DeleteFileW(path.c_str()) != 0; }))
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? "" : Why("cannot delete", path, error);
  Step("remove", path);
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
    Step("write", tmp);
    ok = fsync(fd) == 0;
    if (ok) Step("flush", tmp);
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
  Step("rename", path);
  FlushDir(path.parent_path());
  return {};
}

std::string FlushFile(const fs::path& path, Patience*) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return Why("cannot open", path, uint32_t(errno));
  const bool ok = fsync(fd) == 0;
  const int error = ok ? 0 : errno;
  close(fd);
  if (!ok) return Why("cannot flush", path, uint32_t(error));
  Step("flush", path);
  return {};
}

void FlushDir(const fs::path& dir) {
  const int fd = open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return;
  if (fsync(fd) == 0) Step("flush-dir", dir);
  close(fd);
}

std::string Rename(const fs::path& from, const fs::path& to) {
  if (std::rename(from.c_str(), to.c_str()) != 0) return Why("cannot rename", from, uint32_t(errno));
  Step("rename", to);
  FlushDir(to.parent_path());
  if (from.parent_path() != to.parent_path()) FlushDir(from.parent_path());
  return {};
}

std::string Remove(const fs::path& path) {
  if (unlink(path.c_str()) != 0) return errno == ENOENT ? "" : Why("cannot delete", path, uint32_t(errno));
  Step("remove", path);
  FlushDir(path.parent_path());
  return {};
}
#endif

}  // namespace doa4::durable

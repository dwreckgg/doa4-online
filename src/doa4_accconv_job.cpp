// Parallel DOAX2 accessory conversion job. See doa4_accconv_job.h.

#include "doa4_suitconv_fp.h"

#include "doa4_accconv_job.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "doa4_utf8.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "doa4_acc_manifest.h"
#include "doa4_gamefiles.h"
#include "doa4_suitconv_num.h"

namespace doa4::acc {

namespace fs = std::filesystem;

namespace {

constexpr wchar_t kMarkerName[] = L".doa4-accconv";
constexpr wchar_t kMarkerTmpName[] = L".doa4-accconv.tmp";
constexpr char kMarkerText[] = "doa4 accessory importer\n";
constexpr uint64_t kManifestLimit = uint64_t(1) << 20;
constexpr uint64_t kAccReserve = uint64_t(16) << 20;
constexpr int kRenameTries = 10;
constexpr int kRenameBackoffMs = 22;

#if defined(_WIN32)
std::string Utf8(const fs::path& p) {
  const std::wstring w = p.wstring();
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(n > 0 ? n : 0), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::string OsError(DWORD e) { return "Windows error " + std::to_string(e); }
DWORD LastOsError() { return GetLastError(); }
bool IsBlocked(DWORD e) { return e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED; }

bool RenameNoReplace(const fs::path& from, const fs::path& to, DWORD* err) {
  if (MoveFileExW(from.c_str(), to.c_str(), 0)) return true;
  *err = GetLastError();
  return false;
}
#else
using DWORD = uint32_t;
std::string Utf8(const fs::path& p) { return doa4::Utf8(p); }
std::string OsError(DWORD e) { return std::string(std::strerror(int(e))) + " (errno " + std::to_string(e) + ")"; }
DWORD LastOsError() { return DWORD(errno); }
bool IsBlocked(DWORD e) { return e == EBUSY; }

bool RenameNoReplace(const fs::path& from, const fs::path& to, DWORD* err) {
  if (renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return true;
  *err = DWORD(errno);
  return false;
}

bool WriteAll(int fd, const void* data, size_t n) {
  const auto* p = static_cast<const char*>(data);
  while (n > 0) {
    const ssize_t put = write(fd, p, n);
    if (put < 0 && errno == EINTR) continue;
    if (put <= 0) return false;
    p += put;
    n -= size_t(put);
  }
  return true;
}
#endif

bool Exists(const fs::path& p) {
  std::error_code ec;
  return fs::exists(p, ec);
}

fs::path CurDir(const fs::path& ud) { return ud / L"doax2_accessories"; }
fs::path StagingDir(const fs::path& ud) { return ud / L"doax2_accessories.staging"; }
fs::path OldDir(const fs::path& ud) { return ud / L"doax2_accessories.old"; }

bool HasMarker(const fs::path& dir) { return Exists(dir / kMarkerName); }

bool IsReparseOrLink(const fs::path& p) {
#if defined(_WIN32)
  // A link is a name-surrogate reparse point (a symlink, a junction). Other reparse points (a OneDrive placeholder, for
  // example) are files and folders like any other: taken for links, a synced folder of ours could never be deleted.
  WIN32_FIND_DATAW data;
  const HANDLE find = FindFirstFileW(p.c_str(), &data);
  if (find != INVALID_HANDLE_VALUE) {
    FindClose(find);
    return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(data.dwReserved0);
  }
  // FindFirstFileW cannot read it (a drive root, for example): then every reparse point counts as a link.
  const DWORD attr = GetFileAttributesW(p.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  std::error_code ec;
  const fs::file_status st = fs::symlink_status(p, ec);
  return !ec && fs::is_symlink(st);
#endif
}

bool RemoveLinkOnly(const fs::path& p) {
#if defined(_WIN32)
  const DWORD attr = GetFileAttributesW(p.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) return true;
  if ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0) return RemoveDirectoryW(p.c_str()) != 0;
  return DeleteFileW(p.c_str()) != 0;
#else
  std::error_code ec;
  fs::remove(p, ec);
  return !ec && !IsReparseOrLink(p);
#endif
}

bool IsOwnerless(const fs::path& dir) {
  if (IsReparseOrLink(dir)) return false;
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return false;
  int n = 0;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    ++n;
    if (n > 1 || it->path().filename() != kMarkerTmpName) return false;
    std::error_code e2;
    if (!it->is_regular_file(e2)) return false;
  }
  return !ec;
}

bool RemoveOwnerless(const fs::path& dir, std::string* why) {
  std::error_code ec;
  fs::remove(dir / kMarkerTmpName, ec);
  fs::remove(dir, ec);
  if (Exists(dir)) {
    if (why) *why = "cannot delete " + Utf8(dir);
    return false;
  }
  return true;
}

#if !defined(_WIN32)
void RestoreMarker(const fs::path& dir) {
  const int fd = open((dir / kMarkerName).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
  if (fd < 0) return;
  WriteAll(fd, kMarkerText, sizeof(kMarkerText) - 1);
  close(fd);
}
#else
void RestoreMarker(const fs::path& dir) {
  HANDLE h = CreateFileW((dir / kMarkerName).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD put = 0;
  WriteFile(h, kMarkerText, DWORD(sizeof(kMarkerText) - 1), &put, nullptr);
  CloseHandle(h);
}
#endif

bool RemoveOurs(const fs::path& dir, std::string* why = nullptr) {
  const auto fail = [&](const std::string& what) {
    if (why) *why = what;
    return false;
  };
  if (IsReparseOrLink(dir)) {
    if (!HasMarker(dir)) {
      return fail(Utf8(dir) + " has no .doa4-accconv marker, so it is not ours to delete");
    }
    if (!RemoveLinkOnly(dir) || IsReparseOrLink(dir)) return fail("cannot delete link " + Utf8(dir));
    return true;
  }
  std::error_code ec;
  if (!Exists(dir)) return true;
  if (!HasMarker(dir)) {
    if (IsOwnerless(dir)) return RemoveOwnerless(dir, why);
    return fail(Utf8(dir) + " has no .doa4-accconv marker, so it is not ours to delete");
  }
  std::vector<fs::path> entries;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(it->path());
  if (ec) return fail("cannot list " + Utf8(dir));
  for (const fs::path& e : entries) {
    if (e.filename() == kMarkerName) continue;
    std::error_code e2;
    if (IsReparseOrLink(e)) {
      if (!RemoveLinkOnly(e) || IsReparseOrLink(e)) {
        return fail("cannot delete link " + Utf8(e) + "; the marker stays");
      }
      continue;
    }
    fs::remove_all(e, e2);
    if (e2 || Exists(e)) return fail("cannot delete " + Utf8(e) + " (open in another program?); the marker stays");
  }
  fs::remove(dir / kMarkerName, ec);
  if (Exists(dir / kMarkerName)) return fail("cannot delete the marker in " + Utf8(dir));
  fs::remove(dir, ec);
  if (Exists(dir)) {
    RestoreMarker(dir);
    return fail("cannot delete " + Utf8(dir));
  }
  return true;
}

bool RemoveCreated(const fs::path& dir, std::string* why = nullptr) {
  if (IsReparseOrLink(dir)) {
    if (!RemoveLinkOnly(dir) || IsReparseOrLink(dir)) {
      if (why) *why = "cannot delete link " + Utf8(dir);
      return false;
    }
    return true;
  }
  if (HasMarker(dir)) return RemoveOurs(dir, why);
  std::error_code ec;
  fs::remove_all(dir, ec);
  if (Exists(dir)) {
    if (why) *why = "cannot delete " + Utf8(dir);
    return false;
  }
  return true;
}

enum class RenameResult { kOk, kFailed, kCancelled };

RenameResult RenameRetrying(const fs::path& from, const fs::path& to, DWORD* err, const suitconv::CancelToken* cancel) {
  for (int attempt = 1;; ++attempt) {
    if (RenameNoReplace(from, to, err)) return RenameResult::kOk;
    if (!IsBlocked(*err) || attempt >= kRenameTries) return RenameResult::kFailed;
    for (int waited = 0; waited < kRenameBackoffMs * attempt; waited += 10) {
      if (cancel && cancel->cancelled()) return RenameResult::kCancelled;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (cancel && cancel->cancelled()) return RenameResult::kCancelled;
  }
}

#if !defined(_WIN32)
template <class Take>
bool ReadChunks(int fd, std::vector<char>& buf, Take&& take) {
  for (;;) {
    const ssize_t n = read(fd, buf.data(), buf.size());
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) return false;
    if (n == 0) return true;
    if (!take(size_t(n))) return false;
  }
}

bool ReadWholeFile(const fs::path& p, uint64_t limit, std::string* out) {
  const int fd = open(p.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  out->clear();
  std::vector<char> buf(65536);
  const bool ok = ReadChunks(fd, buf, [&](size_t n) {
    out->append(buf.data(), n);
    return out->size() <= limit;
  });
  close(fd);
  return ok;
}

bool HashFile(const fs::path& p, uint64_t* size, std::string* sha1, const suitconv::CancelToken* cancel) {
  const int fd = open(p.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  gamefiles::Sha1 hash;
  std::vector<char> buf(size_t(1) << 20);
  uint64_t total = 0;
  const bool ok = ReadChunks(fd, buf, [&](size_t n) {
    hash.Update(buf.data(), n);
    total += n;
    return !(cancel && cancel->cancelled());
  });
  close(fd);
  if (!ok) return false;
  *size = total;
  *sha1 = hash.HexDigest();
  return true;
}
#else
bool ReadWholeFile(const fs::path& p, uint64_t limit, std::string* out) {
  HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  out->clear();
  char buf[65536];
  DWORD n = 0;
  bool ok = true;
  for (;;) {
    if (!ReadFile(h, buf, sizeof buf, &n, nullptr)) {
      ok = false;
      break;
    }
    if (n == 0) break;
    out->append(buf, n);
    if (out->size() > limit) {
      ok = false;
      break;
    }
  }
  CloseHandle(h);
  return ok;
}

bool HashFile(const fs::path& p, uint64_t* size, std::string* sha1, const suitconv::CancelToken* cancel) {
  HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  gamefiles::Sha1 hash;
  std::vector<char> buf(size_t(1) << 20);
  uint64_t total = 0;
  bool ok = true;
  for (;;) {
    DWORD n = 0;
    if (cancel && cancel->cancelled()) {
      ok = false;
      break;
    }
    if (!ReadFile(h, buf.data(), DWORD(buf.size()), &n, nullptr)) {
      ok = false;
      break;
    }
    if (n == 0) break;
    hash.Update(buf.data(), n);
    total += n;
  }
  CloseHandle(h);
  if (!ok) return false;
  *size = total;
  *sha1 = hash.HexDigest();
  return true;
}
#endif

bool WriteChecked(const fs::path& dest, const uint8_t* data, size_t n, std::string* why) {
  fs::path tmp = dest;
  tmp += L".tmp";
#if defined(_WIN32)
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    *why = "cannot create " + Utf8(tmp) + ": " + OsError(LastOsError());
    return false;
  }
  bool ok = true;
  for (size_t at = 0; ok && at < n;) {
    const DWORD chunk = DWORD(std::min<size_t>(n - at, size_t(1) << 20));
    DWORD put = 0;
    ok = WriteFile(h, data + at, chunk, &put, nullptr) && put == chunk;
    at += chunk;
  }
  ok = ok && FlushFileBuffers(h);
  const DWORD werr = GetLastError();
  ok = CloseHandle(h) && ok;
  if (!ok) {
    DeleteFileW(tmp.c_str());
    *why = "cannot write " + Utf8(dest) + ": " + OsError(werr);
    return false;
  }
  if (!MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    *why = "cannot rename " + Utf8(tmp) + ": " + OsError(LastOsError());
    DeleteFileW(tmp.c_str());
    return false;
  }
#else
  const int h = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (h < 0) {
    *why = "cannot create " + Utf8(tmp) + ": " + OsError(LastOsError());
    return false;
  }
  bool ok = WriteAll(h, data, n);
  ok = ok && fsync(h) == 0;
  const DWORD werr = LastOsError();
  ok = close(h) == 0 && ok;
  if (!ok) {
    unlink(tmp.c_str());
    *why = "cannot write " + Utf8(dest) + ": " + OsError(werr);
    return false;
  }
  if (std::rename(tmp.c_str(), dest.c_str()) != 0) {
    *why = "cannot rename " + Utf8(tmp) + ": " + OsError(LastOsError());
    unlink(tmp.c_str());
    return false;
  }
#endif
  return true;
}

std::string VerifyImpl(const fs::path& folder, std::string_view expected_converter,
                       std::span<const AccessoryRecipe> recipes, const suitconv::CancelToken* cancel) {
  std::string text;
  if (!ReadWholeFile(folder / L"manifest.txt", kManifestLimit, &text))
    return "no manifest.txt in " + Utf8(folder);
  const AccParseResult parsed = ParseAccManifest(text);
  if (!parsed.manifest) return "manifest.txt: " + parsed.error;
  if (!expected_converter.empty() && parsed.manifest->converter != expected_converter) {
    return "manifest.txt: converter '" + parsed.manifest->converter + "', expected '" +
           std::string(expected_converter) + "'";
  }
  if (parsed.manifest->items.empty()) return "manifest.txt lists no accessories";
  if (parsed.manifest->items.size() != recipes.size()) {
    return "manifest.txt lists " + std::to_string(parsed.manifest->items.size()) + " accessories, expected " +
           std::to_string(recipes.size());
  }

  std::map<std::pair<uint8_t, uint8_t>, const AccessoryRecipe*> by_key;
  for (const AccessoryRecipe& rec : recipes) {
    by_key[{static_cast<uint8_t>(rec.category), rec.id}] = &rec;
  }
  std::set<std::pair<uint8_t, uint8_t>> seen;
  for (const AccManifestEntry& item : parsed.manifest->items) {
    if (cancel && cancel->cancelled()) return "cancelled";
    const auto key = std::make_pair(static_cast<uint8_t>(item.category), item.local_id);
    if (!seen.insert(key).second) {
      return item.chunk_file + ": duplicate entry in manifest.txt";
    }
    const auto it = by_key.find(key);
    if (it == by_key.end()) {
      return item.chunk_file + ": not in the accessory recipe table";
    }
    const AccessoryRecipe& rec = *it->second;
    if (item.design_id != rec.design_id || item.color_id != rec.color_id ||
        item.knockoff_eligible != rec.knockoff_eligible) {
      return item.chunk_file + ": metadata differs from recipe";
    }
    const fs::path p = folder / fs::path(item.chunk_file);
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return item.chunk_file + ": missing";
    uint64_t size = 0;
    std::string sha;
    if (!HashFile(p, &size, &sha, cancel)) {
      if (cancel && cancel->cancelled()) return "cancelled";
      return item.chunk_file + ": cannot be read";
    }
    if (size != item.size) {
      return item.chunk_file + ": size " + std::to_string(size) + ", manifest says " + std::to_string(item.size);
    }
    if (sha != item.sha1) return item.chunk_file + ": SHA-1 differs from manifest";
  }
  return {};
}

enum class SwapStatus { kDone, kBlocked, kFailed, kCancelled };

void CleanupOldDir(const fs::path& old, const std::function<void(std::string_view)>& log) {
  if (!Exists(old)) return;
  if (HasMarker(old) || IsOwnerless(old)) {
    if (RemoveOurs(old)) {
      if (log) log("old accessory import removed: " + Utf8(old));
    } else if (log) {
      log("old accessory import could not be removed (files open?): " + Utf8(old));
    }
  } else if (log) {
    log("old accessory import kept (not ours): " + Utf8(old));
  }
}

SwapStatus SwapStagingIn(const fs::path& ud, std::string* why, const suitconv::CancelToken* cancel,
                         const std::function<void(std::string_view)>& log = {}) {
  const fs::path cur = CurDir(ud), stg = StagingDir(ud), old = OldDir(ud);
  const auto fail = [&](const std::string& what, DWORD e) {
    *why = what + ": " + OsError(e);
    return IsBlocked(e) ? SwapStatus::kBlocked : SwapStatus::kFailed;
  };
  DWORD err = 0;
  const bool had_cur = Exists(cur);
  if (had_cur) {
    if (Exists(old)) {
      if (HasMarker(old) || IsOwnerless(old)) {
        if (!RemoveOurs(old)) {
          *why = "cannot clear " + Utf8(old) + " (files open?)";
          return SwapStatus::kBlocked;
        }
      } else {
        fs::path kept;
        for (int n = 2;; ++n) {
          kept = ud / (L"doax2_accessories.old-" + std::to_wstring(n));
          if (!Exists(kept)) break;
        }
        const RenameResult moved = RenameRetrying(old, kept, &err, cancel);
        if (moved == RenameResult::kCancelled) return SwapStatus::kCancelled;
        if (moved != RenameResult::kOk) return fail("cannot rename " + Utf8(old) + " to " + Utf8(kept), err);
        if (log) log("old accessory import kept (not ours): " + Utf8(old) + " moved to " + Utf8(kept));
      }
    }
    const RenameResult first_move = RenameRetrying(cur, old, &err, cancel);
    if (first_move == RenameResult::kCancelled) return SwapStatus::kCancelled;
    if (first_move != RenameResult::kOk) return fail("cannot rename " + Utf8(cur) + " to " + Utf8(old), err);
  }
  if (RenameRetrying(stg, cur, &err, nullptr) != RenameResult::kOk) {
    const DWORD first = err;
    std::string what = "cannot rename " + Utf8(stg) + " to " + Utf8(cur);
    if (had_cur && RenameRetrying(old, cur, &err, nullptr) != RenameResult::kOk) {
      *why = what + ": " + OsError(first) + "; and the first rename could not be undone: " + OsError(err);
      return SwapStatus::kFailed;
    }
    return fail(what, first);
  }
  CleanupOldDir(old, log);
  return SwapStatus::kDone;
}

}  // namespace

std::string AccChunkFileName(Category category, uint8_t local_id) {
  const char* prefix = "head";
  switch (category) {
    case Category::kHead: prefix = "head"; break;
    case Category::kEyes: prefix = "eyes"; break;
    case Category::kFeet: prefix = "feet"; break;
  }
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%s_%03u.bin", prefix, static_cast<unsigned>(local_id));
  return std::string(buf);
}

uint64_t AccBytesNeeded(std::span<const AccessoryRecipe> recipes) {
  uint64_t total = kAccReserve;
  for (const AccessoryRecipe& rec : recipes) {
    total += rec.tpr.size + rec.cat.size;
  }
  return total;
}

uint64_t ReclaimableAccStagingBytes(const fs::path& user_data_root) {
  const fs::path stg = StagingDir(user_data_root);
  if (!Exists(stg) || !(HasMarker(stg) || IsOwnerless(stg))) return 0;
  uint64_t total = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(stg, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    if (it->is_regular_file(e2)) {
      const uintmax_t n = it->file_size(e2);
      if (!e2) total += n;
    }
  }
  return total;
}

std::string VerifyAccImportFolder(const fs::path& folder, std::string_view expected_converter,
                                  std::span<const AccessoryRecipe> recipes) {
  return VerifyImpl(folder, expected_converter, recipes, nullptr);
}

std::string CompletePendingAccSwap(const fs::path& user_data_root,
                                   const std::function<void(std::string_view)>& log) {
  const fs::path cur = CurDir(user_data_root);
  const fs::path stg = StagingDir(user_data_root);
  const fs::path old = OldDir(user_data_root);

  if (Exists(stg)) {
    if (!HasMarker(stg) && IsOwnerless(stg)) {
      std::string del_why;
      if (!RemoveOwnerless(stg, &del_why)) return del_why;
      if (log) log("accessory swap recovery: deleted empty staging folder (" + Utf8(stg) + ")");
    } else if (!HasMarker(stg)) {
      return Utf8(stg) + " has no .doa4-accconv marker, so it is left alone";
    } else {
      const std::string damaged = Exists(stg / L"manifest.txt") ? VerifyImpl(stg, {}, AllAccessories(), nullptr)
                                                                : "no manifest.txt";
      if (!damaged.empty()) {
        std::string del_why;
        if (!RemoveOurs(stg, &del_why)) return del_why;
        if (log) log("accessory swap recovery: deleted incomplete staging folder (" + Utf8(stg) + "): " + damaged);
        // A swap that ended between its two renames: .old is what the player had, and nothing replaces it now.
        DWORD err = 0;
        if (!Exists(cur) && Exists(old)) {
          const bool back = RenameRetrying(old, cur, &err, nullptr) == RenameResult::kOk;
          if (log) {
            log(back ? "accessory swap recovery: put the earlier accessories back (" + Utf8(cur) + ")"
                     : "accessory swap recovery: the earlier accessories could not be put back (" + Utf8(old) +
                           "): " + OsError(err));
          }
        }
      } else {
        std::string why;
        const SwapStatus st = SwapStagingIn(user_data_root, &why, nullptr, log);
        if (st == SwapStatus::kDone) {
          if (log) log("accessory swap recovery: completed pending accessory swap");
          return {};
        }
        return why;
      }
    }
  }
  if (Exists(cur) && Exists(old)) {
    CleanupOldDir(old, log);
  }
  return {};
}

AccJobResult RunAccImportJob(suitconv::InputSet& inputs,
                             const fs::path& user_data_root,
                             const suitconv::CancelToken& cancel,
                             const std::function<void(size_t done, size_t total)>& progress) {
  return RunAccImportJobForTest(inputs, user_data_root, cancel, progress, AccJobOptions{});
}

AccJobResult RunAccImportJobForTest(suitconv::InputSet& inputs,
                                    const fs::path& user_data_root,
                                    const suitconv::CancelToken& cancel,
                                    const std::function<void(size_t done, size_t total)>& progress,
                                    const AccJobOptions& options) {
  if (cancel.cancelled()) {
    return {AccJobStatus::kCancelled, 0, "cancelled", {}};
  }
  if (!inputs.HasArchive(suitconv::ArcId::kItm)) {
    return {AccJobStatus::kSkippedNoItm, 0, "itm.afs not found on DOAX2 source; accessories skipped", {}};
  }
  if (options.recipes.empty()) {
    return {AccJobStatus::kFailed, 0, "accessory recipe table is empty", {}};
  }

  // Deduplicate and verify all required itm.afs entries before staging anything on disk.
  std::vector<suitconv::EntryRef> refs;
  refs.reserve(options.recipes.size() * 2);
  std::set<uint32_t> seen_indices;
  for (const AccessoryRecipe& rec : options.recipes) {
    if (seen_indices.insert(rec.tpr.index).second) refs.push_back(rec.tpr);
    if (seen_indices.insert(rec.cat.index).second) refs.push_back(rec.cat);
  }

  const suitconv::InputCheck chk =
      inputs.CheckOptionalArchive(suitconv::ArcId::kItm, refs, cancel, options.on_check_bytes);
  if (cancel.cancelled() || chk.status == suitconv::InputStatus::kCancelled) {
    return {AccJobStatus::kCancelled, 0, "cancelled", {}};
  }
  if (chk.status == suitconv::InputStatus::kNoArchives) {
    return {AccJobStatus::kSkippedNoItm, 0,
            chk.detail.empty() ? "itm.afs not found on DOAX2 source; accessories skipped" : chk.detail, {}};
  }
  if (chk.status == suitconv::InputStatus::kMismatch) {
    return {AccJobStatus::kWrongDisc, 0, chk.detail.empty() ? "itm.afs verification failed" : chk.detail,
            chk.mismatched};
  }
  if (chk.status == suitconv::InputStatus::kReadError) {
    return {AccJobStatus::kReadError, 0, chk.detail.empty() ? "itm.afs read error" : chk.detail, chk.mismatched};
  }
  if (chk.status != suitconv::InputStatus::kOk) {
    return {AccJobStatus::kFailed, 0, chk.detail.empty() ? "itm.afs verification failed" : chk.detail,
            chk.mismatched};
  }

  std::error_code ec;
  fs::create_directories(user_data_root, ec);
  if (ec || !fs::is_directory(user_data_root, ec)) {
    return {AccJobStatus::kFailed, 0, "cannot create user data folder " + Utf8(user_data_root), {}};
  }

  const fs::path stg = StagingDir(user_data_root);
  if (Exists(stg)) {
    std::string del_why;
    if (!RemoveOurs(stg, &del_why)) {
      return {AccJobStatus::kFailed, 0, del_why, {}};
    }
  }

  fs::create_directories(stg, ec);
  if (ec || !fs::is_directory(stg, ec)) {
    return {AccJobStatus::kFailed, 0, "cannot create staging folder " + Utf8(stg), {}};
  }

  std::string why;
  if (!WriteChecked(stg / kMarkerName, reinterpret_cast<const uint8_t*>(kMarkerText), sizeof(kMarkerText) - 1, &why)) {
    RemoveCreated(stg);
    return {AccJobStatus::kFailed, 0, why, {}};
  }

  const size_t total = options.recipes.size();
  std::mutex prog_mu;
  size_t done_count = 0;
  auto report_item_done = [&]() -> size_t {
    std::lock_guard<std::mutex> lk(prog_mu);
    const size_t d = ++done_count;
    if (progress) progress(d, total);
    return d;
  };
  if (progress) {
    std::lock_guard<std::mutex> lk(prog_mu);
    progress(0, total);
  }

  int workers = options.workers;
  if (workers <= 0) {
    workers = int(std::clamp<int>(int(std::thread::hardware_concurrency()) - 1, 1, 8));
  }
  workers = int(std::min<size_t>(size_t(workers), total));
  workers = std::max(workers, 1);

  std::vector<AccManifestEntry> entries(total);
  std::atomic<size_t> next{0};
  std::atomic<bool> abort_all{false};
  std::mutex fail_mu;
  AccJobStatus fail_status = AccJobStatus::kOk;
  std::string fail_detail;

  auto record_fail = [&](AccJobStatus status, std::string msg) {
    abort_all.store(true);
    std::lock_guard<std::mutex> lk(fail_mu);
    if (fail_status == AccJobStatus::kOk) {
      fail_status = status;
      fail_detail = std::move(msg);
    }
  };

  std::vector<std::thread> pool;
  pool.reserve(size_t(workers));
  struct JoinPool {
    std::atomic<bool>& abort_flag;
    std::vector<std::thread>& threads;
    ~JoinPool() {
      abort_flag.store(true);
      for (std::thread& t : threads) {
        if (t.joinable()) t.join();
      }
    }
  } join_guard{abort_all, pool};

  try {
    for (int w = 0; w < workers; ++w) {
      pool.emplace_back([&] {
        suitconv::num::FpEnvGuard fp_guard;
        while (!abort_all.load() && !cancel.cancelled()) {
          const size_t i = next.fetch_add(1);
          if (i >= total) break;
          const AccessoryRecipe& rec = options.recipes[i];
          try {
            const auto tpr_bytes = inputs.Read(rec.tpr);
            const auto cat_bytes = inputs.Read(rec.cat);
            if (cancel.cancelled() || abort_all.load()) break;

            const AccChunk chunk = options.convert ? options.convert(*tpr_bytes, *cat_bytes, rec)
                                                   : ConvertAccessory(*tpr_bytes, *cat_bytes, rec);
            if (chunk.bytes.empty()) {
              record_fail(AccJobStatus::kFailed, "converted accessory chunk is empty");
              break;
            }
            if (!options.convert) {
              (void)ParseAccChunk(chunk.bytes);
            }
            if (cancel.cancelled() || abort_all.load()) break;

            const std::string chunk_name = AccChunkFileName(rec.category, rec.id);
            const std::string sha1 = gamefiles::Sha1Hex(chunk.bytes.data(), chunk.bytes.size());
            std::string werr;
            if (!WriteChecked(stg / fs::path(chunk_name), chunk.bytes.data(), chunk.bytes.size(), &werr)) {
              record_fail(AccJobStatus::kFailed, werr);
              break;
            }

            AccManifestEntry entry;
            entry.category = rec.category;
            entry.local_id = rec.id;
            entry.design_id = rec.design_id;
            entry.color_id = rec.color_id;
            entry.knockoff_eligible = rec.knockoff_eligible;
            entry.chunk_file = chunk_name;
            entry.size = chunk.bytes.size();
            entry.sha1 = sha1;
            entries[i] = std::move(entry);

            const size_t d = report_item_done();
            if (options.on_staged_item) options.on_staged_item(d, total);
          } catch (const std::exception& e) {
            record_fail(cancel.cancelled() ? AccJobStatus::kCancelled : AccJobStatus::kFailed, e.what());
            break;
          } catch (...) {
            record_fail(AccJobStatus::kFailed, "unknown error converting accessory");
            break;
          }
        }
      });
    }
  } catch (const std::exception& e) {
    record_fail(AccJobStatus::kFailed, std::string("cannot start worker thread: ") + e.what());
  }

  for (std::thread& t : pool) {
    if (t.joinable()) t.join();
  }

  if (cancel.cancelled()) {
    RemoveCreated(stg);
    return {AccJobStatus::kCancelled, 0, "cancelled", {}};
  }
  if (fail_status != AccJobStatus::kOk) {
    RemoveCreated(stg);
    return {fail_status, 0, fail_detail, {}};
  }

  AccManifest manifest;
  manifest.converter = std::string(options.converter_word);
  manifest.items = std::move(entries);

  if (options.on_writing) options.on_writing();

  const std::string manifest_text = FormatAccManifest(manifest);
  const AccParseResult round_trip = ParseAccManifest(manifest_text);
  if (!round_trip.manifest || !(*round_trip.manifest == manifest)) {
    RemoveCreated(stg);
    return {AccJobStatus::kFailed, 0, "accessory manifest round-trip failed: " + round_trip.error, {}};
  }

  if (!WriteChecked(stg / L"manifest.txt", reinterpret_cast<const uint8_t*>(manifest_text.data()),
                    manifest_text.size(), &why)) {
    RemoveCreated(stg);
    return {AccJobStatus::kFailed, 0, why, {}};
  }

  const std::string verdict = VerifyImpl(stg, options.converter_word, options.recipes, &cancel);
  if (cancel.cancelled()) {
    RemoveCreated(stg);
    return {AccJobStatus::kCancelled, 0, "cancelled", {}};
  }
  if (!verdict.empty()) {
    RemoveCreated(stg);
    return {AccJobStatus::kFailed, 0, "staged accessory folder failed verification: " + verdict, {}};
  }

  if (options.on_swapping) options.on_swapping();

  const SwapStatus sw = SwapStagingIn(user_data_root, &why, &cancel);
  if (sw == SwapStatus::kCancelled) {
    RemoveCreated(stg);
    return {AccJobStatus::kCancelled, 0, "cancelled", {}};
  }
  if (sw != SwapStatus::kDone) {
    RemoveCreated(stg);
    return {AccJobStatus::kFailed, 0, why, {}};
  }

  if (options.after_swap) options.after_swap();
  return {AccJobStatus::kOk, total, {}, {}};
}

}  // namespace doa4::acc

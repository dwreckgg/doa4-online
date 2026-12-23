// Pure portable-mode path helpers and default user-data resolution.
// See doa4_portable.h.

#include "doa4_portable.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <system_error>
#include <vector>

#include "doa4_durable.h"
#include "doa4_utf8.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwchar>
#else
#include <sys/stat.h>
#endif

namespace doa4::portable {

namespace fs = std::filesystem;

namespace {

struct PathParts {
  fs::path::string_type root_name;
  bool has_root_dir = false;
  std::vector<fs::path::string_type> parts;
};

bool ComponentEqual(const fs::path::string_type& a, const fs::path::string_type& b) {
  if (a.empty() && b.empty()) return true;
#ifdef _WIN32
  return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()),
                              b.c_str(), static_cast<int>(b.size()),
                              TRUE) == CSTR_EQUAL;
#else
  return a == b;
#endif
}

PathParts Decompose(const fs::path& p) {
  PathParts out;
  const fs::path norm = p.lexically_normal();
  out.root_name = norm.root_name().native();
  out.has_root_dir = norm.has_root_directory();
  const fs::path dot(".");
  for (const fs::path& part : norm.relative_path()) {
    const auto& native = part.native();
    if (native.empty() || part == dot) continue;
    out.parts.push_back(native);
  }
  return out;
}

bool IsInsideOrEqualParts(const PathParts& cand, const PathParts& root) {
  if (cand.has_root_dir != root.has_root_dir) return false;
  if (!ComponentEqual(cand.root_name, root.root_name)) return false;
  if (cand.parts.size() < root.parts.size()) return false;
  for (size_t i = 0; i < root.parts.size(); ++i) {
    if (!ComponentEqual(cand.parts[i], root.parts[i])) return false;
  }
  if (cand.parts.size() > root.parts.size() &&
      cand.parts[root.parts.size()] == fs::path("..").native()) {
    return false;
  }
  return true;
}

fs::path NormalizeDirPath(const fs::path& p) {
  if (p.empty()) return {};
  fs::path cur = p.lexically_normal();
  while (cur.has_relative_path() && (cur.filename().empty() || cur.filename() == ".")) {
    fs::path parent = cur.parent_path();
    if (parent.empty() || parent == cur) break;
    cur = std::move(parent);
  }
  return cur;
}

fs::path NearestExistingAncestor(const fs::path& p) {
  if (p.empty()) return {};
  std::error_code ec;
  fs::path cur = fs::absolute(p, ec);
  if (ec || cur.empty()) cur = p;
  cur = NormalizeDirPath(cur);
  while (!cur.empty()) {
    ec.clear();
    if (fs::exists(cur, ec) && !ec) return cur;
    fs::path parent = cur.parent_path();
    if (parent == cur) break;
    cur = std::move(parent);
  }
  return {};
}

#ifdef _WIN32
std::wstring GetVolumePath(const fs::path& existing) {
  std::wstring buf(std::max<size_t>(existing.native().size() + 2, MAX_PATH + 1), L'\0');
  for (int attempt = 0; attempt < 6; ++attempt) {
    if (GetVolumePathNameW(existing.c_str(), buf.data(), static_cast<DWORD>(buf.size()))) {
      buf.resize(std::wcslen(buf.c_str()));
      return buf;
    }
    const DWORD err = GetLastError();
    if (err != ERROR_FILENAME_EXCED_RANGE && err != ERROR_INSUFFICIENT_BUFFER) {
      return {};
    }
    buf.resize(buf.size() * 2, L'\0');
  }
  return {};
}
#endif

}  // namespace

bool IsDirWritable(const fs::path& dir) {
  if (dir.empty()) return false;
  std::error_code ec;
  if (!fs::is_directory(dir, ec) || ec) return false;

  static std::atomic<uint64_t> counter{0};
  const auto ns = std::chrono::steady_clock::now().time_since_epoch().count();
  const uint64_t seq = counter.fetch_add(1, std::memory_order_relaxed);
  const fs::path probe =
      dir / (".doa4_write_probe_" + std::to_string(ns) + "_" + std::to_string(seq));

  std::ofstream out(probe, std::ios::out | std::ios::binary | std::ios::trunc);
  if (!out.is_open()) return false;
  out.put('\0');
  out.flush();
  const bool wrote = static_cast<bool>(out);
  out.close();

  std::error_code rm_ec;
  fs::remove(probe, rm_ec);
  return wrote && !rm_ec;
}

bool DirHasContent(const fs::path& dir) {
  if (dir.empty()) return false;
  std::error_code ec;
  if (!fs::is_directory(dir, ec) || ec) return false;
  fs::directory_iterator it(dir, ec);
  if (ec) return false;
  return it != fs::directory_iterator{};
}

bool IsInsideOrEqual(const fs::path& candidate, const fs::path& root) {
  if (candidate.empty() || root.empty()) return false;
  return IsInsideOrEqualParts(Decompose(candidate), Decompose(root));
}

bool IsSameVolume(const fs::path& a, const fs::path& b) {
  const fs::path ea = NearestExistingAncestor(a);
  const fs::path eb = NearestExistingAncestor(b);
  if (ea.empty() || eb.empty()) return false;
#ifdef _WIN32
  const std::wstring va = GetVolumePath(ea);
  const std::wstring vb = GetVolumePath(eb);
  if (va.empty() || vb.empty()) return false;
  return ComponentEqual(va, vb);
#else
  struct stat sa {};
  struct stat sb {};
  if (::stat(ea.c_str(), &sa) != 0 || ::stat(eb.c_str(), &sb) != 0) return false;
  return sa.st_dev == sb.st_dev;
#endif
}

fs::path ResolveSavedPath(const fs::path& exe_dir, const fs::path& saved) {
  if (saved.empty()) return {};
  if (saved.is_relative() && !exe_dir.empty()) {
    return NormalizeDirPath(exe_dir / saved);
  }
  return NormalizeDirPath(saved);
}

std::string FormatSavedPath(const fs::path& exe_dir, const fs::path& target) {
  if (target.empty()) return {};
  if (!exe_dir.empty()) {
    const PathParts cand = Decompose(target);
    const PathParts root = Decompose(exe_dir);
    if (IsInsideOrEqualParts(cand, root)) {
      if (cand.parts.size() == root.parts.size()) {
        return ".";
      }
      fs::path rel;
      for (size_t i = root.parts.size(); i < cand.parts.size(); ++i) {
        rel /= fs::path(cand.parts[i]);
      }
      return doa4::Utf8Generic(rel);
    }
  }
  return doa4::Utf8Generic(target.lexically_normal());
}

UserDataDecision ResolveUserData(const UserDataInputs& in) {
  using gamefiles::UserDataSource;
  if (!in.cli_dir.empty()) {
    return {in.cli_dir, UserDataSource::kCommandLine, false};
  }
  if (!in.saved_dir.empty()) {
    return {ResolveSavedPath(in.exe_dir, in.saved_dir), UserDataSource::kSaved, false};
  }
  const fs::path portable_dir =
      in.exe_dir.empty() ? fs::path{} : (in.exe_dir / "user").lexically_normal();
  if (!portable_dir.empty() && in.portable_has_content) {
    return {portable_dir, UserDataSource::kDefault, false};
  }
  if (in.prefer_legacy) {
    return {in.legacy_dir, UserDataSource::kDefault, false};
  }
  if (!portable_dir.empty() && in.exe_writable) {
    if (in.legacy_has_content && !in.legacy_dir.empty()) {
      return {in.legacy_dir, UserDataSource::kDefault, true};
    }
    return {portable_dir, UserDataSource::kDefault, false};
  }
  return {in.legacy_dir, UserDataSource::kDefault, false};
}

namespace {

constexpr size_t kCopyChunk = 1u << 20;

fs::path AbsNormalized(const fs::path& p) {
  if (p.empty()) return {};
  std::error_code ec;
  fs::path abs = fs::absolute(p, ec);
  if (ec || abs.empty()) abs = p;
  return NormalizeDirPath(abs);
}

fs::path CanonicalNormalized(const fs::path& p) {
  if (p.empty()) return {};
  std::error_code ec;
  fs::path canon = fs::weakly_canonical(p, ec);
  if (ec || canon.empty()) return {};
  return NormalizeDirPath(canon);
}

bool PathsOverlap(const fs::path& a, const fs::path& b) {
  if (IsInsideOrEqual(a, b) || IsInsideOrEqual(b, a)) return true;
  const fs::path abs_a = AbsNormalized(a);
  const fs::path abs_b = AbsNormalized(b);
  if (IsInsideOrEqual(abs_a, abs_b) || IsInsideOrEqual(abs_b, abs_a)) return true;
  const fs::path canon_a = CanonicalNormalized(a);
  const fs::path canon_b = CanonicalNormalized(b);
  return !canon_a.empty() && !canon_b.empty() &&
         (IsInsideOrEqual(canon_a, canon_b) || IsInsideOrEqual(canon_b, canon_a));
}

bool IsRealDirectory(const fs::path& p) {
  if (p.empty()) return false;
  std::error_code ec;
  const fs::file_status st = fs::symlink_status(p, ec);
  if (ec || st.type() == fs::file_type::not_found) return false;
  return !fs::is_symlink(st) && fs::is_directory(st);
}

bool DestinationAvailableForMerge(const fs::path& dst) {
  std::error_code ec;
  const fs::file_status st = fs::symlink_status(dst, ec);
  if (st.type() == fs::file_type::not_found) return true;
  if (ec || fs::is_symlink(st) || !fs::is_directory(st)) return false;
  return !DirHasContent(dst);
}

std::string DescribeXexVerdict(gamefiles::Verdict verdict, const fs::path& dir) {
  const std::string p = doa4::Utf8(dir);
  switch (verdict) {
    case gamefiles::Verdict::kWrongVersion:
      return "Game files in \"" + p + "\" failed default.xex SHA-1 verification.";
    case gamefiles::Verdict::kIncomplete:
      return "Game files in \"" + p + "\" appear incomplete (found a .part file).";
    case gamefiles::Verdict::kUnreadable:
      return "Could not read default.xex in \"" + p + "\".";
    default:
      return "Game files verification failed in \"" + p + "\" (missing default.xex).";
  }
}

// The files arrived, but the setting that names their new folder could not be saved.
MoveResult NotSaved(const std::string& error, bool undone, const fs::path& dst) {
  if (undone) {
    return {MoveOutcome::kFailed, "The new folder could not be saved in the settings (" + error +
                                      "). Your existing folder is used as before."};
  }
  return {MoveOutcome::kDone, "",
          "Moved to \"" + doa4::Utf8(dst) + "\", but the settings could not be saved (" + error +
              "). The game tries it again at the next start.",
          true};
}

struct StagingGuard {
  fs::path path;
  bool active = false;
  ~StagingGuard() {
    if (active && !path.empty()) {
      std::error_code ec;
      fs::remove_all(path, ec);
    }
  }
};

}  // namespace

MergePlan PlanMerge(const MergePlanInputs& in) {
  MergePlan plan;
  plan.free_bytes = in.free_bytes;

  const fs::path exe_dir = NormalizeDirPath(in.exe_dir);
  const fs::path abs_exe_dir = AbsNormalized(exe_dir);
  const fs::path canon_exe_dir = CanonicalNormalized(exe_dir);
  if (exe_dir.empty()) {
    return plan;
  }

  auto consider = [&](const fs::path& raw_src, bool from_cli, const char* target_sub,
                      const char* label, bool is_user, bool is_game) {
    if (raw_src.empty() || from_cli) return;
    const fs::path src = NormalizeDirPath(raw_src);
    const fs::path dst = NormalizeDirPath(exe_dir / target_sub);
    if (src.empty() || dst.empty()) return;

    const fs::path abs_src = AbsNormalized(src);
    const fs::path canon_src = CanonicalNormalized(src);
    if (IsInsideOrEqual(src, exe_dir) || IsInsideOrEqual(abs_src, abs_exe_dir) ||
        (!canon_src.empty() && !canon_exe_dir.empty() &&
         IsInsideOrEqual(canon_src, canon_exe_dir))) {
      return;
    }
    if (PathsOverlap(src, dst)) return;
    if (!IsRealDirectory(src) || !DirHasContent(src)) return;
    if (!DestinationAvailableForMerge(dst)) return;

    MergeItem item;
    item.label = label;
    item.source = src;
    item.target = dst;
    item.same_volume = IsSameVolume(src, exe_dir);
    item.is_user_data = is_user;
    item.is_game_files = is_game;

    if (in.measure_sizes) {
      std::error_code it_ec;
      fs::recursive_directory_iterator it(src, fs::directory_options::none, it_ec);
      for (const fs::recursive_directory_iterator end; !it_ec && it != end; it.increment(it_ec)) {
        std::error_code st_ec;
        const fs::file_status st = it->symlink_status(st_ec);
        if (st_ec || !fs::is_regular_file(st)) continue;
        ++item.files;
        std::error_code sz_ec;
        const uint64_t sz = fs::file_size(it->path(), sz_ec);
        if (!sz_ec) {
          item.bytes += sz;
        }
      }
    }

    plan.items.push_back(std::move(item));
  };

  consider(in.user_data, in.user_data_from_cli, "user", "Saves, costumes & settings", true, false);
  consider(in.game_files, in.game_files_from_cli, "game", "Xbox 360 game files", false, true);

  uint64_t cross_volume_bytes = 0;
  for (const auto& item : plan.items) {
    if (!item.same_volume) {
      cross_volume_bytes += item.bytes;
    }
  }
  if (cross_volume_bytes > 0) {
    if (cross_volume_bytes > (std::numeric_limits<uint64_t>::max)() - kSpaceSlack) {
      plan.extra_bytes_needed = (std::numeric_limits<uint64_t>::max)();
    } else {
      plan.extra_bytes_needed = cross_volume_bytes + kSpaceSlack;
    }
  }

  plan.has_enough_space = plan.extra_bytes_needed == 0 ||
                          (in.free_bytes.has_value() && *in.free_bytes >= plan.extra_bytes_needed);
  plan.should_prompt_at_startup =
      !in.suppressed && in.exe_writable && !plan.items.empty() &&
      (!in.prompt_done || in.merge_pending);
  return plan;
}

MoveResult MoveFolder(const fs::path& src, const fs::path& dst, const MoveOptions& opts,
                      const std::atomic<bool>& cancel,
                      const std::function<void(const MoveProgress&)>& progress) {
  if (src.empty() || dst.empty()) {
    return {MoveOutcome::kFailed, "Source and destination paths must not be empty."};
  }

  const fs::path norm_src = NormalizeDirPath(src);
  const fs::path norm_dst = NormalizeDirPath(dst);
  if (norm_src.empty() || norm_dst.empty()) {
    return {MoveOutcome::kFailed, "Source and destination paths must not be empty."};
  }

  std::error_code src_ec;
  const fs::file_status src_st = fs::symlink_status(norm_src, src_ec);
  if (src_st.type() == fs::file_type::not_found) {
    return {MoveOutcome::kFailed,
            "Source folder does not exist: \"" + doa4::Utf8(norm_src) + "\"."};
  }
  if (src_ec) {
    return {MoveOutcome::kFailed,
            "Could not inspect source folder \"" + doa4::Utf8(norm_src) + "\": " +
                src_ec.message()};
  }
  if (fs::is_symlink(src_st)) {
    return {MoveOutcome::kFailed,
            "Refusing to move symbolic link: \"" + doa4::Utf8(norm_src) + "\"."};
  }
  if (!fs::is_directory(src_st)) {
    return {MoveOutcome::kFailed,
            "Source path is not a folder: \"" + doa4::Utf8(norm_src) + "\"."};
  }

  if (PathsOverlap(norm_src, norm_dst)) {
    return {MoveOutcome::kFailed,
            "Cannot move folder into itself or an overlapping path (\"" + doa4::Utf8(norm_src) +
                "\" -> \"" + doa4::Utf8(norm_dst) + "\")."};
  }

  std::error_code dst_ec;
  const fs::file_status dst_st = fs::symlink_status(norm_dst, dst_ec);
  bool dst_exists_empty_dir = false;
  if (dst_st.type() != fs::file_type::not_found) {
    if (dst_ec) {
      return {MoveOutcome::kFailed,
              "Could not inspect destination \"" + doa4::Utf8(norm_dst) + "\": " +
                  dst_ec.message()};
    }
    if (fs::is_symlink(dst_st) || !fs::is_directory(dst_st)) {
      return {MoveOutcome::kFailed,
              "Destination already exists and is not a folder: \"" + doa4::Utf8(norm_dst) + "\"."};
    }
    std::error_code it_ec;
    fs::directory_iterator it(norm_dst, it_ec);
    if (it_ec) {
      return {MoveOutcome::kFailed,
              "Could not inspect destination folder \"" + doa4::Utf8(norm_dst) + "\": " +
                  it_ec.message()};
    }
    if (it != fs::directory_iterator{}) {
      return {MoveOutcome::kFailed,
              "Destination folder is not empty: \"" + doa4::Utf8(norm_dst) + "\"."};
    }
    dst_exists_empty_dir = true;
  }

  if (cancel.load(std::memory_order_acquire)) {
    return {MoveOutcome::kCancelled};
  }

  // Pre-verify XEX SHA-1 before modifying the filesystem or starting a large copy.
  if (!opts.verify_xex_sha1.empty()) {
    const gamefiles::Verdict pre_v = gamefiles::CheckFolder(norm_src, opts.verify_xex_sha1);
    if (pre_v != gamefiles::Verdict::kOk) {
      return {MoveOutcome::kFailed, DescribeXexVerdict(pre_v, norm_src)};
    }
  }

  const fs::path dst_parent = norm_dst.parent_path();
  const fs::path volume_probe = dst_parent.empty() ? fs::path(".") : dst_parent;

  // Fast same-volume atomic rename path.
  if (!opts.force_copy_for_test && IsSameVolume(norm_src, volume_probe)) {
    std::error_code parent_ec;
    if (!dst_parent.empty()) {
      fs::create_directories(dst_parent, parent_ec);
    }
    if (!parent_ec) {
      if (dst_exists_empty_dir) {
        std::error_code rm_dst_ec;
        fs::remove(norm_dst, rm_dst_ec);
        if (!rm_dst_ec) {
          dst_exists_empty_dir = false;
        }
      }

      if (durable::Rename(norm_src, norm_dst).empty()) {
        if (!opts.verify_xex_sha1.empty()) {
          const gamefiles::Verdict post_v = gamefiles::CheckFolder(norm_dst, opts.verify_xex_sha1);
          if (post_v != gamefiles::Verdict::kOk) {
            std::error_code rb_ec;
            fs::rename(norm_dst, norm_src, rb_ec);
            return {MoveOutcome::kFailed, DescribeXexVerdict(post_v, norm_dst)};
          }
        }
        if (const std::string error = opts.commit ? opts.commit() : std::string(); !error.empty()) {
          return NotSaved(error, durable::Rename(norm_dst, norm_src).empty(), norm_dst);
        }
        return {MoveOutcome::kDone};
      }
    }
    // Fall through to staged cross-volume copy if rename did not succeed.
  }

  // Staged cross-volume copy path through `<dst>.migrating`.
  fs::path staging = (norm_dst.filename() == ".") ? AbsNormalized(norm_dst) : norm_dst;
  staging += ".migrating";
  if (PathsOverlap(norm_src, staging)) {
    return {MoveOutcome::kFailed,
            "Staging path overlaps source folder (\"" + doa4::Utf8(staging) + "\")."};
  }

  if (!dst_parent.empty()) {
    std::error_code mk_parent_ec;
    fs::create_directories(dst_parent, mk_parent_ec);
    if (mk_parent_ec) {
      return {MoveOutcome::kFailed,
              "Could not create parent folder \"" + doa4::Utf8(dst_parent) + "\": " +
                  mk_parent_ec.message()};
    }
  }

  {
    std::error_code st_ec;
    const fs::file_status st = fs::symlink_status(staging, st_ec);
    if (st.type() != fs::file_type::not_found) {
      std::error_code rm_ec;
      fs::remove_all(staging, rm_ec);
      if (rm_ec) {
        return {MoveOutcome::kFailed,
                "Could not clear previous staging folder \"" + doa4::Utf8(staging) + "\": " +
                    rm_ec.message()};
      }
    }
  }

  {
    std::error_code mk_ec;
    fs::create_directories(staging, mk_ec);
    if (mk_ec) {
      return {MoveOutcome::kFailed,
              "Could not create staging folder \"" + doa4::Utf8(staging) + "\": " +
                  mk_ec.message()};
    }
  }

  StagingGuard staging_guard{staging, true};

  struct FileEntry {
    fs::path rel;
    std::string rel_utf8;
    uint64_t size = 0;
  };
  std::vector<fs::path> dirs;
  std::vector<FileEntry> files;
  uint64_t bytes_total = 0;

  // Pre-scan source without following symlinks.
  {
    std::error_code it_ec;
    fs::recursive_directory_iterator it(norm_src, fs::directory_options::none, it_ec);
    if (it_ec) {
      return {MoveOutcome::kFailed,
              "Could not scan source folder \"" + doa4::Utf8(norm_src) + "\": " +
                  it_ec.message()};
    }
    for (const fs::recursive_directory_iterator end; it != end;) {
      if (cancel.load(std::memory_order_acquire)) {
        return {MoveOutcome::kCancelled};
      }
      const fs::path entry_path = it->path();
      std::error_code st_ec;
      const fs::file_status st = it->symlink_status(st_ec);
      if (st_ec) {
        return {MoveOutcome::kFailed,
                "Could not inspect \"" + doa4::Utf8(entry_path) + "\": " + st_ec.message()};
      }
      if (fs::is_symlink(st)) {
        return {MoveOutcome::kFailed,
                "Refusing to copy symbolic link inside source folder: \"" +
                    doa4::Utf8(entry_path) + "\"."};
      }
      const fs::path rel = entry_path.lexically_relative(norm_src);
      if (rel.empty() || rel.is_absolute()) {
        return {MoveOutcome::kFailed,
                "Could not compute relative path for \"" + doa4::Utf8(entry_path) + "\"."};
      }
      if (fs::is_directory(st)) {
        dirs.push_back(rel);
      } else if (fs::is_regular_file(st)) {
        std::error_code sz_ec;
        const uint64_t sz = fs::file_size(entry_path, sz_ec);
        if (sz_ec) {
          return {MoveOutcome::kFailed,
                  "Could not read file size of \"" + doa4::Utf8(entry_path) + "\": " +
                      sz_ec.message()};
        }
        files.push_back({rel, doa4::Utf8Generic(rel), sz});
        bytes_total += sz;
      } else {
        return {MoveOutcome::kFailed,
                "Unsupported entry type in source folder: \"" + doa4::Utf8(entry_path) + "\"."};
      }
      it.increment(it_ec);
      if (it_ec) {
        return {MoveOutcome::kFailed,
                "Error while scanning source folder \"" + doa4::Utf8(norm_src) + "\": " +
                    it_ec.message()};
      }
    }
  }

  std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) {
    return doa4::Utf8Generic(a) < doa4::Utf8Generic(b);
  });
  std::sort(files.begin(), files.end(), [](const FileEntry& a, const FileEntry& b) {
    return a.rel_utf8 < b.rel_utf8;
  });

  // Create all subdirectories under staging.
  for (const fs::path& rel : dirs) {
    if (cancel.load(std::memory_order_acquire)) {
      return {MoveOutcome::kCancelled};
    }
    std::error_code mk_ec;
    fs::create_directories(staging / rel, mk_ec);
    if (mk_ec) {
      return {MoveOutcome::kFailed,
              "Could not create directory \"" + doa4::Utf8(staging / rel) + "\": " +
                  mk_ec.message()};
    }
  }

  // Copy regular files in chunks with cancellation and progress reporting.
  std::vector<char> buf(kCopyChunk);
  uint64_t bytes_done = 0;
  size_t files_done = 0;
  const size_t files_total = files.size();

  for (const FileEntry& f : files) {
    if (cancel.load(std::memory_order_acquire)) {
      return {MoveOutcome::kCancelled};
    }
    const fs::path src_file = norm_src / f.rel;
    const fs::path dst_file = staging / f.rel;

    std::ifstream in(src_file, std::ios::binary);
    if (!in.is_open()) {
      return {MoveOutcome::kFailed,
              "Could not open source file for reading: \"" + doa4::Utf8(src_file) + "\"."};
    }
    std::ofstream out(dst_file, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
      return {MoveOutcome::kFailed,
              "Could not open staging file for writing: \"" + doa4::Utf8(dst_file) + "\"."};
    }

    uint64_t file_written = 0;
    while (in) {
      if (cancel.load(std::memory_order_acquire)) {
        out.close();
        in.close();
        return {MoveOutcome::kCancelled};
      }
      in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
      const std::streamsize got = in.gcount();
      if (got > 0) {
        out.write(buf.data(), got);
        if (!out) {
          out.close();
          in.close();
          return {MoveOutcome::kFailed,
                  "Failed while writing \"" + doa4::Utf8(dst_file) + "\"."};
        }
        bytes_done += static_cast<uint64_t>(got);
        file_written += static_cast<uint64_t>(got);
        if (progress) {
          progress({bytes_done, bytes_total, files_done, files_total, f.rel_utf8});
        }
        if (cancel.load(std::memory_order_acquire)) {
          out.close();
          in.close();
          return {MoveOutcome::kCancelled};
        }
      }
      if (in.bad()) {
        out.close();
        in.close();
        return {MoveOutcome::kFailed,
                "Failed while reading \"" + doa4::Utf8(src_file) + "\"."};
      }
      if (in.eof() || got == 0) {
        break;
      }
    }

    out.flush();
    out.close();
    if (out.fail() || out.bad()) {
      return {MoveOutcome::kFailed,
              "Failed to flush/close \"" + doa4::Utf8(dst_file) + "\"."};
    }
    if (file_written != f.size) {
      return {MoveOutcome::kFailed,
              "File size changed during copy for \"" + doa4::Utf8(src_file) + "\"."};
    }

    ++files_done;
    if (progress) {
      progress({bytes_done, bytes_total, files_done, files_total, f.rel_utf8});
    }
    if (cancel.load(std::memory_order_acquire)) {
      return {MoveOutcome::kCancelled};
    }
  }

  // Verify staged copy: every expected regular file + exact byte size + total count.
  if (cancel.load(std::memory_order_acquire)) {
    return {MoveOutcome::kCancelled};
  }
  for (const FileEntry& f : files) {
    const fs::path dst_file = staging / f.rel;
    std::error_code st_ec;
    const fs::file_status st = fs::symlink_status(dst_file, st_ec);
    if (st_ec || !fs::is_regular_file(st)) {
      return {MoveOutcome::kFailed,
              "Verification failed: missing staged file \"" + doa4::Utf8(dst_file) + "\"."};
    }
    std::error_code sz_ec;
    const uint64_t sz = fs::file_size(dst_file, sz_ec);
    if (sz_ec || sz != f.size) {
      return {MoveOutcome::kFailed,
              "Verification failed: size mismatch for \"" + doa4::Utf8(dst_file) + "\"."};
    }
  }

  {
    size_t staged_files = 0;
    std::error_code it_ec;
    fs::recursive_directory_iterator it(staging, fs::directory_options::none, it_ec);
    if (it_ec) {
      return {MoveOutcome::kFailed,
              "Verification failed: could not scan staging folder \"" + doa4::Utf8(staging) +
                  "\": " + it_ec.message()};
    }
    for (const fs::recursive_directory_iterator end; it != end;) {
      std::error_code st_ec;
      const fs::file_status st = it->symlink_status(st_ec);
      if (st_ec || fs::is_symlink(st)) {
        return {MoveOutcome::kFailed,
                "Verification failed: unexpected entry in staging folder \"" +
                    doa4::Utf8(it->path()) + "\"."};
      }
      if (fs::is_regular_file(st)) {
        ++staged_files;
      }
      it.increment(it_ec);
      if (it_ec) {
        return {MoveOutcome::kFailed,
                "Verification failed while scanning staging folder \"" + doa4::Utf8(staging) +
                    "\": " + it_ec.message()};
      }
    }
    if (staged_files != files.size()) {
      return {MoveOutcome::kFailed,
              "Verification failed: expected " + std::to_string(files.size()) +
                  " files in staging folder, found " + std::to_string(staged_files) + "."};
    }
  }

  if (!opts.verify_xex_sha1.empty()) {
    const gamefiles::Verdict v = gamefiles::CheckFolder(staging, opts.verify_xex_sha1);
    if (v != gamefiles::Verdict::kOk) {
      return {MoveOutcome::kFailed, DescribeXexVerdict(v, staging)};
    }
  }

  // On the disk before it counts: the old folder is removed after this, so a power cut must not find empty files here.
  durable::Patience patience{opts.flush_patience_ms};
  for (const FileEntry& f : files) {
    if (cancel.load(std::memory_order_acquire)) {
      return {MoveOutcome::kCancelled};
    }
    if (progress) {
      progress({bytes_done, bytes_total, files_done, files_total, "Writing to the disk: " + f.rel_utf8});
    }
    if (const std::string error = durable::FlushFile(staging / f.rel, &patience); !error.empty()) {
      return {MoveOutcome::kFailed, "Could not write the copy to the disk: " + error + "."};
    }
  }
  for (const fs::path& rel : dirs) {
    durable::FlushDir(staging / rel);
  }
  durable::FlushDir(staging);

  if (cancel.load(std::memory_order_acquire)) {
    return {MoveOutcome::kCancelled};
  }

  // Swap verified staging folder into destination.
  {
    std::error_code re_dst_ec;
    const fs::file_status re_dst_st = fs::symlink_status(norm_dst, re_dst_ec);
    if (re_dst_st.type() != fs::file_type::not_found) {
      if (re_dst_ec || fs::is_symlink(re_dst_st) || !fs::is_directory(re_dst_st) ||
          DirHasContent(norm_dst)) {
        return {MoveOutcome::kFailed,
                "Destination folder is no longer empty: \"" + doa4::Utf8(norm_dst) + "\"."};
      }
      std::error_code rm_dst_ec;
      fs::remove(norm_dst, rm_dst_ec);
      if (rm_dst_ec) {
        return {MoveOutcome::kFailed,
                "Could not replace empty destination folder \"" + doa4::Utf8(norm_dst) + "\": " +
                    rm_dst_ec.message()};
      }
    }
  }

  {
    if (const std::string error = durable::Rename(staging, norm_dst); !error.empty()) {
      return {MoveOutcome::kFailed,
              "Could not rename staging folder \"" + doa4::Utf8(staging) + "\" to \"" +
                  doa4::Utf8(norm_dst) + "\": " + error};
    }
    staging_guard.active = false;
  }

  // From here on the game must look in the new folder: the setting is saved before anything of the old one goes.
  if (const std::string error = opts.commit ? opts.commit() : std::string(); !error.empty()) {
    staging_guard.active = durable::Rename(norm_dst, staging).empty();
    return NotSaved(error, staging_guard.active, norm_dst);
  }

  // Remove old source folder; if removal fails, keep the move successful with a warning.
  durable::Step("remove", norm_src);
  std::error_code rm_src_ec;
  fs::remove_all(norm_src, rm_src_ec);
  durable::Step("removed", norm_src);
  if (rm_src_ec) {
    return {MoveOutcome::kDone,
            "",
            "Moved successfully, but could not remove old folder " + doa4::Utf8(norm_src) + " (" +
                rm_src_ec.message() + "). You can delete it manually."};
  }

  return {MoveOutcome::kDone};
}

namespace {

constexpr const char* kMoveNote = "moving_to_portable.txt";
constexpr const char* kMoveNoteHead = "doa4 move 1";
constexpr const char* kNoteUser = "user";
constexpr const char* kNoteGame = "game";

void RemoveNote(const fs::path& note) {
  std::error_code ec;
  if (fs::remove(note, ec)) durable::Step("remove", note);
}

}  // namespace

MoveResult MoveItem(const fs::path& exe_dir, const MergeItem& item, const MoveOptions& opts,
                    const std::atomic<bool>& cancel, const std::function<void(const MoveProgress&)>& progress) {
  const fs::path note = exe_dir / kMoveNote;
  const std::string text = std::string(kMoveNoteHead) + "\n" + (item.is_user_data ? kNoteUser : kNoteGame) + "\n" +
                           doa4::Utf8Generic(item.source) + "\n";
  if (const std::string error = durable::WriteFile(note, text); !error.empty()) {
    return {MoveOutcome::kFailed, "Could not write to the portable folder: " + error + "."};
  }
  const MoveResult r = MoveFolder(item.source, item.target, opts, cancel, progress);
  if (!r.setting_unsaved) RemoveNote(note);
  return r;
}

std::vector<std::string> FinishInterruptedMove(const fs::path& exe_dir,
                                               const std::function<std::string(bool user_data)>& save) {
  std::vector<std::string> notes;
  const fs::path note = exe_dir / kMoveNote;
  std::error_code ec;
  if (exe_dir.empty() || !fs::is_regular_file(note, ec)) return notes;

  std::string head, item, source;
  {
    std::ifstream in(note, std::ios::binary);
    std::getline(in, head);
    std::getline(in, item);
    std::getline(in, source);
  }
  const bool user_data = item == kNoteUser;
  if (head != kMoveNoteHead || (!user_data && item != kNoteGame)) {
    notes.push_back("Removed a note about a move that this version cannot read: " + doa4::Utf8(note));
    RemoveNote(note);
    return notes;
  }
  // The folder takes its name in one rename, after everything in it is on the disk: when it is there, it is complete.
  const fs::path target = exe_dir / (user_data ? "user" : "game");
  if (!DirHasContent(target)) {
    notes.push_back("A move into the portable folder was cut off before it was done. Still in use: " + source);
    RemoveNote(note);
    return notes;
  }
  if (const std::string error = save(user_data); !error.empty()) {
    notes.push_back("A move into the portable folder is done, but the settings could not be saved (" + error +
                    "). Used for this start: " + doa4::Utf8(target));
    return notes;
  }
  notes.push_back("Ended a move into the portable folder that was cut off. Now in use: " + doa4::Utf8(target));
  if (DirHasContent(doa4::PathFromUtf8(source))) {
    notes.push_back("The old folder still holds files. You can delete it: " + source);
  }
  RemoveNote(note);
  return notes;
}

std::vector<std::string> CleanUpMigratingAtStart(const fs::path& exe_dir) {
  std::vector<std::string> notes;
  if (exe_dir.empty()) return notes;

  const char* const kCandidates[] = {"user.migrating", "game.migrating"};
  for (const char* name : kCandidates) {
    const fs::path target = (exe_dir / name).lexically_normal();
    std::error_code st_ec;
    const fs::file_status st = fs::symlink_status(target, st_ec);
    if (st.type() == fs::file_type::not_found) continue;
    if (st_ec && !fs::exists(st)) {
      notes.push_back("Could not inspect stale migration folder \"" + doa4::Utf8(target) +
                      "\": " + st_ec.message());
      continue;
    }
    std::error_code rm_ec;
    fs::remove_all(target, rm_ec);
    if (rm_ec) {
      notes.push_back("Failed to remove stale migration folder \"" + doa4::Utf8(target) +
                      "\": " + rm_ec.message());
    } else {
      notes.push_back("Removed stale migration folder: " + doa4::Utf8(target));
    }
  }
  return notes;
}

}  // namespace doa4::portable

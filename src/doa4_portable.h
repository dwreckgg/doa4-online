// Pure portable-mode path helpers and default user-data resolution.
// No SDK or ImGui dependencies; host-tested on Windows and Linux.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_gamefiles.h"

namespace doa4::portable {

// True when `dir` is an existing directory and a temporary probe file can be
// created, written, and removed inside it. Never leaves probe files behind.
bool IsDirWritable(const std::filesystem::path& dir);

// True when `dir` is an existing directory containing at least one entry
// (file, subdirectory, or symlink).
bool DirHasContent(const std::filesystem::path& dir);

// True when `candidate` equals `root` or lies strictly inside `root`,
// comparing normalized path components (case-insensitively on Windows,
// case-sensitively on POSIX). Empty paths return false.
bool IsInsideOrEqual(const std::filesystem::path& candidate, const std::filesystem::path& root);

// True when the nearest existing ancestors of `a` and `b` reside on the same
// filesystem volume / mount point.
bool IsSameVolume(const std::filesystem::path& a, const std::filesystem::path& b);

// Resolves a saved path from config: empty stays empty; a relative path is
// resolved against `exe_dir`; an absolute path stays normalized absolute.
std::filesystem::path ResolveSavedPath(const std::filesystem::path& exe_dir,
                                       const std::filesystem::path& saved);

// Formats a path for saving in config: empty returns ""; a target inside or
// equal to `exe_dir` is stored as a forward-slash relative path ("." if equal);
// any other target is stored as a forward-slash UTF-8 path.
std::string FormatSavedPath(const std::filesystem::path& exe_dir,
                            const std::filesystem::path& target);

struct UserDataInputs {
  std::filesystem::path exe_dir;
  std::filesystem::path legacy_dir;
  std::filesystem::path cli_dir;
  std::filesystem::path saved_dir;
  bool exe_writable = false;
  bool portable_has_content = false;
  bool legacy_has_content = false;
  bool prefer_legacy = false;
};

struct UserDataDecision {
  std::filesystem::path path;
  gamefiles::UserDataSource source = gamefiles::UserDataSource::kDefault;
  bool used_legacy_fallback = false;
};

// Decides the active user_root from CLI override, saved config, portable
// `exe_dir/user`, and legacy OS user-data directory.
UserDataDecision ResolveUserData(const UserDataInputs& in);

inline constexpr uint64_t kSpaceSlack = 64ull << 20;

struct MergeItem {
  std::string label;
  std::filesystem::path source;
  std::filesystem::path target;
  uint64_t bytes = 0;
  size_t files = 0;
  bool same_volume = false;
  bool is_user_data = false;
  bool is_game_files = false;
};

struct MergePlanInputs {
  std::filesystem::path exe_dir;
  bool exe_writable = false;
  std::filesystem::path user_data;
  bool user_data_from_cli = false;
  std::filesystem::path game_files;
  bool game_files_from_cli = false;
  bool prompt_done = false;
  bool merge_pending = false;
  bool suppressed = false;
  bool measure_sizes = true;
  std::optional<uint64_t> free_bytes;
};

struct MergePlan {
  std::vector<MergeItem> items;
  uint64_t extra_bytes_needed = 0;
  std::optional<uint64_t> free_bytes;
  bool has_enough_space = true;
  bool should_prompt_at_startup = false;
};

// Inspects legacy user-data and game-files folders relative to `exe_dir` and
// decides which items can be merged into `exe_dir/user` and `exe_dir/game`.
MergePlan PlanMerge(const MergePlanInputs& in);

struct MoveProgress {
  uint64_t bytes_done = 0;
  uint64_t bytes_total = 0;
  size_t files_done = 0;
  size_t files_total = 0;
  std::string current_file;
};

enum class MoveOutcome { kDone, kCancelled, kFailed };

struct MoveResult {
  MoveOutcome outcome = MoveOutcome::kFailed;
  std::string error;
  std::string cleanup_warning;
  // Only with kDone: the files are in `dst`, but neither could the setting be saved nor the move be undone. The next
  // start saves it (FinishInterruptedMove).
  bool setting_unsaved = false;
};

struct MoveOptions {
  std::string_view verify_xex_sha1;
  bool force_copy_for_test = false;
  // How long the copies wait, all together, for another program (a virus scanner) that holds one of them for a moment.
  uint32_t flush_patience_ms = 30000;
  // Saves the setting that makes the game look in `dst`; "" or why it could not. Called once, when everything is on the
  // disk in `dst` and before anything of `src` is removed. On an error the move is undone.
  std::function<std::string()> commit;
};

// Moves `src` to `dst`, using a same-volume atomic rename when possible and a
// verified staged copy through `<dst>.migrating` otherwise. Never follows
// symlinks during copy and leaves `src` intact on failure or cancellation.
MoveResult MoveFolder(const std::filesystem::path& src,
                      const std::filesystem::path& dst,
                      const MoveOptions& opts,
                      const std::atomic<bool>& cancel,
                      const std::function<void(const MoveProgress&)>& progress);

// Moves one item of the merge plan with MoveFolder so that a kill or a power cut at any moment leaves the player's files
// where the next start finds them: `exe_dir`/moving_to_portable.txt names the item and its old folder from before the
// first change until after the last one.
MoveResult MoveItem(const std::filesystem::path& exe_dir,
                    const MergeItem& item,
                    const MoveOptions& opts,
                    const std::atomic<bool>& cancel,
                    const std::function<void(const MoveProgress&)>& progress);

// At start, before the folders are chosen: ends a move that was cut off. When the files had arrived in the portable
// folder, `save` stores the setting for them (user data or game files; "" or why it could not; it is then tried again at
// the next start). Else the old folder is still whole and stays in use. Nothing is deleted but the note itself.
// Returns lines for the log.
std::vector<std::string> FinishInterruptedMove(const std::filesystem::path& exe_dir,
                                               const std::function<std::string(bool user_data)>& save);

// Removes any abandoned `user.migrating` / `game.migrating` staging folders
// inside `exe_dir`, returning one log note per entry found.
std::vector<std::string> CleanUpMigratingAtStart(const std::filesystem::path& exe_dir);

}  // namespace doa4::portable

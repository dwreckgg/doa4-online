// Host test for src/doa4_portable.{h,cpp}: portable path helpers,
// ResolveUserData, PlanMerge, MoveFolder, and CleanUpMigratingAtStart.
// Built and run by run_portable_test.bat (Windows) and
// tools/run_host_tests_posix.py (Linux).

#include "../../src/doa4_durable.h"
#include "../../src/doa4_portable.h"
#include "../../src/doa4_utf8.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace doa4::portable;
using doa4::gamefiles::UserDataSource;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

struct TempDirGuard {
  fs::path dir;
  ~TempDirGuard() {
    if (!dir.empty()) {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }
  }
};

static void TestIsInsideOrEqual() {
  // Equal paths (with and without trailing slash / dot).
  CHECK(IsInsideOrEqual(fs::path("base/DOA4"), fs::path("base/DOA4")));
  CHECK(IsInsideOrEqual(fs::path("base/DOA4/"), fs::path("base/DOA4")));
  CHECK(IsInsideOrEqual(fs::path("base/DOA4"), fs::path("base/DOA4/")));
  CHECK(IsInsideOrEqual(fs::path("base/DOA4/."), fs::path("base/DOA4")));

  // Child paths and nested "..".
  CHECK(IsInsideOrEqual(fs::path("base/DOA4/user"), fs::path("base/DOA4")));
  CHECK(IsInsideOrEqual(fs::path("base/DOA4/a/b/c"), fs::path("base/DOA4")));
  CHECK(IsInsideOrEqual(fs::path("base/DOA4/a/../user"), fs::path("base/DOA4")));

  // Sibling prefix traps and escapes.
  CHECK(!IsInsideOrEqual(fs::path("base/DOA4_old"), fs::path("base/DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("base/DOA4_old/user"), fs::path("base/DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("base/DOA4/a/../../DOA4_old"), fs::path("base/DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("base/DOA4/.."), fs::path("base/DOA4")));

  // Parent is NOT inside child.
  CHECK(!IsInsideOrEqual(fs::path("base"), fs::path("base/DOA4")));

  // Empty paths.
  CHECK(!IsInsideOrEqual(fs::path{}, fs::path("base/DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("base/DOA4"), fs::path{}));
  CHECK(!IsInsideOrEqual(fs::path{}, fs::path{}));

  // Relative dot and ".." escape.
  CHECK(IsInsideOrEqual(fs::path("."), fs::path(".")));
  CHECK(IsInsideOrEqual(fs::path("sub/file"), fs::path(".")));
  CHECK(!IsInsideOrEqual(fs::path("../escape"), fs::path(".")));

#ifdef _WIN32
  CHECK(IsInsideOrEqual(fs::path("c:/Games/DOA4/user"), fs::path("C:\\Games\\DOA4")));
  CHECK(IsInsideOrEqual(fs::path("c:/games/doa4/user/"), fs::path("C:\\Games\\DOA4")));
  CHECK(IsInsideOrEqual(fs::path("c:\\games\\doa4"), fs::path("C:\\Games\\DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("C:\\Games\\DOA4_old"), fs::path("C:\\Games\\DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("c:/games/doa4_old/user"), fs::path("C:\\Games\\DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("D:\\Games\\DOA4\\user"), fs::path("C:\\Games\\DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("Games/DOA4"), fs::path("C:\\Games\\DOA4")));
#else
  CHECK(IsInsideOrEqual(fs::path("/Games/DOA4/user"), fs::path("/Games/DOA4")));
  CHECK(IsInsideOrEqual(fs::path("/Games/DOA4/user/"), fs::path("/Games/DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("/Games/DOA4_old"), fs::path("/Games/DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("/games/doa4/user"), fs::path("/Games/DOA4")));
  CHECK(!IsInsideOrEqual(fs::path("Games/DOA4"), fs::path("/Games/DOA4")));
#endif
}

static void TestResolveAndFormatSavedPath() {
#ifdef _WIN32
  const fs::path exe_dir("C:\\Games\\DOA4");
  const fs::path moved_exe_dir("D:\\Portable\\DOA4");
  const fs::path outside_dir("E:\\Discs\\DOA4_files");
  const fs::path sibling_dir("C:\\Games\\DOA4_old");
#else
  const fs::path exe_dir("/opt/Games/DOA4");
  const fs::path moved_exe_dir("/home/user/Portable/DOA4");
  const fs::path outside_dir("/mnt/discs/DOA4_files");
  const fs::path sibling_dir("/opt/Games/DOA4_old");
#endif

  // ResolveSavedPath: relative, empty, absolute outside, moved exe_dir, trailing slash/dot.
  CHECK(ResolveSavedPath(exe_dir, fs::path{}).empty());
  CHECK(ResolveSavedPath(exe_dir, fs::path("game")) == (exe_dir / "game").lexically_normal());
  CHECK(ResolveSavedPath(exe_dir, fs::path("game/")) ==
        ResolveSavedPath(exe_dir, fs::path("game")));
  CHECK(ResolveSavedPath(exe_dir, fs::path("game/.")) ==
        ResolveSavedPath(exe_dir, fs::path("game")));
  CHECK(ResolveSavedPath(exe_dir, fs::path("sub/game")) ==
        (exe_dir / "sub" / "game").lexically_normal());
  CHECK(ResolveSavedPath(exe_dir, fs::path("sub/game/")) ==
        ResolveSavedPath(exe_dir, fs::path("sub/game")));
  CHECK(ResolveSavedPath(exe_dir, fs::path(".")) == exe_dir.lexically_normal());
  CHECK(ResolveSavedPath(exe_dir, outside_dir) == outside_dir.lexically_normal());
  CHECK(ResolveSavedPath(exe_dir, outside_dir / "") ==
        ResolveSavedPath(exe_dir, outside_dir));
  CHECK(ResolveSavedPath(moved_exe_dir, fs::path("game")) ==
        (moved_exe_dir / "game").lexically_normal());
  CHECK(ResolveSavedPath(fs::path{}, fs::path("game")) == fs::path("game").lexically_normal());
  CHECK(ResolveSavedPath(fs::path{}, fs::path("game/")) == fs::path("game"));

  // FormatSavedPath: empty, inside, nested, equal, outside, sibling trap.
  CHECK(FormatSavedPath(exe_dir, fs::path{}).empty());
  CHECK(FormatSavedPath(exe_dir, exe_dir / "game") == "game");
  CHECK(FormatSavedPath(exe_dir, exe_dir / "sub" / "game") == "sub/game");
  CHECK(FormatSavedPath(exe_dir, exe_dir) == ".");
  CHECK(FormatSavedPath(exe_dir, outside_dir) == doa4::Utf8Generic(outside_dir.lexically_normal()));
  CHECK(FormatSavedPath(exe_dir, sibling_dir) == doa4::Utf8Generic(sibling_dir.lexically_normal()));

  // Round-trip portability after moving exe_dir.
  const std::string saved_game = FormatSavedPath(exe_dir, exe_dir / "game");
  CHECK(saved_game == "game");
  CHECK(ResolveSavedPath(moved_exe_dir, doa4::PathFromUtf8(saved_game)) ==
        (moved_exe_dir / "game").lexically_normal());

#ifdef _WIN32
  CHECK(FormatSavedPath(exe_dir, fs::path("c:/games/doa4/game")) == "game");
  CHECK(FormatSavedPath(exe_dir, fs::path("c:/games/doa4/sub/game/")) == "sub/game");
  CHECK(FormatSavedPath(exe_dir, fs::path("c:/games/doa4")) == ".");
#endif
}

static void TestFilesystemHelpers() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() /
                     ("doa4_portable_host_test_" + std::to_string(stamp))};
  std::error_code ec;
  fs::remove_all(guard.dir, ec);
  CHECK(fs::create_directories(guard.dir, ec) && !ec);

  // DirHasContent: non-existent, empty, file, empty subdir, regular file path.
  const fs::path missing = guard.dir / "does_not_exist";
  CHECK(!DirHasContent(missing));

  const fs::path empty_dir = guard.dir / "empty";
  CHECK(fs::create_directory(empty_dir, ec) && !ec);
  CHECK(!DirHasContent(empty_dir));

  const fs::path with_subdir = guard.dir / "with_subdir";
  CHECK(fs::create_directories(with_subdir / "child", ec) && !ec);
  CHECK(DirHasContent(with_subdir));

  const fs::path with_file = guard.dir / "with_file";
  CHECK(fs::create_directory(with_file, ec) && !ec);
  {
    std::ofstream f(with_file / "save.bin", std::ios::binary);
    f << "ok";
  }
  CHECK(DirHasContent(with_file));
  CHECK(!DirHasContent(with_file / "save.bin"));

  // IsDirWritable: writable temp dir leaves no probe file; missing/file -> false.
  const fs::path writable_dir = guard.dir / "writable";
  CHECK(fs::create_directory(writable_dir, ec) && !ec);
  CHECK(IsDirWritable(writable_dir));
  CHECK(!DirHasContent(writable_dir));
  CHECK(!IsDirWritable(missing));
  CHECK(!IsDirWritable(with_file / "save.bin"));
  CHECK(!IsDirWritable(fs::path{}));

  // IsSameVolume: existing and non-existent children under temp dir.
  CHECK(IsSameVolume(empty_dir, with_file));
  CHECK(IsSameVolume(empty_dir, guard.dir / "future" / "nested"));
  CHECK(IsSameVolume(guard.dir / "future_a" / "x", guard.dir / "future_b" / "y"));
  CHECK(!IsSameVolume(fs::path{}, empty_dir));
  CHECK(!IsSameVolume(empty_dir, fs::path{}));
}

static void TestResolveUserData() {
#ifdef _WIN32
  const fs::path exe_dir("C:\\Games\\DOA4");
  const fs::path legacy_dir("C:\\Users\\player\\AppData\\Roaming\\DOA4");
  const fs::path cli_dir("D:\\CustomUser");
#else
  const fs::path exe_dir("/opt/Games/DOA4");
  const fs::path legacy_dir("/home/player/.local/share/DOA4");
  const fs::path cli_dir("/mnt/custom_user");
#endif
  const fs::path expected_portable = (exe_dir / "user").lexically_normal();

  // 1. CLI --user_data_root wins over everything.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.cli_dir = cli_dir;
    in.saved_dir = fs::path("user");
    in.exe_writable = true;
    in.portable_has_content = true;
    in.legacy_has_content = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == cli_dir);
    CHECK(d.source == UserDataSource::kCommandLine);
    CHECK(!d.used_legacy_fallback);
  }

  // 2. Saved doa4_user_data relative "user" resolves to exe_dir / "user".
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.saved_dir = fs::path("user");
    in.exe_writable = true;
    in.legacy_has_content = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == expected_portable);
    CHECK(d.source == UserDataSource::kSaved);
    CHECK(!d.used_legacy_fallback);
  }

  // 3. Saved doa4_user_data absolute legacy path returns that path.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.saved_dir = legacy_dir;
    in.exe_writable = true;
    in.portable_has_content = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == legacy_dir.lexically_normal());
    CHECK(d.source == UserDataSource::kSaved);
    CHECK(!d.used_legacy_fallback);
  }

  // 4. Fresh install: writable exe_dir, neither portable nor legacy has content.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = true;
    in.portable_has_content = false;
    in.legacy_has_content = false;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == expected_portable);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(!d.used_legacy_fallback);
  }

  // 5. Upgrading player: writable exe_dir, no portable content, legacy has content.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = true;
    in.portable_has_content = false;
    in.legacy_has_content = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == legacy_dir);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(d.used_legacy_fallback);
  }

  // 6. Already portable: portable has content even when legacy also has content.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = true;
    in.portable_has_content = true;
    in.legacy_has_content = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == expected_portable);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(!d.used_legacy_fallback);
  }

  // 7. Read-only exe dir: falls back to legacy_dir, used_legacy_fallback == false.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = false;
    in.portable_has_content = false;
    in.legacy_has_content = false;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == legacy_dir);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(!d.used_legacy_fallback);
  }

  // Extra: read-only exe dir with legacy content -> still legacy_dir, used_legacy_fallback == false.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = false;
    in.portable_has_content = false;
    in.legacy_has_content = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == legacy_dir);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(!d.used_legacy_fallback);
  }

  // 8. prefer_legacy == true (e.g. RecompLauncher): empty portable -> legacy_dir, no fallback flag.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = true;
    in.portable_has_content = false;
    in.legacy_has_content = false;
    in.prefer_legacy = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == legacy_dir);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(!d.used_legacy_fallback);
  }
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = true;
    in.portable_has_content = false;
    in.legacy_has_content = true;
    in.prefer_legacy = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == legacy_dir);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(!d.used_legacy_fallback);
  }

  // 9. prefer_legacy == true when portable already has content -> still uses exe_dir/user.
  {
    UserDataInputs in;
    in.exe_dir = exe_dir;
    in.legacy_dir = legacy_dir;
    in.exe_writable = true;
    in.portable_has_content = true;
    in.legacy_has_content = true;
    in.prefer_legacy = true;
    const UserDataDecision d = ResolveUserData(in);
    CHECK(d.path == expected_portable);
    CHECK(d.source == UserDataSource::kDefault);
    CHECK(!d.used_legacy_fallback);
  }
}

static bool WriteFileBytes(const fs::path& path, const std::string& data) {
  std::error_code ec;
  if (!path.parent_path().empty()) {
    fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
  }
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) return false;
  if (!data.empty()) {
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
  }
  out.close();
  return !out.fail();
}

static std::string ReadFileBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return {};
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static void TestPlanMerge() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() /
                     ("doa4_portable_plan_test_" + std::to_string(stamp))};
  std::error_code ec;
  fs::remove_all(guard.dir, ec);
  CHECK(fs::create_directories(guard.dir, ec) && !ec);

  CHECK(kSpaceSlack == (64ull << 20));

  const fs::path exe_dir = guard.dir / "app";
  const fs::path legacy_user = guard.dir / "legacy_user";
  const fs::path legacy_game = guard.dir / "legacy_game";
  CHECK(fs::create_directories(exe_dir, ec) && !ec);
  CHECK(WriteFileBytes(legacy_user / "save.dat", "1234567890"));
  CHECK(WriteFileBytes(legacy_user / "costumes" / "kasumi.bin", "abcdef"));
  CHECK(WriteFileBytes(legacy_game / "default.xex", "XEXDATA12345678901234"));
  CHECK(WriteFileBytes(legacy_game / "data" / "stage.afs", "STAGE"));

  // 1. Both external user_data and game_files -> 2 items, accurate bytes/files, prompt enabled.
  {
    MergePlanInputs in;
    in.exe_dir = exe_dir;
    in.exe_writable = true;
    in.user_data = legacy_user;
    in.game_files = legacy_game;
    in.free_bytes = 1024;  // tiny free space, but same-volume needs 0 extra bytes.

    const MergePlan plan = PlanMerge(in);
    CHECK(plan.items.size() == 2);
    if (plan.items.size() == 2) {
      CHECK(plan.items[0].label == "Saves, costumes & settings");
      CHECK(plan.items[0].source == legacy_user.lexically_normal());
      CHECK(plan.items[0].target == (exe_dir / "user").lexically_normal());
      CHECK(plan.items[0].files == 2);
      CHECK(plan.items[0].bytes == 16);
      CHECK(plan.items[0].same_volume);
      CHECK(plan.items[0].is_user_data);
      CHECK(!plan.items[0].is_game_files);

      CHECK(plan.items[1].label == "Xbox 360 game files");
      CHECK(plan.items[1].source == legacy_game.lexically_normal());
      CHECK(plan.items[1].target == (exe_dir / "game").lexically_normal());
      CHECK(plan.items[1].files == 2);
      CHECK(plan.items[1].bytes == 26);
      CHECK(plan.items[1].same_volume);
      CHECK(!plan.items[1].is_user_data);
      CHECK(plan.items[1].is_game_files);
    }
    CHECK(plan.extra_bytes_needed == 0);
    CHECK(plan.free_bytes.has_value() && *plan.free_bytes == 1024);
    CHECK(plan.has_enough_space);
    CHECK(plan.should_prompt_at_startup);
  }

  // 2. Items already inside exe_dir -> excluded.
  {
    const fs::path inside_user = exe_dir / "inside_user";
    const fs::path inside_game = exe_dir / "inside_game";
    CHECK(WriteFileBytes(inside_user / "u.dat", "u"));
    CHECK(WriteFileBytes(inside_game / "g.dat", "g"));

    MergePlanInputs in;
    in.exe_dir = exe_dir;
    in.exe_writable = true;
    in.user_data = inside_user;
    in.game_files = inside_game;

    const MergePlan plan = PlanMerge(in);
    CHECK(plan.items.empty());
    CHECK(!plan.should_prompt_at_startup);

    fs::remove_all(inside_user, ec);
    fs::remove_all(inside_game, ec);
  }

  // 3. Ancestor/descendant trap: exe_dir sits inside user_data or game_files -> excluded.
  {
    const fs::path nested_exe = legacy_user / "app";
    CHECK(fs::create_directories(nested_exe, ec) && !ec);

    MergePlanInputs in;
    in.exe_dir = nested_exe;
    in.exe_writable = true;
    in.user_data = legacy_user;
    in.game_files = legacy_game;

    const MergePlan plan = PlanMerge(in);
    CHECK(plan.items.size() == 1);
    if (plan.items.size() == 1) {
      CHECK(plan.items[0].is_game_files);
    }
    CHECK(plan.should_prompt_at_startup);

    fs::remove_all(nested_exe, ec);
  }

  // 4. Non-empty destination (exe_dir/user) -> excluded; empty destination still allowed.
  {
    const fs::path dst_user = exe_dir / "user";
    CHECK(fs::create_directories(dst_user, ec) && !ec);

    MergePlanInputs in;
    in.exe_dir = exe_dir;
    in.exe_writable = true;
    in.user_data = legacy_user;
    in.game_files = legacy_game;
    // Empty destination directory should still allow planning.
    CHECK(PlanMerge(in).items.size() == 2);

    // Once destination has content, user_data is excluded.
    CHECK(WriteFileBytes(dst_user / "existing.sav", "x"));
    const MergePlan plan = PlanMerge(in);
    CHECK(plan.items.size() == 1);
    if (plan.items.size() == 1) {
      CHECK(plan.items[0].is_game_files);
    }
    fs::remove_all(dst_user, ec);
  }

  // 5. Suppressed, CLI overrides, read-only exe_dir, prompt_done, merge_pending.
  {
    MergePlanInputs base;
    base.exe_dir = exe_dir;
    base.exe_writable = true;
    base.user_data = legacy_user;
    base.game_files = legacy_game;

    // Suppressed.
    {
      MergePlanInputs in = base;
      in.suppressed = true;
      const MergePlan plan = PlanMerge(in);
      CHECK(plan.items.size() == 2);
      CHECK(!plan.should_prompt_at_startup);
    }
    // CLI overrides exclude the overridden candidate(s).
    {
      MergePlanInputs in = base;
      in.user_data_from_cli = true;
      const MergePlan plan = PlanMerge(in);
      CHECK(plan.items.size() == 1);
      if (plan.items.size() == 1) {
        CHECK(plan.items[0].is_game_files);
      }
      CHECK(plan.should_prompt_at_startup);
    }
    {
      MergePlanInputs in = base;
      in.user_data_from_cli = true;
      in.game_files_from_cli = true;
      const MergePlan plan = PlanMerge(in);
      CHECK(plan.items.empty());
      CHECK(!plan.should_prompt_at_startup);
    }
    // Read-only exe_dir.
    {
      MergePlanInputs in = base;
      in.exe_writable = false;
      const MergePlan plan = PlanMerge(in);
      CHECK(!plan.should_prompt_at_startup);
    }
    // prompt_done == true && !merge_pending -> no startup prompt.
    {
      MergePlanInputs in = base;
      in.prompt_done = true;
      in.merge_pending = false;
      const MergePlan plan = PlanMerge(in);
      CHECK(plan.items.size() == 2);
      CHECK(!plan.should_prompt_at_startup);
    }
    // merge_pending == true overrides prompt_done == true.
    {
      MergePlanInputs in = base;
      in.prompt_done = true;
      in.merge_pending = true;
      const MergePlan plan = PlanMerge(in);
      CHECK(plan.items.size() == 2);
      CHECK(plan.should_prompt_at_startup);
    }
    // Suppressed still blocks even when merge_pending == true.
    {
      MergePlanInputs in = base;
      in.prompt_done = true;
      in.merge_pending = true;
      in.suppressed = true;
      CHECK(!PlanMerge(in).should_prompt_at_startup);
    }
  }

  // 6. Symlink inside source is not followed when measuring bytes/files in PlanMerge.
  {
    const fs::path outside_big = guard.dir / "outside_huge.bin";
    CHECK(WriteFileBytes(outside_big, std::string(4096, 'Z')));
    const fs::path sym_user = guard.dir / "sym_plan_user";
    CHECK(WriteFileBytes(sym_user / "real.dat", "12345"));

    std::error_code sym_ec;
    fs::create_symlink(outside_big, sym_user / "link.bin", sym_ec);
#ifndef _WIN32
    CHECK(!sym_ec);
#endif
    if (!sym_ec) {
      MergePlanInputs in;
      in.exe_dir = exe_dir;
      in.exe_writable = true;
      in.user_data = sym_user;
      const MergePlan plan = PlanMerge(in);
      CHECK(plan.items.size() == 1);
      if (plan.items.size() == 1) {
        CHECK(plan.items[0].files == 1);
        CHECK(plan.items[0].bytes == 5);
      }
    }
  }

  // 7. Symlinked ancestor directory bypass regression:
  //    real_root/legacy contains app, alias_root -> real_root, so
  //    exe_dir = alias_root/legacy/app sits inside real_root/legacy.
  {
    const fs::path real_root = guard.dir / "sym_anc_real";
    const fs::path real_legacy = real_root / "legacy";
    const fs::path real_app = real_legacy / "app";
    const fs::path alias_root = guard.dir / "sym_anc_alias";
    CHECK(WriteFileBytes(real_legacy / "save.dat", "PRECIOUS_SAVE"));
    CHECK(fs::create_directories(real_app, ec) && !ec);

    std::error_code sym_ec;
    fs::create_directory_symlink(real_root, alias_root, sym_ec);
#ifndef _WIN32
    CHECK(!sym_ec);
#endif
    if (!sym_ec) {
      // exe_dir inside src via symlinked parent -> must be excluded.
      {
        MergePlanInputs in;
        in.exe_dir = alias_root / "legacy" / "app";
        in.exe_writable = true;
        in.user_data = real_legacy;
        const MergePlan plan = PlanMerge(in);
        CHECK(plan.items.empty());
        CHECK(!plan.should_prompt_at_startup);
      }
      // src inside exe_dir via symlinked parent -> must also be excluded.
      {
        MergePlanInputs in;
        in.exe_dir = alias_root;
        in.exe_writable = true;
        in.user_data = real_legacy;
        const MergePlan plan = PlanMerge(in);
        CHECK(plan.items.empty());
        CHECK(!plan.should_prompt_at_startup);
      }
      CHECK(ReadFileBytes(real_legacy / "save.dat") == "PRECIOUS_SAVE");
    }
  }

  // 8. Relative dot exe_dir (".", "./", "a/..") must NOT collapse to empty path.
  {
    const fs::path cwd_app = guard.dir / "dot_exe_app";
    CHECK(fs::create_directories(cwd_app, ec) && !ec);
    const fs::path orig_cwd = fs::current_path(ec);
    CHECK(!ec);
    struct CwdGuard {
      fs::path prev;
      ~CwdGuard() {
        if (!prev.empty()) {
          std::error_code restore_ec;
          fs::current_path(prev, restore_ec);
        }
      }
    } cwd_guard{orig_cwd};

    fs::current_path(cwd_app, ec);
    CHECK(!ec);

    for (const fs::path& dot_exe : {fs::path("."), fs::path("./"), fs::path("a/..")}) {
      MergePlanInputs in;
      in.exe_dir = dot_exe;
      in.exe_writable = true;
      in.user_data = legacy_user;
      const MergePlan plan = PlanMerge(in);
      CHECK(plan.items.size() == 1);
      if (plan.items.size() == 1) {
        CHECK(plan.items[0].is_user_data);
        CHECK(plan.items[0].target == fs::path("user"));
      }
      CHECK(plan.should_prompt_at_startup);
    }
  }

  // 9. measure_sizes == false skips recursive byte/file scan while keeping eligibility identical.
  {
    MergePlanInputs in;
    in.exe_dir = exe_dir;
    in.exe_writable = true;
    in.user_data = legacy_user;
    in.game_files = legacy_game;
    in.measure_sizes = false;

    const MergePlan plan = PlanMerge(in);
    CHECK(plan.items.size() == 2);
    if (plan.items.size() == 2) {
      CHECK(plan.items[0].is_user_data);
      CHECK(plan.items[0].bytes == 0);
      CHECK(plan.items[0].files == 0);
      CHECK(plan.items[1].is_game_files);
      CHECK(plan.items[1].bytes == 0);
      CHECK(plan.items[1].files == 0);
    }
    CHECK(plan.extra_bytes_needed == 0);
    CHECK(plan.has_enough_space);
    CHECK(plan.should_prompt_at_startup);

    // Non-empty destination is still excluded when measure_sizes == false.
    const fs::path dst_user = exe_dir / "user";
    CHECK(WriteFileBytes(dst_user / "keep.dat", "k"));
    const MergePlan filtered = PlanMerge(in);
    CHECK(filtered.items.size() == 1);
    if (filtered.items.size() == 1) {
      CHECK(filtered.items[0].is_game_files);
      CHECK(filtered.items[0].bytes == 0);
      CHECK(filtered.items[0].files == 0);
    }
    fs::remove_all(dst_user, ec);
  }
}

static void TestMoveFolder() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() /
                     ("doa4_portable_move_test_" + std::to_string(stamp))};
  std::error_code ec;
  fs::remove_all(guard.dir, ec);
  CHECK(fs::create_directories(guard.dir, ec) && !ec);

  std::atomic<bool> no_cancel{false};

  // 1. Fast path (same volume, force_copy_for_test == false).
  {
    const fs::path src = guard.dir / "fast_src";
    const fs::path dst = guard.dir / "fast_dst";
    CHECK(WriteFileBytes(src / "a.txt", "hello"));
    CHECK(WriteFileBytes(src / "nested" / "b.bin", "world123"));
    CHECK(fs::create_directories(src / "empty_sub", ec) && !ec);

    const MoveResult r = MoveFolder(src, dst, {}, no_cancel, nullptr);
    CHECK(r.outcome == MoveOutcome::kDone);
    CHECK(r.error.empty());
    CHECK(r.cleanup_warning.empty());
    CHECK(!fs::exists(src, ec));
    CHECK(ReadFileBytes(dst / "a.txt") == "hello");
    CHECK(ReadFileBytes(dst / "nested" / "b.bin") == "world123");
    CHECK(fs::is_directory(dst / "empty_sub", ec));
  }

  // 2. Cross-volume staged path (force_copy_for_test == true) with multi-chunk file & progress.
  {
    const fs::path src = guard.dir / "copy_src";
    const fs::path dst = guard.dir / "copy_dst";
    std::string big_payload(2500000, '\0');
    for (size_t i = 0; i < big_payload.size(); ++i) {
      big_payload[i] = static_cast<char>((i * 31 + 7) & 0xFF);
    }
    CHECK(WriteFileBytes(src / "big.bin", big_payload));
    CHECK(WriteFileBytes(src / "sub" / "small.txt", "tiny"));
    CHECK(WriteFileBytes(src / "sub" / "zero.dat", ""));
    CHECK(fs::create_directories(src / "empty_dir", ec) && !ec);

    // Pre-create an abandoned .migrating dir and an empty dst dir to verify both are handled.
    CHECK(WriteFileBytes(guard.dir / "copy_dst.migrating" / "stale.tmp", "old"));
    CHECK(fs::create_directories(dst, ec) && !ec);

    int callbacks = 0;
    uint64_t prev_bytes = 0;
    size_t prev_files = 0;
    MoveProgress last_progress;
    bool monotonic = true;

    MoveOptions opts;
    opts.force_copy_for_test = true;
    const MoveResult r = MoveFolder(src, dst, opts, no_cancel, [&](const MoveProgress& p) {
      ++callbacks;
      if (p.bytes_done < prev_bytes || p.files_done < prev_files) {
        monotonic = false;
      }
      prev_bytes = p.bytes_done;
      prev_files = p.files_done;
      last_progress = p;
    });

    CHECK(r.outcome == MoveOutcome::kDone);
    CHECK(r.error.empty());
    CHECK(r.cleanup_warning.empty());
    CHECK(callbacks > 1);
    CHECK(monotonic);
    CHECK(last_progress.bytes_total == big_payload.size() + 4);
    CHECK(last_progress.bytes_done == last_progress.bytes_total);
    CHECK(last_progress.files_total == 3);
    CHECK(last_progress.files_done == 3);
    CHECK(!last_progress.current_file.empty());
    CHECK(!fs::exists(src, ec));
    CHECK(!fs::exists(guard.dir / "copy_dst.migrating", ec));
    CHECK(ReadFileBytes(dst / "big.bin") == big_payload);
    CHECK(ReadFileBytes(dst / "sub" / "small.txt") == "tiny");
    CHECK(fs::is_regular_file(dst / "sub" / "zero.dat", ec));
    CHECK(fs::file_size(dst / "sub" / "zero.dat", ec) == 0);
    CHECK(fs::is_directory(dst / "empty_dir", ec));
  }

  // 3. verify_xex_sha1: matching succeeds (fast + staged); mismatch fails & cleans up.
  {
    const std::string xex_content = "SYNTHETIC_DOA4_DEFAULT_XEX_PAYLOAD_FOR_TEST";
    const std::string good_sha1 =
        doa4::gamefiles::Sha1Hex(xex_content.data(), xex_content.size());
    const std::string bad_sha1 = "0000000000000000000000000000000000000000";

    // Fast path, good SHA-1.
    {
      const fs::path src = guard.dir / "xex_fast_ok_src";
      const fs::path dst = guard.dir / "xex_fast_ok_dst";
      CHECK(WriteFileBytes(src / "default.xex", xex_content));
      MoveOptions opts;
      opts.verify_xex_sha1 = good_sha1;
      const MoveResult r = MoveFolder(src, dst, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kDone);
      CHECK(!fs::exists(src, ec));
      CHECK(ReadFileBytes(dst / "default.xex") == xex_content);
    }

    // Staged copy path, good SHA-1.
    {
      const fs::path src = guard.dir / "xex_copy_ok_src";
      const fs::path dst = guard.dir / "xex_copy_ok_dst";
      CHECK(WriteFileBytes(src / "default.xex", xex_content));
      MoveOptions opts;
      opts.verify_xex_sha1 = good_sha1;
      opts.force_copy_for_test = true;
      const MoveResult r = MoveFolder(src, dst, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kDone);
      CHECK(!fs::exists(src, ec));
      CHECK(!fs::exists(guard.dir / "xex_copy_ok_dst.migrating", ec));
      CHECK(ReadFileBytes(dst / "default.xex") == xex_content);
    }

    // Fast path, wrong SHA-1 -> kFailed, src untouched, dst absent.
    {
      const fs::path src = guard.dir / "xex_fast_bad_src";
      const fs::path dst = guard.dir / "xex_fast_bad_dst";
      CHECK(WriteFileBytes(src / "default.xex", xex_content));
      MoveOptions opts;
      opts.verify_xex_sha1 = bad_sha1;
      const MoveResult r = MoveFolder(src, dst, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(!r.error.empty());
      CHECK(!fs::exists(dst, ec));
      CHECK(ReadFileBytes(src / "default.xex") == xex_content);
    }

    // Staged copy path, wrong SHA-1 -> kFailed, .migrating removed, src untouched.
    {
      const fs::path src = guard.dir / "xex_copy_bad_src";
      const fs::path dst = guard.dir / "xex_copy_bad_dst";
      CHECK(WriteFileBytes(src / "default.xex", xex_content));
      MoveOptions opts;
      opts.verify_xex_sha1 = bad_sha1;
      opts.force_copy_for_test = true;
      const MoveResult r = MoveFolder(src, dst, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(!r.error.empty());
      CHECK(!fs::exists(dst, ec));
      CHECK(!fs::exists(guard.dir / "xex_copy_bad_dst.migrating", ec));
      CHECK(ReadFileBytes(src / "default.xex") == xex_content);
    }

    // Missing default.xex when verify_xex_sha1 is set -> kFailed on both paths.
    {
      const fs::path src = guard.dir / "xex_missing_src";
      const fs::path dst = guard.dir / "xex_missing_dst";
      CHECK(WriteFileBytes(src / "other.bin", "data"));
      MoveOptions opts;
      opts.verify_xex_sha1 = good_sha1;
      CHECK(MoveFolder(src, dst, opts, no_cancel, nullptr).outcome == MoveOutcome::kFailed);
      CHECK(!fs::exists(dst, ec));
      opts.force_copy_for_test = true;
      CHECK(MoveFolder(src, dst, opts, no_cancel, nullptr).outcome == MoveOutcome::kFailed);
      CHECK(!fs::exists(dst, ec));
      CHECK(!fs::exists(guard.dir / "xex_missing_dst.migrating", ec));
      CHECK(ReadFileBytes(src / "other.bin") == "data");
    }
  }

  // 4. Cancel mid-copy -> kCancelled, dst & .migrating absent, src intact.
  {
    const fs::path src = guard.dir / "cancel_src";
    const fs::path dst = guard.dir / "cancel_dst";
    CHECK(WriteFileBytes(src / "file1.bin", std::string(1500000, 'A')));
    CHECK(WriteFileBytes(src / "file2.bin", std::string(1500000, 'B')));

    // Already cancelled before starting.
    {
      std::atomic<bool> pre_cancel{true};
      MoveOptions opts;
      opts.force_copy_for_test = true;
      const MoveResult r = MoveFolder(src, dst, opts, pre_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kCancelled);
      CHECK(!fs::exists(dst, ec));
      CHECK(!fs::exists(guard.dir / "cancel_dst.migrating", ec));
    }

    std::atomic<bool> cancel{false};
    int callbacks = 0;
    MoveOptions opts;
    opts.force_copy_for_test = true;
    const MoveResult r = MoveFolder(src, dst, opts, cancel, [&](const MoveProgress&) {
      ++callbacks;
      cancel.store(true, std::memory_order_release);
    });

    CHECK(callbacks >= 1);
    CHECK(r.outcome == MoveOutcome::kCancelled);
    CHECK(!fs::exists(dst, ec));
    CHECK(!fs::exists(guard.dir / "cancel_dst.migrating", ec));
    CHECK(fs::file_size(src / "file1.bin", ec) == 1500000);
    CHECK(fs::file_size(src / "file2.bin", ec) == 1500000);
  }

  // 5. Refusals: missing src, non-empty dst, ancestor/descendant collisions, trailing slash copy.
  {
    // Non-existent src.
    {
      const MoveResult r = MoveFolder(guard.dir / "nope", guard.dir / "nope_dst", {}, no_cancel,
                                      nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(!r.error.empty());
    }
    // Non-empty dst.
    {
      const fs::path src = guard.dir / "refuse_src";
      const fs::path dst = guard.dir / "refuse_nonempty_dst";
      CHECK(WriteFileBytes(src / "s.txt", "src_data"));
      CHECK(WriteFileBytes(dst / "d.txt", "dst_data"));

      const MoveResult r = MoveFolder(src, dst, {}, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(!r.error.empty());
      CHECK(ReadFileBytes(src / "s.txt") == "src_data");
      CHECK(ReadFileBytes(dst / "d.txt") == "dst_data");
    }
    // dst inside src, dst == src, and src inside dst.
    {
      const fs::path parent = guard.dir / "collision_parent";
      const fs::path child = parent / "child";
      CHECK(WriteFileBytes(child / "f.txt", "keep"));

      CHECK(MoveFolder(parent, parent, {}, no_cancel, nullptr).outcome == MoveOutcome::kFailed);
      CHECK(MoveFolder(parent, parent / "sub_dst", {}, no_cancel, nullptr).outcome ==
            MoveOutcome::kFailed);
      CHECK(MoveFolder(child, parent, {}, no_cancel, nullptr).outcome == MoveOutcome::kFailed);
      CHECK(ReadFileBytes(child / "f.txt") == "keep");
    }
    // Trailing slash on dst uses sibling .migrating and succeeds cleanly.
    {
      const fs::path src = guard.dir / "trailing_src";
      const fs::path dst = guard.dir / "trailing_dst";
      CHECK(WriteFileBytes(src / "ok.txt", "trail"));
      MoveOptions opts;
      opts.force_copy_for_test = true;
      const MoveResult r = MoveFolder(src, dst / "", opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kDone);
      CHECK(!fs::exists(src, ec));
      CHECK(!fs::exists(guard.dir / "trailing_dst.migrating", ec));
      CHECK(ReadFileBytes(dst / "ok.txt") == "trail");
    }
  }

  // 6. Symlink safety during staged copy (file symlink, directory symlink, and src as symlink).
  {
    const fs::path outside_file = guard.dir / "outside_secret.txt";
    CHECK(WriteFileBytes(outside_file, "SECRET_DO_NOT_COPY"));

    const fs::path src = guard.dir / "symlink_src";
    const fs::path dst = guard.dir / "symlink_dst";
    CHECK(WriteFileBytes(src / "normal.txt", "normal"));

    std::error_code sym_ec;
    fs::create_symlink(outside_file, src / "evil_link.txt", sym_ec);
#ifndef _WIN32
    CHECK(!sym_ec);
#endif
    if (!sym_ec) {
      MoveOptions opts;
      opts.force_copy_for_test = true;
      const MoveResult r = MoveFolder(src, dst, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(!r.error.empty());
      CHECK(!fs::exists(dst, ec));
      CHECK(!fs::exists(guard.dir / "symlink_dst.migrating", ec));
      CHECK(ReadFileBytes(outside_file) == "SECRET_DO_NOT_COPY");
      CHECK(ReadFileBytes(src / "normal.txt") == "normal");
      CHECK(fs::is_symlink(fs::symlink_status(src / "evil_link.txt", ec)));
    }

    // Directory symlink cycle inside src.
    const fs::path cyc_src = guard.dir / "symlink_cycle_src";
    const fs::path cyc_dst = guard.dir / "symlink_cycle_dst";
    CHECK(WriteFileBytes(cyc_src / "ok.txt", "ok"));
    std::error_code dsym_ec;
    fs::create_directory_symlink(cyc_src, cyc_src / "loop_back", dsym_ec);
#ifndef _WIN32
    CHECK(!dsym_ec);
#endif
    if (!dsym_ec) {
      MoveOptions opts;
      opts.force_copy_for_test = true;
      const MoveResult r = MoveFolder(cyc_src, cyc_dst, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(!r.error.empty());
      CHECK(!fs::exists(cyc_dst, ec));
      CHECK(!fs::exists(guard.dir / "symlink_cycle_dst.migrating", ec));
      CHECK(ReadFileBytes(cyc_src / "ok.txt") == "ok");
    }

    // Source itself is a symlink -> refused without touching target.
    const fs::path real_dir = guard.dir / "real_target_dir";
    const fs::path link_src = guard.dir / "link_as_src";
    const fs::path link_dst = guard.dir / "link_as_dst";
    CHECK(WriteFileBytes(real_dir / "keep.txt", "safe"));
    std::error_code lsrc_ec;
    fs::create_directory_symlink(real_dir, link_src, lsrc_ec);
#ifndef _WIN32
    CHECK(!lsrc_ec);
#endif
    if (!lsrc_ec) {
      const MoveResult r = MoveFolder(link_src, link_dst, {}, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(!r.error.empty());
      CHECK(!fs::exists(link_dst, ec));
      CHECK(ReadFileBytes(real_dir / "keep.txt") == "safe");
    }

    // Symlinked ancestor overlap regression: src = real_root/legacy,
    // dst = alias_root/legacy/app/user (where alias_root -> real_root).
    // Both fast path and forced staged copy must refuse without deleting src!
    {
      const fs::path real_root = guard.dir / "move_anc_real";
      const fs::path real_legacy = real_root / "legacy";
      const fs::path real_app = real_legacy / "app";
      const fs::path alias_root = guard.dir / "move_anc_alias";
      CHECK(WriteFileBytes(real_legacy / "save.dat", "DO_NOT_LOSE"));
      CHECK(fs::create_directories(real_app, ec) && !ec);

      std::error_code anc_ec;
      fs::create_directory_symlink(real_root, alias_root, anc_ec);
#ifndef _WIN32
      CHECK(!anc_ec);
#endif
      if (!anc_ec) {
        const fs::path alias_dst = alias_root / "legacy" / "app" / "user";
        const MoveResult r_fast = MoveFolder(real_legacy, alias_dst, {}, no_cancel, nullptr);
        CHECK(r_fast.outcome == MoveOutcome::kFailed);
        CHECK(!r_fast.error.empty());
        CHECK(!fs::exists(alias_dst, ec));
        CHECK(ReadFileBytes(real_legacy / "save.dat") == "DO_NOT_LOSE");

        MoveOptions opts;
        opts.force_copy_for_test = true;
        const MoveResult r_copy = MoveFolder(real_legacy, alias_dst, opts, no_cancel, nullptr);
        CHECK(r_copy.outcome == MoveOutcome::kFailed);
        CHECK(!r_copy.error.empty());
        CHECK(!fs::exists(alias_dst, ec));
        CHECK(!fs::exists(alias_root / "legacy" / "app" / "user.migrating", ec));
        CHECK(ReadFileBytes(real_legacy / "save.dat") == "DO_NOT_LOSE");

        // Also reverse: alias src == real dst.
        const MoveResult r_eq = MoveFolder(alias_root / "legacy", real_legacy, {}, no_cancel,
                                           nullptr);
        CHECK(r_eq.outcome == MoveOutcome::kFailed);
        CHECK(ReadFileBytes(real_legacy / "save.dat") == "DO_NOT_LOSE");
      }
    }
  }

  // 7. Relative dot paths (".", "./", "a/..") must not collapse to empty path in MoveFolder.
  {
    const fs::path dot_dir = guard.dir / "move_dot_cwd";
    CHECK(WriteFileBytes(dot_dir / "keep.txt", "alive"));
    const fs::path orig_cwd = fs::current_path(ec);
    CHECK(!ec);
    struct CwdGuard {
      fs::path prev;
      ~CwdGuard() {
        if (!prev.empty()) {
          std::error_code restore_ec;
          fs::current_path(prev, restore_ec);
        }
      }
    } cwd_guard{orig_cwd};

    fs::current_path(dot_dir, ec);
    CHECK(!ec);

    for (const fs::path& dot_src : {fs::path("."), fs::path("./"), fs::path("a/..")}) {
      const MoveResult r = MoveFolder(dot_src, fs::path("child_dst"), {}, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed);
      CHECK(r.error.find("empty") == std::string::npos);
      CHECK(r.error.find("overlapping") != std::string::npos);
    }
    CHECK(ReadFileBytes(dot_dir / "keep.txt") == "alive");
  }
}

static void TestCleanUpMigratingAtStart() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() /
                     ("doa4_portable_cleanup_test_" + std::to_string(stamp))};
  std::error_code ec;
  fs::remove_all(guard.dir, ec);
  CHECK(fs::create_directories(guard.dir, ec) && !ec);

  const fs::path exe_dir = guard.dir / "app";
  CHECK(WriteFileBytes(exe_dir / "user.migrating" / "foo", "partial_user"));
  CHECK(WriteFileBytes(exe_dir / "game.migrating" / "bar", "partial_game"));
  CHECK(WriteFileBytes(exe_dir / "user" / "save.dat", "REAL_SAVE"));
  CHECK(WriteFileBytes(exe_dir / "game" / "default.xex", "REAL_GAME"));

  const std::vector<std::string> notes = CleanUpMigratingAtStart(exe_dir);
  CHECK(notes.size() == 2);
  for (const auto& note : notes) {
    CHECK(!note.empty());
  }
  CHECK(!fs::exists(exe_dir / "user.migrating", ec));
  CHECK(!fs::exists(exe_dir / "game.migrating", ec));
  CHECK(ReadFileBytes(exe_dir / "user" / "save.dat") == "REAL_SAVE");
  CHECK(ReadFileBytes(exe_dir / "game" / "default.xex") == "REAL_GAME");

  // Clean exe_dir -> empty vector; empty exe_dir -> empty vector.
  const std::vector<std::string> second = CleanUpMigratingAtStart(exe_dir);
  CHECK(second.empty());
  CHECK(ReadFileBytes(exe_dir / "user" / "save.dat") == "REAL_SAVE");
  CHECK(CleanUpMigratingAtStart(fs::path{}).empty());
}

// ---- a kill or a power cut at any step of "move to portable" ----
//
// A child process runs the move and leaves by _Exit at step N, as a kill would: no destructor, no clean-up. The parent
// then does what the next start does and looks for the saves. N goes up until the child gets through.

static int g_stop_at = 0;
static int g_step = 0;
static void StopAtStep(const char*, const fs::path&) {
  if (++g_step == g_stop_at) std::_Exit(77);
}

struct Pc {
  fs::path root;
  fs::path exe_dir() const { return root / "app"; }
  fs::path old_user() const { return root / "old" / "user data"; }
  fs::path old_game() const { return root / "old" / "disc"; }
  fs::path settings() const { return exe_dir() / "settings.txt"; }  // stands for dead_or_alive_4.toml: "<user>\n<game>\n"
};

static std::string SaveSetting(const Pc& pc, bool user_data) {
  const std::string text = ReadFileBytes(pc.settings());
  const size_t nl = text.find('\n');
  const std::string user = user_data ? "" : text.substr(0, nl);
  const std::string game = user_data ? text.substr(nl + 1) : "game\n";
  return doa4::durable::WriteFile(pc.settings(), user + "\n" + game);
}

static const std::vector<std::pair<std::string, std::string>> kSaves = {
    {"save.dat", "PROGRESS"}, {"photos/album/1.bin", std::string(5000, 'p')}, {"costumes/a.pak", "SUIT"}};
static const std::vector<std::pair<std::string, std::string>> kGame = {{"default.xex", "XEX"}, {"data/big.afs", "AFS"}};

static bool Holds(const fs::path& dir, const std::vector<std::pair<std::string, std::string>>& files) {
  for (const auto& [name, bytes] : files) {
    if (ReadFileBytes(dir / name) != bytes) return false;
  }
  return true;
}

// `saved`: the settings name the old user folder (the setup did); else it is the older versions' folder, found by itself.
static void MakePc(const Pc& pc, bool saved) {
  std::error_code ec;
  fs::remove_all(pc.root, ec);
  for (const auto& [name, bytes] : kSaves) CHECK(WriteFileBytes(pc.old_user() / name, bytes));
  for (const auto& [name, bytes] : kGame) CHECK(WriteFileBytes(pc.old_game() / name, bytes));
  CHECK(WriteFileBytes(pc.settings(), (saved ? doa4::Utf8Generic(pc.old_user()) : std::string()) + "\n" +
                                          doa4::Utf8Generic(pc.old_game()) + "\n"));
}

static std::vector<MoveResult> MoveBoth(const Pc& pc, bool copy) {
  std::vector<MoveResult> out;
  const std::atomic<bool> no_cancel{false};
  for (const bool user_data : {true, false}) {
    MergeItem item;
    item.label = user_data ? "saves" : "game files";
    item.source = user_data ? pc.old_user() : pc.old_game();
    item.target = pc.exe_dir() / (user_data ? "user" : "game");
    item.is_user_data = user_data;
    item.is_game_files = !user_data;
    MoveOptions opts;
    opts.force_copy_for_test = copy;
    opts.commit = [&pc, user_data] { return SaveSetting(pc, user_data); };
    out.push_back(MoveItem(pc.exe_dir(), item, opts, no_cancel, nullptr));
  }
  return out;
}

static std::vector<std::string> CleanUpLikeAStart(const Pc& pc) {
  std::vector<std::string> notes = CleanUpMigratingAtStart(pc.exe_dir());
  for (std::string& line : FinishInterruptedMove(pc.exe_dir(), [&pc](bool user_data) { return SaveSetting(pc, user_data); })) {
    notes.push_back(std::move(line));
  }
  return notes;
}

// The folders the next start uses, chosen by the game's own functions.
struct Found {
  fs::path user;
  fs::path game;
};
static Found ChooseLikeAStart(const Pc& pc) {
  const std::string text = ReadFileBytes(pc.settings());
  const size_t nl = text.find('\n');
  UserDataInputs in;
  in.exe_dir = pc.exe_dir();
  in.legacy_dir = pc.old_user();
  in.saved_dir = doa4::PathFromUtf8(text.substr(0, nl));
  in.exe_writable = IsDirWritable(in.exe_dir);
  in.portable_has_content = DirHasContent(in.exe_dir / "user");
  in.legacy_has_content = DirHasContent(in.legacy_dir);
  std::string game = text.substr(nl + 1);
  while (!game.empty() && game.back() == '\n') game.pop_back();
  return {ResolveUserData(in).path,
          doa4::gamefiles::ChooseStartPath({}, ResolveSavedPath(in.exe_dir, doa4::PathFromUtf8(game)), doa4::gamefiles::HasXex,
                                           in.exe_dir / "game").path};
}

// A child's work: "move" or "start", left at step `stop_at`.
static int RunChild(const std::string& what, const fs::path& root, bool copy, int stop_at) {
  const Pc pc{root};
  g_stop_at = stop_at;
  doa4::durable::SetTraceForTest(StopAtStep);
  if (what == "move") {
    for (const MoveResult& r : MoveBoth(pc, copy)) {
      if (r.outcome != MoveOutcome::kDone) return 3;
    }
  }
  if (what == "start") CleanUpLikeAStart(pc);
  return 0;
}

static std::string g_exe;
// Runs `what` in a child that leaves at step `stop_at`. True when it was stopped there, false when it got through.
static bool StoppedChild(const char* what, const Pc& pc, bool copy, int stop_at) {
#ifdef _WIN32
  std::wstring cmd = L"\"" + doa4::PathFromUtf8(g_exe).wstring() + L"\" --child " + fs::path(what).wstring() + L" \"" +
                     pc.root.wstring() + L"\" " + (copy ? L"1 " : L"0 ") + std::to_wstring(stop_at);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  DWORD code = 0;
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    CHECK(!"the child did not start");
    return false;
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
#else
  const pid_t pid = fork();
  if (pid == 0) std::_Exit(RunChild(what, pc.root, copy, stop_at));
  int status = 0;
  waitpid(pid, &status, 0);
  const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
  CHECK(code == 77 || code == 0);
  return code == 77;
}

static void TestMoveCutAtEveryStep() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() / ("doa4_portable_cut_test_" + std::to_string(stamp))};
  const Pc pc{guard.dir};
  for (const bool copy : {false, true}) {
    for (const bool saved : {true, false}) {
      int cuts = 0;
      for (int n = 1; n < 400; ++n) {
        MakePc(pc, saved);
        const bool stopped = StoppedChild("move", pc, copy, n);
        // the next start may be cut as well, at any of its own steps
        for (int m = 1; stopped && m < 50 && StoppedChild("start", pc, copy, m); ++m) {
        }
        CleanUpLikeAStart(pc);
        const Found found = ChooseLikeAStart(pc);
        const bool ok = Holds(found.user, kSaves) && Holds(found.game, kGame);
        if (!ok) std::printf("  copy=%d saved=%d cut at step %d: saves %s, game %s\n", copy, saved, n,
                             doa4::Utf8(found.user).c_str(), doa4::Utf8(found.game).c_str());
        CHECK(ok);
        // and it stays so: nothing is left to do for the start after it
        CHECK(CleanUpLikeAStart(pc).empty());
        CHECK(ChooseLikeAStart(pc).user == found.user);
        if (!stopped) {
          CHECK(found.user == pc.exe_dir() / "user" && found.game == pc.exe_dir() / "game");
          CHECK(!fs::exists(pc.old_user()) && !fs::exists(pc.old_game()));
          break;
        }
        ++cuts;
      }
      std::printf("  copy=%d saved=%d: %d cuts\n", copy, saved, cuts);
      CHECK(cuts >= (copy ? 20 : 10));
    }
  }
}

// What a kill cannot show: bytes that were written but never reached the disk. So the order of the steps is checked too.
static std::vector<std::string> g_order;
static void TestMoveFlushesBeforeItCounts() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() / ("doa4_portable_order_test_" + std::to_string(stamp))};
  const Pc pc{guard.dir};
  const auto at = [](const std::string& step) {
    return size_t(std::find(g_order.begin(), g_order.end(), step) - g_order.begin());
  };
  for (const bool copy : {false, true}) {
    MakePc(pc, true);
    g_order.clear();
    doa4::durable::SetTraceForTest([](const char* step, const fs::path& p) {
      g_order.push_back(std::string(step) + " " + p.filename().string());
    });
    const std::vector<MoveResult> r = MoveBoth(pc, copy);
    doa4::durable::SetTraceForTest(nullptr);
    CHECK(r[0].outcome == MoveOutcome::kDone && r[1].outcome == MoveOutcome::kDone);
    const size_t note = at("rename moving_to_portable.txt");
    const size_t arrived = at("rename user");
    const size_t setting = at("rename settings.txt");
    CHECK(note < arrived && arrived < setting && setting < g_order.size());
    CHECK(at("remove moving_to_portable.txt") > setting && at("remove moving_to_portable.txt") < g_order.size());
    CHECK(at("rename game") > at("remove moving_to_portable.txt"));  // the game files start when the saves are done
    if (copy) {
      for (const char* name : {"flush save.dat", "flush 1.bin", "flush a.pak"}) CHECK(at(name) < arrived);
      for (const char* name : {"flush default.xex", "flush big.afs"}) CHECK(at(name) < at("rename game"));
      CHECK(setting < at("remove user data") && at("remove user data") < g_order.size());
    }
  }
}

#if defined(_WIN32)
// A virus scanner reads each new file for a moment and lets nobody write to it meanwhile: the move waits for it, but for
// all files together no longer than MoveOptions::flush_patience_ms.
static void TestMoveWaitsForAScanner() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() / ("doa4_portable_scanner_test_" + std::to_string(stamp))};
  const Pc pc{guard.dir};
  const std::atomic<bool> no_cancel{false};
  for (const uint32_t patience_ms : {30000u, 400u}) {
    MakePc(pc, true);
    std::vector<std::thread> scans;
    std::string last;
    const auto progress = [&](const MoveProgress& p) {
      const std::string head = "Writing to the disk: ";
      if (!p.current_file.starts_with(head) || p.current_file == last) return;
      last = p.current_file;
      const fs::path file = pc.exe_dir() / "user.migrating" / p.current_file.substr(head.size());
      const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
      CHECK(h != INVALID_HANDLE_VALUE);
      scans.emplace_back([h] {
        Sleep(250);
        CloseHandle(h);
      });
    };
    MoveOptions opts;
    opts.force_copy_for_test = true;
    opts.flush_patience_ms = patience_ms;
    const MoveResult r = MoveFolder(pc.old_user(), pc.exe_dir() / "user", opts, no_cancel, progress);
    for (std::thread& t : scans) t.join();
    if (patience_ms > 1000) {
      CHECK(r.outcome == MoveOutcome::kDone);
      if (!r.error.empty()) std::printf("  %s\n", r.error.c_str());
      CHECK(scans.size() == kSaves.size() && Holds(pc.exe_dir() / "user", kSaves));
    } else {  // 3 files of 250 ms each are more than 400 ms
      CHECK(r.outcome == MoveOutcome::kFailed && r.error.find("Could not write the copy to the disk") == 0);
      CHECK(Holds(pc.old_user(), kSaves) && !fs::exists(pc.exe_dir() / "user"));
    }
  }
}
#endif

static void TestMoveWhenTheSettingCannotBeSaved() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() / ("doa4_portable_unsaved_test_" + std::to_string(stamp))};
  const Pc pc{guard.dir};
  const std::atomic<bool> no_cancel{false};
  const fs::path note = pc.exe_dir() / "moving_to_portable.txt";
  for (const bool copy : {false, true}) {
    MergeItem item;
    item.source = pc.old_user();
    item.target = pc.exe_dir() / "user";
    item.is_user_data = true;
    MoveOptions opts;
    opts.force_copy_for_test = copy;
    {  // undone: the old folder is whole and in use, nothing is left in the portable folder
      MakePc(pc, true);
      opts.commit = [] { return std::string("disk full"); };
      const MoveResult r = MoveItem(pc.exe_dir(), item, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kFailed && r.error.find("disk full") != std::string::npos);
      CHECK(Holds(pc.old_user(), kSaves) && !fs::exists(item.target) && !fs::exists(note));
      CHECK(!fs::exists(pc.exe_dir() / "user.migrating"));
      CHECK(ChooseLikeAStart(pc).user == pc.old_user());
    }
    {  // not even that works (something took the old place): the files stay where they are, and the next start sets it
      MakePc(pc, true);
      opts.commit = [&] {
        if (!copy) WriteFileBytes(pc.old_user(), "in the way");
        if (copy) fs::create_directories(pc.exe_dir() / "user.migrating" / "in the way");
        return std::string("disk full");
      };
      const MoveResult r = MoveItem(pc.exe_dir(), item, opts, no_cancel, nullptr);
      CHECK(r.outcome == MoveOutcome::kDone && r.setting_unsaved);
      CHECK(r.cleanup_warning.find("disk full") != std::string::npos);
      CHECK(fs::exists(note));
      // the next start cannot save it either: the note stays for the one after
      CHECK(FinishInterruptedMove(pc.exe_dir(), [](bool) { return std::string("disk full"); }).size() >= 1);
      CHECK(fs::exists(note));
      CleanUpLikeAStart(pc);
      CHECK(!fs::exists(note));
      CHECK(ChooseLikeAStart(pc).user == pc.exe_dir() / "user" && Holds(pc.exe_dir() / "user", kSaves));
    }
  }
  {  // the note itself cannot be written: nothing was touched
    MakePc(pc, true);
    MergeItem item;
    item.source = pc.old_user();
    item.target = pc.exe_dir() / "user";
    item.is_user_data = true;
    MoveOptions opts;
    opts.commit = [&pc] { return SaveSetting(pc, true); };
    fs::create_directories(note / "x");
    const MoveResult r = MoveItem(pc.exe_dir(), item, opts, no_cancel, nullptr);
    CHECK(r.outcome == MoveOutcome::kFailed && !r.error.empty());
    CHECK(Holds(pc.old_user(), kSaves) && !fs::exists(item.target));
  }
}

static void TestNoteOfAnotherKind() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  TempDirGuard guard{fs::temp_directory_path() / ("doa4_portable_note_test_" + std::to_string(stamp))};
  const Pc pc{guard.dir};
  const fs::path note = pc.exe_dir() / "moving_to_portable.txt";
  int saves = 0;
  const auto save = [&saves](bool) {
    ++saves;
    return std::string();
  };
  CHECK(FinishInterruptedMove(fs::path{}, save).empty());
  // no note: a portable folder in normal use is nobody's unfinished move, and a chosen folder stays chosen
  MakePc(pc, true);
  CHECK(WriteFileBytes(pc.exe_dir() / "user" / "save.dat", "REAL"));
  CHECK(FinishInterruptedMove(pc.exe_dir(), save).empty() && saves == 0);
  // a note that says nothing this version knows: dropped, no setting touched
  for (const char* text : {"", "garbage", "doa4 move 9\nuser\nD:/x\n", "doa4 move 1\nphotos\nD:/x\n"}) {
    CHECK(WriteFileBytes(note, text));
    CHECK(FinishInterruptedMove(pc.exe_dir(), save).size() == 1);
    CHECK(!fs::exists(note) && saves == 0);
  }
  CHECK(ReadFileBytes(pc.exe_dir() / "user" / "save.dat") == "REAL");
}

// The repository's root: works whether __FILE__ is absolute (Windows .bat) or repo-relative (POSIX runner, cwd tests/host).
static fs::path RepoRoot() {
  const fs::path file(__FILE__);
  return file.is_absolute() ? file.parent_path().parent_path().parent_path() : fs::path("..") / "..";
}

// The app side, read from the source: the recovery runs between the first read of the settings and the choice of the
// folder, and the dialog moves by MoveItem with a commit.
static void TestAppFinishesTheMoveBeforeItChooses() {
  const fs::path src = RepoRoot() / "src";
  const std::string app = ReadFileBytes(src / "dead_or_alive_4_app.h");
  const size_t clean = app.find("doa4::portable::CleanUpMigratingAtStart(");
  const size_t read = app.find("doa4::sdk::LoadLocalCvarsFromToml(ConfigPath())");
  const size_t finish = app.find("doa4::portable::FinishInterruptedMove(");
  const size_t choose = app.find("doa4::portable::ResolveUserData(");
  CHECK(finish != std::string::npos && choose != std::string::npos);
  CHECK(clean < read && read < finish && finish < choose);
  const std::string dialog = ReadFileBytes(src / "doa4_portable_dialog.cpp");
  CHECK(dialog.find("portable::MoveItem(host_.exe_dir") != std::string::npos);
  CHECK(dialog.find("portable::MoveFolder(") == std::string::npos);
  CHECK(dialog.find("opts.commit = ") != std::string::npos);
}

int main(int argc, char** argv) {
#ifdef _WIN32
  if (int count = 0; wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count)) {
    if (count == 6 && fs::path(args[1]) == "--child") {
      return RunChild(fs::path(args[2]).string(), args[3], fs::path(args[4]) == "1", _wtoi(args[5]));
    }
    LocalFree(args);
  }
#endif
  g_exe = argc > 0 ? argv[0] : "";
  TestIsInsideOrEqual();
  TestResolveAndFormatSavedPath();
  TestFilesystemHelpers();
  TestResolveUserData();
  TestPlanMerge();
  TestMoveFolder();
  TestCleanUpMigratingAtStart();
  TestMoveCutAtEveryStep();
  TestMoveFlushesBeforeItCounts();
#if defined(_WIN32)
  TestMoveWaitsForAScanner();
#endif
  TestMoveWhenTheSettingCannotBeSaved();
  TestNoteOfAnotherKind();
  TestAppFinishesTheMoveBeforeItChooses();

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}

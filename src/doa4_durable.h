// Files that must survive a power cut: the one place that writes a file in a single step. The bytes go to <path>.tmp, are
// flushed to the disk, and only then take the file's name by one replacing rename. Without the flush the rename can
// reach the disk before the bytes do, and the file comes back empty after a cut.
// No SDK, no ImGui; host-tested (tests/host/toml_upsert_host_test.cpp, update_notice_host_test.cpp).
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace doa4::durable {

// `path` := `bytes`, by way of <path>.tmp as described above (Linux: the folder is flushed too, so that the rename itself
// is on the disk). After a kill or a power cut at any moment `path` holds its old bytes or the new ones, never a part.
// Returns "" on success, else why it failed (naming the file), with `path` untouched and no .tmp left.
std::string WriteFile(const std::filesystem::path& path, std::string_view bytes);

// Tests only: called after each step that worked, in order: "write", "flush", "rename" (with the file's new name) and, on
// Linux, "flush-dir". Returns the function that was set before; null switches it off.
using TraceFn = void (*)(const char* step, const std::filesystem::path& path);
TraceFn SetTraceForTest(TraceFn fn);

}  // namespace doa4::durable

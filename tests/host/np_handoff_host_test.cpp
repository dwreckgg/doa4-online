// Host test for src/net/np_handoff.cpp (the session hand-off: the host's save copy, seed, delay and guest-visible
// settings, carried across the restart into a session). Built and run by run_np_handoff_test.bat;
// "np_handoff_host_test.exe -v" prints each check group before it runs, so a crash (the build uses the standard
// library's hardening mode, which fast-fails an out-of-range index) names the group it happened in.
//
// The joiner writes files named and sized by a REMOTE host, so every path and size rule below is a security
// boundary and is tested with the hostile input, not only with the honest one.
//
// Every expected value is derived independently of the code under test:
//  - the layout is pinned by a hand-derived byte string (kGolden) and a byte-by-byte encoder of the documented
//    layout in this file (Raw / Encode), which can also write what Pack refuses (a bad name, a lying length);
//  - the limits are the brief's numbers (16 files, 262,144 / 300,000 bytes, 120-byte names, 6 components);
//  - the allowed name characters are a literal string, not a predicate copied from the code;
//  - the guest-setting names are pinned from the census (EVERY cvar the SDK's src defines, decided
//    by reading its uses): the carried list, the not-carried list with a family tag each, the total, and the trust
//    class with its defaults; the last test scans the real SDK and port sources and fails if a defined cvar is in
//    neither list, a listed one is not defined, or a trust-class default differs from the SDK's own.

#include "../../src/net/np_handoff.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/doa4_hotkeys.h"
#include "../../src/doa4_language.h"
#include "../../src/doa4_suits_bust.h"
#include "../../src/doa4_tweaks.h"
#include "../../src/doa4_vanilla.h"

namespace ho = doa4::np::handoff;
namespace lang = doa4::language;
namespace bust = doa4::suits::bust;
namespace rules = doa4::np::rules;
using Bytes = std::vector<uint8_t>;

static int g_checks = 0;
static int g_failures = 0;
static bool g_verbose = false;
static const char* g_group = "";
static std::string g_ctx;
// Variadic: a check may carry commas outside parentheses (a braced initialiser, template arguments).
#define CHECK(...)                                                                                       \
  do {                                                                                                   \
    ++g_checks;                                                                                          \
    if (!(__VA_ARGS__)) {                                                                                \
      std::printf("FAIL %s:%d [%s] %s: %s\n", __FILE__, __LINE__, g_group, g_ctx.c_str(), #__VA_ARGS__); \
      std::fflush(stdout); /* a later check may crash (a hardened out-of-range read) */                  \
      ++g_failures;                                                                                      \
    }                                                                                                    \
  } while (0)

// Names the checks that follow: a FAIL line carries it, so a red check is attributable to a rule.
static void Group(const char* name) {
  g_group = name;
  g_ctx.clear();
  if (g_verbose) {
    std::printf("group: %s\n", name);
    std::fflush(stdout);
  }
}

// ---- helpers (independent of the code under test) ----

static std::span<const uint8_t> S(const Bytes& b) { return std::span<const uint8_t>(b.data(), b.size()); }
static bool Has(const std::string& hay, std::string_view needle) { return hay.find(needle) != std::string::npos; }

static rules::Endpoint Ep(int a, int b, int c, int d, unsigned port) {
  rules::Endpoint e;
  e.ip = {uint8_t(a), uint8_t(b), uint8_t(c), uint8_t(d)};
  e.port = uint16_t(port);
  return e;
}

struct Rng {  // xorshift64: a seeded, reproducible stream
  uint64_t x;
  explicit Rng(uint64_t seed) : x(seed) {}
  uint64_t Next() {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
  }
  size_t Below(size_t n) { return size_t(Next() % n); }
};

// A non-uniform byte pattern: a shifted, swapped or truncated copy differs from the original.
static Bytes Pattern(size_t n, unsigned seed) {
  Bytes b(n);
  for (size_t i = 0; i < n; ++i) b[i] = uint8_t(i * 7 + i / 251 + seed * 13);
  return b;
}

// The save prefix and the two real file names of the brief (the profile XUID is a constant of the SDK,
// sdk src/system/xam/user_profile.cpp:28; 544307D1 is DOA4's title id).
static const std::string kPre = "B13EBABEBABEBABE/544307D1/";
static const std::string kUps = kPre + "00000001/ups.dat/ups.dat";
static const std::string kHdr = kPre + "Headers/00000001/ups.dat.header";

// ---- the census as data (fix round 1) ----
// Generated by np_runs/t4/census.py from the classification of sdk-np1 b2bd3ac (each cvar's reason is in the Task 4
// report's table) and pinned here: the carried list in the order GuestSettingNames() uses, EVERY other cvar the
// SDK's src defines with a family tag, the port's host-only names, and the trust class with its defaults. The last
// test scans the real SDK and port sources: an SDK merge that adds a cvar turns it red until someone classifies the
// cvar (a name in one of the lists here and, if carried, in np_handoff.cpp).
// generated by np_runs/t4/census.py from the classification of sdk-np1 b2bd3ac: the carried list (the order of
// GuestSettingNames()), the not-carried list with a family tag each, and the port's host-only names
static const char* const kSdkNames[] = {
    "user_language", "user_country", "license_mask", "cl",
    "xex_apply_patches", "kernel_debug_monitor", "kernel_cert_monitor", "kernel_pix",
    "rexcrt_heap_enable", "rexcrt_heap_size_mb", "protect_zero", "protect_on_release",
    "scribble_heap", "ignore_thread_priorities", "ignore_thread_affinities", "allow_game_relative_writes",
    "clock_no_scaling", "clock_source_raw", "video_mode_width", "video_mode_height",
    "video_mode_refresh_rate", "resolution", "window_width", "window_height",
    "vsync", "readback_resolve", "readback_resolve_half_pixel_offset", "readback_memexport",
    "readback_memexport_fast", "d3d12_readback_resolve", "d3d12_readback_memexport", "vulkan_readback_resolve",
    "vulkan_readback_memexport", "query_occlusion_fake_sample_count", "occlusion_query_enable", "clear_memory_page_state",
    "gpu_upload_prefetch", "gpu_submit_snapshot", "async_shader_compilation", "audio_maxqframes",
};
struct NotCarried {
  const char* name;
  const char* family;
};
static const NotCarried kSdkNotCarried[] = {
    {"anisotropic_override", "gpu-render"},
    {"audio_follow_speed", "audio-out"},
    {"audio_mute", "audio-out"},
    {"audio_speakers", "audio-out"},
    {"audio_volume", "audio-out"},
    {"backward_scan_limit", "codegen"},
    {"cache_path", "path"},
    {"cheap_physical_protect", "memory"},  // 0.3.8: host memory protection calls only (game state byte-identical off and on); first of its group
    {"d3d12_adapter", "gpu-backend"},
    {"d3d12_allow_variable_refresh_rate_and_tearing", "present"},
    {"d3d12_bindless", "gpu-budget"},
    {"d3d12_break_on_error", "gpu-backend"},
    {"d3d12_break_on_warning", "gpu-backend"},
    {"d3d12_clear_depth_via_drawing", "gpu-backend"},
    {"d3d12_clear_depth_via_drawing_intel", "gpu-backend"},
    {"d3d12_constant_alpha_blend_factor", "gpu-render"},  // 0.3.8: picture only (blend factor of constant-alpha draws); resolved pixels can reach guest memory (readback_resolve=some), no game logic known to read them
    {"d3d12_debug", "gpu-backend"},
    {"d3d12_dxbc_disasm", "log"},
    {"d3d12_dxbc_disasm_dxilconv", "log"},
    {"d3d12_gpu_timing", "log"},  // GPU transfer trial: only logs the per-frame GPU time line
    {"d3d12_pipeline_creation_threads", "gpu-budget"},
    {"d3d12_queue_priority", "gpu-backend"},
    {"d3d12_submit_on_primary_buffer_end", "gpu-budget"},
    {"d3d12_tessellation_wireframe", "gpu-render"},
    {"d3d12_tiled_shared_memory", "gpu-budget"},
    {"depth_float24_convert_in_pixel_shader", "gpu-render"},
    {"depth_float24_round", "gpu-render"},
    {"depth_transfer_not_equal_test", "gpu-render"},
    {"direct_host_resolve", "gpu-render"},
    {"draw_resolution_scale_x", "render-scale"},
    {"draw_resolution_scale_y", "render-scale"},
    {"draw_resolution_scaled_texture_offsets", "gpu-render"},
    {"dump_path", "log"},
    {"dump_shaders", "log"},
    {"dump_source", "log"},
    {"dxbc_source_map", "log"},
    {"dxbc_switch", "gpu-render"},
    {"execute_unclipped_draw_vs_on_cpu", "gpu-render"},
    {"execute_unclipped_draw_vs_on_cpu_for_psi_render_backend", "gpu-render"},
    {"execute_unclipped_draw_vs_on_cpu_with_scissor", "gpu-render"},
    {"ffmpeg_verbose", "log"},
    {"force_1x_msaa", "gpu-render"},
    {"force_convert_line_loops_to_strips", "gpu-render"},
    {"force_convert_quad_lists_to_triangle_lists", "gpu-render"},
    {"force_convert_triangle_fans_to_lists", "gpu-render"},
    {"fullscreen", "window"},
    {"fullscreen_exclusive", "window"},  // Task 9: presentation only (DXGI exclusive fullscreen on the host's own monitor)
    {"fullscreen_exclusive_mode", "window"},  // Task 9c: presentation only (the host monitor's mode; never the guest's video mode)
    {"game_data_root", "path"},
    {"gamma_render_target_as_unorm16", "gpu-render"},
    {"gpu_3d_to_2d_texture", "gpu-render"},
    {"gpu_allow_invalid_fetch_constants", "gpu-render"},
    {"gpu_debug_markers", "log"},
    {"gpu_refresh_stretch_ms", "gpu-budget"},  // N2 probe: host-timing test switch, default 0; its run computed records equal to the run without it
    {"gpu_submit_snapshot_check", "log"},  // submit snapshot diagnostic: counts and logs only
    {"guide_button", "input"},
    {"half_pixel_offset", "gpu-render"},
    {"headless", "excluded"},
    {"hid_mappings_file", "input"},
    {"host_present_from_non_ui_thread", "present"},
    {"input_backend", "input"},
    {"keybind_a", "input"},
    {"keybind_b", "input"},
    {"keybind_back", "input"},
    {"keybind_dpad_down", "input"},
    {"keybind_dpad_left", "input"},
    {"keybind_dpad_right", "input"},
    {"keybind_dpad_up", "input"},
    {"keybind_guide", "input"},
    {"keybind_left_shoulder", "input"},
    {"keybind_left_trigger", "input"},
    {"keybind_lstick_down", "input"},
    {"keybind_lstick_left", "input"},
    {"keybind_lstick_press", "input"},
    {"keybind_lstick_right", "input"},
    {"keybind_lstick_up", "input"},
    {"keybind_right_shoulder", "input"},
    {"keybind_right_trigger", "input"},
    {"keybind_rstick_press", "input"},
    {"keybind_start", "input"},
    {"keybind_x", "input"},
    {"keybind_y", "input"},
    {"log_file", "log"},
    {"log_flush_interval", "log"},
    {"log_high_frequency_kernel_calls", "log"},
    {"log_level", "log"},
    {"log_max_file_size_mb", "log"},
    {"log_max_files", "log"},
    {"log_noisy", "log"},
    {"log_verbose", "log"},
    {"max_blocks_per_function", "codegen"},
    {"max_discovery_iterations", "codegen"},
    {"max_eh_ip_map_entries", "codegen"},
    {"max_eh_states", "codegen"},
    {"max_eh_try_blocks", "codegen"},
    {"max_file_size_bytes", "codegen"},
    {"max_jump_table_entries", "codegen"},
    {"max_resolve_iterations", "codegen"},
    {"max_seh_scope_entries", "codegen"},
    {"max_vtable_iterations", "codegen"},
    {"mnk_mode", "input"},
    {"mnk_sensitivity", "input"},
    {"mnk_user_index", "input"},
    {"monitor", "window"},
    {"mrt_edram_used_range_clamp_to_min", "gpu-render"},
    {"native_2x_msaa", "gpu-render"},
    {"native_stencil_value_output", "gpu-backend"},
    {"native_stencil_value_output_d3d12_intel", "gpu-backend"},
    {"non_seamless_cube_map", "gpu-render"},
    {"pad_calibration_p1", "input"},
    {"pad_calibration_p2", "input"},
    {"pad_calibration_p3", "input"},
    {"pad_calibration_p4", "input"},
    {"pad_fresh_read", "input"},
    {"pad_remap_p1", "input"},
    {"pad_remap_p2", "input"},
    {"pad_remap_p3", "input"},
    {"pad_remap_p4", "input"},
    {"pad_vibration_p1", "input"},
    {"pad_vibration_p2", "input"},
    {"pad_vibration_p3", "input"},
    {"pad_vibration_p4", "input"},
    {"perf_log_csv", "log"},
    {"physical_protect_timing", "log"},  // 0.3.8: only logs the physical protect stats line
    {"pre_mask_resolve_l2_block", "gpu-render"},
    {"present_allow_overscan_cutoff", "present"},
    {"present_before_vblank_wait", "present"},  // Task 8: host present timing only (the guest's order is unchanged)
    {"present_cas_additional_sharpness", "present"},
    {"present_dither", "present"},
    {"present_effect", "present"},
    {"present_fsr_max_upsampling_passes", "present"},
    {"present_fsr_quality_mode", "present"},
    {"present_fsr_sharpness_reduction", "present"},
    {"present_letterbox", "present"},
    {"present_render_pass_clear", "present"},
    {"present_safe_area_x", "present"},
    {"present_safe_area_y", "present"},
    {"present_vsync", "present"},  // Task 9b: presentation only (presented on the UI thread; never changes guest timing or memory; not the guest's vsync)
    {"primitive_processor_cache_min_indices", "gpu-budget"},
    {"progress_log_frequency", "codegen"},
    {"render_target_path_d3d12", "gpu-backend"},
    {"render_target_path_vulkan", "gpu-backend"},
    {"resolution_scale", "render-scale"},
    {"resolve_resolution_scale_fill_half_pixel_offset", "gpu-render"},
    {"snorm16_render_target_full_range", "gpu-render"},
    {"store_shaders", "gpu-budget"},
    {"swap_post_effect", "post"},
    {"texture_cache_memory_limit_hard", "gpu-budget"},
    {"texture_cache_memory_limit_render_to_texture", "gpu-budget"},
    {"texture_cache_memory_limit_soft", "gpu-budget"},
    {"texture_cache_memory_limit_soft_lifetime", "gpu-budget"},
    {"trace_gpu_prefix", "log"},
    {"trace_gpu_stream", "log"},
    {"unlocked_damp", "present"},        // unlocked frame rate: presentation only; never carried online
    {"unlocked_frame_rate", "present"},  // unlocked frame rate: presentation only; never carried online
    {"update_data_root", "path"},
    {"use_fuzzy_alpha_epsilon", "gpu-render"},
    {"user_data_root", "path"},
    {"video_driver", "window"},
    {"vulkan_allow_present_mode_fifo_relaxed", "present"},
    {"vulkan_allow_present_mode_immediate", "present"},
    {"vulkan_allow_present_mode_mailbox", "present"},
    {"vulkan_async_skip_incomplete_frames", "gpu-budget"},
    {"vulkan_device", "gpu-backend"},
    {"vulkan_dynamic_rendering", "gpu-budget"},
    {"vulkan_force_convert_quad_lists_to_triangle_lists", "gpu-render"},
    {"vulkan_force_expand_point_sprites_in_vs", "gpu-render"},
    {"vulkan_force_expand_rectangle_lists_in_vs", "gpu-render"},
    {"vulkan_log_debug_messages", "gpu-backend"},
    {"vulkan_pipeline_creation_threads", "gpu-budget"},
    {"vulkan_prefer_fill_mode_non_solid", "gpu-backend"},
    {"vulkan_prefer_fragment_stores_and_atomics", "gpu-backend"},
    {"vulkan_prefer_geometry_shader", "gpu-backend"},
    {"vulkan_prefer_vertex_pipeline_stores_and_atomics", "gpu-backend"},
    {"vulkan_require_fill_mode_non_solid", "gpu-backend"},
    {"vulkan_require_fragment_stores_and_atomics", "gpu-backend"},
    {"vulkan_require_geometry_shader", "gpu-backend"},
    {"vulkan_require_vertex_pipeline_stores_and_atomics", "gpu-backend"},
    {"vulkan_sparse_shared_memory", "gpu-budget"},
    {"vulkan_submit_on_primary_buffer_end", "gpu-budget"},
    {"vulkan_tessellation_wireframe", "gpu-render"},
    {"vulkan_validation_enabled", "gpu-backend"},
    {"window_client_size", "window"},  // Task 9c: presentation only (the window's client size; unlike window_width it never feeds the guest)
    {"writable_executable_memory", "unused"},
    {"xma_trace", "log"},  // look-around Task 3: a diagnostic trace of XMA contexts into the log; reads guest state, writes none
};
// (Task 9 adds the Online tab's netplay_* settings: each player's own network preferences; the input delay a session
// uses travels in the hand-off itself, not as a guest setting.)
// doa4_suits_full_bust is carried (Task 5, kPortCarried): no longer read since the "Age:" box (Part B), but kept so old
// recordings and hand-offs, which hold its line, still apply. doa4_bust_age_on and doa4_bust_age are carried (Part B,
// ruling A35): their rescale writes guest memory, so both PCs run the host's box and age.
// doa4_suits_import_pending: a player's own start-up state; never carried into a session.
// doa4_doa2u_import_pending and doa4_doa2u_source (DOA2U one-pick, Task 5): the same for the DOA2U import, a player's
// own start-up state and a path on this PC; never carried. What a session loads is the library's checksum, not these.
// doa4_skip_intro (update G6, Task 14, ruling R50): not carried; a session skips every movie on both PCs (kMovie), and the
// intro rule never applies in a session (doa4_intro_skip.h), so both sides are equal by construction.
// doa4_discord_status (2026-11-11): not carried, host-only; the Discord status talks to the Discord app on this PC and
// touches no guest memory.
// doa4_update_notice (update G7, Task 15): not carried, host-only; a session relaunch never checks or shows the notice
// (doa4_update_notice.h), and nothing it does touches guest memory.
// doa4_idle_waits (issue #4, CPU heat): not carried, host-only; it changes only the host time between the guest's own checks
// (the loader and fence waits sleep instead of spinning), never a guest-visible value: a fight recorded with it off and with
// it on is equal on every digest frame, sweep block and progress counter (ou_runs/cpu det_off / det_on, 2026-11-11).
// doa4_colour_costumes_dir (colour costumes, plan D1): not carried, host-only; it names a folder on this PC, and what a
// session reads from that folder changes texture bytes only (every colour entry is overlaid with its file or a stand-in
// of the same size, and the table rows are compiled in), so the two PCs' tables are equal whatever each one's folder is.
static const char* const kPortNotCarried[] = {"doa4_game_files", "doa4_suits_import_pending", "doa4_show_fps", "doa4_show_hitboxes", "doa4_frame_data", "doa4_frame_data_tint", "doa4_freecam_enabled", "doa4_freecam_pause_on_enter", "doa4_freecam_look_sens", "doa4_freecam_pad_binds", "doa4_freecam_key_binds", "doa4_skip_intro", "doa4_discord_status", "doa4_update_notice", "doa4_idle_waits", "doa4_low_latency_sync", "doa4_disable_native_msaa", "doa4_photo_auto","doa4_photo_dir", "doa4_photo_format", "doa4_user_data",
                                              "doa4_colour_costumes_dir",
                                              // never carried: a window setting of this PC (the fullscreen hotkey's mode)
                                              "doa4_fullscreen_last",
                                              // DOA2U one-pick (Task 5): the import's own start-up state, never sent
                                              "doa4_doa2u_import_pending", "doa4_doa2u_source",
                                              // portable folder migration: local start-up prompt and merge flag, never sent
                                              "doa4_portable_prompt_done", "doa4_portable_merge_pending",
                                              // DOA3 one-pick (Task 9): the import's own start-up state, never sent
                                              "doa4_doa3_import_pending", "doa4_doa3_source",
                                              // never sent: a lobby-only setting; a match process ignores it
                                              "doa4_vanilla_only",
                                              // never sent: the lobby's own view of the imported costumes
                                              "doa4_hide_duplicate_costumes",
                                              // host-only DOAX2 accessories toggle in Extras; never carried
                                              "doa4_doax2_accessories",
                                              // never sent: the button pictures of this PC (doa4_button_prompts.h)
                                              "doa4_button_prompts",
                                              // never sent: lobby-only settings (doa4_ultrawide.h); a match process runs 16:9
                                              // and story mode never runs in one
                                              "doa4_aspect_ratio", "doa4_skippable_endings",
                                              // offline local player name override; never carried into a netplay session
                                              "doa4_player_name",
                                              // host-only music (BGM) mute toggle beside Volume; never carried
                                              "doa4_mute_music",
                                              // host-only Extras toggle for Story Mode random CPU costumes; never carried
                                              "doa4_story_random_cpu_costumes",
                                              // host-only Friends tab toast notification toggles; never carried
                                              "doa4_friends_notices", "doa4_friends_online_notices",
                                              // host-only Online Chat overlay & keybind settings; never carried
                                              "doa4_chat_always_show", "doa4_chat_always_hide", "doa4_chat_position",
                                              "doa4_chat_open_key", "doa4_chat_close_key",
                                              "netplay_port", "netplay_delay_auto", "netplay_delay", "netplay_last_join",
                                              "netplay_match_box", "netplay_upnp",
                                              // local tuning of DOA ONLINE rooms (match-wait Task 5), never carried
                                              "rpo_match_wait_ms", "rpo_match_repeats", "rpo_match_scope",
                                              // lockstep port B3: the host's worker order; the hand-off carries its result as the
                                              // typed byte worker_order, never the key's text
                                              "netplay_worker_order",
                                              // rollback M3: host-only rollback settings; carried as Handoff::rollback_window (v5)
                                              "netplay_rollback", "netplay_rollback_window",
                                              // DOA ONLINE lobby rollback (Option A): local lobby-rollback toggle & window cap, never carried
                                              "rpo_rollback", "rpo_rollback_window",
                                              // DOA ONLINE Create Lobby Max Ping preference: local room-creation UI setting, never carried
                                              "online_create_max_ping",
                                              // DOA ONLINE Create Lobby one-time Alpha-152 notice seen flag: local UI setting, never carried
                                              "online_alpha152_notice_seen"};
// the trust class: carried settings whose non-default value weakens a boundary of the PC that applies it
struct Trusted {
  const char* name;
  const char* default_text;
};
static const Trusted kTrusted[] = {
    {"cl", ""},
    {"xex_apply_patches", "false"},
    {"kernel_debug_monitor", "false"},
    {"kernel_cert_monitor", "false"},
    {"kernel_pix", "false"},
    {"rexcrt_heap_enable", "false"},
    {"rexcrt_heap_size_mb", "256"},
    {"protect_zero", "true"},
    {"ignore_thread_priorities", "true"},
    {"ignore_thread_affinities", "true"},
    {"allow_game_relative_writes", "false"},
};
static constexpr size_t kSdkCount = sizeof(kSdkNames) / sizeof(kSdkNames[0]);
static constexpr size_t kSdkNotCarriedCount = sizeof(kSdkNotCarried) / sizeof(kSdkNotCarried[0]);
static constexpr size_t kPortNotCarriedCount = sizeof(kPortNotCarried) / sizeof(kPortNotCarried[0]);
static constexpr size_t kTrustedCount = sizeof(kTrusted) / sizeof(kTrusted[0]);
static constexpr size_t kSdkTotal = 225;  // the distinct cvar names the SDK's src defines at that commit (+1 Task 8, +1 Task 9, +1 Task 9b, +2 Task 9c, +1 audio_volume, +2 GPU trial diagnostics, +1 gpu_upload_prefetch, +1 pad_fresh_read, +2 Intel depth clear, +1 the SDL window's video_driver, +2 cheap physical protect, +1 constant-alpha blend, +4 pad vibration, +2 submit snapshot, +1 audio_follow_speed, +1 look-around Task 3 xma_trace, +2 unlocked frame rate, +1 force_1x_msaa, +4 pad calibration)

// The expected names: the carried list, then the Extras tweak cvars of the tweaks module.
// The port's own carried settings beyond the tweaks: they change guest memory and are no trust matter (np_handoff.cpp
// kPortSettings). doa4_bust_age_on and doa4_bust_age (Part B): both PCs run the host's "Age:" box and age; the old
// doa4_suits_full_bust stays carried so a recording that holds its line still applies. doa4_language and doa4_subtitles
// (update G1): in a session both PCs boot with the host's language and subtitles; the pair stays last.
static const char* const kPortCarried[] = {"doa4_suits_full_bust", "doa4_bust_age_on", "doa4_bust_age", "doa4_language",
                                           "doa4_subtitles"};
static constexpr size_t kPortCarriedCount = sizeof(kPortCarried) / sizeof(kPortCarried[0]);

static std::vector<std::string> ExpectedNames() {
  std::vector<std::string> v(kSdkNames, kSdkNames + kSdkCount);
  for (const doa4::tweaks::Tweak& t : doa4::tweaks::AllTweaks()) v.push_back(t.cvar);
  for (const char* n : kPortCarried) v.push_back(n);
  return v;
}

// The trust-class default of `name` (pinned above), if it is in the class.
static bool IsTrusted(const std::string& name, std::string* default_text = nullptr) {
  for (const Trusted& t : kTrusted) {
    if (name == t.name) {
      if (default_text) *default_text = t.default_text;
      return true;
    }
  }
  return false;
}

// A fake cvar store: values with the shapes real ones have (booleans, numbers, a path-like string, an empty
// string, a value holding '=', one holding spaces and ';'). A trust-class setting holds its default: what a host
// that has not changed it holds, and the only value a session accepts.
static std::map<std::string, std::string> Store() {
  static const char* const kValues[] = {"true", "false", "0", "1280", "60.000000", "none", "a=b", "", " spaced value ",
                                        "x;y;z", "-1", "some"};
  std::map<std::string, std::string> m;
  size_t i = 0;
  for (const std::string& n : ExpectedNames()) {
    std::string def;
    m[n] = IsTrusted(n, &def) ? def : std::string(kValues[i % (sizeof(kValues) / sizeof(kValues[0]))]);
    ++i;
  }
  return m;
}
// The value of `n` in the fake store, or a sentinel (never .at(): a throw in a check ends the run, #0422).
static std::string Val(const std::map<std::string, std::string>& m, const std::string& n) {
  auto it = m.find(n);
  return it == m.end() ? std::string("<missing>") : it->second;
}
static std::string ExpectedText(const std::map<std::string, std::string>& m) {
  std::string t;
  for (const std::string& n : ExpectedNames()) t += n + "=" + Val(m, n) + "\n";
  return t;
}
// A valid settings text (every carried name once, trust-class settings at their default), built from the pinned list.
static std::string GoodText() { return ExpectedText(Store()); }
// GoodText with the value of one setting replaced.
static std::string TextWith(const std::string& name, const std::string& value) {
  std::map<std::string, std::string> m = Store();
  m[name] = value;
  return ExpectedText(m);
}
// GoodText grown to exactly `total` bytes by padding the value of `resolution` (not a trust-class setting).
static std::string PaddedText(size_t total) {
  std::string text = GoodText();
  const size_t at = text.find("resolution=");
  const size_t eol = at == std::string::npos ? at : text.find('\n', at);
  if (eol != std::string::npos && total > text.size()) text.insert(eol, std::string(total - text.size(), 'g'));
  return text;
}

// The encoder of the documented layout: it writes whatever it is given (bad names, lying lengths), byte by byte.
struct RawFile {
  std::string name;
  Bytes data;
  std::optional<uint16_t> name_len;  // a lie about the name length
  std::optional<uint32_t> data_len;  // a lie about the data length
};
struct Raw {
  std::string magic = "D4HO";
  uint16_t version = 5;
  uint64_t build = 0x1122334455667788ull;
  std::string release = "netplay-v1.0.3";
  std::optional<uint16_t> release_len;
  uint8_t role = 1;
  uint8_t delay = 3;
  uint16_t local_port = 7201;
  std::array<uint8_t, 4> ip = {203, 0, 113, 7};
  uint16_t peer_port = 7200;
  uint32_t token = 0xCAFEF00Du;
  uint64_t seed = 0x0102030405060708ull;
  uint8_t suit_state = 2;
  uint8_t suit_holders = 1;     // kMixed, only the host
  uint8_t worker_order = 1;     // serial (version 4): not the default 0, so a writer that drops the field is seen
  uint8_t rollback_window = 6;  // version 5: non-zero, so a writer that drops the field is seen
  std::string guest = GoodText();
  std::optional<uint32_t> guest_len;
  std::optional<uint32_t> count;
  std::vector<RawFile> files;
};
static void PutLe(Bytes* b, uint64_t v, int n) {
  for (int i = 0; i < n; ++i) b->push_back(uint8_t(v >> (8 * i)));
}
static void PutText(Bytes* b, const std::string& s) { b->insert(b->end(), s.begin(), s.end()); }
static Bytes Encode(const Raw& r) {
  Bytes b;
  PutText(&b, r.magic);
  PutLe(&b, r.version, 2);
  PutLe(&b, r.build, 8);
  PutLe(&b, r.release_len ? *r.release_len : r.release.size(), 2);
  PutText(&b, r.release);
  PutLe(&b, r.role, 1);
  PutLe(&b, r.delay, 1);
  PutLe(&b, r.local_port, 2);
  b.insert(b.end(), r.ip.begin(), r.ip.end());
  PutLe(&b, r.peer_port, 2);
  PutLe(&b, r.token, 4);
  PutLe(&b, r.seed, 8);
  PutLe(&b, r.suit_state, 1);
  PutLe(&b, r.suit_holders, 1);
  PutLe(&b, r.worker_order, 1);
  PutLe(&b, r.rollback_window, 1);
  PutLe(&b, r.guest_len ? *r.guest_len : r.guest.size(), 4);
  PutText(&b, r.guest);
  PutLe(&b, r.count ? *r.count : r.files.size(), 4);
  for (const RawFile& f : r.files) {
    PutLe(&b, f.name_len ? *f.name_len : f.name.size(), 2);
    PutText(&b, f.name);
    PutLe(&b, f.data_len ? *f.data_len : f.data.size(), 4);
    b.insert(b.end(), f.data.begin(), f.data.end());
  }
  return b;
}
static Raw RawOf(std::vector<RawFile> files) {
  Raw r;
  r.files = std::move(files);
  return r;
}

// The packed size by the documented layout: 50 fixed bytes + release + guest + per file (2 + name + 4 + data).
static size_t ExpectedSize(const ho::Handoff& h) {
  size_t n = 50 + h.release.size() + h.guest_settings.size();
  for (const ho::File& f : h.files) n += 2 + f.name.size() + 4 + f.data.size();
  return n;
}

static ho::Handoff Full() {
  ho::Handoff h;
  h.build = 0x1122334455667788ull;
  h.release = "netplay-v1.0.3";
  h.role = ho::Role::kJoiner;
  h.delay = 3;
  h.local_port = 7201;
  h.peer = Ep(203, 0, 113, 7, 7200);
  h.session_token = 0xCAFEF00Du;
  h.seed = 0x0102030405060708ull;
  h.guest_settings = GoodText();
  h.files.push_back({kUps, Pattern(81920, 1)});
  h.files.push_back({kHdr, Pattern(328, 2)});
  return h;
}

// Every field of two hand-offs, one check each.
static void CheckSame(const ho::Handoff& a, const ho::Handoff& b) {
  CHECK(a.build == b.build);
  CHECK(a.release == b.release);
  CHECK(a.role == b.role);
  CHECK(a.delay == b.delay);
  CHECK(a.local_port == b.local_port);
  CHECK(a.peer == b.peer);
  CHECK(a.session_token == b.session_token);
  CHECK(a.seed == b.seed);
  CHECK(a.suit_state == b.suit_state);
  CHECK(a.suit_holders == b.suit_holders);
  CHECK(a.worker_order == b.worker_order);
  CHECK(a.rollback_window == b.rollback_window);
  CHECK(a.guest_settings == b.guest_settings);
  CHECK(a.files.size() == b.files.size());
  for (size_t i = 0; i < a.files.size() && i < b.files.size(); ++i) {
    CHECK(a.files[i].name == b.files[i].name);
    CHECK(a.files[i].data == b.files[i].data);
  }
}

static bool IsEmpty(const ho::Handoff& h) {
  return h.build == 0 && h.release.empty() && h.role == ho::Role::kHost && h.delay == 2 && h.local_port == 0 &&
         h.peer == rules::Endpoint{} && h.session_token == 0 && h.seed == 0 && h.worker_order == 0 &&
         h.rollback_window == 0 && h.guest_settings.empty() && h.files.empty();
}

// A hand-off that is not empty in any field (and small, so a loop can build one per call): Unpack must leave
// it empty when it refuses.
static ho::Handoff GoldenHandoff();
static ho::Handoff Dirty() {
  ho::Handoff h = GoldenHandoff();
  h.files.push_back({kPre + "dirty", Pattern(5, 9)});
  return h;
}

// Unpacks `b` into a pre-filled hand-off and checks that a refusal leaves nothing behind.
static std::string UnpackRefusal(const Bytes& b) {
  ho::Handoff out = Dirty();
  const std::string why = ho::Unpack(S(b), &out);
  if (!why.empty()) CHECK(IsEmpty(out));
  return why;
}

// =====================================================================================================
// The layout, round trips, truncation
// =====================================================================================================

// Hand-derived from the documented layout (np_handoff.h), not by running Pack: "D4HO", u16 version 5, u64 build,
// text release "v1", u8 role 1, u8 delay 3, u16 local port 7201 (0x1C21), peer 203.0.113.7, u16 peer port 7200
// (0x1C20), u32 token 0xCAFEF00D, u64 seed, u8 suit_state 2 (kMixed), u8 suit_holders 1 (the host), u8 worker_order 1 (serial),
// u8 rollback_window 6,
// u32 guest length + the settings text (GoodText: every carried name once,
// built from the pinned list), u32 file count 1, then the file: u16 name length 27 (26-byte prefix + "x"), the name,
// u32 data length 3, 09 08 07. 88 bytes plus the text.
static Bytes Golden() {
  Bytes g = {0x44, 0x34, 0x48, 0x4F,                                                  // "D4HO"
             0x05, 0x00,                                                              // version 5
             0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,                          // build
             0x02, 0x00, 0x76, 0x31,                                                  // "v1"
             0x01, 0x03,                                                              // role joiner, delay 3
             0x21, 0x1C,                                                              // local port 7201
             0xCB, 0x00, 0x71, 0x07,                                                  // peer ip 203.0.113.7
             0x20, 0x1C,                                                              // peer port 7200
             0x0D, 0xF0, 0xFE, 0xCA,                                                  // token
             0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,                          // seed
             0x02,                                                                    // suit_state kMixed
             0x01,                                                                    // suit_holders: the host
             0x01,                                                                    // worker_order: serial
             0x06,                                                                    // rollback_window: 6
             };
  const std::string text = GoodText();  // u32 length, then the text
  for (int k = 0; k < 4; ++k) g.push_back(uint8_t(text.size() >> (8 * k)));
  g.insert(g.end(), text.begin(), text.end());
  const Bytes files = {0x01, 0x00, 0x00, 0x00,  // one file
                       0x1B, 0x00};             // name length 27
  g.insert(g.end(), files.begin(), files.end());
  const std::string name = kPre + "x";
  g.insert(g.end(), name.begin(), name.end());
  const Bytes tail = {0x03, 0x00, 0x00, 0x00, 0x09, 0x08, 0x07};
  g.insert(g.end(), tail.begin(), tail.end());
  return g;
}
static ho::Handoff GoldenHandoff() {
  ho::Handoff h;
  h.build = 0x1122334455667788ull;
  h.release = "v1";
  h.role = ho::Role::kJoiner;
  h.delay = 3;
  h.local_port = 7201;
  h.peer = Ep(203, 0, 113, 7, 7200);
  h.session_token = 0xCAFEF00Du;
  h.seed = 0x0102030405060708ull;
  h.suit_state = rules::SuitSession::kMixed;
  h.suit_holders = 1;
  h.worker_order = 1;
  h.rollback_window = 6;
  h.guest_settings = GoodText();
  h.files.push_back({kPre + "x", {9, 8, 7}});
  return h;
}

// Task 5: the session's swimsuit state. Each value round-trips; a value that is none of the three is refused by Pack and by
// Unpack (a joiner reads a remote host's byte); a cut packet is refused like any other (TestTruncation's sweep has the field).
static void TestSuitState() {
  Group("suit state: every value round-trips, at its place");
  for (const rules::SuitSession v : {rules::SuitSession::kNone, rules::SuitSession::kSame, rules::SuitSession::kMixed}) {
    const uint8_t holders = v == rules::SuitSession::kNone ? 0 : v == rules::SuitSession::kSame ? 3 : 2;
    ho::Handoff h = GoldenHandoff();
    h.suit_state = v;
    h.suit_holders = holders;
    const Bytes packed = ho::Pack(h);
    CHECK(!packed.empty());
    CHECK(packed.size() == ExpectedSize(h));
    ho::Handoff out;
    CHECK(ho::Unpack(packed, &out).empty());
    CHECK(out.suit_state == v);
    CHECK(out.suit_holders == holders);
    Raw r = RawOf({{kPre + "x", {9, 8, 7}}});
    r.release = "v1";
    r.suit_state = uint8_t(v);
    r.suit_holders = holders;
    CHECK(Encode(r) == packed);  // the byte sits where the layout says, by hand
    CHECK(ho::Pack(out) == packed);
  }
  CHECK(ho::Handoff{}.suit_state == rules::SuitSession::kNone);  // a hand-off nobody set a state on is today's session
  CHECK(ho::Handoff{}.suit_holders == 0);

  Group("suit holders: every value that matches its state round-trips; one that contradicts it is refused both ways");
  {
    using SS = rules::SuitSession;
    const struct { SS state; uint8_t holders; bool ok; } cases[] = {
        {SS::kNone, 0, true},  {SS::kNone, 1, false}, {SS::kNone, 3, false},
        {SS::kSame, 3, true},  {SS::kSame, 1, false}, {SS::kSame, 0, false},
        {SS::kMixed, 1, true}, {SS::kMixed, 2, true}, {SS::kMixed, 3, true}, {SS::kMixed, 0, false}, {SS::kMixed, 4, false},
        {SS::kMixed, 255, false}};
    for (const auto& c : cases) {
      g_ctx = "state " + std::to_string(int(c.state)) + " holders " + std::to_string(c.holders);
      ho::Handoff h = GoldenHandoff();
      h.suit_state = c.state;
      h.suit_holders = c.holders;
      CHECK(ho::Pack(h).empty() == !c.ok);
      Raw r = RawOf({{kPre + "x", {9, 8, 7}}});
      r.suit_state = uint8_t(c.state);
      r.suit_holders = c.holders;
      const std::string why = UnpackRefusal(Encode(r));
      if (c.ok) {
        CHECK(why.empty());
      } else {
        CHECK(why == "swimsuit holders that do not match the swimsuit state");
      }
    }
    g_ctx.clear();
  }

  Group("suit state: a value outside the three is refused both ways");
  for (const unsigned bad : {3u, 4u, 255u}) {
    Raw r = RawOf({{kPre + "x", {9, 8, 7}}});
    r.suit_state = uint8_t(bad);
    g_ctx = "suit_state " + std::to_string(bad);
    CHECK(UnpackRefusal(Encode(r)) == "an unknown swimsuit state");
    ho::Handoff h = GoldenHandoff();
    h.suit_state = rules::SuitSession(bad);
    CHECK(ho::Pack(h).empty());
  }
  g_ctx.clear();

  Group("suit state: an old hand-off (version 1 without the state, version 2 without the holders) is refused, not misread");
  for (const uint16_t old : {uint16_t(1), uint16_t(2)}) {
    Raw r = RawOf({{kPre + "x", {9, 8, 7}}});
    r.version = old;
    CHECK(UnpackRefusal(Encode(r)) == "a different hand-off version");
  }
  Group("suit state: a packet cut at the state byte is refused");
  {
    const Bytes packed = ho::Pack(GoldenHandoff());
    const size_t at = 4 + 2 + 8 + 2 + 2 + 1 + 1 + 2 + 4 + 2 + 4 + 8;  // the bytes before it, with the two-byte release text
    CHECK(packed[at] == 2);
    const Bytes cut(packed.begin(), packed.begin() + at);
    CHECK(UnpackRefusal(cut) == "the hand-off is cut short");
  }
}

static void TestLayout() {
  Group("layout: Pack writes the documented bytes (little-endian, in the documented order)");
  const Bytes golden = Golden();
  CHECK(golden.size() == 88 + GoodText().size());
  CHECK(ho::Pack(GoldenHandoff()) == golden);
  CHECK(Encode([] {
          Raw r;
          r.release = "v1";
          r.guest = GoodText();
          r.files.push_back({kPre + "x", {9, 8, 7}, std::nullopt, std::nullopt});
          return r;
        }()) == golden);  // the test's own encoder agrees with the hand-derived bytes
  CHECK(ho::Pack(GoldenHandoff()).size() == ExpectedSize(GoldenHandoff()));
  CHECK(std::string(ho::kSavePrefix) == kPre);

  Group("layout: Unpack reads the documented bytes");
  ho::Handoff out;
  CHECK(ho::Unpack(S(golden), &out).empty());
  CheckSame(out, GoldenHandoff());

  Group("layout: the fields each sit where the layout says (one field changed at a time)");
  {
    const ho::Handoff base = GoldenHandoff();
    const Bytes bb = ho::Pack(base);
    // Byte offsets from the layout: build 6..14, release length 14..16 and text 16..18, role 18, delay 19,
    // local port 20..22, peer ip 22..26, peer port 26..28, token 28..32, seed 32..40.
    auto differs_only_at = [&](const ho::Handoff& h, size_t lo, size_t hi) {
      const Bytes b = ho::Pack(h);
      CHECK(b.size() == bb.size());
      if (b.size() != bb.size()) return;
      size_t first = b.size(), last = 0;
      for (size_t i = 0; i < b.size(); ++i)
        if (b[i] != bb[i]) {
          first = std::min(first, i);
          last = i + 1;
        }
      CHECK(first >= lo && last <= hi && first < last);
    };
    ho::Handoff h = base;
    h.build ^= 0xFF00000000000000ull;
    differs_only_at(h, 6, 14);
    h = base;
    h.role = ho::Role::kHost;
    differs_only_at(h, 18, 19);
    h = base;
    h.delay = 4;
    differs_only_at(h, 19, 20);
    h = base;
    h.local_port = 7202;
    differs_only_at(h, 20, 22);
    h = base;
    h.peer.ip[3] = 8;
    differs_only_at(h, 22, 26);
    h = base;
    h.peer.port = 7201;
    differs_only_at(h, 26, 28);
    h = base;
    h.session_token ^= 0x01000000u;
    differs_only_at(h, 28, 32);
    h = base;
    h.seed ^= 0x0100000000000000ull;
    differs_only_at(h, 32, 40);
    h = base;  // lockstep port B3: suit state 40, suit holders 41, worker order 42, rollback window 43, then guest length
    h.worker_order = 0;
    differs_only_at(h, 42, 43);
    h = base;
    h.rollback_window = 0;
    differs_only_at(h, 43, 44);
  }

  Group("layout (M3): version 5, 50 fixed bytes, rollback_window right after worker_order");
  {
    ho::Handoff h = GoldenHandoff();
    h.suit_holders = 3;  // two different values in the neighbouring bytes, so a swap is seen
    h.worker_order = 1;
    h.rollback_window = 7;
    const Bytes b = ho::Pack(h);
    CHECK(b.size() > 45);
    if (b.size() > 45) {
      CHECK(b[4] == 0x05 && b[5] == 0x00);  // u16 version 5
      CHECK(b[40] == 0x02);                 // suit state kMixed
      CHECK(b[41] == 0x03);                 // suit holders 3
      CHECK(b[42] == 0x01);                 // worker order 1 (serial)
      CHECK(b[43] == 0x07);                 // rollback_window 7
      const size_t guest = size_t(b[44]) | size_t(b[45]) << 8;  // guest length follows at 44 (low 16 bits; GoodText < 64 KB)
      CHECK(guest == h.guest_settings.size());
    }
    size_t variable = h.release.size() + h.guest_settings.size();
    for (const ho::File& f : h.files) variable += 2 + f.name.size() + 4 + f.data.size();
    CHECK(b.size() == 50 + variable);  // fixed part: 4+2+8+2+1+1+2+4+2+4+8+1+1+1+1+4+4
  }
}

static void TestRoundTrip() {
  Group("round trip: the brief's two-file hand-off, field by field");
  const ho::Handoff h = Full();
  const Bytes packed = ho::Pack(h);
  CHECK(!packed.empty());
  CHECK(packed.size() == ExpectedSize(h));
  CHECK(h.files[0].data.size() == 81920 && h.files[1].data.size() == 328);
  ho::Handoff back = Dirty();
  CHECK(ho::Unpack(S(packed), &back).empty());
  CheckSame(back, h);
  CHECK(ho::Pack(back) == packed);  // canonical: packing the unpacked copy gives the same bytes
  CHECK(ho::Pack(h) == packed);     // deterministic

  Group("round trip (B3): worker order 0 and 1 survive Pack, Unpack, Pack");
  for (const uint8_t order : {uint8_t(0), uint8_t(1)}) {
    ho::Handoff x = Full();
    x.worker_order = order;
    const Bytes first = ho::Pack(x);
    ho::Handoff y = Dirty();
    CHECK(!first.empty() && ho::Unpack(S(first), &y).empty());
    g_ctx = "worker order " + std::to_string(order);
    CHECK(y.worker_order == order);
    CHECK(ho::Pack(y) == first);  // the second pack's bytes equal the first's
  }
  g_ctx.clear();
  {
    ho::Handoff zero = Full(), one = Full();
    zero.worker_order = 0;
    one.worker_order = 1;
    CHECK(ho::Pack(zero) != ho::Pack(one));  // the byte is written at all
  }

  Group("round trip: both roles, every delay, no files, a file with no bytes");
  for (ho::Role role : {ho::Role::kHost, ho::Role::kJoiner}) {
    for (int d = 1; d <= 8; ++d) {
      ho::Handoff x = Full();
      x.files.clear();
      x.role = role;
      x.delay = uint8_t(d);
      ho::Handoff y;
      const Bytes b = ho::Pack(x);
      CHECK(!b.empty());
      CHECK(ho::Unpack(S(b), &y).empty());
      CheckSame(y, x);
    }
  }
  {
    ho::Handoff x = Full();
    x.files = {{kPre + "empty.bin", {}}};
    x.release.clear();
    ho::Handoff y;
    const Bytes b = ho::Pack(x);
    CHECK(!b.empty() && ho::Unpack(S(b), &y).empty());
    CheckSame(y, x);
    CHECK(y.files.size() == 1 && y.files[0].data.empty());
  }

  Group("round trip: extreme values of every numeric field");
  {
    ho::Handoff x = Full();
    x.build = ~0ull;
    x.seed = ~0ull;
    x.session_token = 0xFFFFFFFFu;
    x.local_port = 0xFFFF;
    x.peer = Ep(255, 255, 255, 255, 65535);
    ho::Handoff y;
    const Bytes b = ho::Pack(x);
    CHECK(!b.empty() && ho::Unpack(S(b), &y).empty());
    CheckSame(y, x);
    x.build = 0;
    x.seed = 0;
    x.session_token = 1;
    x.local_port = 1;
    x.peer = Ep(0, 0, 0, 1, 1);
    ho::Handoff z;
    const Bytes b2 = ho::Pack(x);
    CHECK(!b2.empty() && ho::Unpack(S(b2), &z).empty());
    CheckSame(z, x);
  }
}

static void TestTruncation() {
  Group("truncation: every strict prefix of the packed bytes is refused as cut short, and leaves nothing behind");
  CHECK(!IsEmpty(Dirty()));  // every refusal below starts from a hand-off that is not empty, so "left empty" is a change
  for (const Bytes& packed : {ho::Pack(Full()), Golden()}) {
    CHECK(packed.size() > 80);
    size_t refused = 0;
    for (size_t cut = 0; cut < packed.size(); ++cut) {
      const Bytes prefix(packed.begin(), packed.begin() + long(cut));
      const std::string why = UnpackRefusal(prefix);
      if (why == "the hand-off is cut short") ++refused;
      else {
        g_ctx = "cut " + std::to_string(cut) + ": " + why;
        CHECK(false);
      }
    }
    CHECK(refused == packed.size());
  }
  g_ctx.clear();

  Group("truncation: the whole bytes are accepted; one trailing byte is refused (the bytes end where the last file does)");
  {
    Bytes b = ho::Pack(Full());
    ho::Handoff out;
    CHECK(ho::Unpack(S(b), &out).empty());
    b.push_back(0);
    CHECK(UnpackRefusal(b) == "extra bytes after the hand-off");
    b.back() = 0x41;
    CHECK(UnpackRefusal(b) == "extra bytes after the hand-off");
    b.insert(b.end(), 1000, 0);
    CHECK(UnpackRefusal(b) == "extra bytes after the hand-off");
  }
  Group("truncation: counts that disagree with the bytes");
  {
    Raw r = RawOf({{kUps, Pattern(10, 1), std::nullopt, std::nullopt}, {kHdr, Pattern(10, 2), std::nullopt, std::nullopt}});
    r.count = 3;  // one file more than there is
    CHECK(UnpackRefusal(Encode(r)) == "the hand-off is cut short");
    r.count = 1;  // one file fewer: the second file's bytes are extra
    CHECK(UnpackRefusal(Encode(r)) == "extra bytes after the hand-off");
    r.count = 2;
    ho::Handoff out;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty() && out.files.size() == 2);
  }
  Group("truncation: no destination");
  {
    const Bytes b = ho::Pack(Full());
    CHECK(ho::Unpack(S(b), nullptr) == "no destination");
  }
}

// =====================================================================================================
// Limits, both sides of every one (#0356)
// =====================================================================================================

static void TestFileCountLimit() {
  Group("limit: 16 files accepted, a 17th refused (Pack and Unpack)");
  for (size_t n : {size_t(1), size_t(15), size_t(16)}) {
    ho::Handoff h = Full();
    h.files.clear();
    for (size_t i = 0; i < n; ++i) h.files.push_back({kPre + "f" + std::to_string(i), Pattern(10 + i, unsigned(i))});
    const Bytes b = ho::Pack(h);
    ho::Handoff out;
    g_ctx = std::to_string(n) + " files";
    CHECK(!b.empty() && ho::Unpack(S(b), &out).empty());
    CheckSame(out, h);
  }
  g_ctx.clear();
  CHECK(ho::kMaxFiles == 16);
  {
    ho::Handoff h = Full();
    h.files.clear();
    for (size_t i = 0; i < 17; ++i) h.files.push_back({kPre + "f" + std::to_string(i), Pattern(10, unsigned(i))});
    CHECK(ho::Pack(h).empty());
    Raw r;
    for (size_t i = 0; i < 17; ++i) r.files.push_back({kPre + "f" + std::to_string(i), Pattern(10, unsigned(i)), std::nullopt, std::nullopt});
    CHECK(UnpackRefusal(Encode(r)) == "too many files");
    r.files.pop_back();  // the same bytes with 16: the control (the refusal is the count, nothing else)
    ho::Handoff out;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty() && out.files.size() == 16);
    // the count field alone: 17 with no file after it is refused for the count, not as cut short; so is a huge one
    Raw c;
    c.count = 17;
    CHECK(UnpackRefusal(Encode(c)) == "too many files");
    c.count = 0xFFFFFFFFu;
    CHECK(UnpackRefusal(Encode(c)) == "too many files");
    c.count = 0x80000000u;
    CHECK(UnpackRefusal(Encode(c)) == "too many files");
    c.count = 16;  // 16 promised, none present
    CHECK(UnpackRefusal(Encode(c)) == "the hand-off is cut short");
  }
}

static void TestFileSizeLimit() {
  Group("limit: a 262,144-byte file accepted, 262,145 refused (Pack and Unpack)");
  CHECK(ho::kMaxFileBytes == 262144);
  {
    ho::Handoff h = Full();
    h.files = {{kUps, Pattern(262144, 3)}};
    const Bytes b = ho::Pack(h);
    ho::Handoff out;
    CHECK(!b.empty() && b.size() < ho::kMaxPackedBytes);  // the per-file limit is what the next case hits
    CHECK(ho::Unpack(S(b), &out).empty());
    CheckSame(out, h);
    h.files[0].data.push_back(0);
    CHECK(h.files[0].data.size() == 262145 && ExpectedSize(h) < ho::kMaxPackedBytes);
    CHECK(ho::Pack(h).empty());
    Raw r = RawOf({{kUps, Pattern(262145, 3), std::nullopt, std::nullopt}});
    CHECK(Encode(r).size() < ho::kMaxPackedBytes);
    CHECK(UnpackRefusal(Encode(r)) == "a file too large");
    r.files[0].data.pop_back();
    CHECK(ho::Unpack(S(Encode(r)), &out).empty() && out.files[0].data.size() == 262144);
  }
  Group("limit: a data length field that lies (past the bytes, past the limit, huge) is refused before the bytes are used");
  {
    Raw r = RawOf({{kUps, Pattern(10, 1), std::nullopt, std::nullopt}});
    r.files[0].data_len = 11;  // one more than there is
    CHECK(UnpackRefusal(Encode(r)) == "the hand-off is cut short");
    r.files[0].data_len = 9;  // one fewer: the last byte is extra
    CHECK(UnpackRefusal(Encode(r)) == "extra bytes after the hand-off");
    r.files[0].data_len = 262145;
    CHECK(UnpackRefusal(Encode(r)) == "a file too large");
    r.files[0].data_len = 0xFFFFFFFFu;
    CHECK(UnpackRefusal(Encode(r)) == "a file too large");
    r.files[0].data_len = 0x80000000u;
    CHECK(UnpackRefusal(Encode(r)) == "a file too large");
    r.files[0].data_len = 262144;  // within the limit but past the bytes
    CHECK(UnpackRefusal(Encode(r)) == "the hand-off is cut short");
    r.files[0].data_len = 10;
    ho::Handoff out;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty());
  }
}

static void TestTotalLimit() {
  Group("limit: a hand-off of exactly 300,000 bytes accepted, one byte more refused (Pack and Unpack)");
  CHECK(ho::kMaxPackedBytes == 300000);
  ho::Handoff h = Full();
  // the overhead = the packed size of the same hand-off with the second file empty
  h.files[1].data.clear();
  const size_t overhead = ho::Pack(h).size();
  CHECK(overhead == ExpectedSize(h));  // the formula agrees with Pack here, so the padding below is exact
  const size_t pad = ho::kMaxPackedBytes - overhead;
  CHECK(pad > 200000 && pad < ho::kMaxFileBytes);  // "about 217 KB, under the per-file limit"
  h.files[1].data = Pattern(pad, 5);
  const Bytes at = ho::Pack(h);
  CHECK(at.size() == 300000);
  ho::Handoff out = Dirty();
  CHECK(ho::Unpack(S(at), &out).empty());
  CheckSame(out, h);
  h.files[1].data.push_back(0x5A);
  CHECK(ExpectedSize(h) == 300001 && h.files[1].data.size() < ho::kMaxFileBytes);
  CHECK(ho::Pack(h).empty());
  // the same bytes, one more, written by the test's own encoder: refused as too large, not for any per-file rule
  Raw r = RawOf({{kUps, Pattern(81920, 1), std::nullopt, std::nullopt}, {kHdr, Pattern(pad + 1, 5), std::nullopt, std::nullopt}});
  r.release = h.release;
  r.guest = h.guest_settings;
  const Bytes over = Encode(r);
  CHECK(over.size() == 300001);
  CHECK(UnpackRefusal(over) == "the hand-off is too large");
  r.files[1].data.pop_back();  // the same bytes with one byte less: exactly 300,000
  const Bytes exact = Encode(r);
  CHECK(exact.size() == 300000);
  CHECK(ho::Unpack(S(exact), &out).empty() && out.files[1].data.size() == pad);
  // far over: the size is refused before anything is read (a hostile host's 5 MB blob)
  Bytes huge(5u << 20, 0x41);
  CHECK(UnpackRefusal(huge) == "the hand-off is too large");
}

static void TestFieldLimits() {
  Group("limit: release text 200 bytes accepted, 201 refused; guest settings 16,384 bytes accepted, 16,385 refused");
  CHECK(ho::kMaxReleaseBytes == 200 && ho::kMaxGuestBytes == 16384);
  {
    ho::Handoff h = Full();
    h.release = std::string(200, 'r');
    ho::Handoff out;
    const Bytes b = ho::Pack(h);
    CHECK(!b.empty() && ho::Unpack(S(b), &out).empty() && out.release == h.release);
    h.release += 'r';
    CHECK(ho::Pack(h).empty());
    Raw r;
    r.release = std::string(201, 'r');
    CHECK(UnpackRefusal(Encode(r)) == "the release text is too long");
    r.release = std::string(200, 'r');
    CHECK(ho::Unpack(S(Encode(r)), &out).empty());
    r.release = "x";
    r.release_len = 0xFFFF;  // the length field lies, huge: refused for the limit before it is believed
    CHECK(UnpackRefusal(Encode(r)) == "the release text is too long");
    r.release_len = 201;  // one past the limit with the bytes to back it (the text is "x" + the next 200 bytes)
    CHECK(UnpackRefusal(Encode(r)) == "the release text is too long");
  }
  {
    ho::Handoff h = Full();
    h.guest_settings = PaddedText(16384);
    CHECK(h.guest_settings.size() == 16384);
    ho::Handoff out;
    const Bytes b = ho::Pack(h);
    CHECK(!b.empty() && ho::Unpack(S(b), &out).empty() && out.guest_settings == h.guest_settings);
    h.guest_settings = PaddedText(16385);
    CHECK(h.guest_settings.size() == 16385);
    CHECK(ho::Pack(h).empty());
    Raw r;
    r.guest = PaddedText(16385);
    CHECK(UnpackRefusal(Encode(r)) == "the guest settings are too long");
    r.guest = PaddedText(16384);
    CHECK(ho::Unpack(S(Encode(r)), &out).empty());
    r.guest = "x";
    r.guest_len = 0xFFFFFFFFu;
    CHECK(UnpackRefusal(Encode(r)) == "the guest settings are too long");
    r.guest_len = 0x80000000u;
    CHECK(UnpackRefusal(Encode(r)) == "the guest settings are too long");
    r.guest_len = 2;  // one byte more than the text: it takes a byte of the file count, which is then cut short
    CHECK(UnpackRefusal(Encode(r)) == "the hand-off is cut short");
  }
  Group("limit: input delay 1 and 8 accepted, 0 and 9 refused; token 1 accepted, 0 refused; role 0 and 1 accepted, 2 refused");
  for (int d : {0, 1, 2, 7, 8, 9, 255}) {
    ho::Handoff h = Full();
    h.delay = uint8_t(d);
    ho::Handoff out;
    const Bytes b = ho::Pack(h);
    Raw r;
    r.delay = uint8_t(d);
    r.rollback_window = 0;  // match Full() (lockstep): delay 0 is refused without rollback
    g_ctx = "delay " + std::to_string(d);
    if (d >= 1 && d <= 8) {
      CHECK(!b.empty() && ho::Unpack(S(b), &out).empty() && out.delay == d);
      CHECK(ho::Unpack(S(Encode(r)), &out).empty());
    } else {
      CHECK(b.empty());
      CHECK(UnpackRefusal(Encode(r)) == "a bad input delay");
    }
  }
  g_ctx.clear();
  {  // delay 0 accepted when rollback_window > 0, still refused when rollback_window == 0 (lockstep)
    ho::Handoff h = Full();
    h.delay = 0;
    h.rollback_window = 7;
    ho::Handoff out;
    const Bytes b = ho::Pack(h);
    CHECK(!b.empty() && ho::Unpack(S(b), &out).empty() && out.delay == 0 && out.rollback_window == 7);
    Raw r;
    r.delay = 0;
    r.rollback_window = 7;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty() && out.delay == 0 && out.rollback_window == 7);
  }
  {
    ho::Handoff h = Full();
    h.session_token = 1;
    ho::Handoff out;
    CHECK(!ho::Pack(h).empty() && ho::Unpack(S(ho::Pack(h)), &out).empty() && out.session_token == 1);
    h.session_token = 0;
    CHECK(ho::Pack(h).empty());
    Raw r;
    r.token = 0;
    CHECK(UnpackRefusal(Encode(r)) == "a zero session token");
    r.token = 1;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty());
  }
  {
    ho::Handoff h = Full();
    h.role = static_cast<ho::Role>(2);
    CHECK(ho::Pack(h).empty());
    h.role = static_cast<ho::Role>(255);
    CHECK(ho::Pack(h).empty());
    Raw r;
    ho::Handoff out;
    for (int role : {0, 1}) {
      r.role = uint8_t(role);
      CHECK(ho::Unpack(S(Encode(r)), &out).empty() && int(out.role) == role);
    }
    for (int role : {2, 3, 128, 255}) {
      r.role = uint8_t(role);
      CHECK(UnpackRefusal(Encode(r)) == "an unknown role");
    }
  }

  Group("limit (B3): worker order 0 and 1 accepted, 2 and 255 refused by Pack and by Unpack");
  {
    for (const int v : {0, 1, 2, 255}) {
      g_ctx = "worker order " + std::to_string(v);
      ho::Handoff h = Full();
      h.worker_order = uint8_t(v);
      CHECK(ho::Pack(h).empty() == (v > 1));  // Packable
      Raw r;
      r.worker_order = uint8_t(v);
      ho::Handoff out = Dirty();
      const std::string why = ho::Unpack(S(Encode(r)), &out);
      if (v <= 1) {
        CHECK(why.empty() && out.worker_order == v);
      } else {
        CHECK(why == "an unknown worker order");
        CHECK(IsEmpty(out));
      }
    }
    g_ctx.clear();
  }
  Group("limit (B3): a packed file with the worker order byte patched: to 2 refused, to 0 read as 0 (the patch's control)");
  {
    ho::Handoff h = GoldenHandoff();
    h.suit_holders = 3;
    h.worker_order = 1;
    const Bytes packed = ho::Pack(h);
    const size_t at = 4 + 2 + 8 + 2 + 2 + 1 + 1 + 2 + 4 + 2 + 4 + 8 + 1 + 1;  // the bytes before it, with the two-byte release text
    CHECK(packed.size() > at);
    if (packed.size() > at) {
      CHECK(packed[at] == 1);
      Bytes two = packed;
      two[at] = 2;
      CHECK(UnpackRefusal(two) == "an unknown worker order");
      Bytes zero = packed;
      zero[at] = 0;
      ho::Handoff out = Dirty();
      CHECK(ho::Unpack(S(zero), &out).empty());
      CHECK(out.worker_order == 0 && out.suit_holders == 3);  // the patch reached the worker order byte and nothing else
    }
  }
  Group("limit (M3): rollback_window 0..8 accepted, 9 and 255 refused by Pack and by Unpack");
  {
    CHECK(ho::kMaxRollbackWindow == 8);
    for (const int v : {0, 1, 4, 8, 9, 255}) {
      g_ctx = "rollback_window " + std::to_string(v);
      ho::Handoff h = Full();
      h.rollback_window = uint8_t(v);
      CHECK(ho::Pack(h).empty() == (v > 8));
      Raw r;
      r.rollback_window = uint8_t(v);
      ho::Handoff out = Dirty();
      const std::string why = ho::Unpack(S(Encode(r)), &out);
      if (v <= 8) {
        CHECK(why.empty() && out.rollback_window == v);
      } else {
        CHECK(why == "a bad rollback window");
        CHECK(IsEmpty(out));
      }
    }
    g_ctx.clear();
  }
}

// Lockstep port B3: the host's netplay_worker_order text as the hand-off's byte. Exact: the likeliest wrong versions are a
// comparison without regard to case, one that trims spaces, and one that reads a digit.
static void TestWorkerOrderText() {
  Group("worker order text (B3): lanes 0, serial 1, every other text 0");
  CHECK(ho::WorkerOrderFromText("lanes") == 0);
  CHECK(ho::WorkerOrderFromText("serial") == 1);
  for (const char* t : {"", "Serial", "serial ", " serial", "SERIAL", "1", "seria", "serial\n", "lanes "}) {
    g_ctx = std::string("'") + t + "'";
    CHECK(ho::WorkerOrderFromText(t) == 0);
  }
  g_ctx.clear();
}

static void TestHeaderRefusals() {
  Group("header: magic, version");
  {
    Raw r;
    ho::Handoff out;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty());  // the control
    for (const char* magic : {"D4HP", "d4ho", "4DHO", "D4H", "DNH1", "XXXX", "RIFF"}) {
      Raw m;
      m.magic = magic;
      g_ctx = magic;
      CHECK(UnpackRefusal(Encode(m)) == "not a session hand-off");
    }
    g_ctx.clear();
    for (int pos = 0; pos < 4; ++pos) {
      Bytes b = Encode(r);
      b[size_t(pos)] ^= 0xFF;
      CHECK(UnpackRefusal(b) == "not a session hand-off");
    }
    for (unsigned v : {0u, 1u, 2u, 3u, 4u, 6u, 0x0400u, 0x0500u, 0xFFFFu}) {  // M3: version 4 (before rollback_window) is refused
      Raw m;
      m.version = uint16_t(v);
      g_ctx = "version " + std::to_string(v);
      CHECK(UnpackRefusal(Encode(m)) == "a different hand-off version");
    }
    g_ctx.clear();
  }
}

// =====================================================================================================
// Names: the security boundary
// =====================================================================================================

static void TestNameOk() {
  Group("NameOk: the names of the real save, a 120-byte name and a 6-component name are accepted");
  CHECK(ho::NameOk(kUps));
  CHECK(ho::NameOk(kHdr));
  CHECK(ho::NameOk(kPre + "00000001/ups.dat/__thumbnail.png"));
  const std::string n120 = kPre + std::string(120 - kPre.size(), 'a');
  CHECK(n120.size() == 120 && ho::NameOk(n120));
  const std::string n121 = kPre + std::string(121 - kPre.size(), 'a');
  CHECK(n121.size() == 121 && !ho::NameOk(n121));
  const std::string six = kPre + "a/b/c/d";
  CHECK(six == "B13EBABEBABEBABE/544307D1/a/b/c/d" && ho::NameOk(six));
  CHECK(!ho::NameOk(six + "/e"));  // 7 components
  CHECK(ho::kMaxNameBytes == 120);
  // the two limits are independent: a 7-component name well under 120 bytes, a 6-component name of 120 bytes
  CHECK(!ho::NameOk(kPre + "a/b/c/d/e/f/g"));
  const std::string six120 = kPre + std::string(30, 'a') + "/" + std::string(30, 'b') + "/" + std::string(30, 'c') + "/d";
  CHECK(six120.size() == 120 && ho::NameOk(six120));
  CHECK(!ho::NameOk(six120 + "d"));    // 121 bytes, 6 components
  CHECK(!ho::NameOk(six120 + "/e"));   // 122 bytes, 7 components: both limits broken

  Group("NameOk: the names the brief refuses");
  CHECK(!ho::NameOk("UserData/x"));
  CHECK(!ho::NameOk("B13EBABEBABEBABE/544307D1/../x"));
  CHECK(!ho::NameOk("B13EBABEBABEBABE/544307D1/CON"));
  CHECK(!ho::NameOk("B13EBABEBABEBABE/544307D1/con.txt"));
  CHECK(!ho::NameOk("B13EBABEBABEBABE/544307D1/a."));
  CHECK(!ho::NameOk("B13EBABEBABEBABE/544307D1/a\\b"));
  CHECK(!ho::NameOk("B13EBABEBABEBABE/544307D1/a b"));
  CHECK(!ho::NameOk("B13EBABEBABEBABE/544307D1/"));
  CHECK(!ho::NameOk(""));
  CHECK(!ho::NameOk("/"));

  Group("NameOk: names that look odd but are fine");
  for (const char* tail : {".hidden", "a..b", "..a", "-x", "_x", "a.b.c", "x.dat", "CONSOLE.dat", "COM10", "LPT10", "COM00",
                           "LPT01", "CON1", "NUL1", "AUXX", "PRNT", "COM", "LPT", "CO", "xCON", "COMA", "con_", ".con", "1"}) {
    g_ctx = tail;
    CHECK(ho::NameOk(kPre + tail));
  }
  g_ctx.clear();
}

static void TestNameSweeps() {
  Group("NameOk: every byte value as a name character, at the start, in the middle and at the end of a component");
  const std::string allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
  CHECK(allowed.size() == 65);
  int accepted = 0, refused = 0;
  for (int c = 0; c < 256; ++c) {
    if (c == '/') continue;  // the separator, tested on its own
    const char ch = char(c);
    const bool in_set = allowed.find(ch) != std::string::npos;
    g_ctx = "byte " + std::to_string(c);
    CHECK(ho::NameOk(kPre + "a" + ch + "b") == in_set);
    CHECK(ho::NameOk(kPre + ch + "ab") == in_set);
    CHECK(ho::NameOk(kPre + "ab" + ch) == (in_set && ch != '.'));  // a trailing dot is refused
    (in_set ? accepted : refused)++;
  }
  g_ctx.clear();
  CHECK(accepted == 65 && refused == 190);  // 255 byte values besides '/'

  Group("NameOk: the separator");
  CHECK(ho::NameOk(kPre + "a/b"));
  CHECK(!ho::NameOk(kPre + "a//b"));
  CHECK(!ho::NameOk(kPre + "/a"));
  CHECK(!ho::NameOk(kPre + "a/"));
  CHECK(!ho::NameOk(kPre + "a/b/"));
  CHECK(!ho::NameOk(kPre + "//"));

  Group("NameOk: a component that is only dots, in every place");
  for (const char* d : {".", "..", "...", "...."}) {
    g_ctx = d;
    CHECK(!ho::NameOk(kPre + d));
    CHECK(!ho::NameOk(kPre + d + "/x"));
    CHECK(!ho::NameOk(kPre + "a/" + d));
    CHECK(!ho::NameOk(kPre + "a/" + d + "/x"));
  }
  g_ctx.clear();
  CHECK(!ho::NameOk(kPre + "a/../../x"));
  CHECK(!ho::NameOk(kPre + "a/./b"));
  CHECK(!ho::NameOk(kPre + "a/b/../c"));
  CHECK(!ho::NameOk(kPre + "a./b"));  // a trailing dot on a middle component too
  CHECK(ho::NameOk(kPre + ".a/b"));

  Group("NameOk: the prefix is exact (case, length, separator)");
  for (const char* bad : {"b13ebabebabebabe/544307D1/x", "B13EBABEBABEBABE/544307d1/x", "B13EBABEBABEBABE/544307D1x/y",
                          "B13EBABEBABEBABE//544307D1/x", "B13EBABEBABEBABE/544307D1", "XB13EBABEBABEBABE/544307D1/x",
                          "B13EBABEBABEBABF/544307D1/x", "B13EBABEBABEBABE/544307D2/x", "B13EBABEBABEBAB/544307D1/x",
                          "B13EBABEBABEBABE544307D1/x", "/B13EBABEBABEBABE/544307D1/x", "./B13EBABEBABEBABE/544307D1/x",
                          "B13EBABEBABEBABE\\544307D1\\x", "UserData/x", "TitleData/x", "x"}) {
    g_ctx = bad;
    CHECK(!ho::NameOk(bad));
  }
  g_ctx.clear();
}

static void TestDeviceNames() {
  Group("NameOk: Windows device names, any case, with or without an extension, in any component");
  std::vector<std::string> bases = {"CON", "PRN", "AUX", "NUL"};
  for (char d = '0'; d <= '9'; ++d) {  // COM0 and LPT0 too: newer Windows lists them as reserved
    bases.push_back(std::string("COM") + d);
    bases.push_back(std::string("LPT") + d);
  }
  CHECK(bases.size() == 24);
  auto lower = [](std::string s) {
    for (char& c : s) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
  };
  auto capital = [&](std::string s) { return s.substr(0, 1) + lower(s.substr(1)); };
  auto alternate = [](std::string s) {
    for (size_t i = 1; i < s.size(); i += 2) s[i] = char(s[i] >= 'A' && s[i] <= 'Z' ? s[i] + 32 : s[i]);
    return s;
  };
  int refused = 0, control_ok = 0;
  for (const std::string& base : bases) {
    for (const std::string& spelled : {base, lower(base), capital(base), alternate(base)}) {
      for (const char* ext : {"", ".txt", ".a.b", ".x", ".dat"}) {
        const std::string comp = spelled + ext;
        g_ctx = comp;
        CHECK(!ho::NameOk(kPre + comp));                 // the last component
        CHECK(!ho::NameOk(kPre + comp + "/x"));          // a middle component
        CHECK(!ho::NameOk(kPre + "a/" + comp));          // below another folder
        refused += 3;
        // the control: the same shape one character longer is not a device (CONx, COM1x ... )
        CHECK(ho::NameOk(kPre + spelled + "x" + ext));
        ++control_ok;
      }
    }
  }
  g_ctx.clear();
  CHECK(refused == 24 * 4 * 5 * 3 && control_ok == 24 * 4 * 5);
}

struct Hostile {
  std::string name;
  const char* why;
};

static std::vector<Hostile> HostileNames() {
  std::vector<Hostile> v;
  auto add = [&](std::string n, const char* why) { v.push_back({std::move(n), why}); };
  add("", "empty");
  add(kPre, "the prefix alone");
  add(kPre + "/", "empty last component");
  // absolute paths, drive letters, UNC
  add("/" + kUps, "absolute");
  add("C:/" + kUps, "drive letter, forward slash");
  add("C:\\" + kUps, "drive letter, back slash");
  add("C:" + kUps, "drive-relative");
  add("//server/share/x", "UNC");
  add("\\\\?\\C:\\Windows\\x", "extended-length path");
  add("\\\\.\\COM1", "device path");
  add("/etc/passwd", "unix absolute");
  add(kPre + "C:x", "drive letter inside a component");
  add(kPre + "C:/x", "drive letter as a component");
  add(kPre + "a/C:/x", "drive letter as a component, deeper");
  // parent and current directory
  add(kPre + "../x", "parent");
  add(kPre + "a/../../x", "parent, climbing out");
  add(kPre + "a/../b", "parent, staying inside");
  add(kPre + "..", "parent alone");
  add(kPre + "a/..", "parent last");
  add("../" + kUps, "parent before the prefix");
  add("B13EBABEBABEBABE/../544307D1/x", "parent between the prefix parts");
  add(kPre + ".", "dot alone");
  add(kPre + "./x", "dot first");
  add(kPre + "a/./b", "dot inside");
  add(kPre + "...", "three dots");
  add(kPre + "..\\x", "parent with a back slash");
  add(kPre + "a\\..\\..\\x", "climbing with back slashes");
  // back slashes
  add(kPre + "a\\b", "back slash");
  add("B13EBABEBABEBABE\\544307D1\\x", "back slashes for the prefix");
  // alternate data streams and other NTFS names
  add(kPre + "ups.dat:stream", "alternate data stream");
  add(kPre + "x::$DATA", "default stream name");
  add(kPre + "x:Zone.Identifier", "Zone.Identifier stream");
  add(kPre + "x:$I30:$INDEX_ALLOCATION", "index stream");
  add(kPre + "a/b:c/d", "stream in a middle component");
  add(kPre + "PROGRA~1", "8.3 short name");
  add(kPre + "a*b", "wildcard");
  add(kPre + "a?b", "wildcard");
  add(kPre + "a<b", "reserved character");
  add(kPre + "a>b", "reserved character");
  add(kPre + "a|b", "reserved character");
  add(kPre + "a\"b", "reserved character");
  add(kPre + "a%2e%2eb", "percent escape");
  // device names
  add(kPre + "CON", "device");
  add(kPre + "con.txt", "device with an extension");
  add(kPre + "NUL", "device");
  add(kPre + "Aux.dat", "device, mixed case");
  add(kPre + "COM1", "device");
  add(kPre + "lpt9.x", "device, lower case");
  add(kPre + "PRN/x", "device as a folder");
  add(kPre + "a/COM3/x", "device as an inner folder");
  add(kPre + "NUL.tar.gz", "device with two extensions");
  add(kPre + "COM0", "device (newer Windows)");
  add(kPre + "lpt0.txt", "device (newer Windows), lower case with an extension");
  add(kPre + "CONIN$", "console input device");
  add(kPre + "CONOUT$", "console output device");
  // trailing dots and spaces, leading space
  add(kPre + "a.", "trailing dot");
  add(kPre + "a ", "trailing space");
  add(kPre + "a. ", "dot and space");
  add(kPre + "a/b./c", "trailing dot on a middle component");
  add(kPre + "a /b", "trailing space on a middle component");
  add(kPre + " a", "leading space");
  // control characters, NUL, high bytes
  add(kPre + std::string("a\0b", 3), "NUL inside");
  add(kPre + std::string("\0", 1), "NUL alone");
  add(kPre + "a\nb", "newline");
  add(kPre + "a\rb", "carriage return");
  add(kPre + "a\tb", "tab");
  add(kPre + "a\x7F", "DEL");
  add(kPre + "\xC3\xA9", "UTF-8 letter");
  add(kPre + "a\xEF\xBC\x8E" "b", "full-width dot");
  add(kPre + "a\xFF", "0xFF");
  // the prefix
  add("UserData/x", "another prefix");
  add("b13ebabebabebabe/544307D1/x", "prefix in another case");
  add("B13EBABEBABEBABE/544307d1/x", "prefix in another case");
  add("B13EBABEBABEBABE/544307D1x/y", "prefix not at a separator");
  add("B13EBABEBABEBABE//544307D1/x", "double separator in the prefix");
  add("B13EBABEBABEBABE/544307D1", "prefix without its separator");
  // length and depth
  add(kPre + std::string(121 - kPre.size(), 'a'), "121 bytes");
  add(kPre + "a/b/c/d/e", "7 components");
  add(kPre + std::string(200, 'a'), "200 bytes");
  add(kPre + std::string(1000, 'a'), "1000 bytes");
  add(kPre + "a/b/c/d/e/f/g/h/i/j", "10 components");
  return v;
}

static void TestHostileNamesInBytes() {
  Group("hostile names inside the bytes: each is refused by Unpack as a refused name, and Pack will not write it");
  {  // the control: the same bytes with an honest name are accepted, so every refusal below is the name's
    Raw r = RawOf({{kUps, Pattern(10, 1), std::nullopt, std::nullopt}});
    ho::Handoff out;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty() && out.files.size() == 1 && out.files[0].name == kUps);
  }
  const std::vector<Hostile> list = HostileNames();
  CHECK(list.size() >= 81);  // a floor: the list has 81 names; a loop over an emptied list would pass vacuously
  for (const Hostile& h : list) {
    g_ctx = std::string(h.why) + " / " + (h.name.size() > 60 ? h.name.substr(0, 60) + "..." : h.name);
    CHECK(!ho::NameOk(h.name));
    ho::Handoff pack = Full();
    pack.files = {{h.name, Pattern(10, 1)}};
    CHECK(ho::Pack(pack).empty());
    Raw r = RawOf({{h.name, Pattern(10, 1), std::nullopt, std::nullopt}});
    const std::string why = UnpackRefusal(Encode(r));
    // (an empty or over-long name is refused through the same reason, before its bytes are read)
    CHECK(why == "a refused file name");
    // a hostile name second in the list: the honest first file does not shield it
    Raw r2 = RawOf({{kUps, Pattern(10, 1), std::nullopt, std::nullopt}, {h.name, Pattern(10, 2), std::nullopt, std::nullopt}});
    CHECK(UnpackRefusal(Encode(r2)) == "a refused file name");
  }
  g_ctx.clear();

  Group("hostile names inside the bytes: a name length that lies");
  {
    Raw r = RawOf({{kUps, Pattern(10, 1), std::nullopt, std::nullopt}});
    r.files[0].name_len = uint16_t(kUps.size() + 1);  // one more: the first data-length byte joins the name
    CHECK(!UnpackRefusal(Encode(r)).empty());
    r.files[0].name_len = uint16_t(kUps.size() - 1);  // one fewer: the last character joins the data length
    CHECK(!UnpackRefusal(Encode(r)).empty());
    r.files[0].name_len = 0xFFFF;
    CHECK(UnpackRefusal(Encode(r)) == "a refused file name");  // over the name limit: refused before it is read
    r.files[0].name_len = 0;
    CHECK(UnpackRefusal(Encode(r)) == "a refused file name");
    r.files[0].name_len = 121;
    CHECK(UnpackRefusal(Encode(r)) == "a refused file name");
    r.files[0].name_len.reset();
    ho::Handoff out;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty());
  }

  Group("hostile names: odd but legal names are accepted through the bytes too (the refusals are not blanket)");
  for (const char* tail : {".hidden", "a..b", "-x", "CONSOLE.dat", "COM10", "00000001/ups.dat/__thumbnail.png"}) {
    g_ctx = tail;
    Raw r = RawOf({{kPre + tail, Pattern(10, 1), std::nullopt, std::nullopt}});
    ho::Handoff out;
    CHECK(ho::Unpack(S(Encode(r)), &out).empty() && out.files.size() == 1 && out.files[0].name == kPre + tail);
  }
  g_ctx.clear();
}

static void TestDuplicates() {
  Group("duplicate names: the same name twice is refused (Pack and Unpack), in any position");
  {
    ho::Handoff h = Full();
    h.files = {{kUps, Pattern(10, 1)}, {kUps, Pattern(10, 2)}};
    CHECK(ho::Pack(h).empty());
    Raw r = RawOf({{kUps, Pattern(10, 1), std::nullopt, std::nullopt}, {kUps, Pattern(10, 2), std::nullopt, std::nullopt}});
    CHECK(UnpackRefusal(Encode(r)) == "a duplicate file name");
    // the first and the sixteenth of 16
    Raw r16;
    ho::Handoff h16 = Full();
    h16.files.clear();
    for (int i = 0; i < 16; ++i) {
      const std::string n = kPre + "f" + std::to_string(i);
      r16.files.push_back({i == 15 ? kPre + "f0" : n, Pattern(10, unsigned(i)), std::nullopt, std::nullopt});
      h16.files.push_back({i == 15 ? kPre + "f0" : n, Pattern(10, unsigned(i))});
    }
    CHECK(ho::Pack(h16).empty());
    CHECK(UnpackRefusal(Encode(r16)) == "a duplicate file name");
    r16.files[15].name = kPre + "f15";
    h16.files[15].name = kPre + "f15";
    ho::Handoff out;
    CHECK(!ho::Pack(h16).empty() && ho::Unpack(S(Encode(r16)), &out).empty());  // the control: all distinct
  }
  Group("duplicate names: Windows file names are not case-sensitive, so a name differing only in case is a duplicate");
  {
    for (auto pair : {std::pair<std::string, std::string>{kPre + "00000001/UPS.DAT/ups.dat", kPre + "00000001/ups.dat/UPS.DAT"},
                      {kPre + "A", kPre + "a"},
                      {kPre + "Z", kPre + "z"},   // the ends of the alphabet: a fold that stops one short
                      {kPre + "m", kPre + "M"},
                      {kPre + "x/Y", kPre + "x/y"},
                      {kPre + "ups.dat", kPre + "UPS.dat"},
                      {kPre + "a", kPre + "A"}}) {
      g_ctx = pair.first + " vs " + pair.second;
      ho::Handoff h = Full();
      h.files = {{pair.first, Pattern(10, 1)}, {pair.second, Pattern(10, 2)}};
      CHECK(ho::Pack(h).empty());
      Raw r = RawOf({{pair.first, Pattern(10, 1), std::nullopt, std::nullopt}, {pair.second, Pattern(10, 2), std::nullopt, std::nullopt}});
      CHECK(UnpackRefusal(Encode(r)) == "a duplicate file name");
    }
    g_ctx.clear();
    // names one character apart are different files
    ho::Handoff h = Full();
    h.files = {{kPre + "a1", Pattern(10, 1)}, {kPre + "a2", Pattern(10, 2)}, {kPre + "a", Pattern(10, 3)}, {kPre + "aa", Pattern(10, 4)}};
    ho::Handoff out;
    const Bytes b = ho::Pack(h);
    CHECK(!b.empty() && ho::Unpack(S(b), &out).empty() && out.files.size() == 4);
  }
  Group("duplicate names: a file name that is also a folder of another file is refused");
  {
    for (auto pair : {std::pair<std::string, std::string>{kPre + "a", kPre + "a/b"},
                      {kPre + "a/b", kPre + "a"},
                      {kPre + "A", kPre + "a/b"},
                      {kPre + "x/y", kPre + "x/y/z/w"},
                      {kPre + "00000001/ups.dat", kUps}}) {
      g_ctx = pair.first + " vs " + pair.second;
      ho::Handoff h = Full();
      h.files = {{pair.first, Pattern(10, 1)}, {pair.second, Pattern(10, 2)}};
      CHECK(ho::Pack(h).empty());
      Raw r = RawOf({{pair.first, Pattern(10, 1), std::nullopt, std::nullopt}, {pair.second, Pattern(10, 2), std::nullopt, std::nullopt}});
      CHECK(UnpackRefusal(Encode(r)) == "a file name is also a folder");
    }
    g_ctx.clear();
    // the controls: a shared start that is not a whole component, siblings, a name that extends with a dot
    for (auto pair : {std::pair<std::string, std::string>{kPre + "ab", kPre + "a/b"},
                      {kPre + "a/b", kPre + "a/c"},
                      {kPre + "a", kPre + "a.b"},
                      {kPre + "a", kPre + "b/a"},
                      {kPre + "00000001/ups.dat/ups.dat", kPre + "00000001/ups.dat/__thumbnail.png"}}) {
      g_ctx = pair.first + " vs " + pair.second;
      ho::Handoff h = Full();
      h.files = {{pair.first, Pattern(10, 1)}, {pair.second, Pattern(10, 2)}};
      ho::Handoff out;
      const Bytes b = ho::Pack(h);
      CHECK(!b.empty() && ho::Unpack(S(b), &out).empty());
    }
    g_ctx.clear();
  }
}

// =====================================================================================================
// Hostile bytes: mutated and random input
// =====================================================================================================

// Whatever Unpack accepts must satisfy every rule, and packing it again must give the same bytes.
static void CheckAcceptedInvariants(const Bytes& b, const ho::Handoff& h) {
  CHECK(h.files.size() <= ho::kMaxFiles);
  CHECK(h.delay >= 1 && h.delay <= 8);
  CHECK(h.session_token != 0);
  CHECK(h.local_port != 0 && h.peer.port != 0);
  CHECK(h.peer.ip[0] != 0 || h.peer.ip[1] != 0 || h.peer.ip[2] != 0 || h.peer.ip[3] != 0);
  CHECK(h.role == ho::Role::kHost || h.role == ho::Role::kJoiner);
  CHECK(h.release.size() <= 200 && h.guest_settings.size() <= 16384);
  CHECK(h.release.find_first_not_of(" !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~") ==
        std::string::npos);  // printable ASCII, spelled out
  std::set<std::string> seen;
  for (const ho::File& f : h.files) {
    CHECK(ho::NameOk(f.name));
    CHECK(f.data.size() <= ho::kMaxFileBytes);
    std::string folded = f.name;
    for (char& c : folded) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    CHECK(seen.insert(folded).second);
  }
  CHECK(b.size() <= ho::kMaxPackedBytes);
  CHECK(ho::Pack(h) == b);
}

static void TestFuzz() {
  Group("hostile bytes: mutated hand-offs are refused or satisfy every rule and re-pack to the same bytes");
  ho::Handoff base = GoldenHandoff();
  base.files.push_back({kHdr, Pattern(100, 4)});
  base.files.push_back({kPre + "a/b", Pattern(33, 5)});
  base.guest_settings = GoodText();
  const Bytes packed = ho::Pack(base);
  CHECK(packed.size() > 200);
  if (packed.size() <= 200) return;  // nothing to mutate: a Pack that refuses the base is red above, and must not end the run (#0422)
  Rng rng(0x5EED1234u);
  size_t accepted = 0, refused = 0;
  const uint32_t edge[] = {0, 1, 2, 0x7F, 0x80, 0xFF, 0x100, 0xFFFF, 0x10000, 0x7FFFFFFF, 0x80000000u, 0xFFFFFFFFu, 300000, 262145, 120, 121};
  for (int i = 0; i < 40000; ++i) {
    Bytes m = packed;
    switch (rng.Below(5)) {
      case 0:  // one byte replaced
        m[rng.Below(m.size())] = uint8_t(rng.Next());
        break;
      case 1: {  // two bytes replaced
        m[rng.Below(m.size())] = uint8_t(rng.Next());
        m[rng.Below(m.size())] = uint8_t(rng.Next());
        break;
      }
      case 2: {  // an edge value written over 4 bytes (the length fields are the target)
        const size_t at = rng.Below(m.size() - 3);
        const uint32_t v = edge[rng.Below(sizeof(edge) / sizeof(edge[0]))];
        for (int k = 0; k < 4; ++k) m[at + size_t(k)] = uint8_t(v >> (8 * k));
        break;
      }
      case 3:  // cut at a random place
        m.resize(rng.Below(m.size()));
        break;
      default: {  // a random byte string
        m.resize(rng.Below(400));
        for (uint8_t& c : m) c = uint8_t(rng.Next());
        break;
      }
    }
    ho::Handoff out = Dirty();
    const std::string why = ho::Unpack(S(m), &out);
    if (why.empty()) {
      ++accepted;
      CheckAcceptedInvariants(m, out);
    } else {
      ++refused;
      CHECK(IsEmpty(out));
    }
  }
  // both outcomes happen often, so neither side of the property is vacuous
  CHECK(accepted > 2000 && refused > 2000);
  if (g_verbose) std::printf("fuzz: %zu accepted, %zu refused\n", accepted, refused);
}

// =====================================================================================================
// Guest-visible settings
// =====================================================================================================

static void TestGuestNames() {
  Group("guest settings: the names are the census list, then every Extras tweak cvar, in that order");
  const std::vector<std::string>& names = ho::GuestSettingNames();
  const std::vector<std::string> want = ExpectedNames();
  CHECK(kSdkCount == 40);
  CHECK(doa4::tweaks::AllTweaks().size() >= 2);
  CHECK(names.size() == want.size());
  CHECK(names == want);
  CHECK(&ho::GuestSettingNames() == &names);  // one list, not rebuilt per call

  Group("guest settings: the names are unique, plain identifiers (they sit before '=' in a line), and headless is not among them");
  std::set<std::string> uniq(names.begin(), names.end());
  CHECK(uniq.size() == names.size());
  for (const std::string& n : names) {
    g_ctx = n;
    CHECK(!n.empty());
    CHECK(n.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos);
  }
  g_ctx.clear();
  CHECK(!uniq.count("headless"));
  CHECK(uniq.count("vsync") && uniq.count("window_width") && uniq.count("doa4_tag_all_stages") &&
        uniq.count("doa4_mp_hidden_characters") && uniq.count("doa4_suits_full_bust"));
  CHECK(uniq.count("async_shader_compilation"));  // fix round 1: a draw skipped while its pipeline is built drops readback work
  for (const doa4::tweaks::Tweak& t : doa4::tweaks::AllTweaks()) CHECK(uniq.count(t.cvar));

  Group("guest settings: the list ends with the port's five (old full bust, the Age box, the age, the language pair last); none is in the trust class");
  CHECK(kPortCarriedCount == 5);
  CHECK(names.size() >= 5);
  if (names.size() >= 5) {
    CHECK(names[names.size() - 5] == "doa4_suits_full_bust");
    CHECK(names[names.size() - 4] == "doa4_bust_age_on");
    CHECK(names[names.size() - 3] == "doa4_bust_age");
    CHECK(names[names.size() - 2] == "doa4_language");
    CHECK(names[names.size() - 1] == "doa4_subtitles");
  }
  for (const char* n : {"doa4_bust_age_on", "doa4_bust_age", "doa4_language", "doa4_subtitles"}) {
    g_ctx = n;
    CHECK(!IsTrusted(n));
    bool in_module_class = false;
    for (const ho::TrustedSetting& t : ho::TrustedSettings()) in_module_class = in_module_class || t.name == n;
    CHECK(!in_module_class);
  }
  g_ctx.clear();
}

// Alpha-152 playable (the sixth Extras tweak, 2026-11-12) is carried like every tweak: a session runs the HOST's value on
// both PCs, whatever the joiner's own box says, because her select cell and her fighter are guest state. T2.2: the
// likeliest wrong versions are a name that is defined but not carried (each PC keeps its own: a desync when the two differ),
// a carried name in the trust class (forced off: a host with the box on gets a session without her), and a replay that
// fills her in for a recording that never had her line.
static std::string Without(const std::string& text, std::initializer_list<const char*> names);  // defined below
static void TestAlphaCarried() {
  Group("alpha-152: her cvar is a carried tweak name, after the SDK names in the tweaks' order, and no trust matter");
  const std::vector<std::string>& names = ho::GuestSettingNames();
  const std::string alpha = "doa4_alpha152";
  CHECK(std::count(names.begin(), names.end(), alpha) == 1);
  CHECK(std::string(doa4::tweaks::AllTweaks()[doa4::tweaks::kAlpha152].cvar) == alpha);
  const size_t at = kSdkCount + doa4::tweaks::kAlpha152;
  CHECK(at < names.size() && names[at < names.size() ? at : 0] == alpha);
  // the last tweak: right before the port's own names, located by name (the first port name), not by a count from the end
  const size_t port_first = size_t(std::find(names.begin(), names.end(), std::string("doa4_suits_full_bust")) - names.begin());
  CHECK(port_first >= 1 && port_first < names.size() && names[port_first >= 1 && port_first < names.size() ? port_first - 1 : 0] == alpha);
  CHECK(!IsTrusted(alpha));
  bool in_module_class = false;
  for (const ho::TrustedSetting& t : ho::TrustedSettings()) in_module_class = in_module_class || t.name == alpha;
  CHECK(!in_module_class);
  for (const char* n : kPortNotCarried) CHECK(alpha != n);

  Group("alpha-152: the host's value reaches the joiner, on and off, whatever the joiner's own setting");
  for (const bool host_on : {true, false}) {
    g_ctx = host_on ? "host on, joiner off" : "host off, joiner on";
    std::map<std::string, std::string> host = Store();
    host[alpha] = host_on ? "true" : "false";
    const std::string text = ho::CaptureGuestSettings([&host](const std::string& n) { return Val(host, n); });
    CHECK(!text.empty());
    CHECK(ho::GuestSettingValue(text, alpha) == std::optional<std::string>(host_on ? "true" : "false"));
    std::map<std::string, std::string> joiner = Store();
    joiner[alpha] = host_on ? "false" : "true";  // the joiner's own box says the opposite
    CHECK(Val(joiner, alpha) != Val(host, alpha));
    const std::string why = ho::ApplyGuestSettings(text, [&joiner](const std::string& n, const std::string& v) {
      joiner[n] = v;
      return true;
    });
    CHECK(why.empty());
    CHECK(Val(joiner, alpha) == (host_on ? "true" : "false"));
    CHECK(joiner == host);  // and every other carried setting with it
  }
  g_ctx.clear();

  Group("alpha-152: a text without her line is refused as a hand-off and is not filled in for a replay (she is a tweak, not a port setting)");
  {
    const std::string cut = Without(GoodText(), {"doa4_alpha152"});
    CHECK(cut.size() < GoodText().size() && !ho::GuestSettingValue(cut, alpha).has_value());
    int sets = 0;
    const auto count = [&sets](const std::string&, const std::string&) {
      ++sets;
      return true;
    };
    CHECK(ho::ApplyGuestSettings(cut, count) == "guest setting doa4_alpha152: missing");
    CHECK(sets == 0);
    std::vector<std::pair<std::string, std::string>> filled;
    const std::string done =
        ho::CompleteGuestText(cut, ho::TextSource::kReplay, [](const std::string&) { return std::string("false"); }, &filled);
    CHECK(done == cut && filled.empty());
    CHECK(ho::ApplyGuestSettings(done, count) == "guest setting doa4_alpha152: missing");
    CHECK(sets == 0);
  }
}

// The reader of a session's bust setting (np::SessionBust) takes it from the hand-off's text. T2.2: the likeliest wrong
// versions are a prefix match, the first line whatever its name, and a value cut at the next '='.
static void TestGuestSettingValue() {
  Group("guest setting value: the exact name's value, whole, from any line");
  const char* text = "doa4_suits_full_bust_old=false\nvsync=1\ndoa4_suits_full_bust=true\nwindow_title=a=b\nempty=\n";
  CHECK(ho::GuestSettingValue(text, "doa4_suits_full_bust") == std::optional<std::string>("true"));  // NOT the _old line's false
  CHECK(ho::GuestSettingValue(text, "vsync") == std::optional<std::string>("1"));
  CHECK(ho::GuestSettingValue(text, "window_title") == std::optional<std::string>("a=b"));
  CHECK(ho::GuestSettingValue(text, "empty") == std::optional<std::string>(""));  // a value that is empty is a value
  CHECK(!ho::GuestSettingValue(text, "doa4_suits_full").has_value());
  CHECK(!ho::GuestSettingValue(text, "nothing").has_value());
  CHECK(!ho::GuestSettingValue("", "vsync").has_value());
  CHECK(ho::GuestSettingValue("vsync=2", "vsync") == std::optional<std::string>("2"));  // a last line without a newline
  // and the real text: what Capture writes, the reader finds
  const std::string captured = ho::CaptureGuestSettings(
      [](const std::string& name) { return name == "doa4_suits_full_bust" ? std::string("true") : std::string("0"); });
  CHECK(!captured.empty());
  CHECK(ho::GuestSettingValue(captured, "doa4_suits_full_bust") == std::optional<std::string>("true"));
}

// R1: a replay keeps its recording's guest text as one meta value (np_session GuestMeta: the lines joined by ';',
// "(none)" when the recording has none); np::SessionGuestValue reads one name from it. T2.2: the likeliest wrong versions
// are a prefix match, the separator taken as '\n' (only the first line found), and "(none)" read as a text.
static void TestGuestMetaValue() {
  Group("guest meta value: the exact name's value from a ';'-joined guest text; \"(none)\" and a missing name give nothing");
  const std::string meta = "doa4_language_old=5;vsync=1;doa4_language=3;doa4_subtitles=8;";
  CHECK(ho::GuestMetaValue(meta, "doa4_language") == std::optional<std::string>("3"));  // NOT the _old line's 5
  CHECK(ho::GuestMetaValue(meta, "doa4_subtitles") == std::optional<std::string>("8"));     // the last line
  CHECK(ho::GuestMetaValue(meta, "doa4_language_old") == std::optional<std::string>("5"));  // the first line
  CHECK(!ho::GuestMetaValue(meta, "doa4_lang").has_value());
  CHECK(!ho::GuestMetaValue("(none)", "doa4_language").has_value());
  CHECK(!ho::GuestMetaValue("", "vsync").has_value());
  // a recording made before G1: its guest text has no language line
  CHECK(!ho::GuestMetaValue("vsync=1;doa4_suits_full_bust=false;", "doa4_language").has_value());
  CHECK(ho::GuestMetaValue("vsync=1;doa4_suits_full_bust=false;", "doa4_suits_full_bust") == std::optional<std::string>("false"));
  // the real text: what Capture writes, joined the way np_session joins it
  std::string captured = ho::CaptureGuestSettings([](const std::string& name) {
    return name == "doa4_language" ? std::string("2") : name == "doa4_subtitles" ? std::string("-1") : std::string("0");
  });
  CHECK(!captured.empty());
  std::replace(captured.begin(), captured.end(), '\n', ';');
  CHECK(ho::GuestMetaValue(captured, "doa4_language") == std::optional<std::string>("2"));
  CHECK(ho::GuestMetaValue(captured, "doa4_subtitles") == std::optional<std::string>("-1"));
}

// #428/#429: doa4_language and doa4_subtitles are also what a REMOTE host imposes on the joiner. The hand-off checks names,
// lines and the trust class, never a value, so 42 and abc travel exactly as the same value in another carried integer
// (video_mode_width) does; the joiner's language code then takes only a valid id (doa4::language::ResolveText) and
// boots with the game's own language and subtitles, naming the ignored value. (What the joiner's cvar setter does with abc
// is the SDK's int parser, not reachable here.)
static void TestHostileLanguage() {
  for (const char* bad : {"42", "abc"}) {
    Group(std::string_view(bad) == "42" ? "hostile host: 42 passes the hand-off as in another carried integer, and resolves to the game's own"
                                        : "hostile host: abc passes the hand-off as in another carried integer, and resolves to the game's own");
    // Part B PB4: the Age box and age travel the same way (names and lines are checked, never values)
    for (const char* name : {"doa4_language", "doa4_subtitles", "video_mode_width", "doa4_bust_age", "doa4_bust_age_on"}) {
      g_ctx = std::string(name) + "=" + bad;
      ho::Handoff h = Full();
      h.guest_settings = TextWith(name, bad);
      const Bytes b = ho::Pack(h);
      ho::Handoff out;
      CHECK(!b.empty());
      CHECK(ho::Unpack(S(b), &out).empty());
      CHECK(ho::GuestSettingValue(out.guest_settings, name) == std::optional<std::string>(bad));
      std::vector<std::string> given;  // ApplyGuestSettings hands the value to the game's setter unchanged
      CHECK(ho::ApplyGuestSettings(out.guest_settings, [&](const std::string& n, const std::string& v) {
              if (n == name) given.push_back(v);
              return true;
            }).empty());
      CHECK(given == std::vector<std::string>{bad});
    }
    g_ctx = bad;
    std::string note = "stale";
    const lang::Saved s = lang::ResolveText(std::string(bad), std::string(bad), &note);
    CHECK(!s.text.has_value() && !s.subtitles.has_value());       // the game's own language and subtitles
    CHECK(note.find(std::string("language ") + bad) != std::string::npos);  // the log names each ignored value
    CHECK(note.find(std::string("subtitles ") + bad) != std::string::npos);
  }
  g_ctx.clear();
  // Part B PB4: a hostile "maybe" box and "abc" age pass the hand-off unchanged too; the joiner's reader of the session
  // value (np::SessionBust over doa4::suits::bust::SettingFromText) then runs the box off at 18 and names the value. The
  // joiner's refusal (the SDK's bool and int parsers in SetFlagByName, ApplyGuestText's read-back, np_session.cpp) is
  // not reachable here.
  Group("hostile host: a maybe box and an abc age pass the hand-off unchanged; the session reader runs the box off at 18, naming them");
  {
    ho::Handoff h = Full();
    std::map<std::string, std::string> m = Store();
    m["doa4_bust_age_on"] = "maybe";
    m["doa4_bust_age"] = "abc";
    h.guest_settings = ExpectedText(m);
    const Bytes b = ho::Pack(h);
    ho::Handoff out;
    CHECK(!b.empty());
    CHECK(ho::Unpack(S(b), &out).empty());
    std::map<std::string, std::string> given;
    CHECK(ho::ApplyGuestSettings(out.guest_settings, [&](const std::string& n, const std::string& v) {
            given[n] = v;
            return true;
          }).empty());
    CHECK(Val(given, "doa4_bust_age_on") == "maybe" && Val(given, "doa4_bust_age") == "abc");
    std::string note = "stale";
    const bust::AgeSetting s = bust::SettingFromText(ho::GuestSettingValue(out.guest_settings, "doa4_bust_age"),
                                                     ho::GuestSettingValue(out.guest_settings, "doa4_bust_age_on"), &note);
    CHECK(s == (bust::AgeSetting{false, 18}));
    CHECK(note.find("doa4_bust_age \"abc\"") != std::string::npos && note.find("doa4_bust_age_on \"maybe\"") != std::string::npos);
  }
  Group("hostile host: a valid pair from a hand-off resolves to itself; a missing line is the game's own, silently");
  {
    std::string note = "stale";
    const lang::Saved s = lang::ResolveText(std::string("2"), std::string("8"), &note);
    CHECK(s.text == std::optional<uint8_t>(2) && s.subtitles == std::optional<uint8_t>(8));
    CHECK(note.empty());
    const lang::Saved none = lang::ResolveText(std::nullopt, std::nullopt, &note);
    CHECK(!none.text.has_value() && !none.subtitles.has_value() && note.empty());
  }
}

// `text` without the lines of `names` (a recording made before those names were carried).
static std::string Without(const std::string& text, std::initializer_list<const char*> names) {
  std::string out;
  for (size_t i = 0; i < text.size();) {
    const size_t end = text.find('\n', i);
    const std::string line = text.substr(i, end - i + 1);
    i = end + 1;
    bool drop = false;
    for (const char* n : names) drop = drop || line.rfind(std::string(n) + "=", 0) == 0;
    if (!drop) out += line;
  }
  return out;
}

// R13 (the user's decision): a REPLAY of a recording made before a port setting existed applies it at its default; a
// hand-off without it is still refused, and a replay without an SDK or tweak setting is still refused. T2.2: the likeliest
// wrong versions are a fill that also reaches hand-offs, a fill of every missing name (SDK ones included), and a fill
// that duplicates a line the text already has.
static void TestReplayDefaults() {
  using Filled = std::vector<std::pair<std::string, std::string>>;
  // defaults the test can tell apart from every Store() value
  const auto default_of = [](const std::string& n) { return "<default of " + n + ">"; };
  const std::string full = GoodText();
  const std::string old_text = Without(full, {"doa4_language", "doa4_subtitles"});  // a recording made before G1
  CHECK(old_text.size() < full.size() && old_text.find("doa4_language=") == std::string::npos);
  std::map<std::string, std::string> set;
  const auto record = [&](const std::string& n, const std::string& v) {
    set[n] = v;
    return true;
  };

  Group("replay defaults: a replay text without doa4_language and doa4_subtitles gets both at their defaults, named, and applies");
  {
    Filled filled = {{"stale", "x"}};
    const std::string done = ho::CompleteGuestText(old_text, ho::TextSource::kReplay, default_of, &filled);
    CHECK(filled == Filled({{"doa4_language", "<default of doa4_language>"}, {"doa4_subtitles", "<default of doa4_subtitles>"}}));
    CHECK(done.rfind(old_text, 0) == 0);  // every recorded line kept as it is, first
    set.clear();
    CHECK(ho::ApplyGuestSettings(done, record).empty());
    CHECK(set.size() == ExpectedNames().size());
    CHECK(Val(set, "doa4_language") == "<default of doa4_language>" && Val(set, "doa4_subtitles") == "<default of doa4_subtitles>");
    const std::map<std::string, std::string> store = Store();
    for (const std::string& n : ExpectedNames()) {  // the rest of the recording's text exactly as recorded
      if (n == "doa4_language" || n == "doa4_subtitles") continue;
      g_ctx = n;
      CHECK(Val(set, n) == Val(store, n));
    }
    g_ctx.clear();
  }
  Group("replay defaults: the same text as a hand-off is not completed and is refused exactly as before");
  {
    Filled filled = {{"stale", "x"}};
    const std::string as_handoff = ho::CompleteGuestText(old_text, ho::TextSource::kHandoff, default_of, &filled);
    CHECK(as_handoff == old_text && filled.empty());
    CHECK(ho::ApplyGuestSettings(as_handoff, record) == "guest setting doa4_language: missing");
    ho::Handoff h = Full();
    h.guest_settings = as_handoff;
    CHECK(ho::Pack(h).empty());
    Raw r;
    r.guest = as_handoff;
    CHECK(UnpackRefusal(Encode(r)) == "guest setting doa4_language: missing");
  }
  Group("replay defaults: a replay text without an SDK or a tweak setting is still refused (only port names are filled)");
  for (const char* other : {"vsync", "doa4_tag_all_stages"}) {
    g_ctx = other;
    Filled filled;
    const std::string done =
        ho::CompleteGuestText(Without(old_text, {other}), ho::TextSource::kReplay, default_of, &filled);
    CHECK(filled.size() == 2);
    CHECK(ho::ApplyGuestSettings(done, record) == "guest setting " + std::string(other) + ": missing");
  }
  g_ctx.clear();
  Group("replay defaults: a complete text is unchanged; a recording without the bust setting gets it too");
  {
    Filled filled = {{"stale", "x"}};
    CHECK(ho::CompleteGuestText(full, ho::TextSource::kReplay, default_of, &filled) == full && filled.empty());
    const std::string done =
        ho::CompleteGuestText(Without(full, {"doa4_suits_full_bust"}), ho::TextSource::kReplay, default_of, &filled);
    CHECK(filled == Filled({{"doa4_suits_full_bust", "<default of doa4_suits_full_bust>"}}));
    CHECK(ho::ApplyGuestSettings(done, record).empty());
  }
  Group("replay defaults: a recording made before the Age box (0.3.7) gets doa4_bust_age_on and doa4_bust_age at their defaults, in list order, and applies");
  {
    Filled filled = {{"stale", "x"}};
    const std::string before_age = Without(full, {"doa4_bust_age_on", "doa4_bust_age"});
    CHECK(before_age.size() < full.size() && before_age.find("doa4_suits_full_bust=") != std::string::npos);
    const std::string done = ho::CompleteGuestText(before_age, ho::TextSource::kReplay, default_of, &filled);
    CHECK(filled == Filled({{"doa4_bust_age_on", "<default of doa4_bust_age_on>"}, {"doa4_bust_age", "<default of doa4_bust_age>"}}));
    set.clear();
    CHECK(ho::ApplyGuestSettings(done, record).empty());
    CHECK(Val(set, "doa4_bust_age_on") == "<default of doa4_bust_age_on>" && Val(set, "doa4_bust_age") == "<default of doa4_bust_age>");
    CHECK(Val(set, "doa4_suits_full_bust") == Val(Store(), "doa4_suits_full_bust"));  // the old line still applies as recorded
  }
  Group("replay defaults: a replay text without a final newline is completed on new lines; its last line keeps its value");
  {
    std::string cut = old_text;
    CHECK(!cut.empty() && cut.back() == '\n');
    cut.pop_back();  // the last recorded line (doa4_bust_age, the last port name before the language pair) now has no newline
    CHECK(cut.substr(cut.rfind('\n') + 1).rfind("doa4_bust_age=", 0) == 0);
    Filled filled;
    const std::string done = ho::CompleteGuestText(cut, ho::TextSource::kReplay, default_of, &filled);
    CHECK(filled.size() == 2);
    set.clear();
    CHECK(ho::ApplyGuestSettings(done, record).empty());  // NOT "doa4_language: missing" (merged into the age line)
    CHECK(Val(set, "doa4_bust_age") == Val(Store(), "doa4_bust_age"));  // the unterminated last line keeps its value
    CHECK(Val(set, "doa4_suits_full_bust") == Val(Store(), "doa4_suits_full_bust"));
    CHECK(Val(set, "doa4_language") == "<default of doa4_language>");
    // nothing to fill: the text is left as it is, and its unterminated last line is refused as before
    const std::string unfilled = ho::CompleteGuestText(full.substr(0, full.size() - 1), ho::TextSource::kReplay, default_of, &filled);
    CHECK(unfilled == full.substr(0, full.size() - 1) && filled.empty());
    CHECK(ho::ApplyGuestSettings(unfilled, record) == "the last guest setting line has no newline");
  }
}

static void TestCapture() {
  Group("capture: one query per name, in list order; the text is name=value lines in that order");
  const std::map<std::string, std::string> m = Store();
  std::vector<std::string> asked;
  const std::string text = ho::CaptureGuestSettings([&](const std::string& n) {
    asked.push_back(n);
    auto it = m.find(n);
    return it == m.end() ? std::string("<missing>") : it->second;
  });
  std::vector<std::string> want_asked;  // the trust-class settings are written at their default and not asked for
  for (const std::string& n : ExpectedNames()) {
    if (!IsTrusted(n)) want_asked.push_back(n);
  }
  CHECK(asked == want_asked);
  CHECK(text == ExpectedText(m));
  CHECK(!text.empty() && text.back() == '\n');
  CHECK(std::count(text.begin(), text.end(), '\n') == long(ExpectedNames().size()));
  CHECK(Has(text, "video_mode_width=a=b\n"));  // a value holding '=' is kept whole (the fixture gives it to index 18)
  CHECK(Has(text, "video_mode_height=\n"));    // an empty value stays an empty value (index 19)

  Group("capture: a value no line can hold (a newline or a carriage return) is refused, as empty text");
  for (const char* bad : {"x\ny", "\n", "x\r", "\r\n", "line1\nline2=3"}) {
    std::vector<size_t> untrusted;  // positions of the settings that are asked for
    for (size_t i = 0; i < ExpectedNames().size(); ++i) {
      if (!IsTrusted(ExpectedNames()[i])) untrusted.push_back(i);
    }
    for (size_t at : {untrusted.front(), untrusted[untrusted.size() / 2], untrusted.back()}) {
      g_ctx = std::string("value ") + (bad[0] == '\n' ? "newline-first" : bad) + " at " + std::to_string(at);
      const std::string t = ho::CaptureGuestSettings([&](const std::string& n) {
        return n == ExpectedNames()[at] ? std::string(bad) : std::string("1");
      });
      CHECK(t.empty());
    }
  }
  g_ctx.clear();
  {  // the control for the loop above: the same query with plain values captures
    const std::string t = ho::CaptureGuestSettings([&](const std::string&) { return std::string("1"); });
    CHECK(!t.empty());
  }

  // Vanilla mode (colour generator plan Task 7, amendment r2-F9): a host whose lobby latched vanilla mode carries its OWN
  // live values, the six boxes and the Age box on and the age 40 (vanilla mode leaves the tweaks and Age to their own
  // boxes; it never changes the values sent).
  // Excludes: a capture that consults vanilla::Running() and sends a vanilla view, every box off and age 18 (plan probe
  // 4), and a vanilla mode that clears the live values (then the reader below would not return them).
  std::printf("-- TestCapture (vanilla latched)\n");
  Group("capture: in vanilla mode the host's live boxes and Age go out, not the vanilla view");
  doa4::vanilla::ResetForTest();
  doa4::vanilla::Latch(true);
  {
    std::map<std::string, std::string> live = Store();
    for (const doa4::tweaks::Tweak& t : doa4::tweaks::AllTweaks()) live[t.cvar] = "true";
    live["doa4_bust_age_on"] = "true";
    live["doa4_bust_age"] = "40";
    const std::string text = ho::CaptureGuestSettings([&](const std::string& n) { return Val(live, n); });
    std::map<std::string, std::string> sent;  // the text's name=value lines, split at the first '='
    for (size_t i = 0; i < text.size();) {
      size_t end = text.find('\n', i);
      if (end == std::string::npos) end = text.size();
      const std::string line = text.substr(i, end - i);
      const size_t eq = line.find('=');
      if (eq != std::string::npos) sent[line.substr(0, eq)] = line.substr(eq + 1);
      i = end + 1;
    }
    for (const doa4::tweaks::Tweak& t : doa4::tweaks::AllTweaks()) {
      g_ctx = t.cvar;
      CHECK(Val(sent, t.cvar) == "true");  // the live value; the vanilla view would be "false"
    }
    g_ctx.clear();
    CHECK(Val(sent, "doa4_bust_age_on") == "true");  // not "false"
    CHECK(Val(sent, "doa4_bust_age") == "40");       // not "18"
    CHECK(text == ExpectedText(live));               // nothing else changed either
  }
  doa4::vanilla::ResetForTest();
}

// Vanilla mode's setting is never sent (design 6): it is not a carried name, and no Extras tweak is named so.
// Excludes: the cvar added to kPortSettings or made a tweak (then a joiner would apply the host's vanilla mode to a match
// process, which must ignore it).
static void TestVanillaNotCarried() {
  std::printf("-- TestVanillaNotCarried\n");
  Group("vanilla: doa4_vanilla_only is not carried and not a tweak");
  const std::vector<std::string>& names = ho::GuestSettingNames();
  CHECK(!names.empty());  // the absence below is read in a list that holds names
  CHECK(std::count(names.begin(), names.end(), std::string("doa4_vanilla_only")) == 0);
  CHECK(std::count(names.begin(), names.end(), std::string("doa4_hide_duplicate_costumes")) == 0);
  CHECK(std::count(names.begin(), names.end(), std::string("doa4_bust_age")) == 1);  // a positive control of the search
  for (const doa4::tweaks::Tweak& t : doa4::tweaks::AllTweaks()) {
    g_ctx = t.cvar;
    CHECK(std::string(t.cvar) != "doa4_vanilla_only");
    CHECK(std::string(t.cvar) != "doa4_hide_duplicate_costumes");
  }
  g_ctx.clear();
  bool listed_not_carried = false;
  for (const char* n : kPortNotCarried) listed_not_carried = listed_not_carried || std::string(n) == "doa4_vanilla_only";
  CHECK(listed_not_carried);  // classified in the census as host-only (R-i)
  bool hide_dups_not_carried = false;
  for (const char* n : kPortNotCarried) {
    hide_dups_not_carried = hide_dups_not_carried || std::string(n) == "doa4_hide_duplicate_costumes";
  }
  CHECK(hide_dups_not_carried);  // the same class
}

static void TestApply() {
  const std::map<std::string, std::string> want = Store();
  const std::string text = ExpectedText(want);
  const std::vector<std::string> names = ExpectedNames();

  Group("apply: capture then apply restores every value, one set per name in list order");
  {
    std::map<std::string, std::string> cur;
    for (const std::string& n : names) cur[n] = "OTHER-" + n;  // every value differs from the one to restore
    std::vector<std::string> order;
    const std::string why = ho::ApplyGuestSettings(text, [&](const std::string& n, const std::string& v) {
      order.push_back(n);
      cur[n] = v;
      return true;
    });
    CHECK(why.empty());
    CHECK(order == names);
    CHECK(cur == want);
    // the same through the real capture of a fake store
    std::map<std::string, std::string> dest;
    for (const std::string& n : names) dest[n] = "OTHER-" + n;
    const std::string cap = ho::CaptureGuestSettings([&](const std::string& n) { return Val(want, n); });
    CHECK(cap == text);
    CHECK(ho::ApplyGuestSettings(cap, [&](const std::string& n, const std::string& v) {
            dest[n] = v;
            return true;
          }).empty());
    CHECK(dest == want);
  }

  Group("apply: the order of the lines does not matter; the sets still go in list order");
  {
    std::vector<std::string> lines;
    for (size_t i = 0, at = 0; i < text.size();) {
      at = text.find('\n', i);
      lines.push_back(text.substr(i, at - i + 1));
      i = at + 1;
    }
    CHECK(lines.size() == names.size());
    std::string reversed;
    for (size_t i = lines.size(); i-- > 0;) reversed += lines[i];
    CHECK(reversed != text);
    std::vector<std::string> order;
    CHECK(ho::ApplyGuestSettings(reversed, [&](const std::string& n, const std::string&) {
            order.push_back(n);
            return true;
          }).empty());
    CHECK(order == names);
  }

  Group("apply: a value keeps '=', spaces and an empty value exactly");
  {
    std::map<std::string, std::string> cur;
    CHECK(ho::ApplyGuestSettings(text, [&](const std::string& n, const std::string& v) {
            cur[n] = v;
            return true;
          }).empty());
    size_t equals = 0, empties = 0, spaced = 0;
    for (const auto& kv : cur) {
      equals += kv.second == "a=b";
      empties += kv.second.empty();
      spaced += kv.second == " spaced value ";
    }
    CHECK(equals >= 2 && empties >= 2 && spaced >= 2);  // the fixture holds each shape, more than once
    CHECK(cur == want);
  }

  Group("apply: text missing any one listed name is refused, naming it, and nothing is set");
  for (size_t k = 0; k < names.size(); ++k) {
    const std::string line = names[k] + "=" + Val(want, names[k]) + "\n";
    const size_t at = text.find(line);
    CHECK(at != std::string::npos);
    std::string cut = text;
    cut.erase(at, line.size());
    int sets = 0;
    g_ctx = "without " + names[k];
    const std::string why = ho::ApplyGuestSettings(cut, [&](const std::string&, const std::string&) {
      ++sets;
      return true;
    });
    CHECK(why == "guest setting " + names[k] + ": missing");
    CHECK(sets == 0);
  }
  g_ctx.clear();
  {
    int sets = 0;
    const std::string why = ho::ApplyGuestSettings("", [&](const std::string&, const std::string&) {
      ++sets;
      return true;
    });
    CHECK(why == "guest setting " + names[0] + ": missing" && sets == 0);
  }

  Group("apply: an unknown name is refused (also one that is a near miss of a real name), and nothing is set");
  for (const char* extra : {"bogus_setting=1\n", "vsync2=1\n", "vsyn=1\n", " vsync=1\n", "VSYNC=1\n", "vsync =1\n", "headless=true\n",
                            "doa4_user_data=x\n", "d3d12_adapter=1\n"}) {
    int sets = 0;
    const std::string name = std::string(extra).substr(0, std::string(extra).find('='));
    g_ctx = extra;
    const std::string why = ho::ApplyGuestSettings(text + extra, [&](const std::string&, const std::string&) {
      ++sets;
      return true;
    });
    CHECK(why == "unknown guest setting " + name);
    CHECK(sets == 0);
  }
  g_ctx.clear();

  Group("apply: an unknown name is shown in the reason as printable ASCII, at most 64 characters");
  {
    auto none = [](const std::string&, const std::string&) { return true; };
    CHECK(ho::ApplyGuestSettings(text + "bad\x01name=1\n", none) == "unknown guest setting bad?name");
    CHECK(ho::ApplyGuestSettings(text + "caf\xC3\xA9=1\n", none) == "unknown guest setting caf??");
    // the edges of the printable range: space and '~' are shown, 0x1F and DEL are not
    CHECK(ho::ApplyGuestSettings(text + "a b~c=1\n", none) == "unknown guest setting a b~c");
    CHECK(ho::ApplyGuestSettings(text + "a\x1F" "b\x7F" "c=1\n", none) == "unknown guest setting a?b?c");
    CHECK(ho::ApplyGuestSettings(text + std::string(64, 'x') + "=1\n", none) == "unknown guest setting " + std::string(64, 'x'));
    CHECK(ho::ApplyGuestSettings(text + std::string(65, 'x') + "=1\n", none) ==
          "unknown guest setting " + std::string(64, 'x') + "...");
    CHECK(ho::ApplyGuestSettings(text + std::string(5000, 'y') + "=1\n", none) ==
          "unknown guest setting " + std::string(64, 'y') + "...");
  }

  Group("apply: a name given twice, a line without '=', an empty name, a blank line, a carriage return, no final newline");
  {
    int sets = 0;
    auto count = [&](const std::string&, const std::string&) {
      ++sets;
      return true;
    };
    CHECK(ho::ApplyGuestSettings(text + "vsync=false\n", count) == "guest setting vsync given twice" && sets == 0);
    CHECK(ho::ApplyGuestSettings(text + names[0] + "=" + Val(want, names[0]) + "\n", count) ==
          "guest setting " + names[0] + " given twice" && sets == 0);
    CHECK(ho::ApplyGuestSettings(text + "vsync\n", count) == "a malformed guest setting line" && sets == 0);
    CHECK(ho::ApplyGuestSettings(text + "=x\n", count) == "a malformed guest setting line" && sets == 0);
    CHECK(ho::ApplyGuestSettings(text + "\n", count) == "a malformed guest setting line" && sets == 0);
    CHECK(ho::ApplyGuestSettings("\n" + text, count) == "a malformed guest setting line" && sets == 0);
    std::string cr = text;
    cr.insert(cr.size() - 1, "\r");
    CHECK(ho::ApplyGuestSettings(cr, count) == "a carriage return in the guest settings" && sets == 0);
    std::string nonl = text;
    nonl.pop_back();
    CHECK(ho::ApplyGuestSettings(nonl, count) == "the last guest setting line has no newline" && sets == 0);
    CHECK(ho::ApplyGuestSettings(text, count).empty() && sets == int(names.size()));  // the control: the text itself applies
  }

  Group("apply: the first value the game refuses is the result; later names are not set, earlier ones were");
  for (size_t k : {size_t(0), names.size() / 2, names.size() - 1}) {
    std::vector<std::string> order;
    g_ctx = "refuse " + names[k];
    const std::string why = ho::ApplyGuestSettings(text, [&](const std::string& n, const std::string&) {
      order.push_back(n);
      return n != names[k];
    });
    CHECK(why == "the game refused guest setting " + names[k]);
    CHECK(order.size() == k + 1 && order.back() == names[k]);
    CHECK(std::equal(order.begin(), order.end(), names.begin()));
  }
  g_ctx.clear();
  {  // two refusals: the first in list order is the one reported
    const std::string why = ho::ApplyGuestSettings(text, [&](const std::string& n, const std::string&) {
      return n != names[3] && n != names[10];
    });
    CHECK(why == "the game refused guest setting " + names[3]);
  }
}

// =====================================================================================================
// The trust class (fix round 1): settings that would loosen the joiner's PC are forced to their default
// =====================================================================================================

// Values that are not the default of a trust-class setting, among them spellings of the default the registry would
// not print ("False", "1", " false"): the check is on the exact text, so every one of them is refused.
static std::vector<std::string> NonDefaults(const std::string& def) {
  if (def == "true" || def == "false") {
    return {def == "true" ? "false" : "true", "True", "TRUE", "False", "FALSE", "1", "0", "yes", "no", "", " ", def + " ", " " + def};
  }
  if (def.empty()) return {"x", " ", "-nologo", "0", "false"};
  return {"255", "257", "0", "-256", def + "0", "0" + def, def + ".0", def + " ", "", "true"};  // a number
}

static std::string TrustReason(const std::string& name) { return "guest setting " + name + " may not differ from its default"; }

static void TestTrustClass() {
  Group("trust: the class is the pinned list, in list order; each member is carried; the two judged-not-trust names are outside");
  const std::vector<ho::TrustedSetting>& got = ho::TrustedSettings();
  CHECK(kTrustedCount == 11);
  CHECK(got.size() == kTrustedCount);
  for (size_t i = 0; i < got.size() && i < kTrustedCount; ++i) {
    g_ctx = kTrusted[i].name;
    CHECK(got[i].name == kTrusted[i].name);
    CHECK(got[i].default_text == kTrusted[i].default_text);
  }
  g_ctx.clear();
  CHECK(&ho::TrustedSettings() == &got);
  const std::vector<std::string> names = ExpectedNames();
  const std::set<std::string> carried(names.begin(), names.end());
  for (const Trusted& t : kTrusted) {
    g_ctx = t.name;
    CHECK(carried.count(t.name));
    for (const std::string& other : NonDefaults(t.default_text)) CHECK(other != t.default_text);  // the examples differ
  }
  g_ctx.clear();
  // judged, not trust: a non-default value does not weaken a boundary (stricter protection; a fill with 0xCD)
  CHECK(!IsTrusted("protect_on_release") && !IsTrusted("scribble_heap"));
  CHECK(!IsTrusted("vsync") && !IsTrusted("window_width") && !IsTrusted("doa4_tag_all_stages") && !IsTrusted("async_shader_compilation"));

  Group("trust: Capture writes the default of a trust-class setting whatever the host has, and does not ask for it");
  {
    std::vector<std::string> asked;
    const std::string text = ho::CaptureGuestSettings([&](const std::string& n) {
      asked.push_back(n);
      return "HOST-" + n;  // every host value is a non-default
    });
    std::vector<std::string> want_asked;
    std::map<std::string, std::string> m;
    for (const std::string& n : names) {
      std::string def;
      if (IsTrusted(n, &def)) {
        m[n] = def;
      } else {
        m[n] = "HOST-" + n;
        want_asked.push_back(n);
      }
    }
    CHECK(asked == want_asked);
    CHECK(text == ExpectedText(m));
    for (const Trusted& t : kTrusted) {
      g_ctx = t.name;
      CHECK(Has(text, std::string(t.name) + "=" + t.default_text + "\n"));
      CHECK(!Has(text, std::string(t.name) + "=HOST-"));
    }
    g_ctx.clear();
    // a trust-class value that no line could hold is never read, so it cannot stop the capture; an asked one still does
    const std::string t2 = ho::CaptureGuestSettings([&](const std::string& n) { return IsTrusted(n) ? std::string("a\nb") : std::string("1"); });
    CHECK(!t2.empty() && Has(t2, "cl=\n"));
    // and the captured text is accepted by Apply (the host's own session applies it too)
    int sets = 0;
    CHECK(ho::ApplyGuestSettings(text, [&](const std::string&, const std::string&) {
            ++sets;
            return true;
          }).empty());
    CHECK(sets == int(names.size()));
  }

  Group("trust: Apply refuses every trust-class setting off its default, with the pinned reason, and sets nothing");
  size_t refused = 0;
  for (const Trusted& t : kTrusted) {
    for (const std::string& other : NonDefaults(t.default_text)) {
      g_ctx = std::string(t.name) + "=" + other;
      int sets = 0;
      const std::string why = ho::ApplyGuestSettings(TextWith(t.name, other), [&](const std::string&, const std::string&) {
        ++sets;
        return true;
      });
      CHECK(why == TrustReason(t.name));
      CHECK(sets == 0);
      ++refused;
    }
  }
  g_ctx.clear();
  CHECK(refused >= 11 * 5);
  {  // two settings off: the first in list order is the one named
    std::map<std::string, std::string> m = Store();
    m[kTrusted[10].name] = "true";
    m[kTrusted[3].name] = "true";
    CHECK(ho::ApplyGuestSettings(ExpectedText(m), [](const std::string&, const std::string&) { return true; }) == TrustReason(kTrusted[3].name));
  }
  {  // the control: at their defaults they apply, and a joiner whose own values differ is forced to the defaults
    std::map<std::string, std::string> cur;
    for (const std::string& n : names) cur[n] = "OTHER-" + n;
    CHECK(ho::ApplyGuestSettings(GoodText(), [&](const std::string& n, const std::string& v) {
            cur[n] = v;
            return true;
          }).empty());
    for (const Trusted& t : kTrusted) {
      g_ctx = t.name;
      CHECK(Val(cur, t.name) == t.default_text);
    }
    g_ctx.clear();
  }

  Group("trust: Pack and Unpack refuse a hand-off whose settings carry a trust-class setting off its default");
  for (const Trusted& t : kTrusted) {
    for (const std::string& other : NonDefaults(t.default_text)) {
      g_ctx = std::string(t.name) + "=" + other;
      ho::Handoff h = Full();
      h.guest_settings = TextWith(t.name, other);
      CHECK(ho::Pack(h).empty());
      Raw r;
      r.guest = TextWith(t.name, other);
      CHECK(UnpackRefusal(Encode(r)) == TrustReason(t.name));
    }
  }
  g_ctx.clear();
  {
    ho::Handoff out;
    CHECK(!ho::Pack(Full()).empty() && ho::Unpack(S(Encode(Raw())), &out).empty());  // the control: the defaults pass
  }
}

static void TestSettingsInHandoff() {
  Group("settings text: Pack and Unpack refuse what ApplyGuestSettings refuses (the host fails early, the joiner before it writes a file)");
  const std::string good = GoodText();
  const std::vector<std::string> names = ExpectedNames();
  std::string reversed;  // the same lines in the opposite order: valid
  {
    std::vector<std::string> lines;
    for (size_t i = 0; i < good.size();) {
      const size_t end = good.find('\n', i);
      lines.push_back(good.substr(i, end - i + 1));
      i = end + 1;
    }
    for (size_t i = lines.size(); i-- > 0;) reversed += lines[i];
  }
  CHECK(reversed != good);
  {
    ho::Handoff h = Full();
    ho::Handoff out;
    h.guest_settings = reversed;
    const Bytes b = ho::Pack(h);
    CHECK(!b.empty() && ho::Unpack(S(b), &out).empty() && out.guest_settings == reversed);  // no order is demanded
  }
  struct Case {
    std::string text;
    std::string reason;
  };
  const std::vector<Case> cases = {
      {"", "guest setting " + names.front() + ": missing"},                                  // empty: nothing to apply
      {good.substr(0, good.size() - 1), "the last guest setting line has no newline"},
      {good + "bogus_setting=1\n", "unknown guest setting bogus_setting"},
      {good + "vsync=false\n", "guest setting vsync given twice"},
      {good + "vsync\n", "a malformed guest setting line"},
      {good + "=x\n", "a malformed guest setting line"},
      {good + "\n", "a malformed guest setting line"},
      {"\n" + good, "a malformed guest setting line"},
      {TextWith("vsync", "x\ry"), "a carriage return in the guest settings"},
      {TextWith("vsync", "x\ny=2"), "unknown guest setting y"},                              // a newline in a value is a new line
      {good.substr(good.find('\n') + 1), "guest setting " + names.front() + ": missing"},    // the first line missing
      {good.substr(0, good.rfind('\n', good.size() - 2) + 1), "guest setting " + names.back() + ": missing"},  // the last
  };
  size_t n = 0;
  for (const Case& c : cases) {
    g_ctx = "case " + std::to_string(n++);
    CHECK(ho::ApplyGuestSettings(c.text, [](const std::string&, const std::string&) { return true; }) == c.reason);
    ho::Handoff h = Full();
    h.guest_settings = c.text;
    CHECK(ho::Pack(h).empty());
    Raw r;
    r.guest = c.text;
    CHECK(UnpackRefusal(Encode(r)) == c.reason);  // the same parser, the same words
  }
  g_ctx.clear();
  CHECK(n == 12);
  {  // a value no line can hold never reaches Pack: Capture returned empty text for it
    const std::string empty_capture = ho::CaptureGuestSettings([](const std::string&) { return std::string("x\ny"); });
    ho::Handoff h = Full();
    h.guest_settings = empty_capture;
    CHECK(empty_capture.empty() && ho::Pack(h).empty());
  }
}

static void TestPeerAndRelease() {
  Group("peer and ports: a zero local port, peer port or peer address 0.0.0.0 is refused (Pack and Unpack); their neighbours are not");
  struct PCase {
    uint16_t local;
    std::array<uint8_t, 4> ip;
    uint16_t port;
    const char* reason;  // "" = accepted
  };
  const std::array<uint8_t, 4> ok_ip = {203, 0, 113, 7};
  const PCase cases[] = {
      {7201, ok_ip, 7200, ""},
      {0, ok_ip, 7200, "a zero local port"},
      {1, ok_ip, 7200, ""},
      {65535, ok_ip, 7200, ""},
      {7201, {0, 0, 0, 0}, 7200, "a zero peer address"},
      {7201, {0, 0, 0, 1}, 7200, ""},
      {7201, {0, 0, 1, 0}, 7200, ""},
      {7201, {0, 1, 0, 0}, 7200, ""},
      {7201, {1, 0, 0, 0}, 7200, ""},
      {7201, {255, 255, 255, 255}, 7200, ""},
      {7201, ok_ip, 0, "a zero peer port"},
      {7201, ok_ip, 1, ""},
      {7201, ok_ip, 65535, ""},
  };
  size_t n = 0;
  for (const PCase& c : cases) {
    g_ctx = "case " + std::to_string(n++);
    ho::Handoff h = Full();
    h.local_port = c.local;
    h.peer.ip = c.ip;
    h.peer.port = c.port;
    Raw r;
    r.local_port = c.local;
    r.ip = c.ip;
    r.peer_port = c.port;
    ho::Handoff out;
    if (std::string(c.reason).empty()) {
      CHECK(!ho::Pack(h).empty() && ho::Unpack(S(Encode(r)), &out).empty());
      CHECK(out.local_port == c.local && out.peer.ip == c.ip && out.peer.port == c.port);
    } else {
      CHECK(ho::Pack(h).empty());
      CHECK(UnpackRefusal(Encode(r)) == c.reason);
    }
  }
  g_ctx.clear();
  CHECK(n == 13);

  Group("release text: printable ASCII only (every byte value at the start, middle and end), the empty text and 200 characters are fine");
  int accepted = 0, rejected = 0;
  for (int c = 0; c < 256; ++c) {
    const bool printable = c >= 0x20 && c <= 0x7E;
    for (int where = 0; where < 3; ++where) {
      const std::string ch(1, char(c));
      const std::string release = where == 0 ? ch + "bc" : where == 1 ? "a" + ch + "c" : "ab" + ch;
      g_ctx = "byte " + std::to_string(c) + " position " + std::to_string(where);
      ho::Handoff h = Full();
      h.release = release;
      Raw r;
      r.release = release;
      ho::Handoff out;
      if (printable) {
        CHECK(!ho::Pack(h).empty() && ho::Unpack(S(Encode(r)), &out).empty() && out.release == release);
        ++accepted;
      } else {
        CHECK(ho::Pack(h).empty());
        CHECK(UnpackRefusal(Encode(r)) == "the release text is not printable ASCII");
        ++rejected;
      }
    }
  }
  g_ctx.clear();
  CHECK(accepted == 95 * 3 && rejected == 161 * 3);
  {
    std::string all;
    for (int c = 0x20; c <= 0x7E; ++c) all += char(c);
    ho::Handoff h = Full();
    h.release = all;
    Raw r;
    r.release = all;
    ho::Handoff out;
    CHECK(!ho::Pack(h).empty() && ho::Unpack(S(Encode(r)), &out).empty() && out.release == all);
    h.release.clear();
    r.release.clear();
    CHECK(!ho::Pack(h).empty() && ho::Unpack(S(Encode(r)), &out).empty() && out.release.empty());  // "" = no tag sent
  }
}

// =====================================================================================================
// Every cvar the SDK and the port define is classified; the trust-class defaults are the SDK's own
// =====================================================================================================

struct CvarDef {
  std::string type;           // BOOL, STRING, INT32, UINT32, DOUBLE ... (the macro's suffix)
  std::string default_token;  // the second macro argument as written
};

// The cvars defined by REXCVAR_DEFINE_<TYPE>( name, default ... in the .cpp/.h/.cc files below `root` (the definition
// may continue on the next line, as audio_maxqframes' does). The first definition of a name counts.
static std::map<std::string, CvarDef> ScanCvars(const std::filesystem::path& root, size_t* files) {
  std::map<std::string, CvarDef> defs;
  std::error_code ec;
  *files = 0;
  for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
       !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const std::string ext = it->path().extension().string();
    if (ext != ".cpp" && ext != ".h" && ext != ".cc") continue;
    std::ifstream in(it->path(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    ++*files;
    static const std::string kKey = "REXCVAR_DEFINE_";
    auto skip_space = [&](size_t p) {
      while (p < text.size() && std::isspace(static_cast<unsigned char>(text[p]))) ++p;
      return p;
    };
    for (size_t at = text.find(kKey); at != std::string::npos; at = text.find(kKey, at + 1)) {
      // Skip macro definitions (#define REXCVAR_DEFINE_*(name, ...)) in doa4_sdk.h
      size_t ls = at;
      while (ls > 0 && text[ls - 1] != '\n') --ls;
      while (ls < at && std::isspace(static_cast<unsigned char>(text[ls]))) ++ls;
      if (ls < at && text[ls] == '#') continue;
      size_t p = at + kKey.size();
      const size_t type_begin = p;
      while (p < text.size() && (std::isupper(static_cast<unsigned char>(text[p])) || std::isdigit(static_cast<unsigned char>(text[p])) || text[p] == '_')) ++p;
      const std::string type = text.substr(type_begin, p - type_begin);
      if (p >= text.size() || text[p] != '(') continue;
      p = skip_space(p + 1);
      size_t q = p;
      while (q < text.size() && (std::isalnum(static_cast<unsigned char>(text[q])) || text[q] == '_')) ++q;
      if (q == p) continue;
      const std::string name = text.substr(p, q - p);
      // the second argument: up to a comma or the closing parenthesis outside quotes and nested parentheses
      std::string token;
      p = skip_space(q);
      if (p < text.size() && text[p] == ',') {
        p = skip_space(p + 1);
        int depth = 0;
        bool quoted = false;
        for (; p < text.size(); ++p) {
          const char c = text[p];
          if (quoted) {
            token += c;
            if (c == '\\' && p + 1 < text.size()) token += text[++p];
            else if (c == '"') quoted = false;
            continue;
          }
          if (c == '"') quoted = true;
          else if (c == '(') ++depth;
          else if (c == ')' && depth == 0) break;
          else if (c == ')') --depth;
          else if (c == ',' && depth == 0) break;
          token += c;
        }
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back()))) token.pop_back();
      }
      defs.emplace(name, CvarDef{type, token});
    }
  }
  return defs;
}

// Hotkeys Task 3 (spec P1.C2): the ten hotkey binds of the Esc menu's Hotkeys table. RegisterBind (the SDK's
// src/ui/keybinds.cpp) makes each one a string cvar at run time, so no REXCVAR_DEFINE_ names it and neither census
// holds it; this list is their own, checked against doa4::hotkeys::kHotkeys and against the RegisterBind calls of both
// source trees (a new bind turns the test red until it is classified here).
static const char* const kRunTimeBindNames[] = {
    "bind_doa4_menu",      "bind_doa4_fullscreen", "bind_doa4_photo",    "bind_doa4_fps",  "bind_doa4_netstats",
    "bind_doa4_audiomark", "bind_doa4_diag",       "bind_debug_overlay", "bind_settings",  "bind_achievements",
    "bind_console",        "bind_doa4_hitboxes",   "bind_doa4_freecam",  "bind_doa4_frame_data"};
static constexpr size_t kRunTimeBindCount = sizeof(kRunTimeBindNames) / sizeof(kRunTimeBindNames[0]);

// The literal first argument of every `RegisterBind("<name>"` in text (qualified or not; never the declaration, whose
// first argument is not a literal; UnregisterBind's lower-case r never matches), one entry per call site, with its
// line in `lines` (same index).
static std::vector<std::string> ScanBindsInText(const std::string& text, std::vector<size_t>* lines) {
  std::vector<std::string> names;
  static const std::string kKey = "RegisterBind(\"";
  for (size_t at = text.find(kKey); at != std::string::npos; at = text.find(kKey, at + 1)) {
    const size_t begin = at + kKey.size();
    const size_t close = text.find('"', begin);
    names.push_back(close == std::string::npos ? text.substr(begin) : text.substr(begin, close - begin));
    lines->push_back(1 + static_cast<size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')));
  }
  return names;
}

// ScanBindsInText over every .cpp, .h and .cc under root; `where` gets "<file>:<line>" per site (same index).
// Supports both v0.8 RegisterBind("<name>") and v0.13 PortBind("<name>") + SDK kStandardOverlayEntries.
static std::vector<std::string> ScanRegisterBinds(const std::filesystem::path& root, std::vector<std::string>* where) {
  std::vector<std::string> names;
  std::error_code ec;
  for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
       !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const std::string ext = it->path().extension().string();
    if (ext != ".cpp" && ext != ".h" && ext != ".cc") continue;
    std::ifstream in(it->path(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<size_t> lines;
    for (std::string& n : ScanBindsInText(text, &lines)) names.push_back(std::move(n));
    for (size_t line : lines) where->push_back(it->path().filename().string() + ":" + std::to_string(line));
    // v0.13 port binds: PortBind("bind_doa4_...", ...)
    static const std::string kPortKey = "PortBind(\"";
    for (size_t at = text.find(kPortKey); at != std::string::npos; at = text.find(kPortKey, at + 1)) {
      const size_t begin = at + kPortKey.size();
      const size_t close = text.find('"', begin);
      if (close == std::string::npos) continue;
      names.push_back(text.substr(begin, close - begin));
      const size_t line = 1 + static_cast<size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
      where->push_back(it->path().filename().string() + ":" + std::to_string(line));
    }
    // v0.13 SDK standard overlay entries in src/ui/ui_system.cpp
    if (it->path().filename() == "ui_system.cpp") {
      const size_t tbl = text.find("kStandardOverlayEntries[]");
      const size_t end_tbl = tbl == std::string::npos ? std::string::npos : text.find("};", tbl);
      if (tbl != std::string::npos && end_tbl != std::string::npos) {
        const std::string block = text.substr(tbl, end_tbl - tbl);
        for (const std::pair<const char*, const char*> entry :
             {std::pair{"\"debug\"", "bind_debug_overlay"}, std::pair{"\"console\"", "bind_console"},
              std::pair{"\"settings\"", "bind_settings"}, std::pair{"\"achievements\"", "bind_achievements"}}) {
          const size_t pos = block.find(entry.first);
          if (pos != std::string::npos) {
            names.push_back(entry.second);
            const size_t line = 1 + static_cast<size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(tbl + pos), '\n'));
            where->push_back(it->path().filename().string() + ":" + std::to_string(line));
          }
        }
      }
    }
  }
  return names;
}

// ReXGlue v0.13.0 SDK setting scanner: collects every REX_SETTING(type, name, default, ...) under
// <sdk_root>/src and <sdk_root>/include, keyed by "<SettingOwner>.<name>".
static std::string MapV13Type(const std::string& cpp_type) {
  if (cpp_type == "bool") return "BOOL";
  if (cpp_type == "std::string" || cpp_type == "std::filesystem::path") return "STRING";
  if (cpp_type == "i32" || cpp_type == "int32_t") return "INT32";
  if (cpp_type == "u32" || cpp_type == "uint32_t") return "UINT32";
  if (cpp_type == "i64" || cpp_type == "int64_t") return "INT64";
  if (cpp_type == "u64" || cpp_type == "uint64_t") return "UINT64";
  if (cpp_type == "f64" || cpp_type == "double") return "DOUBLE";
  return cpp_type;
}

static std::map<std::string, CvarDef> ScanV13SdkSettings(const std::filesystem::path& sdk_src,
                                                         const std::filesystem::path& port_src,
                                                         size_t* files,
                                                         std::map<std::string, CvarDef>* scoped_out) {
  const std::filesystem::path sdk_root = sdk_src.parent_path();
  std::map<std::string, std::string> class_owner;
  std::vector<std::filesystem::path> all_files;
  std::error_code ec;
  *files = 0;
  for (const std::filesystem::path& dir : {sdk_src, sdk_root / "include"}) {
    for (std::filesystem::recursive_directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const std::string ext = it->path().extension().string();
      if (ext != ".cpp" && ext != ".h" && ext != ".cc") continue;
      all_files.push_back(it->path());
      ++*files;
    }
    ec.clear();
  }
  // Pass 1: find SettingOwner("prefix") constructors -> class_owner[ClassName] = "prefix"
  for (const auto& path : all_files) {
    std::ifstream in(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    static const std::string kOwner = "SettingOwner(\"";
    for (size_t at = text.find(kOwner); at != std::string::npos; at = text.find(kOwner, at + 1)) {
      const size_t p0 = at + kOwner.size();
      const size_t p1 = text.find('"', p0);
      if (p1 == std::string::npos) continue;
      const std::string prefix = text.substr(p0, p1 - p0);
      const size_t win_start = at > 160 ? at - 160 : 0;
      const std::string ctx = text.substr(win_start, at - win_start);
      const size_t lp = ctx.rfind('(');
      if (lp == std::string::npos) continue;
      size_t id_end = lp;
      while (id_end > 0 && std::isspace(static_cast<unsigned char>(ctx[id_end - 1]))) --id_end;
      size_t id_beg = id_end;
      while (id_beg > 0 && (std::isalnum(static_cast<unsigned char>(ctx[id_beg - 1])) || ctx[id_beg - 1] == '_')) --id_beg;
      if (id_end > id_beg) class_owner[ctx.substr(id_beg, id_end - id_beg)] = prefix;
    }
  }
  // Pass 2: scan REX_SETTING(type, name, default, ...)
  std::map<std::string, CvarDef> scoped;
  for (const auto& path : all_files) {
    if (path.filename() == "setting.h") continue;  // macro definition & doc comment
    std::ifstream in(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    static const std::string kKey = "REX_SETTING(";
    if (text.find(kKey) == std::string::npos) continue;
    auto skip_space = [&](size_t p) {
      while (p < text.size() && std::isspace(static_cast<unsigned char>(text[p]))) ++p;
      return p;
    };
    for (size_t at = text.find(kKey); at != std::string::npos; at = text.find(kKey, at + 1)) {
      // Find enclosing SettingOwner subclass before `at`
      std::string owner = "?";
      size_t best = std::string::npos;
      for (const auto& kv : class_owner) {
        const std::string needle1 = "class " + kv.first;
        const std::string needle2 = "struct " + kv.first;
        const std::string needle3 = "API " + kv.first;
        for (const std::string& nd : {needle1, needle2, needle3}) {
          const size_t pos = text.rfind(nd, at);
          if (pos != std::string::npos && (best == std::string::npos || pos > best)) {
            best = pos;
            owner = kv.second;
          }
        }
      }
      size_t p = skip_space(at + kKey.size());
      const size_t comma1 = text.find(',', p);
      if (comma1 == std::string::npos) continue;
      std::string cpp_type = text.substr(p, comma1 - p);
      while (!cpp_type.empty() && std::isspace(static_cast<unsigned char>(cpp_type.back()))) cpp_type.pop_back();
      p = skip_space(comma1 + 1);
      size_t q = p;
      while (q < text.size() && (std::isalnum(static_cast<unsigned char>(text[q])) || text[q] == '_')) ++q;
      if (q == p) continue;
      const std::string leaf = text.substr(p, q - p);
      p = skip_space(q);
      std::string token;
      if (p < text.size() && text[p] == ',') {
        p = skip_space(p + 1);
        int depth = 0;
        bool quoted = false;
        for (; p < text.size(); ++p) {
          const char c = text[p];
          if (quoted) {
            token += c;
            if (c == '\\' && p + 1 < text.size()) token += text[++p];
            else if (c == '"') quoted = false;
            continue;
          }
          if (c == '"') quoted = true;
          else if (c == '(') ++depth;
          else if (c == ')' && depth == 0) break;
          else if (c == ')') --depth;
          else if (c == ',' && depth == 0) break;
          token += c;
        }
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back()))) token.pop_back();
      }
      scoped.emplace(owner + "." + leaf, CvarDef{MapV13Type(cpp_type), token});
    }
  }
  if (scoped_out) *scoped_out = scoped;

  // Map v0.8 flat names through doa4_sdk.cpp kSettingAliases + add_fallback + sdk aliases.cpp
  std::map<std::string, CvarDef> flat;
  auto load_aliases = [&](const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (size_t at = text.find("{\""); at != std::string::npos; at = text.find("{\"", at + 2)) {
      const size_t a0 = at + 2;
      const size_t a1 = text.find('"', a0);
      if (a1 == std::string::npos) break;
      const size_t c = text.find(',', a1);
      if (c == std::string::npos || c > a1 + 4) continue;
      const size_t b0 = text.find('"', c);
      if (b0 == std::string::npos || b0 > c + 12) continue;
      const size_t b1 = text.find('"', b0 + 1);
      if (b1 == std::string::npos) break;
      const std::string old_name = text.substr(a0, a1 - a0);
      const std::string new_name = text.substr(b0 + 1, b1 - (b0 + 1));
      const auto it = scoped.find(new_name);
      if (it != scoped.end()) flat.emplace(old_name, it->second);
    }
    static const std::string kFb = "add_fallback(\"";
    for (size_t at = text.find(kFb); at != std::string::npos; at = text.find(kFb, at + 1)) {
      const size_t a0 = at + kFb.size();
      const size_t a1 = text.find('"', a0);
      if (a1 == std::string::npos) break;
      const size_t b0 = text.find('"', a1 + 1);
      if (b0 == std::string::npos) break;
      const size_t b1 = text.find('"', b0 + 1);
      if (b1 == std::string::npos) break;
      const std::string name = text.substr(a0, a1 - a0);
      const std::string def = text.substr(b0 + 1, b1 - (b0 + 1));
      const std::string typ = (def == "true" || def == "false") ? "BOOL" : "STRING";
      const std::string tok = (typ == "STRING") ? ("\"" + def + "\"") : def;
      flat.emplace(name, CvarDef{typ, tok});
    }
  };
  load_aliases(port_src / "doa4_sdk.cpp");
  load_aliases(sdk_src / "base" / "settings" / "aliases.cpp");
  return flat;
}

// Task 2b: the controller keys a session keeps in the player's config (the Esc menu's Controls tab saves) are exactly
// these 31, and every one is the player's own: not carried, family "input", never trusted. A carried or trusted key here
// would let a host-imposed value persist after the session (carry 2b). Hotkeys Task 3: so are the ten run-time binds
// (kRunTimeBindNames): a Hotkeys save made during a session is kept after it (spec Part 1 goal 7).
static void TestSessionLocalKeys(const std::string& sdk_src, const std::string& port_src) {
  Group("session-local keys: the Controls tab's saves, all not carried");
  std::vector<std::string> want = {"pad_calibration_p1", "pad_calibration_p2", "pad_calibration_p3", "pad_calibration_p4",
                                   "pad_remap_p1", "pad_remap_p2", "pad_remap_p3", "pad_remap_p4",
                                   "pad_vibration_p1", "pad_vibration_p2", "pad_vibration_p3", "pad_vibration_p4",
                                   "mnk_mode", "mnk_user_index"};
  for (const char* k : {"a", "b", "x", "y", "left_shoulder", "right_shoulder", "left_trigger", "right_trigger", "back",
                        "start", "guide", "lstick_press", "rstick_press", "lstick_up", "lstick_down", "lstick_left",
                        "lstick_right", "dpad_up", "dpad_down", "dpad_left", "dpad_right"}) {
    want.push_back(std::string("keybind_") + k);
  }
  CHECK(want.size() == 35);
  std::set<std::string> carried(kSdkNames, kSdkNames + kSdkCount);
  for (const std::string& n : want) {
    g_ctx = n;
    CHECK(ho::IsSessionLocalKey(n));
    const NotCarried* nc = nullptr;
    for (const NotCarried& e : kSdkNotCarried) {
      if (n == e.name) nc = &e;
    }
    CHECK(nc != nullptr && std::string(nc->family) == "input");
    CHECK(!carried.count(n));
    CHECK(!IsTrusted(n));
  }
  g_ctx.clear();
  // every carried and every trusted name is refused (the whole lists, not a sample)
  for (const std::string& n : carried) {
    g_ctx = n;
    CHECK(!ho::IsSessionLocalKey(n));
  }
  for (const Trusted& t : kTrusted) {
    g_ctx = t.name;
    CHECK(!ho::IsSessionLocalKey(t.name));
  }
  g_ctx.clear();
  // near misses and other menu saves
  for (const char* n : {"resolution_scale", "audio_volume", "audio_follow_speed", "doa4_bust_age", "mnk_sensitivity", "input_backend",
                        "pad_fresh_read", "pad_calibration_p5", "pad_remap_p5", "pad_vibration_p0", "keybind_", "keybind_a ", "PAD_REMAP_P1",
                        "doa4_photo_dir", "swap_post_effect", "bind_doa4_", "bind_doa4_menu ", "BIND_CONSOLE",
                        "bind_", "doa4_fullscreen_last", ""}) {
    g_ctx = n;
    CHECK(!ho::IsSessionLocalKey(n));
  }
  g_ctx.clear();
  // exactly 35 among every name the census knows, all of them in kSdkNotCarried; none of the port's
  size_t accepted = 0;
  for (const NotCarried& e : kSdkNotCarried) accepted += ho::IsSessionLocalKey(e.name) ? 1 : 0;
  CHECK(accepted == 35);
  size_t accepted_port = 0;
  for (const char* n : kPortNotCarried) accepted_port += ho::IsSessionLocalKey(n) ? 1 : 0;
  for (const char* n : kPortCarried) accepted_port += ho::IsSessionLocalKey(n) ? 1 : 0;
  CHECK(accepted_port == 0);  // doa4_fullscreen_last among them (spec P2.C2: never session-local)

  Group("session-local keys: the ten run-time hotkey binds, the player's own");
  CHECK(kRunTimeBindCount == 14);
  const std::set<std::string> binds(kRunTimeBindNames, kRunTimeBindNames + kRunTimeBindCount);
  CHECK(binds.size() == 14);  // no name twice
  std::set<std::string> not_carried, port_names;
  for (const NotCarried& e : kSdkNotCarried) not_carried.insert(e.name);
  for (const char* n : kPortNotCarried) port_names.insert(n);
  for (const char* n : kPortCarried) port_names.insert(n);
  const std::vector<std::string>& guest = ho::GuestSettingNames();
  CHECK(!guest.empty());
  for (const std::string& n : binds) {
    g_ctx = n;
    CHECK(ho::IsSessionLocalKey(n));
    CHECK(!carried.count(n));
    CHECK(!not_carried.count(n));
    CHECK(!port_names.count(n));
    CHECK(!IsTrusted(n));
    CHECK(std::find(guest.begin(), guest.end(), n) == guest.end());
  }
  g_ctx.clear();
  // the list is the Hotkeys table's cvars (src/doa4_hotkeys.cpp kHotkeys), no more, no fewer
  std::set<std::string> table;
  for (const doa4::hotkeys::Hotkey& h : doa4::hotkeys::kHotkeys) table.insert(h.cvar);
  CHECK(table.size() == doa4::hotkeys::kHotkeys.size());
  CHECK(table == binds);
  // the scanner's own controls: a call qualified or not, on its own line; never UnregisterBind, the declaration, or a
  // name that is not a literal
  {
    std::vector<size_t> lines;
    const std::vector<std::string> got = ScanBindsInText(
        "void RegisterBind(std::string_view name, std::string_view default_key);\n"
        "  rex::ui::RegisterBind(\"bind_a\", \"F1\", \"A\", [] {});\n"
        "rex::ui::UnregisterBind(\"bind_b\");\n"
        "RegisterBind(kName, \"F2\", \"C\", [] {});\n"
        "RegisterBind(\"bind_d\", \"F3\", \"D\", [] {});",
        &lines);
    CHECK(got == std::vector<std::string>{"bind_a", "bind_d"});
    CHECK(lines == std::vector<size_t>{2, 5});
  }
  // and the binds both trees register: the literal first argument of each RegisterBind(" in --port-src and --sdk-src
  CHECK(!sdk_src.empty() && !port_src.empty());
  if (!sdk_src.empty() && !port_src.empty()) {
    std::vector<std::string> where;
    std::vector<std::string> found = ScanRegisterBinds(port_src, &where);
    const std::vector<std::string> sdk_found = ScanRegisterBinds(sdk_src, &where);
    found.insert(found.end(), sdk_found.begin(), sdk_found.end());
    if (g_verbose) {
      for (size_t i = 0; i < found.size(); ++i) std::printf("bind scan: %s %s\n", where[i].c_str(), found[i].c_str());
    }
    const std::set<std::string> found_set(found.begin(), found.end());
    for (const std::string& n : binds) {
      g_ctx = "missing from the scan: " + n;
      CHECK(found_set.count(n));
    }
    for (const std::string& n : found_set) {
      g_ctx = "registered but not in kRunTimeBindNames: " + n;
      CHECK(binds.count(n));
    }
    g_ctx.clear();
    CHECK(found.size() == 14);  // one call site each
  }
  // the count: 35 among the census and the 14 run-time binds, 49 in all
  size_t all = 0;
  for (const NotCarried& e : kSdkNotCarried) all += ho::IsSessionLocalKey(e.name) ? 1 : 0;
  for (const std::string& n : carried) all += ho::IsSessionLocalKey(n) ? 1 : 0;
  all += accepted_port;
  for (const std::string& n : binds) all += ho::IsSessionLocalKey(n) ? 1 : 0;
  CHECK(all == 49);
}

static void TestSdkNames(const std::string& sdk_src, const std::string& port_src) {
  Group("census: every cvar the SDK and the port define is classified, every classified name is defined, the total is pinned");
  CHECK(!sdk_src.empty() && !port_src.empty());  // the runner passes --sdk-src and --port-src; a missing one is a failure, not a skip
  if (sdk_src.empty() || port_src.empty()) return;
  size_t sdk_files = 0, port_files = 0;
  std::map<std::string, CvarDef> sdk = ScanCvars(sdk_src, &sdk_files);
  std::map<std::string, CvarDef> scoped_v13;
  const bool is_v13_sdk = sdk.empty();
  if (is_v13_sdk) {
    sdk = ScanV13SdkSettings(sdk_src, port_src, &sdk_files, &scoped_v13);
  }
  const std::map<std::string, CvarDef> port = ScanCvars(port_src, &port_files);
  if (g_verbose) std::printf("sdk: %zu files, %zu cvars (%zu v13 scoped); port: %zu files, %zu cvars\n", sdk_files, sdk.size(), scoped_v13.size(), port_files, port.size());
  // non-vacuity floors and the scanner's own controls
  CHECK(sdk_files > 300 && (is_v13_sdk ? scoped_v13.size() > 150 : sdk.size() > 150));
  CHECK(port_files > 20 && port.size() >= 7);
  CHECK(sdk.count("vsync") && sdk.count("user_language"));
  CHECK(sdk.count("audio_maxqframes"));  // a definition whose name is on the line after the macro
  CHECK(sdk.count("headless"));          // defined, deliberately not carried (the session forces it)
  CHECK(port.count("doa4_tag_all_stages"));
  CHECK(!sdk.count("no_such_cvar_xyz") && !port.count("no_such_cvar_xyz"));
  // the per-slot vibration switch (issue #25): on by default, as the game shipped; each player's own (not carried)
  for (const char* n : {"pad_vibration_p1", "pad_vibration_p2", "pad_vibration_p3", "pad_vibration_p4"}) {
    g_ctx = n;
    const auto it = sdk.find(n);
    CHECK(it != sdk.end() && it->second.default_token == "true");
  }
  // the output speed follower's switch (audio_follow_speed): on by default; this PC's own output (not carried)
  {
    g_ctx = "audio_follow_speed";
    const auto it = sdk.find("audio_follow_speed");
    CHECK(it != sdk.end() && it->second.default_token == "true");
  }
  g_ctx.clear();

  // the two lists: no repeats, no overlap, and together the pinned total
  std::set<std::string> carried(kSdkNames, kSdkNames + kSdkCount), not_carried;
  for (const NotCarried& nc : kSdkNotCarried) {
    CHECK(not_carried.insert(nc.name).second);
    CHECK(nc.family[0] != '\0');
  }
  CHECK(carried.size() == kSdkCount);
  CHECK(not_carried.size() == kSdkNotCarriedCount);
  for (const std::string& n : carried) CHECK(!not_carried.count(n));
  CHECK(kSdkCount + kSdkNotCarriedCount == kSdkTotal);
  if (is_v13_sdk) {
    // ReXGlue v0.13.0 SDK: pin total scoped REX_SETTING count and verify every carried name resolves
    // through doa4_sdk.cpp aliases/fallbacks, plus pin the kernel/runtime/title/clock non-carried set.
    CHECK(scoped_v13.size() == 207);
    for (const std::string& n : carried) {
      g_ctx = n;
      CHECK(sdk.count(n) == 1);
    }
    static const std::set<std::string> kV13CoreKnown = {
        "clock.no_scaling",
        "kernel.command_line",
        "kernel.debug_text_encoding",
        "kernel.headless",
        "kernel.license_mask",
        "kernel.user_country",
        "kernel.user_language",
        "runtime.ffmpeg_verbose",
        "runtime.heap_size_mb",
        "runtime.ignore_thread_affinities",
        "runtime.ignore_thread_priorities",
        "runtime.protect_on_release",
        "runtime.protect_zero",
        "runtime.scribble_heap",
        "runtime.terminate_timeout_ms",
        "runtime.title_memory_mb",
        "runtime.writable_code_segments",
        "title.entry",
        "title.game_root",
        "title.game_writable",
        "title.imports",
        "title.metadata_root",
        "title.update_root",
    };
    std::set<std::string> v13_core_found;
    for (const auto& kv : scoped_v13) {
      if (kv.first.rfind("kernel.", 0) == 0 || kv.first.rfind("runtime.", 0) == 0 ||
          kv.first.rfind("title.", 0) == 0 || kv.first.rfind("clock.", 0) == 0) {
        v13_core_found.insert(kv.first);
      }
    }
    CHECK(v13_core_found == kV13CoreKnown);
  } else {
    CHECK(sdk.size() == kSdkTotal);
    // every defined name is in exactly one list; every listed name is defined
    for (const auto& d : sdk) {
      g_ctx = d.first;
      CHECK(carried.count(d.first) + not_carried.count(d.first) == 1);
    }
    for (const std::string& n : carried) {
      g_ctx = n;
      CHECK(sdk.count(n) == 1);
    }
    for (const std::string& n : not_carried) {
      g_ctx = n;
      CHECK(sdk.count(n) == 1);
    }
  }
  g_ctx.clear();
  CHECK(not_carried.count("headless") == 1);  // the one deliberate exclusion

  // the port: its cvars are the Extras tweaks (carried through the tweaks module) and the listed host-only names
  std::set<std::string> port_expected(kPortNotCarried, kPortNotCarried + kPortNotCarriedCount);
  for (const doa4::tweaks::Tweak& t : doa4::tweaks::AllTweaks()) CHECK(port_expected.insert(t.cvar).second);
  for (const char* n : kPortCarried) CHECK(port_expected.insert(n).second);
  CHECK(port_expected.size() == kPortNotCarriedCount + doa4::tweaks::AllTweaks().size() + kPortCarriedCount);
  CHECK(kPortCarriedCount == 5);
  for (const char* n : kPortCarried) CHECK(!IsTrusted(n));  // carried at the host's value, not forced: no boundary of the PC
  // Part B: a 0.3.7 recording (no Age lines) replays with the box and the age at their cvar defaults: the fill takes the
  // default the registry prints, and the port defines them as false and 0 (box off, never saved: retail DOA4).
  {
    const auto def = [&](const std::string& n) { auto it = port.find(n); return it == port.end() ? std::string("<missing>") : it->second.default_token; };
    CHECK(def("doa4_bust_age_on") == "false" && def("doa4_bust_age") == "0");
    CHECK(def("doa4_language") == "-1");  // a positive control of the extraction on the port's integers
    std::vector<std::pair<std::string, std::string>> filled;
    const std::string done =
        ho::CompleteGuestText(Without(GoodText(), {"doa4_bust_age_on", "doa4_bust_age"}), ho::TextSource::kReplay, def, &filled);
    CHECK(done.find("\ndoa4_bust_age_on=false\n") != std::string::npos && done.find("\ndoa4_bust_age=0\n") != std::string::npos);
    CHECK(filled.size() == 2);
  }
  for (const auto& d : port) {
    g_ctx = d.first;
    CHECK(port_expected.count(d.first) == 1);
  }
  for (const std::string& n : port_expected) {
    g_ctx = n;
    CHECK(port.count(n) == 1);
  }
  g_ctx.clear();
  CHECK(port.size() == port_expected.size());

  // Task 5: every test switch named DOA4_SUITS_*, DOA4_BUST_* (Part B) or DOA4_TEST_DOA2U_* (one-pick 5b) in the port is
  // classified. One that changes guest
  // state goes through np::TestSwitch, so in a session it counts only with DOA4_NP_TEST_DIR set: a player's environment cannot
  // fork one peer. One read by a bare getenv must be on the list of switches that only log or take a picture.
  {
    static const std::set<std::string> kGuarded = {"DOA4_SUITS_NATIVE_CLOTH_BUDGET", "DOA4_SUITS_NO_FUR_GUARD", "DOA4_SUITS_SCENE",
                                                   "DOA4_SUITS_BUST_FLIP_S", "DOA4_SUITS_IMPORT_TEST",
                                                   "DOA4_BUST_AGE_MAX",  // the retail strongest ratio: the poses it writes are guest state
                                                   "DOA4_TEST_DOA2U_IMPORT",  // one-pick Task 5b: starts an import (writes N and M)
                                                   "DOA4_TEST_DOA3_IMPORT"};  // DOA3 Task 9: starts an import (writes N and M)
    static const std::set<std::string> kHarmless = {"DOA4_SUITS_COUNT_TRACE", "DOA4_SUITS_LABEL_TRACE", "DOA4_SUITS_TATAMI_TRACE",
                                                    "DOA4_SUITS_COMPLETE_TRACE", "DOA4_SUITS_PIN_TRACE", "DOA4_SUITS_CLOTH_TRACE",
                                                    "DOA4_SUITS_PHOTOS"};
    std::set<std::string> guarded, bare;
    int extras_request_bare = 0, extras_request_guarded = 0;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(port_src, std::filesystem::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const std::string ext = it->path().extension().string();
      if (ext != ".cpp" && ext != ".h") continue;
      std::ifstream in(it->path(), std::ios::binary);
      const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      const auto collect = [&](const std::string& call, std::set<std::string>* into) {
        for (const char* prefix : {"DOA4_SUITS_", "DOA4_BUST_", "DOA4_TEST_DOA2U_", "DOA4_TEST_DOA3_"}) {
          const std::string key = call + "(\"" + prefix;
          for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + 1)) {
            const size_t name = at + call.size() + 2;
            into->insert(text.substr(name, text.find('"', name) - name));
          }
        }
      };
      collect("getenv", &bare);
      collect("TestSwitch", &guarded);
      for (size_t at = text.find("getenv(\"DOA4_EXTRAS_REQUEST\")"); at != std::string::npos;
           at = text.find("getenv(\"DOA4_EXTRAS_REQUEST\")", at + 1)) {
        ++extras_request_bare;
      }
      for (size_t at = text.find("TestSwitch(\"DOA4_EXTRAS_REQUEST\")"); at != std::string::npos;
           at = text.find("TestSwitch(\"DOA4_EXTRAS_REQUEST\")", at + 1)) {
        ++extras_request_guarded;
      }
    }
    CHECK(guarded == kGuarded);
    CHECK(bare == kHarmless);
    CHECK(extras_request_bare == 0);      // the record-run stand-in: the same class of switch, on the count-copy rule's path
    CHECK(extras_request_guarded == 4);   // the hook's rule, SyncCostumeCounts, PollExtrasRequest and the language frame step's session check
  }

  // every carried name is a cvar of the SDK or the port (a typo would refuse every session)
  for (const std::string& n : ho::GuestSettingNames()) {
    g_ctx = n;
    CHECK(sdk.count(n) + port.count(n) >= 1);
  }
  g_ctx.clear();

  Group("trust: each trust-class default is the default the SDK defines (the registry prints a bool as true or false, a string as itself)");
  for (const Trusted& t : kTrusted) {
    g_ctx = t.name;
    const auto it = sdk.find(t.name);
    CHECK(it != sdk.end());
    if (it == sdk.end()) continue;
    const std::string def = t.default_text;
    if (it->second.type == "BOOL") {
      CHECK(def == "true" || def == "false");
      CHECK(it->second.default_token == def);
    } else if (it->second.type == "STRING") {
      CHECK(it->second.default_token == "\"" + def + "\"");
    } else {  // an integer type: the decimal text
      CHECK(it->second.default_token == def);
    }
  }
  g_ctx.clear();
  auto token = [&](const char* n) { auto it = sdk.find(n); return it == sdk.end() ? std::string("<missing>") : it->second.default_token; };
  CHECK(token("allow_game_relative_writes") == "false");  // a positive control of the extraction
  CHECK(token("cl") == "\"\"" && token("rexcrt_heap_size_mb") == "256");
}

int main(int argc, char** argv) {
  std::string sdk_src, port_src;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "-v") == 0) g_verbose = true;
    else if (std::strcmp(argv[i], "--sdk-src") == 0 && i + 1 < argc) sdk_src = argv[++i];
    else if (std::strcmp(argv[i], "--port-src") == 0 && i + 1 < argc) port_src = argv[++i];
  }
  TestLayout();
  TestSuitState();
  TestRoundTrip();
  TestTruncation();
  TestFileCountLimit();
  TestFileSizeLimit();
  TestTotalLimit();
  TestFieldLimits();
  TestWorkerOrderText();
  TestHeaderRefusals();
  TestNameOk();
  TestNameSweeps();
  TestDeviceNames();
  TestHostileNamesInBytes();
  TestDuplicates();
  TestFuzz();
  TestGuestNames();
  TestAlphaCarried();
  TestGuestSettingValue();
  TestGuestMetaValue();
  TestHostileLanguage();
  TestReplayDefaults();
  TestCapture();
  TestVanillaNotCarried();
  TestApply();
  TestTrustClass();
  TestSettingsInHandoff();
  TestPeerAndRelease();
  TestSessionLocalKeys(sdk_src, port_src);
  TestSdkNames(sdk_src, port_src);
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}

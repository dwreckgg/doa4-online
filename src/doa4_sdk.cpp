// doa4_sdk.cpp — Implementation of the DOA4 Online -> ReXGlue v0.13.0 SDK bridge.

#include "doa4_sdk.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <unordered_map>

#include <toml++/toml.hpp>

#include <rex/apu/audio_system.h>
#include <rex/gpu/graphics_system.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/thread_state.h>
#include <rex/kernel/title_runtime.h>
#include <rex/netplay/audio_control.h>

#if defined(_WIN32)
#include <cwchar>
#endif

namespace doa4::sdk {

FILE* OpenFile(const std::filesystem::path& path, std::string_view mode) {
#if defined(_WIN32)
  std::wstring wmode;
  wmode.reserve(mode.size());
  for (char c : mode) wmode.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
  return _wfopen(path.c_str(), wmode.c_str());
#else
  std::string smode(mode);
  return std::fopen(path.c_str(), smode.c_str());
#endif
}

rex::kernel::TitleRuntime* Runtime() { return rex::kernel::GetProcessRuntime(); }

rex::kernel::GuestAddressSpace* GuestSpace() {
  auto* rt = Runtime();
  if (!rt || !rt->IsLoaded()) return nullptr;
  return &static_cast<rex::kernel::GuestAddressSpace&>(rt->GetGuestHeap());
}

uint8_t* GuestBase() {
  auto* rt = Runtime();
  if (!rt || !rt->IsLoaded()) return nullptr;
  return rt->GetMembase().TranslateVirtual<uint8_t*>(0);
}

bool IsGuestMapped(uint32_t address, uint32_t size, bool require_write) {
  if (size == 0) return false;
  auto* space = GuestSpace();
  if (!space) return false;
  auto* heap = space->LookupHeap(address);
  if (!heap) return false;
  const uint32_t end = address + size - 1;
  if (end < address) return false;
  const rex::memory::PageAccess got = heap->QueryRangeAccess(address, end);
  if (require_write) return got == rex::memory::PageAccess::kReadWrite;
  return got != rex::memory::PageAccess::kNoAccess;
}

uint32_t CurrentThreadId() {
  auto* ts = rex::kernel::ThreadState::Get();
  return ts ? ts->GetThreadID() : 0;
}

uint32_t CurrentThreadHandle() {
  return rex::kernel::KernelThread::IsInThread()
             ? rex::kernel::KernelThread::GetCurrentThreadHandle()
             : 0;
}

bool IsMainGuestThread() {
  auto* t = rex::kernel::KernelThread::IsInThread()
                ? rex::kernel::KernelThread::GetCallingThread()
                : nullptr;
  return t && t->IsMainThread();
}

namespace {

struct AliasEntry {
  std::string_view old_name;
  std::string_view new_name;
};

// Complete mapping from v0.8 flat cvar names used by 0.3.10 to v0.13 scoped setting names.
constexpr AliasEntry kSettingAliases[] = {
    // Kernel & paths
    {"headless", "kernel.headless"},
    {"user_language", "kernel.user_language"},
    {"user_country", "kernel.user_country"},
    {"license_mask", "kernel.license_mask"},
    {"cl", "kernel.command_line"},
    {"rexcrt_heap_size_mb", "runtime.heap_size_mb"},
    {"protect_zero", "runtime.protect_zero"},
    {"protect_on_release", "runtime.protect_on_release"},
    {"scribble_heap", "runtime.scribble_heap"},
    {"ignore_thread_priorities", "runtime.ignore_thread_priorities"},
    {"ignore_thread_affinities", "runtime.ignore_thread_affinities"},
    {"clock_no_scaling", "clock.no_scaling"},
    {"game_data_root", "title.game_root"},
    {"allow_game_relative_writes", "title.game_writable"},
    {"update_data_root", "title.update_root"},
    {"user_data_root", "app.user_root"},
    {"cache_path", "app.cache_root"},
    {"cache_root", "app.cache_root"},
    {"log_level", "log.level"},
    {"log_file", "log.file_name"},
    // Audio
    {"audio_mute", "apu.mute"},
    {"audio_mute_unfocused", "apu.mute_unfocused"},
    {"audio_speakers", "apu.speakers"},
    {"audio_follow_speed", "apu.follow_speed"},
    {"audio_limiter", "apu.limiter"},
    {"audio_force_stereo", "apu.force_stereo"},
    {"audio_max_queued_frames", "apu.max_queued_frames"},
    {"audio_maxqframes", "apu.max_queued_frames"},
    // GPU & Xenos
    {"gpu_driver", "gpu.driver"},
    {"vsync", "gpu.vsync"},
    {"present_vsync", "gpu.present_vsync"},
    {"frame_limit", "gpu.frame_limit"},
    {"vblank_rate", "gpu.vblank_rate"},
    {"unlocked_frame_rate", "gpu.unlocked_frame_rate"},
    {"unlocked_damp", "gpu.unlocked_damp"},
    {"resolution_scale_x", "gpu.resolution_scale_x"},
    {"resolution_scale_y", "gpu.resolution_scale_y"},
    {"anisotropic_override", "gpu.anisotropic_override"},
    {"readback_resolve", "gpu.xenos.readback_resolve"},
    {"d3d12_readback_resolve", "gpu.d3d12.readback_resolve"},
    {"vulkan_readback_resolve", "gpu.vulkan.readback_resolve"},
    {"readback_resolve_half_pixel_offset", "gpu.xenos.readback_resolve_half_pixel_offset"},
    {"readback_memexport", "gpu.xenos.readback_memexport"},
    {"d3d12_readback_memexport", "gpu.d3d12.readback_memexport"},
    {"vulkan_readback_memexport", "gpu.vulkan.readback_memexport"},
    {"readback_memexport_fast", "gpu.xenos.readback_memexport_fast"},
    {"query_occlusion_fake_sample_count", "gpu.xenos.query_occlusion_fake_sample_count"},
    {"occlusion_query_enable", "gpu.xenos.occlusion_query_enable"},
    {"swap_post_effect", "gpu.xenos.swap_post_effect"},
    {"present_letterbox", "gpu.xenos.present_letterbox"},
    {"async_shader_compilation", "gpu.xenos.async_shader_compilation"},
    {"store_shaders", "gpu.xenos.store_shaders"},
    {"half_pixel_offset", "gpu.xenos.half_pixel_offset"},
    {"draw_resolution_scale_threshold", "gpu.xenos.draw_resolution_scale_threshold"},
    {"gpu_upload_prefetch", "gpu.xenos.gpu_upload_prefetch"},
    {"gpu_submit_snapshot", "gpu.xenos.gpu_submit_snapshot"},
    {"gpu_submit_snapshot_check", "gpu.xenos.gpu_submit_snapshot_check"},
    {"present_before_vblank_wait", "gpu.xenos.present_before_vblank_wait"},
    {"clear_memory_page_state", "gpu.xenos.clear_memory_page_state"},
    {"native_2x_msaa", "gpu.xenos.native_2x_msaa"},
    {"force_1x_msaa", "gpu.xenos.force_1x_msaa"},
    {"direct_host_resolve", "gpu.xenos.direct_host_resolve"},
    // UI / Window & Overlay binds
    {"fullscreen", "ui.fullscreen"},
    {"fullscreen_exclusive", "ui.fullscreen_exclusive"},
    {"window_width", "ui.window_width"},
    {"window_height", "ui.window_height"},
    {"video_mode_width", "ui.video_mode_width"},
    {"video_mode_height", "ui.video_mode_height"},
    {"video_mode_refresh_rate", "ui.video_mode_refresh_rate"},
    {"resolution", "ui.resolution"},
    {"aspect_ratio", "ui.aspect_ratio"},
    {"cursor_timeout", "ui.cursor_timeout"},
    {"bind_debug_overlay", "ui.bind.debug"},
    {"bind_settings", "ui.bind.settings"},
    {"bind_achievements", "ui.bind.achievements"},
    {"bind_console", "ui.bind.console"},
    {"bind_doa4_menu", "ui.bind.doa4_menu"},
    {"bind_doa4_fullscreen", "ui.bind.doa4_fullscreen"},
    {"bind_doa4_photo", "ui.bind.doa4_photo"},
    {"bind_doa4_fps", "ui.bind.doa4_fps"},
    {"bind_doa4_netstats", "ui.bind.doa4_netstats"},
    {"bind_doa4_audiomark", "ui.bind.doa4_audiomark"},
    {"bind_doa4_diag", "ui.bind.doa4_diag"},
    {"bind_doa4_freecam", "ui.bind.doa4_freecam"},
    // HID / Input
    {"hid", "hid.drivers"},
    {"input_drivers", "hid.drivers"},
    {"vibration", "hid.vibration"},
    {"pad_vibration_p1", "hid.pad_vibration_p1"},
    {"pad_vibration_p2", "hid.pad_vibration_p2"},
    {"pad_vibration_p3", "hid.pad_vibration_p3"},
    {"pad_vibration_p4", "hid.pad_vibration_p4"},
    {"pad_remap_p1", "hid.pad_remap_p1"},
    {"pad_remap_p2", "hid.pad_remap_p2"},
    {"pad_remap_p3", "hid.pad_remap_p3"},
    {"pad_remap_p4", "hid.pad_remap_p4"},
    {"pad_calibration_p1", "hid.pad_calibration_p1"},
    {"pad_calibration_p2", "hid.pad_calibration_p2"},
    {"pad_calibration_p3", "hid.pad_calibration_p3"},
    {"pad_calibration_p4", "hid.pad_calibration_p4"},
    {"guide_button", "hid.guide_button"},
    {"mnk_mode", "hid.mnk_mode"},
    {"mnk_user_index", "hid.mnk_user_index"},
    {"mnk_mouse", "hid.mnk_mouse"},
    {"mnk_sensitivity", "hid.mnk_sensitivity"},
    {"mnk_passthrough", "hid.mnk_passthrough"},
    {"shared_pads", "hid.shared_pads"},
    {"pad_fresh_read", "hid.sdl.pad_fresh_read"},
    {"keybind_a", "hid.keybind_a"},
    {"keybind_b", "hid.keybind_b"},
    {"keybind_x", "hid.keybind_x"},
    {"keybind_y", "hid.keybind_y"},
    {"keybind_left_shoulder", "hid.keybind_left_shoulder"},
    {"keybind_right_shoulder", "hid.keybind_right_shoulder"},
    {"keybind_left_trigger", "hid.keybind_left_trigger"},
    {"keybind_right_trigger", "hid.keybind_right_trigger"},
    {"keybind_lstick_press", "hid.keybind_lstick_press"},
    {"keybind_rstick_press", "hid.keybind_rstick_press"},
    {"keybind_back", "hid.keybind_back"},
    {"keybind_start", "hid.keybind_start"},
    {"keybind_dpad_up", "hid.keybind_dpad_up"},
    {"keybind_dpad_down", "hid.keybind_dpad_down"},
    {"keybind_dpad_left", "hid.keybind_dpad_left"},
    {"keybind_dpad_right", "hid.keybind_dpad_right"},
    {"keybind_lstick_up", "hid.keybind_lstick_up"},
    {"keybind_lstick_down", "hid.keybind_lstick_down"},
    {"keybind_lstick_left", "hid.keybind_lstick_left"},
    {"keybind_lstick_right", "hid.keybind_lstick_right"},
    {"keybind_rstick_up", "hid.keybind_rstick_up"},
    {"keybind_rstick_down", "hid.keybind_rstick_down"},
    {"keybind_rstick_left", "hid.keybind_rstick_left"},
    {"keybind_rstick_right", "hid.keybind_rstick_right"},
    {"keybind_guide", "hid.keybind_guide"},
};

struct LocalCvar {
  rex::cvar::FlagEntry entry;
  std::string value;
  bool has_range = false;
  double lo = 0.0;
  double hi = 0.0;
  std::vector<std::string> allowed;
  std::vector<rex::cvar::ChangeCallback> callbacks;
};

struct BridgeState {
  std::mutex mu;
  std::unordered_map<std::string, LocalCvar> locals;
  std::unordered_map<std::string, std::vector<rex::cvar::ChangeCallback>> reg_callbacks;
  std::unordered_map<std::string, rex::cvar::FlagEntry> info_cache;
  bool aliases_registered = false;
};

BridgeState& State() {
  static BridgeState s;
  return s;
}

bool ParseBoolStr(std::string_view s, bool fallback = false) {
  if (s == "true" || s == "1" || s == "on" || s == "yes") return true;
  if (s == "false" || s == "0" || s == "off" || s == "no") return false;
  return fallback;
}

}  // namespace

std::string_view ResolveSettingName(std::string_view v08_name) {
  for (const auto& a : kSettingAliases) {
    if (a.old_name == v08_name) return a.new_name;
  }
  return v08_name;
}

void RegisterSettingsAndAliases() {
  auto& st = State();
  std::lock_guard lk(st.mu);
  if (st.aliases_registered) return;
  st.aliases_registered = true;
  auto& reg = rex::GetSettingsRegistry();
  for (const auto& a : kSettingAliases) {
    reg.AddAlias(a.old_name, a.new_name);
  }
  auto add_fallback = [&](std::string_view name, std::string_view def) {
    std::string key(name);
    if (st.locals.find(key) == st.locals.end()) {
      auto& lc = st.locals[key];
      lc.entry = rex::cvar::FlagEntry{key, std::string(def)};
      lc.value = std::string(def);
    }
  };
  // Retired v0.8 settings still carried in netplay handoffs/replays or queried by menus.
  add_fallback("xex_apply_patches", "false");
  add_fallback("kernel_debug_monitor", "false");
  add_fallback("kernel_cert_monitor", "false");
  add_fallback("kernel_pix", "false");
  add_fallback("rexcrt_heap_enable", "false");
  add_fallback("clock_source_raw", "false");
  add_fallback("log_noisy", "false");
  add_fallback("window_client_size", "");
  add_fallback("fullscreen_exclusive_mode", "");
}

bool IsLocalCvar(std::string_view name) {
  if (name == "resolution_scale" || name == "audio_volume") return true;
  auto& st = State();
  std::lock_guard lk(st.mu);
  return st.locals.find(std::string(name)) != st.locals.end();
}

namespace {

bool TomlNodeToText(const toml::node& v, std::string* out) {
  if (v.is_boolean()) {
    *out = v.as_boolean()->get() ? "true" : "false";
    return true;
  }
  if (v.is_integer()) {
    *out = std::to_string(v.as_integer()->get());
    return true;
  }
  if (v.is_floating_point()) {
    *out = std::to_string(v.as_floating_point()->get());
    return true;
  }
  if (v.is_string()) {
    *out = v.as_string()->get();
    return true;
  }
  return false;
}

// `joint` goes between a table's name and a key's: "_" gives the v0.8 cvar name, "." the SDK's setting name.
template <typename Visit>
void FlattenToml(const toml::table& table, const std::string& prefix, const char* joint, const Visit& visit) {
  for (const auto& [key, value] : table) {
    const std::string full = prefix.empty() ? std::string(key.str()) : prefix + joint + std::string(key.str());
    if (value.is_table()) {
      FlattenToml(*value.as_table(), full, joint, visit);
    } else {
      visit(full, value);
    }
  }
}

bool ParseToml(const std::string& text, toml::table* table) {
  try {
    *table = toml::parse(text);
    return true;
  } catch (const toml::parse_error&) {
    return false;  // doa4::RepairConfigAtStart has dealt with it before
  }
}

void LoadLocalCvars(const toml::table& tbl) {
  std::vector<std::pair<std::string, std::string>> entries;
  FlattenToml(tbl, "", "_", [&](const std::string& full, const toml::node& node) {
    std::string val;
    if (TomlNodeToText(node, &val)) {
      entries.emplace_back(full, std::move(val));
    }
  });
  auto& reg = rex::GetSettingsRegistry();
  for (const auto& [name, val] : entries) {
    if (name == "resolution_scale") {
      (void)reg.SetText(rex::SettingLayer::kFile, "gpu.resolution_scale_x", val);
      (void)reg.SetText(rex::SettingLayer::kFile, "gpu.resolution_scale_y", val);
      continue;
    }
    if (name == "audio_volume") {
      char* end = nullptr;
      const long pct = std::strtol(val.c_str(), &end, 10);
      if (end && *end == '\0' && pct >= 0 && pct <= 200) {
        const double gain = static_cast<double>(pct) / 100.0;
        (void)reg.SetText(rex::SettingLayer::kFile, "apu.gain", std::format("{:.2f}", gain));
      }
      continue;
    }
    bool is_local = false;
    {
      auto& st = State();
      std::lock_guard lk(st.mu);
      is_local = st.locals.find(name) != st.locals.end();
    }
    if (is_local) {
      rex::cvar::SetFlagByName(name, val);
    }
  }
}

}  // namespace

void LoadLocalCvarsFromToml(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (toml::table table; ParseToml(text, &table)) LoadLocalCvars(table);
}

void LoadAllSettingsFromText(const std::string& text) {
  toml::table table;
  if (!ParseToml(text, &table)) return;
  auto& reg = rex::GetSettingsRegistry();
  FlattenToml(table, "", ".", [&](const std::string& name, const toml::node& node) {
    std::string value;
    if (const auto* number = node.as_floating_point()) {
      value = std::format("{}", number->get());
    } else if (!TomlNodeToText(node, &value)) {
      return;
    }
    if (name != "app.config_file" && !IsLocalCvar(name)) (void)reg.SetText(rex::SettingLayer::kFile, name, value);
  });
  LoadLocalCvars(table);  // after it: resolution_scale and audio_volume set two of the SDK's settings
}

}  // namespace doa4::sdk

namespace rex::cvar {

namespace {

using doa4::sdk::ResolveSettingName;

// Special synthetic mappings where v0.8 used one key and v0.13 uses two or different units:
// - "resolution_scale" <-> gpu.resolution_scale_x & gpu.resolution_scale_y
// - "audio_volume" (0..200 %) <-> apu.gain (0.0..2.0)

std::string ReadSpecial(std::string_view name, bool* handled) {
  if (name == "resolution_scale") {
    *handled = true;
    if (auto s = rex::GetSettingsRegistry().Find("gpu.resolution_scale_x"); s && *s) {
      return (*s)->GetText();
    }
    return "1";
  }
  if (name == "audio_volume") {
    *handled = true;
    if (auto s = rex::GetSettingsRegistry().Find("apu.gain"); s && *s) {
      const double g = std::strtod((*s)->GetText().c_str(), nullptr);
      const int pct = static_cast<int>(g * 100.0 + 0.5);
      return std::to_string(std::clamp(pct, 0, 200));
    }
    return "100";
  }
  *handled = false;
  return {};
}

bool WriteSpecial(std::string_view name, std::string_view value, bool* handled) {
  if (name == "resolution_scale") {
    *handled = true;
    auto& reg = rex::GetSettingsRegistry();
    auto r1 = reg.SetText("gpu.resolution_scale_x", value);
    auto r2 = reg.SetText("gpu.resolution_scale_y", value);
    return static_cast<bool>(r1) && static_cast<bool>(r2);
  }
  if (name == "audio_volume") {
    *handled = true;
    char* end = nullptr;
    const long pct = std::strtol(std::string(value).c_str(), &end, 10);
    if (!end || *end != '\0' || pct < 0 || pct > 200) return false;
    const double gain = static_cast<double>(pct) / 100.0;
    if (auto* audio = REX_INTERFACE(rex::netplay::IAudioTitleControl)) {
      audio->SetMasterGain(static_cast<float>(gain));
    }
    return static_cast<bool>(rex::GetSettingsRegistry().SetText("apu.gain", std::format("{:.2f}", gain)));
  }
  *handled = false;
  return false;
}

void FireCallbacks(std::string_view name, std::string_view value) {
  std::vector<ChangeCallback> cbs;
  {
    auto& st = doa4::sdk::State();
    std::lock_guard lk(st.mu);
    if (auto it = st.locals.find(std::string(name)); it != st.locals.end()) {
      cbs.insert(cbs.end(), it->second.callbacks.begin(), it->second.callbacks.end());
    }
    if (auto it = st.reg_callbacks.find(std::string(name)); it != st.reg_callbacks.end()) {
      cbs.insert(cbs.end(), it->second.begin(), it->second.end());
    }
  }
  for (auto& cb : cbs) {
    if (cb) cb(name, value);
  }
}

}  // namespace

CvarRegistrar& CvarRegistrar::range(double lo, double hi) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  if (auto it = st.locals.find(name); it != st.locals.end()) {
    it->second.has_range = true;
    it->second.lo = lo;
    it->second.hi = hi;
  }
  return *this;
}

CvarRegistrar& CvarRegistrar::allowed(std::initializer_list<const char*> values) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  if (auto it = st.locals.find(name); it != st.locals.end()) {
    it->second.allowed.clear();
    for (const char* v : values) it->second.allowed.emplace_back(v);
  }
  return *this;
}

CvarRegistrar DefineBool(std::string_view name, bool def, std::string_view /*help*/) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  const std::string key(name);
  const std::string def_s = def ? "true" : "false";
  auto& lc = st.locals[key];
  lc.entry = FlagEntry{key, def_s};
  lc.value = def_s;
  return CvarRegistrar{key};
}

CvarRegistrar DefineInt32(std::string_view name, int32_t def, std::string_view /*help*/) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  const std::string key(name);
  const std::string def_s = std::to_string(def);
  auto& lc = st.locals[key];
  lc.entry = FlagEntry{key, def_s};
  lc.value = def_s;
  return CvarRegistrar{key};
}

CvarRegistrar DefineUint32(std::string_view name, uint32_t def, std::string_view /*help*/) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  const std::string key(name);
  const std::string def_s = std::to_string(def);
  auto& lc = st.locals[key];
  lc.entry = FlagEntry{key, def_s};
  lc.value = def_s;
  return CvarRegistrar{key};
}

CvarRegistrar DefineString(std::string_view name, std::string_view def, std::string_view /*help*/) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  const std::string key(name);
  const std::string def_s(def);
  auto& lc = st.locals[key];
  lc.entry = FlagEntry{key, def_s};
  lc.value = def_s;
  return CvarRegistrar{key};
}

const FlagEntry* GetFlagInfo(std::string_view name) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  if (auto it = st.locals.find(std::string(name)); it != st.locals.end()) {
    return &it->second.entry;
  }
  // The caller reads the entry after the lock is gone, so an entry is written once and never again (a map's entries stay
  // where they are). Filling it anew at every call freed the text another thread was reading.
  if (auto it = st.info_cache.find(std::string(name)); it != st.info_cache.end()) {
    return &it->second;
  }
  const auto keep = [&st, name](std::string default_text) -> const FlagEntry* {
    FlagEntry entry{std::string(name), std::move(default_text)};
    return &st.info_cache.emplace(std::string(name), std::move(entry)).first->second;
  };
  if (name == "resolution_scale") return keep("1");
  if (name == "audio_volume") return keep("100");
  const std::string_view mapped = ResolveSettingName(name);
  if (auto found = rex::GetSettingsRegistry().Find(mapped); found && *found) {
    return keep((*found)->GetDefaultText());
  }
  return nullptr;
}

std::string GetFlagByName(std::string_view name) {
  bool special = false;
  std::string sv = ReadSpecial(name, &special);
  if (special) return sv;

  {
    auto& st = doa4::sdk::State();
    std::lock_guard lk(st.mu);
    if (auto it = st.locals.find(std::string(name)); it != st.locals.end()) {
      return it->second.value;
    }
  }
  const std::string_view mapped = ResolveSettingName(name);
  if (auto found = rex::GetSettingsRegistry().Find(mapped); found && *found) {
    return (*found)->GetText();
  }
  return {};
}

bool SetFlagByName(std::string_view name, std::string_view value) {
  bool special = false;
  const bool special_ok = WriteSpecial(name, value, &special);
  if (special) {
    if (special_ok) FireCallbacks(name, value);
    return special_ok;
  }

  {
    auto& st = doa4::sdk::State();
    std::lock_guard lk(st.mu);
    if (auto it = st.locals.find(std::string(name)); it != st.locals.end()) {
      auto& lc = it->second;
      if (!lc.allowed.empty()) {
        if (std::find(lc.allowed.begin(), lc.allowed.end(), value) == lc.allowed.end()) {
          return false;
        }
      }
      if (lc.has_range) {
        char* end = nullptr;
        const double num = std::strtod(std::string(value).c_str(), &end);
        if (!end || *end != '\0' || num < lc.lo || num > lc.hi) return false;
      }
      lc.value = std::string(value);
      goto notify;
    }
  }

  {
    const std::string_view mapped = ResolveSettingName(name);
    auto& reg = rex::GetSettingsRegistry();
    if (auto found = reg.Find(mapped); found && *found) {
      if (!reg.SetText(mapped, value)) return false;
      goto notify;
    }
    // Wait-list unknown setting in registry so if its module loads later, it applies.
    if (reg.SetText(rex::SettingLayer::kRuntime, mapped, value)) {
      goto notify;
    }
    return false;
  }

notify:
  FireCallbacks(name, value);
  return true;
}

bool HasNonDefaultValue(std::string_view name) {
  const FlagEntry* info = GetFlagInfo(name);
  if (!info) return false;
  return GetFlagByName(name) != info->default_value;
}

void RegisterChangeCallback(std::string_view name, ChangeCallback cb) {
  auto& st = doa4::sdk::State();
  std::lock_guard lk(st.mu);
  if (auto it = st.locals.find(std::string(name)); it != st.locals.end()) {
    it->second.callbacks.push_back(std::move(cb));
  } else {
    st.reg_callbacks[std::string(name)].push_back(std::move(cb));
  }
}

template <>
bool Query<bool>(std::string_view name) {
  return doa4::sdk::ParseBoolStr(GetFlagByName(name), false);
}

template <>
int32_t Query<int32_t>(std::string_view name) {
  const std::string s = GetFlagByName(name);
  if (s.empty()) return 0;
  int32_t v = 0;
  std::from_chars(s.data(), s.data() + s.size(), v);
  return v;
}

template <>
uint32_t Query<uint32_t>(std::string_view name) {
  const std::string s = GetFlagByName(name);
  if (s.empty()) return 0;
  uint32_t v = 0;
  std::from_chars(s.data(), s.data() + s.size(), v);
  return v;
}

template <>
double Query<double>(std::string_view name) {
  const std::string s = GetFlagByName(name);
  return s.empty() ? 0.0 : std::strtod(s.c_str(), nullptr);
}

template <>
std::string Query<std::string>(std::string_view name) {
  return GetFlagByName(name);
}

}  // namespace rex::cvar

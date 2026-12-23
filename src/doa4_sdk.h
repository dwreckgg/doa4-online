// doa4_sdk.h — Thin bridge between DOA4 Online (0.3.10) and ReXGlue v0.13.0 SDK.
//
// Provides:
//  - `fmt::format` alias to C++23 `std::format`
//  - `doa4::sdk` helpers for TitleRuntime, GuestAddressSpace, guest thread identity, and UTF-8 OpenFile
//  - `rex::cvar` bridge backed by real `rex::GetSettingsRegistry()` + v0.8 -> v0.13 setting aliases
//  - `doa4::ui::ImGuiDialog` base class adapting v0.8 `OnDraw(ImGuiIO&)` / `Close()` to `rex::ui::DialogBase`

#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/module.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

namespace fmt {
using std::format;
}

namespace rex::kernel {
class TitleRuntime;
class GuestAddressSpace;
}  // namespace rex::kernel

namespace doa4::sdk {

// Wide-path file open (replaces v0.8 rex::filesystem::OpenFile).
FILE* OpenFile(const std::filesystem::path& path, std::string_view mode);

// Registers DOA4's SettingOwner and v0.8 -> v0.13 setting name aliases into rex::GetSettingsRegistry().
// Safe to call multiple times (idempotent).
void RegisterSettingsAndAliases();

// Loads DOA4-owned local cvars (doa4_*, netplay_*, rpo_*, window_client_size, fullscreen_exclusive_mode)
// plus legacy synthetic keys (resolution_scale, audio_volume) from dead_or_alive_4.toml.
void LoadLocalCvarsFromToml(const std::filesystem::path& path);
// The same from the text of a settings file, plus the SDK's own settings in it, as SettingsRegistry::Load applies them:
// for the start whose dead_or_alive_4.toml holds a mistake and cannot be repaired on the disk.
void LoadAllSettingsFromText(const std::string& text);

// Returns true if `name` is a DOA4-owned local cvar (or legacy synthetic key) managed outside SettingsRegistry.
bool IsLocalCvar(std::string_view name);

// Guest runtime & thread helpers (safe from any thread; return 0/null/false when unloaded).
rex::kernel::TitleRuntime* Runtime();
rex::kernel::GuestAddressSpace* GuestSpace();
uint8_t* GuestBase();
bool IsGuestMapped(uint32_t address, uint32_t size, bool require_write = false);
uint32_t CurrentThreadId();
uint32_t CurrentThreadHandle();
bool IsMainGuestThread();

// Maps a v0.8 flat cvar name (e.g. "headless", "audio_mute", "pad_remap_p1") to its v0.13 scoped name
// (e.g. "kernel.headless", "apu.mute", "hid.pad_remap_p1"), or returns the input unchanged.
std::string_view ResolveSettingName(std::string_view v08_name);

}  // namespace doa4::sdk

// Real settings bridge under rex::cvar, backed by rex::GetSettingsRegistry() (with a small in-process
// fallback map for retired/host-only keys that have no v0.13 SDK owner).
namespace rex::cvar {

struct FlagEntry {
  std::string name;
  std::string default_value;
};

// The entry stays valid and unchanged for the life of the process: it may be read from any thread.
const FlagEntry* GetFlagInfo(std::string_view name);
std::string GetFlagByName(std::string_view name);
bool SetFlagByName(std::string_view name, std::string_view value);
bool HasNonDefaultValue(std::string_view name);

using ChangeCallback = std::function<void(std::string_view name, std::string_view value)>;
void RegisterChangeCallback(std::string_view name, ChangeCallback cb);

template <typename T>
T Query(std::string_view name) = delete;

template <>
bool Query<bool>(std::string_view name);
template <>
int32_t Query<int32_t>(std::string_view name);
template <>
uint32_t Query<uint32_t>(std::string_view name);
template <>
double Query<double>(std::string_view name);
template <>
std::string Query<std::string>(std::string_view name);

// Registration helper for REXCVAR_DEFINE_* in doa4_cvars.cpp.
struct CvarRegistrar {
  std::string name;
  CvarRegistrar& range(double lo, double hi);
  CvarRegistrar& allowed(std::initializer_list<const char*> values);
};

CvarRegistrar DefineBool(std::string_view name, bool def, std::string_view help);
CvarRegistrar DefineInt32(std::string_view name, int32_t def, std::string_view help);
CvarRegistrar DefineUint32(std::string_view name, uint32_t def, std::string_view help);
CvarRegistrar DefineString(std::string_view name, std::string_view def, std::string_view help);

}  // namespace rex::cvar

// Drop-in macros compatible with 0.3.10's doa4_cvars.cpp and callers.
#define REXCVAR_DEFINE_BOOL(name, def, cat, help) \
  static ::rex::cvar::CvarRegistrar kDoa4CvarReg_##name = ::rex::cvar::DefineBool(#name, (def), (help))
#define REXCVAR_DEFINE_INT32(name, def, cat, help) \
  static ::rex::cvar::CvarRegistrar kDoa4CvarReg_##name = ::rex::cvar::DefineInt32(#name, (def), (help))
#define REXCVAR_DEFINE_UINT32(name, def, cat, help) \
  static ::rex::cvar::CvarRegistrar kDoa4CvarReg_##name = ::rex::cvar::DefineUint32(#name, (def), (help))
#define REXCVAR_DEFINE_STRING(name, def, cat, help) \
  static ::rex::cvar::CvarRegistrar kDoa4CvarReg_##name = ::rex::cvar::DefineString(#name, (def), (help))

#define REXCVAR_DECLARE(type, name) \
  namespace doa4_cvar_decl_ { using type_##name = type; }
#define REXCVAR_GET(name) (::rex::cvar::Query<doa4_cvar_decl_::type_##name>(#name))
#define REXCVAR_SET(name, val)                                                            \
  do {                                                                                    \
    if constexpr (std::is_same_v<std::decay_t<decltype(val)>, bool>) {                    \
      ::rex::cvar::SetFlagByName(#name, (val) ? "true" : "false");                        \
    } else if constexpr (std::is_convertible_v<decltype(val), std::string_view>) {        \
      ::rex::cvar::SetFlagByName(#name, std::string_view(val));                           \
    } else {                                                                              \
      ::rex::cvar::SetFlagByName(#name, std::to_string(val));                             \
    }                                                                                     \
  } while (0)

// ImGuiDialog adapter on top of rex::ui::DialogBase so 0.3.10 dialogs keep OnDraw(ImGuiIO&) & Close().
namespace doa4::ui {

class ImGuiDialog : public ::rex::ui::DialogBase {
 public:
  explicit ImGuiDialog(::rex::ui::IUISystem* ui = nullptr) : ui_(ui) {}
  ~ImGuiDialog() override = default;

  bool Draw(ImGuiIO& io) final {
    if (closed_) return false;
    OnDraw(io);
    return !closed_;
  }

  void Close() { closed_ = true; }
  bool IsClosed() const { return closed_; }

 protected:
  virtual void OnDraw(ImGuiIO& io) = 0;
  ::rex::ui::IUISystem* ui() const { return ui_; }

 private:
  ::rex::ui::IUISystem* ui_ = nullptr;
  bool closed_ = false;
};

}  // namespace doa4::ui

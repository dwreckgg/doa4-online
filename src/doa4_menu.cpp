// In-game menu (Escape): Game, Controls, Photo, Extras and Online tabs. See doa4_menu.h.

#include "doa4_menu.h"
#include "doa4_vanilla.h"

#include <imgui.h>
// SetFocusID, ClosePopupToLevel, IsPopupOpen(ImGuiID), ImGuiContext (quit confirm plan, HK74). Never an inline
// imgui_internal accessor (GetFocusID, GetCurrentWindow, ...): they read GImGui, a DATA export of rexruntime.dll that
// does not link from the exe; read GetCurrentContext()->... instead (HK99).
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <rex/app/app.h>
#include <rex/apu/output_gain.h>
#include <rex/apu/speaker_mode.h>
#include <rex/hid/input_system.h>
#include <rex/hid/pad_remap.h>
#include <rex/hid/pad_vibration.h>
#include <rex/input_keys.h>
#include <rex/logging/log_category.h>
#include <rex/netplay/audio_control.h>
#include <rex/netplay/hid_control.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>
#include <rex/ui/window.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "doa4_config.h"
#include "doa4_discord.h"
#include "doa4_display.h"
#include "doa4_doa2u_import_view.h"
#include "doa4_extras_copies.h"
#include "doa4_gamefiles.h"
#include "doa4_graphics.h"
#include "doa4_language.h"
#include "doa4_photo_win.h"
#include "doa4_sdk.h"
#include "doa4_suits_import_view.h"
#include "doa4_speakers.h"
#include "doa4_suits_bust.h"
#include "doa4_utf8.h"
#include "net/np_restart.h"
#include "net/np_session.h"
#include "doa4_unlocks.h"

namespace doa4 {

namespace {
ImFont* g_menu_font = nullptr;  // AddMenuFont's; set once at start-up on the UI thread, before any menu draws
}  // namespace

void AddMenuFont(ImFontAtlas* atlas) {
  if (!atlas) return;
  ImFontConfig config;
  config.OversampleH = config.OversampleV = 1;
  config.PixelSnapH = true;
  config.SizePixels = display::kMenuLargeFontPx;  // ProggyClean's own size, 13 px
  g_menu_font = atlas->AddFontDefault(&config);
  // The SDK's Japanese merge (rexglue imgui_drawer.cpp), at this font's size: paths and names can hold Japanese.
  const char* jp_font_path = "C:\\Windows\\Fonts\\msgothic.ttc";
  std::error_code ec;
  if (g_menu_font && std::filesystem::exists(jp_font_path, ec)) {
    ImFontConfig jp;
    jp.MergeMode = true;
    jp.OversampleH = jp.OversampleV = 1;
    jp.PixelSnapH = true;
    jp.FontNo = 0;
    atlas->AddFontFromFileTTF(jp_font_path, display::kMenuLargeFontPx, &jp, atlas->GetGlyphRangesJapanese());
  }
  REXLOG_INFO("[doa4][menu] menu font: {}", g_menu_font ? "ProggyClean 13 px" : "none (the default font, scaled)");
}

namespace {

using rex::hid::PadControl;
using rex::hid::PadRemap;

// The quit confirm's popup (HK73): title bar "Quit Game", id doa4_quit_confirm (OpenPopup and BeginPopupModal both use
// this string in the menu window's ID stack).
constexpr const char* kQuitConfirmId = "Quit Game###doa4_quit_confirm";

// Quit Game's red (the user, 2026-11-11), also the confirm's Quit button: four colours, popped with PopStyleColor(4).
void PushQuitColours() {
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.08f, 0.08f, 1.00f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.15f, 0.15f, 1.00f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.55f, 0.05f, 0.05f, 1.00f));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 1.00f, 1.00f, 1.00f));
}

constexpr std::array<std::string_view, 4> kPadRemapCvars = {"pad_remap_p1", "pad_remap_p2",
                                                            "pad_remap_p3", "pad_remap_p4"};
constexpr std::array<std::string_view, 4> kPadVibrationCvars = {"pad_vibration_p1", "pad_vibration_p2",
                                                                "pad_vibration_p3", "pad_vibration_p4"};

// Indexed by PadControl.
constexpr std::array<const char*, rex::hid::kPadControlCount> kPadLabels = {
    "A",     "B",    "X",           "Y",           "LB",       "RB",         "LT",         "RT",
    "Back",  "Start", "L-stick click", "R-stick click", "D-pad up", "D-pad down", "D-pad left",
    "D-pad right"};

// What each button does in the game's Type A layout, its first Button Config choice: the action bits of the preset
// table at 0x821FA660 read through the button masks at 0x82E46B40 (sub_822F0098 ORs them per pressed button).
constexpr std::array<std::array<const char*, 2>, 8> kButtonNotes = {{
    {"A", "Throw (F+P)"},
    {"B", "Kick"},
    {"X", "Free/Hold"},
    {"Y", "Punch"},
    {"LB", "Taunt (F+P+K)"},
    {"RB", "Tag Change"},
    {"LT", "P+K"},
    {"RT", "F+K"},
}};

struct KeyRow {
  const char* cvar;
  const char* label;
};
// The SDK's keyboard-as-controller binds (src/input/mnk/mnk_input_driver.cpp).
constexpr std::array<KeyRow, 21> kKeyRows = {{
    {"keybind_a", "A"},
    {"keybind_b", "B"},
    {"keybind_x", "X"},
    {"keybind_y", "Y"},
    {"keybind_left_shoulder", "LB"},
    {"keybind_right_shoulder", "RB"},
    {"keybind_left_trigger", "LT"},
    {"keybind_right_trigger", "RT"},
    {"keybind_back", "Back"},
    {"keybind_start", "Start"},
    {"keybind_guide", "Guide"},
    {"keybind_lstick_press", "L-stick click"},
    {"keybind_rstick_press", "R-stick click"},
    {"keybind_lstick_up", "L-stick up"},
    {"keybind_lstick_down", "L-stick down"},
    {"keybind_lstick_left", "L-stick left"},
    {"keybind_lstick_right", "L-stick right"},
    {"keybind_dpad_up", "D-pad up"},
    {"keybind_dpad_down", "D-pad down"},
    {"keybind_dpad_left", "D-pad left"},
    {"keybind_dpad_right", "D-pad right"},
}};

constexpr ImVec4 kErrorColor(1.0f, 0.45f, 0.4f, 1.0f);
constexpr ImVec4 kNoteColor(1.0f, 0.85f, 0.4f, 1.0f);
// Beside the Extras tab's "Vanilla DoA4 content only" box (the user's text, 2026-11-23).
constexpr const char* kVanillaNote =
    "(Turns off all custom costumes not included inside the retail DoA4 game files)";
constexpr ImVec4 kDoneColor(0.45f, 0.9f, 0.5f, 1.0f);

struct UnlockRow {
  unlocks::Unlock what;
  const char* label;
};
constexpr std::array<UnlockRow, 5> kUnlockRows = {{
    {unlocks::Unlock::kCharacters, "Unlock all characters"},
    {unlocks::Unlock::kCostumes, "Unlock all costumes"},
    {unlocks::Unlock::kVoices, "Unlock all system voices"},
    {unlocks::Unlock::kStages, "Unlock all stages"},
    {unlocks::Unlock::kEverything, "Unlock everything"},
}};

// Texts drawn without wrapping, named so the window width (MenuDialog::WidestRow) measures exactly what is drawn.
constexpr std::array<const char*, 3> kDisplayModes = {"Windowed", "Borderless fullscreen",
                                                      "Exclusive fullscreen (experimental)"};
constexpr const char* kDisplayModeNote = "Experimental: measured no lower input lag than borderless fullscreen.";
constexpr const char* kVsyncNote =
    "Removes tearing on monitors without G-Sync/FreeSync; can add up to one screen refresh of input lag.";
constexpr const char* kOutputSizeLabel = "Output size";
constexpr float kOutputSizeComboWidth = 260.0f;
constexpr const char* kOutputSizeNote = "The size the picture is shown at. Render scale sets how sharp the game draws.";
// The Show FPS box, with the FPS hotkey's current key (K4: no bracket when it is (none)).
std::string ShowFpsLabel() {
  return hotkeys::WithKey("Show FPS over the game",
                          rex::cvar::Query<std::string>(hotkeys::kHotkeys[hotkeys::kFps].cvar));
}
// The menu's Close button, with the menu hotkey's current key ("Close (Esc)" at the default).
std::string CloseLabel() {
  return hotkeys::WithKey("Close", rex::cvar::Query<std::string>(hotkeys::kHotkeys[hotkeys::kMenu].cvar));
}
constexpr std::array<const char*, 2> kAntiAliasingNote = {
    "The game uses 2x MSAA; FXAA Extreme suits it best. FXAA also softens", "text a little."};
constexpr std::array<const char*, 2> kTextureFilteringNote = {
    "Applies to textures as the game draws them; you may see it after the", "next screen loads."};
constexpr const char* kGpuUploadsLabel = "Batch GPU uploads (for slower graphics cards)";
constexpr std::array<const char*, 3> kGpuUploadsNote = {
    "May raise the frame rate when the graphics card is the limit. Side effect:",
    "hair and other moving parts can be drawn one frame late now and then.",
    "In an online session the host's choice is used."};
constexpr std::array<const char*, 2> kSpeakersNote = {
    "Automatic follows Windows: 5.1 when the speakers are set to 5.1 or more,",
    "stereo otherwise. 5.1 surround always sends six channels."};
constexpr float kVolumeSliderWidth = 260.0f;
constexpr const char* kVolumeSessionNote = "In an online session the volume is kept until the game closes.";
constexpr const char* kFollowSpeedLabel = "Slow the sound with the game (online)";
constexpr const char* kFollowSpeedNote =
    "Online, when a match runs below full speed, the sound plays slower and lower instead of crackling.";
constexpr const char* kFollowSpeedSessionNote = "In an online match a change here lasts until it ends.";
constexpr float kLanguageComboWidth = 220.0f;
constexpr const char* kSkipIntroLabel = "Skip the intro at start-up";
constexpr const char* kSkipIntroNote = "Starts at the title screen. Applies at the next start.";
constexpr const char* kDiscordLabel = "Show \"Playing Dead or Alive 4 Online\" on Discord";
constexpr const char* kDiscordNote = "Needs the Discord app running on this PC. Applies at once.";
constexpr const char* kDiscordNoteUnavailable = "Not available in this build yet.";
const char* DiscordNote() { return discord::Available() ? kDiscordNote : kDiscordNoteUnavailable; }
constexpr const char* kGameFilesNote = "A new location is used from the next start.";
constexpr const char* kButtonNotesNote = "The game's Type A layout. Its Button Config (Options) can change these.";
constexpr const char* kNoControllerNote = "No controller in this slot.";
constexpr const char* kKeyboardLabel = "Use keyboard as controller";
constexpr const char* kPadListenText = "Press a button... (Esc cancels)";
constexpr const char* kKeyListenText = "Press a key or mouse button... (Esc cancels)";
// A Hotkeys row listens for a key only (a mouse button is refused there: binds fire on key events), HK25.
constexpr const char* kHotkeyListenText = "Press a key... (Esc cancels)";
constexpr const char* kHotkeysClear = "Clear";
constexpr const char* kResetHotkeys = "Reset hotkeys";
constexpr float kTableFirstColumnWidth = 140.0f;
constexpr float kExtrasButtonWidth = 220.0f;
constexpr const char* kLoadProfileNote = "Load a profile first (reach the main menu).";
constexpr const char* kWipeQuestion = "Lock everything again, as in a new save?";
constexpr float kBustAgeSliderWidth = 260.0f;  // the "Age:" slider, as wide as the Volume slider
// Under Alpha-152's box while the saved setting differs from the running game (the game copies her select cell at boot, so
// the box only saves): `running` = she is in the running game.
constexpr const char* AlphaRestartNote(bool running) {
  return running ? "Applies after a restart (running with Alpha-152)." : "Applies after a restart (running without Alpha-152).";
}
constexpr const char* kPhotoMonitorNote = "Monitor size: at x4 the same clean, supersampled image you see on screen.";
constexpr const char* kPhotoCopyLabel = "Also save a full-quality copy when you save a snapshot to the in-game Album";
constexpr const char* kPhotoCopyNote = "The copy is the game's 3:2 photo, at the render scale's full quality.";

uint32_t PressedControls(const rex::hid::PadState& pad) {
  uint32_t mask = 0;
  for (size_t i = 0; i < rex::hid::kPadControlCount; ++i) {
    if (rex::hid::IsPadControlPressed(pad, static_cast<PadControl>(i))) mask |= 1u << i;
  }
  return mask;
}

PadRemap CurrentRemap(int slot, rex::netplay::IHidTitleControl* hid) {
  if (hid) return hid->GetPadRemap(static_cast<uint32_t>(slot));
  PadRemap remap;
  rex::hid::ParsePadRemap(rex::cvar::Query<std::string>(kPadRemapCvars[slot]), &remap);
  return remap;
}

std::string QueryKeybind(const char* cvar) {
  std::string v = rex::cvar::Query<std::string>(cvar);
  if (!v.empty()) return v;
  const std::string scoped = std::string("hid.") + cvar;
  if (auto found = rex::GetSettingsRegistry().Find(scoped); found && *found) {
    return (*found)->GetText();
  }
  return {};
}

std::string DefaultKeybind(const char* cvar) {
  if (const rex::cvar::FlagEntry* info = rex::cvar::GetFlagInfo(cvar)) {
    return info->default_value;
  }
  const std::string scoped = std::string("hid.") + cvar;
  if (auto found = rex::GetSettingsRegistry().Find(scoped); found && *found) {
    return (*found)->GetDefaultText();
  }
  return QueryKeybind(cvar);
}

std::vector<std::pair<uint32_t, uint32_t>> ListWindowedSizes(rex::ui::IUISystem* ui) {
  static constexpr std::array<std::pair<uint32_t, uint32_t>, 8> kCandidates = {{
      {640, 360},
      {960, 540},
      {1280, 720},
      {1366, 768},
      {1600, 900},
      {1920, 1080},
      {2560, 1440},
      {3840, 2160},
  }};
  uint32_t max_w = 0, max_h = 0;
#if defined(_WIN32)
  if (ui) {
    if (auto nw = ui->GetNativeWindow(); nw && nw->type == rex::NativeWindow::Type::kWin32 && nw->window) {
      HMONITOR mon = MonitorFromWindow(static_cast<HWND>(nw->window), MONITOR_DEFAULTTONEAREST);
      MONITORINFO mi{};
      mi.cbSize = sizeof(mi);
      if (mon && GetMonitorInfoW(mon, &mi)) {
        max_w = static_cast<uint32_t>(std::max<LONG>(0, mi.rcWork.right - mi.rcWork.left));
        max_h = static_cast<uint32_t>(std::max<LONG>(0, mi.rcWork.bottom - mi.rcWork.top));
      }
    }
  }
#endif
  if ((!max_w || !max_h) && ui) {
    const auto displays = ui->GetDisplays();
    if (!displays.empty()) {
      max_w = displays.front().width;
      max_h = displays.front().height;
    }
  }
  std::vector<std::pair<uint32_t, uint32_t>> out;
  for (const auto& [cw, ch] : kCandidates) {
    if (!max_w || !max_h || (cw <= max_w && ch <= max_h)) out.emplace_back(cw, ch);
  }
  return out;
}

// A Hotkeys row's current key: its bind's cvar ("" = (none)).
std::string HotkeyKey(size_t row) { return rex::cvar::Query<std::string>(hotkeys::kHotkeys[row].cvar); }

// The cvar an outcome's row names, or null for a row outside both tables.
const char* RowCvar(const hotkeys::RowRef& r) {
  if (r.table == hotkeys::Table::kKeyboard) return r.row < kKeyRows.size() ? kKeyRows[r.row].cvar : nullptr;
  return r.row < hotkeys::kHotkeys.size() ? hotkeys::kHotkeys[r.row].cvar : nullptr;
}

// HK19, the Tables' same_key: one key when both names parse to one key (the SDK's "NumpadEnter" is "Return"); when
// either is no key name, only the same text.
bool SameKeyName(std::string_view a, std::string_view b) {
  return hotkeys::SameKey(a, b, [](std::string_view name) -> std::optional<int> {
    const rex::VirtualKey vk = rex::ParseVirtualKey(name);
    if (vk == rex::VirtualKey::kNone) return std::nullopt;
    return static_cast<int>(vk);
  });
}

// The Keyboard and Hotkeys tables as their cvars hold them now.
hotkeys::Tables CurrentTables() {
  hotkeys::Tables t;
  for (const KeyRow& row : kKeyRows) {
    t.keyboard_keys.push_back(QueryKeybind(row.cvar));
    t.keyboard_labels.emplace_back(row.label);
  }
  for (size_t i = 0; i < hotkeys::kHotkeys.size(); ++i) t.hotkey_keys.push_back(HotkeyKey(i));
  t.same_key = SameKeyName;
  return t;
}

// The Keyboard rows' defaults for hotkeys::ResetKeyboard, in kKeyRows order: the SDK's keybind_* defaults with Escape
// as Return (Escape opens this menu: the app's start-up change of keybind_start). A row without flag info keeps its key.
std::vector<std::string> KeyboardDefaults() {
  std::vector<std::string> defaults;
  for (const KeyRow& row : kKeyRows) {
    std::string value = DefaultKeybind(row.cvar);
    if (value == "Escape") value = "Return";
    defaults.push_back(std::move(value));
  }
  return defaults;
}

// The Hotkeys table's first column: as wide as its widest label (they are longer than the other tables' 140 px).
float HotkeyLabelWidth() {
  float w = 0;
  for (const hotkeys::Hotkey& h : hotkeys::kHotkeys) w = std::max(w, ImGui::CalcTextSize(h.label).x);
  return w;
}

// The row of either table with the widest label: the one the K1 refusal and the K5 reset note are measured with.
hotkeys::RowRef WidestLabelRow() {
  hotkeys::RowRef widest{hotkeys::Table::kHotkeys, 0};
  float w = -1;
  for (size_t i = 0; i < hotkeys::kHotkeys.size(); ++i) {
    const float x = ImGui::CalcTextSize(hotkeys::kHotkeys[i].label).x;
    if (x > w) {
      w = x;
      widest = {hotkeys::Table::kHotkeys, i};
    }
  }
  for (size_t i = 0; i < kKeyRows.size(); ++i) {
    const float x = ImGui::CalcTextSize(kKeyRows[i].label).x;
    if (x > w) {
      w = x;
      widest = {hotkeys::Table::kKeyboard, i};
    }
  }
  return widest;
}

}  // namespace

MenuDialog::MenuDialog(rex::ui::IUISystem* ui_sys, MenuHost host)
    : doa4::ui::ImGuiDialog(ui_sys), host_(std::move(host)) {
  if (ui()) {
    event_listener_guard_ = ui()->AddEventListener(*this);
    // HK12: ImGui's gamepad navigation while a menu exists (the menu feeds the events itself, DrivePad).
    ImGuiIO& io = ui()->GetImGuiIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
  }
  if (host_.opened_by_pad && *host_.opened_by_pad >= 0 && *host_.opened_by_pad < 4) {
    drive_slot_ = *host_.opened_by_pad;  // A2
    slot_ = *host_.opened_by_pad;        // A5: the remap table listens on the pad in the player's hand
  }
}

MenuDialog::~MenuDialog() {
  *alive_ = false;
  if (ui()) {
    ImGuiIO& io = ui()->GetImGuiIO();
    FeedNav(io, nav_feed_.Stop());  // no key left down in ImGui (applied at its next frame)
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
  }
  quit_nav_.Reset();  // paired with every nav_feed_.Stop() (quit confirm plan)
  // HK96: the quit confirm never outlives the menu. The menu key, Guide and the Close button destroy the menu on the UI
  // thread outside any ImGui frame (CloseMenu -> menu_.reset()), so there is no frame of this menu to close it in; a
  // popup left in ImGui's open-popup stack would keep blocking mouse hover on every other ImGui window (an inactive
  // modal still counts, imgui.cpp GetTopMostPopupModal). ClosePopupToLevel with restore_focus false only trims that
  // stack (exempt from HK74's "inside Begin": the menu window is gone). OnDraw's stale-popup close stays the backstop.
  if (confirm_id_ != 0) {
    if (ImGuiContext* ctx = ImGui::GetCurrentContext()) {
      for (int n = 0; n < ctx->OpenPopupStack.Size; ++n) {
        if (ctx->OpenPopupStack[n].PopupId == confirm_id_) {
          ImGui::ClosePopupToLevel(n, false);
          break;
        }
      }
    }
  }
  event_listener_guard_.Reset();
}

rex::netplay::IHidTitleControl* MenuDialog::HidControl() const {
  if (host_.hid) return host_.hid();
  return REX_INTERFACE(rex::netplay::IHidTitleControl);
}

void MenuDialog::FeedNav(ImGuiIO& io, const std::vector<pad_menu::NavEvent>& events) {
  for (const pad_menu::NavEvent& e : events) {
    ImGuiKey key = ImGuiKey_None;
    switch (e.key) {
      case pad_menu::Nav::kActivate: key = ImGuiKey_GamepadFaceDown; break;  // A (Cross on PlayStation pads, SDL)
      case pad_menu::Nav::kCancel: key = ImGuiKey_GamepadFaceRight; break;   // B (Circle)
      case pad_menu::Nav::kUp: key = ImGuiKey_GamepadDpadUp; break;
      case pad_menu::Nav::kDown: key = ImGuiKey_GamepadDpadDown; break;
      case pad_menu::Nav::kLeft: key = ImGuiKey_GamepadDpadLeft; break;
      case pad_menu::Nav::kRight: key = ImGuiKey_GamepadDpadRight; break;
    }
    io.AddKeyEvent(key, e.down);
  }
}

bool MenuDialog::TabItem(const char* label, int index, bool steer_focus) {
  const ImGuiTabItemFlags flags = select_tab_ == index ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
  // A4: the window's first-frame highlight goes to the first item that is a default-focus candidate; the tab buttons
  // (and Quit Game) are taken out for that frame so it lands on the first control of the tab shown.
  if (steer_focus) ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);
  const bool open = ImGui::BeginTabItem(label, nullptr, flags);
  if (steer_focus) ImGui::PopItemFlag();
  if (index == 4) {  // the Online tab: its button's id, open or not (GetItemID after BeginTabItem), and a pending jump
    online_tab_id_ = ImGui::GetItemID();
    ApplyPendingFocus(pad_menu::Spot::kOnlineTab);
  }
  if (open) current_tab_ = index;
  return open;
}

void MenuDialog::ApplyPendingFocus(pad_menu::Spot spot) {
  if (focus_pending_ != spot) return;
  focus_pending_.reset();
  // Never under the confirm (the modal holds the highlight); a pending focus that meets an open confirm is dropped.
  if (!confirm_open_ && ImGui::GetItemID() != 0) {
    // HK74: inside the menu window's Begin scope; CurrentWindow = GetCurrentWindow()'s value without its inline (HK99)
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentContext()->CurrentWindow);
    if (focus_by_pad_) ImGui::SetNavCursorVisible(true);               // HK82: only for a focus DrivePad asked for
  }
  focus_by_pad_ = false;
}

void MenuDialog::DrivePad(ImGuiIO& io) {
  namespace pm = doa4::pad_menu;
  rex::netplay::IHidTitleControl* hid = HidControl();
  if (!hid) return;
  const auto sample = [](const rex::hid::PadState& g) {
    return pm::PadSample{uint16_t(g.buttons), int16_t(g.thumb_lx), int16_t(g.thumb_ly)};
  };
  // A press on a pad that begins from no menu key down (A, B, a direction, LB, RB).
  const auto menu_key_down = [](const pm::PadSample& s) {
    return pm::AnyNavKeyDown(s) || (s.buttons & (pm::kLB | pm::kRB)) != 0;
  };
  // HK45 on every route (fix round 1): pad_menu::ListenGuard decides, once per frame and before any claim, from the
  // listen state after this frame's PollPadListen.
  pm::PadFrameIn in;
  in.listening = listen_ == Listen::kPad;
  in.driving = drive_slot_.has_value();
  pm::PadSample s{};
  std::optional<int> claimer;
  uint16_t claim_prev_buttons = 0;
  if (!drive_slot_) {
    // Opened by Escape (or the keyboard): the first pad pressed in this opening drives it (A2). Every slot is read on
    // every frame, a listen running or not, so a button held from a listen stays "held" and cannot claim later.
    for (int slot = 0; slot < 4; ++slot) {
      const rex::netplay::RawPadReading reading = hid->GetRawPadState(uint32_t(slot));
      if (reading.status == rex::netplay::RawPadStatus::kBusy) continue;
      if (reading.status != rex::netplay::RawPadStatus::kOk) {
        claim_seen_[slot] = false;
        continue;
      }
      const pm::PadSample now = sample(reading.state);
      if (!claimer && claim_seen_[slot] && menu_key_down(now) && !menu_key_down(claim_last_[slot])) {
        claimer = slot;
        claim_prev_buttons = claim_last_[slot].buttons;  // TabStep's prev: the sample before the press
        s = now;
      }
      claim_last_[slot] = now;
      claim_seen_[slot] = true;
    }
    in.claim_press = claimer.has_value();
    in.has_sample = true;
  } else {
    const rex::netplay::RawPadReading reading = hid->GetRawPadState(uint32_t(*drive_slot_));
    if (reading.status == rex::netplay::RawPadStatus::kOk) {
      s = sample(reading.state);
      in.has_sample = true;
    } else if (reading.status != rex::netplay::RawPadStatus::kBusy) {  // HK46: the driving pad is gone: its keys go up
      FeedNav(io, nav_feed_.Stop());
      quit_nav_.Reset();
      drive_has_last_ = false;
    }
  }
  in.any_nav_down = pm::AnyNavKeyDown(s);
  const pm::PadFrameOut out = listen_guard_.Step(in);
  if (out.claim) {  // never while a listen runs (ListenGuard)
    drive_slot_ = *claimer;
    drive_last_buttons_ = claim_prev_buttons;
    drive_has_last_ = true;
  }
  if (!drive_slot_ || !in.has_sample) return;
  const uint16_t prev = drive_has_last_ ? drive_last_buttons_ : s.buttons;
  drive_last_buttons_ = s.buttons;
  drive_has_last_ = true;
  if (out.stop) {  // a row listens on a pad: the next press is the binding, nothing reaches the menu
    FeedNav(io, nav_feed_.Stop());
    quit_nav_.Reset();
    return;  // HK45: before QuitNav
  }
  // after a listen: not fed until a sample with no nav key down (NavFeed was stopped by the listen, or never fed)
  if (out.step) {
    // Quit confirm plan (HK67-HK69, HK74): QuitNav sees where ImGui's highlight is after this frame's draw (reads
    // only), takes the jump's direction and the confirm's B out of the feed; the focus and the cancel happen in the
    // next draw.
    const ImGuiID focus = ImGui::GetCurrentContext()->NavId;  // = GetFocusID(), not inlined (HK99)
    const pm::Spot spot = focus != 0 && focus == online_tab_id_  ? pm::Spot::kOnlineTab
                          : focus != 0 && focus == quit_game_id_ ? pm::Spot::kQuitGame
                                                                 : pm::Spot::kOther;
    const pm::QuitNavOut q = quit_nav_.Step(spot, confirm_open_, s);
    if (q.jump == pm::Jump::kToQuitGame) {
      focus_pending_ = pm::Spot::kQuitGame;
      focus_by_pad_ = true;
      REXLOG_INFO("[doa4][menu] pad: Online tab -> Quit Game");
    } else if (q.jump == pm::Jump::kToOnlineTab) {
      focus_pending_ = pm::Spot::kOnlineTab;
      focus_by_pad_ = true;
      REXLOG_INFO("[doa4][menu] pad: Quit Game -> Online tab");
    }
    if (q.cancel_confirm) cancel_pending_ = true;
    FeedNav(io, nav_feed_.Step(q.feed));
  }
  // LB / RB (never fed to ImGui, old C4); never on a listen's last press; HK69: no tab behind the confirm
  if (!out.tab_step || confirm_open_) return;
  if (const int step = pm::TabStep(prev, s.buttons)) select_tab_ = pm::NextTab(current_tab_, kTabCount, step);
}

std::optional<MenuDialog::PadPress> MenuDialog::PadPressNow() const {
  if (!drive_slot_ || !drive_has_last_ || (drive_last_buttons_ & pad_menu::kA) == 0) return std::nullopt;
  return PadPress{*drive_slot_, drive_last_buttons_};
}

std::function<void(std::function<void()>)> MenuDialog::GuardedDefer() {
  return [this, alive = std::weak_ptr<bool>(alive_)](std::function<void()> fn) {
    host_.defer([alive, fn = std::move(fn)] {
      if (auto a = alive.lock(); a && *a) fn();
    });
  };
}

bool MenuDialog::SuitsImportEnabled(std::string* why) const {
  const std::string none;
  std::string reason;
  if (!host_.suits_import) {
    reason = "no import in this build";
  } else if (host_.suits_import->busy()) {
    reason = "an import is running";
  } else if (vanilla::Running()) {
    reason = vanilla::kOffText;  // the button greyed in vanilla mode; the files on disk stay as they are
  } else if (Locked(online_view::Control::kExtras)) {
    reason = online_view::kLockedText;
  } else if (host_.online.state) {
    const online_view::In in = host_.online.state(false);
    if (!online_view::Describe(in).suits_import_enabled) reason = "online play is on: disconnect first";
  }
  if (why) *why = reason;
  return reason.empty();
}

void MenuDialog::StartSuitsImport() {
  if (!host_.suits_import) return;
  std::string why;
  if (!SuitsImportEnabled(&why)) {
    REXLOG_INFO("[doa4][SUITS] import: start refused: {}", why);
    return;
  }
  const MenuHost::SuitsImportInfo info = host_.suits_import_info ? host_.suits_import_info() : MenuHost::SuitsImportInfo{};
  if (info.game_root.empty() || info.user_data.empty()) {
    REXLOG_INFO("[doa4][SUITS] import: start refused: the game files or the user data folder is not known yet");
    return;
  }
  REXLOG_INFO("[doa4][SUITS] import: game files {}, user data {}", Utf8(info.game_root), Utf8(info.user_data));
  host_.suits_import->Start(info.game_root, info.user_data, 2);
}

bool MenuDialog::SessionLocked() const { return host_.session_locked && host_.session_locked(); }

bool MenuDialog::Locked(online_view::Control control) const {
  return online_view::LockedInSession(control, SessionLocked());
}

void MenuDialog::LogNetState(const online_view::In& in, const online_view::View& view) {
  const std::string tab = online_view::TabLogLine(in, view);
  if (tab != logged_tab_line_) {
    logged_tab_line_ = tab;
    REXLOG_INFO("{}", tab);
  }
  const std::string locks = online_view::LockedLine(SessionLocked());
  if (!locks.empty() && !logged_locks_) {
    logged_locks_ = true;
    REXLOG_INFO("{}", locks);
  }
}

void MenuDialog::PollNetState() {
  if (!host_.online.state) return;
  const online_view::In online_in = host_.online.state(false);  // not the tab: no build id
  LogNetState(online_in, online_view::Describe(online_in));
}

void MenuDialog::OnDraw(ImGuiIO& io) {
  // The Online tab's state and the session locks are logged whichever tab is shown (the log is the test hook:
  // the session's shots never hold the menu).
  PollNetState();
  // The exclusive mode list, whichever tab is shown and before any radio (Task 10 review I1): made while exclusive
  // fullscreen is off, at this opening's first frame.
  EnsureExclusiveModes();
  // On every tab: the Game and Online tabs show the unsaved warning too.
  if (ImGui::GetTime() >= next_save_poll_) {
    if (host_.guest && host_.extras) PollSaved(*host_.guest, host_.save_dir, host_.extras);
    next_save_poll_ = ImGui::GetTime() + 1.0;
  }
  // The menu's text size (AddMenuFont; display::kMenuFontScale), pushed before WidestRow so the window's width is measured
  // with it.
  // The user (2026-11-11): the larger font in fullscreen (borderless or exclusive), the SDK's 10 px one in a window, from
  // the window's live state, so a switch while the menu is open changes it on the next frame.
  const bool large = ui() ? ui()->GetSettings().fullscreen.Get() : rex::cvar::Query<bool>("fullscreen");
  if (!large) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase);
  } else if (g_menu_font) {
    ImGui::PushFont(g_menu_font, g_menu_font->LegacySize);
  } else {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * display::kMenuFontScale);
  }
  // The font changed since the last frame (a display mode switch): the window takes the new measured width once.
  const bool font_changed = drawn_large_.has_value() && *drawn_large_ != large;
  drawn_large_ = large;
  // centred again on that switch too (review2 M3), or a taller window from a large display can hang off a smaller one
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                          font_changed ? ImGuiCond_Always : ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  // Task 12 fix round 2: wide enough for the widest unwrapped row of every tab (measured, WidestRow), and never narrower
  // (a constraint, so a narrower size from an earlier opening or a drag cannot cut text off); clamped to the display.
  const ImGuiStyle& style = ImGui::GetStyle();
  const float width = display::MenuWindowWidth(WidestRow(), style.WindowPadding.x, style.ScrollbarSize, io.DisplaySize.x);
  ImGui::SetNextWindowSize(ImVec2(width, 0.0f), font_changed ? ImGuiCond_Always : ImGuiCond_Appearing);
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(FLT_MAX, FLT_MAX));
  // Menu-width design: a minimum that grows while the menu is open (a longer row on another tab or state) would widen the
  // window to the right, past the game window's edge; it moves left as needed instead. Only from a recorded frame
  // (last_x_ set), never on a font change (that frame keeps its centring call above).
  if (!font_changed && last_x_) {
    if (auto x = display::MenuWindowXAfterWiden(*last_x_, *last_w_, *last_min_w_, width, io.DisplaySize.x)) {
      ImGui::SetNextWindowPos(ImVec2(*x, *last_y_), ImGuiCond_Always, ImVec2(0, 0));
    }
  }
  if (ImGui::Begin("DOA4###doa4_menu", nullptr, ImGuiWindowFlags_NoCollapse)) {
    // Record from this opening's second drawn frame on: ImGui hides a newly created window for its first frame and
    // applies the centring pivot a frame later (imgui.cpp 1.92.5, HiddenFramesCannotSkipItems / SetWindowPosVal; no ini
    // file, imgui_drawer.cpp:121), so frame 1's position is not the centred one, and recording it and clamping on frame 2
    // would cancel the pending centring.
    if (++frames_drawn_ >= 2) {
      last_x_ = ImGui::GetWindowPos().x;
      last_y_ = ImGui::GetWindowPos().y;
      last_w_ = ImGui::GetWindowSize().x;
      last_min_w_ = width;
    }
    // A4 (Hotkeys Task 8): an opening by pad highlights the first control of the tab shown. The window's first frame
    // asks ImGui for its default highlight (it takes the first default-focus candidate); Quit Game and the tab buttons are
    // no candidates on that frame. The highlight is shown for the first frames (ImGui shows it only after a nav input).
    const bool by_pad = host_.opened_by_pad.has_value();
    const bool steer_focus = by_pad && frames_drawn_ == 1;
    if (by_pad && frames_drawn_ <= 2) ImGui::SetNavCursorVisible(true);
    // Quit Game (the user, 2026-11-11): a red button at the top right that closes the game, the same way as closing its
    // window (the Restart buttons' path), in or out of an online session. Quit confirm plan (Part 2): on every route it
    // asks first (DrawQuitConfirm); the confirm's Quit closes the game.
    const float quit_w = ImGui::CalcTextSize("Quit Game").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - quit_w));
    PushQuitColours();
    if (steer_focus) ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);
    if (ImGui::Button("Quit Game")) {
      REXLOG_INFO("[doa4][menu] Quit Game pressed: asking first");
      confirm_open_ = true;  // the popup opens after the tab bar (same ID stack as BeginPopupModal, HK73)
    }
    quit_game_id_ = ImGui::GetItemID();
    ApplyPendingFocus(pad_menu::Spot::kQuitGame);  // a pad jump, or a cancelled confirm (HK74)
    if (steer_focus) ImGui::PopItemFlag();
    ImGui::PopStyleColor(4);
    if (ImGui::BeginTabBar("tabs")) {
      // TabItem: an LB / RB step's tab gets ImGuiTabItemFlags_SetSelected (old C4); the indexes are kTabCount's order.
      if (TabItem("Game", 0, steer_focus)) {
        DrawGameTab();
        ImGui::EndTabItem();
      }
      if (TabItem("Controls", 1, steer_focus)) {
        DrawControlsTab();
        ImGui::EndTabItem();
      } else if (listen_ != Listen::kNone) {
        listen_ = Listen::kNone;  // left the tab while a row was listening
      }
      if (TabItem("Photo", 2, steer_focus)) {
        DrawPhotoTab();
        ImGui::EndTabItem();
      }
      if (TabItem("Extras", 3, steer_focus)) {
        DrawExtrasTab();
        ImGui::EndTabItem();
      }
      if (TabItem("Online", 4, steer_focus)) {
        DrawOnlineTab();
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
    select_tab_.reset();  // given to its tab this frame (ImGui shows it from the next)
    if (!status_.empty()) {
      ImGui::Separator();
      // Fix 1 (L220/L233): wrapped like the menu's other notes, so a reset note naming several rows is never cut
      ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
      ImGui::TextWrapped("%s", status_.c_str());
      ImGui::PopStyleColor();
    }
    ImGui::Separator();
    // The menu hotkey's current key (K4); "###close" keeps one ImGui id whatever the key.
    if (ImGui::Button((CloseLabel() + "###close").c_str())) {
      host_.defer(host_.close_menu);
    }
    // The quit confirm, in the menu window's own ID stack (HK73). Invariant: on every drawn frame the popup is open
    // exactly when confirm_open_ is set. A popup left in ImGui's popup stack by a menu closed with the confirm up (the
    // menu key or Guide; a new MenuDialog starts with confirm_open_ false) is closed on the frame it is seen.
    const ImGuiID confirm_id = ImGui::GetID(kQuitConfirmId);
    confirm_id_ = confirm_id;  // for ~MenuDialog (HK96)
    const bool popup_open = ImGui::IsPopupOpen(confirm_id, ImGuiPopupFlags_None);  // the ImGuiID overload: no default
    if (confirm_open_ && !popup_open) {
      ImGui::OpenPopup(confirm_id);
    } else if (!confirm_open_ && popup_open) {
      ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->BeginPopupStack.Size, false);
    }
    if (confirm_open_) DrawQuitConfirm();
    cancel_pending_ = false;  // a pad B is for this frame's confirm only
  }
  ImGui::End();
  cancel_pending_ = false;  // also when Begin returned false: a pad B never goes stale across such a frame
  ImGui::PopFont();
  DrivePad(io);  // after the tab bar: the tab shown this frame is known; its events apply at the next frame (HK12)
}

void MenuDialog::DrawQuitConfirm() {
  // Centred on the display at each opening (BeginPopupModal's own centring is ImGuiCond_FirstUseEver only).
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(kQuitConfirmId, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                  ImGuiWindowFlags_NoSavedSettings)) {
    return;
  }
  ImGui::TextUnformatted("Quit the game? Any unsaved progress will be lost.");
  for (const char* line : online_view::QuitConfirmLines(
           SessionLocked(), host_.doa2u_import && host_.doa2u_import->busy(),
           host_.suits_import && host_.suits_import->busy())) {
    ImGui::TextUnformatted(line);
  }
  PushQuitColours();
  const bool quit = ImGui::Button("Quit");
  ImGui::PopStyleColor(4);
  ImGui::SameLine();
  const bool cancel = ImGui::Button("Cancel");
  ImGui::SetItemDefaultFocus();  // D2: Cancel is the first highlight on every route (only acts on the appearing frame)
  if (quit) {
    REXLOG_INFO("[doa4][menu] Quit Game pressed: closing the game");
    if (host_.request_close) {
      host_.defer(host_.request_close);
    } else {
      host_.defer([] { rex::app::RequestShutdown(0); });
    }
  } else if (cancel || cancel_pending_) {
    ImGui::CloseCurrentPopup();
    confirm_open_ = false;
    focus_pending_ = pad_menu::Spot::kQuitGame;  // applied after Quit Game's next submission (one frame later, HK74)
    focus_by_pad_ = !cancel;  // HK82: a pad B (DrivePad) shows the cursor; a Cancel press leaves it to ImGui's own nav
    REXLOG_INFO("[doa4][menu] quit confirm: cancelled ({})", cancel ? "Cancel" : "pad B");
  }
  ImGui::EndPopup();
}

// Task 12 fix round 2: the widest row any tab draws without wrapping, measured with the font in use (ImGui sizes a
// radio button or checkbox as square + inner spacing + label, a button as its label + frame padding). TextWrapped texts
// follow the window and are not measured. Dynamic texts are measured as they are now (the suits notes, the custom
// texture filter value; the Online tab's notes in OnlineTab::WidestRow), so one that appears widens the window then.
float MenuDialog::WidestRow() {
  const ImGuiStyle& st = ImGui::GetStyle();
  const float frame = ImGui::GetFrameHeight();
  const auto text = [](const std::string& t) { return ImGui::CalcTextSize(t.c_str(), nullptr, true).x; };
  const auto toggle = [&](const std::string& t) { return display::ToggleWidth(frame, st.ItemInnerSpacing.x, text(t)); };
  const auto button = [&](const std::string& t) { return text(t) + st.FramePadding.x * 2; };
  const auto row = [&](const std::vector<float>& items) { return display::RowWidth(items, st.ItemSpacing.x); };
  // a row of the two-column tables (first column kTableFirstColumnWidth): each column's cell padding and the 1-pixel inner
  // border (ImGuiTableFlags_BordersInnerV)
  const auto table = [&](float second) { return display::MenuPx(kTableFirstColumnWidth, ImGui::GetFontSize()) + second + st.CellPadding.x * 4 + 1.0f; };
  const auto toggles = [&](const auto& labels) {
    std::vector<float> items;
    for (const auto& l : labels) items.push_back(toggle(l));
    return row(items);
  };
  std::vector<float> w;
  // Game
  for (const char* m : kDisplayModes) w.push_back(toggle(m));
  for (const char* t : {kDisplayModeNote, kVsyncNote, kOutputSizeNote, kSkipIntroNote, kGameFilesNote}) w.push_back(text(t));
  w.push_back(toggle("VSync"));
  w.push_back(row({text(kOutputSizeLabel), display::MenuPx(kOutputSizeComboWidth, ImGui::GetFontSize())}));
  w.push_back(toggle(ShowFpsLabel()));
  for (const char* s : graphics::kRenderScales) w.push_back(toggle(s));
  for (const auto& r : graphics::kFrameRates) w.push_back(toggle(r.label));
  w.push_back(text("Turn VSync off above for 120+ FPS (active in offline fights)."));
  w.push_back(text(fmt::format("Applies after a restart (running at x{}).", graphics::kRenderScales.size())));
  w.push_back(button("Restart now"));
  {
    std::vector<std::string> aa, tf, sp;
    for (const auto& c : graphics::kAntiAliasing) aa.push_back(c.label);
    for (const auto& c : graphics::kTextureFiltering) tf.push_back(c.label);
    for (const auto& c : speakers::kChoices) {
      sp.push_back(c.label);
      w.push_back(text(fmt::format("Applies after a restart (running on {}).", c.label)));
    }
    w.push_back(toggles(aa));
    w.push_back(toggles(tf));
    w.push_back(toggles(sp));
  }
  for (const char* t : kAntiAliasingNote) w.push_back(text(t));
  for (const char* t : kTextureFilteringNote) w.push_back(text(t));
  w.push_back(toggle(kGpuUploadsLabel));
  for (const char* t : kGpuUploadsNote) w.push_back(text(t));
  for (const char* t : kSpeakersNote) w.push_back(text(t));
  w.push_back(text(kVolumeSessionNote));
  w.push_back(toggle(kFollowSpeedLabel));
  w.push_back(text(kFollowSpeedNote));
  w.push_back(text(kFollowSpeedSessionNote));
  w.push_back(row({display::MenuPx(kVolumeSliderWidth, ImGui::GetFontSize()), text("Reset")}));
  w.push_back(text(fmt::format("Custom ({}) set in dead_or_alive_4.toml.", rex::cvar::Query<int32_t>("anisotropic_override"))));
  {
    ExtrasState unsaved;  // both restart warnings (UnsavedUnlocksWarning), whichever shows
    unsaved.waiting_for_save = true;
    w.push_back(text(UnsavedUnlocksWarning(unsaved)));
    unsaved.pending_wipe = true;
    w.push_back(text(UnsavedUnlocksWarning(unsaved)));
  }
  w.push_back(row({display::MenuPx(kLanguageComboWidth, ImGui::GetFontSize()), text(online_view::kLockedText)}));
  w.push_back(toggle(kSkipIntroLabel));
  w.push_back(toggle(kDiscordLabel));
  w.push_back(text(DiscordNote()));
  w.push_back(row({button("Change..."), text(online_view::kLockedText), button("Open folder")}));
  // Controls
  w.push_back(toggles(std::array<std::string, 4>{"Player 1", "Player 2", "Player 3", "Player 4"}));
  w.push_back(toggle("Vibration (Player 4)"));
  w.push_back(text(kNoControllerNote));
  w.push_back(text(kButtonNotesNote));
  for (const auto& note : kButtonNotes) w.push_back(table(text(note[1])));
  w.push_back(table(button(kPadListenText)));
  w.push_back(table(button(kKeyListenText)));
  w.push_back(button("Reset Player 4"));
  w.push_back(toggle(kKeyboardLabel));
  w.push_back(row({text("Keyboard is"), toggle("P1##kbd"), toggle("P2##kbd"), toggle("P3##kbd"), toggle("P4##kbd")}));
  w.push_back(button("Reset keyboard"));
  // Hotkeys (P1.C3): each row as drawn (its label column, its key button with today's key or the listen text, Clear),
  // Reset hotkeys, and the red status line's K1 refusal and K5 reset note for the widest label of either table.
  {
    const float label_w = HotkeyLabelWidth();  // the table's first column, as DrawHotkeysSection sets it
    const auto hotkey_row = [&](const std::string& key_text) {
      return label_w + row({button(key_text), button(kHotkeysClear)}) + st.CellPadding.x * 4 + 1.0f;
    };
    w.push_back(hotkey_row(kHotkeyListenText));
    for (size_t i = 0; i < hotkeys::kHotkeys.size(); ++i) {
      const std::string key = HotkeyKey(i);
      w.push_back(hotkey_row(key.empty() ? "(none)" : key));
    }
    w.push_back(button(kResetHotkeys));
    const hotkeys::Tables tables = CurrentTables();
    const hotkeys::RowRef widest = WidestLabelRow();
    const std::string label = widest.table == hotkeys::Table::kHotkeys ? hotkeys::kHotkeys[widest.row].label
                                                                       : kKeyRows[widest.row].label;
    w.push_back(text(hotkeys::MenuNeedsKeyText(label)));
    w.push_back(text(hotkeys::ResetNote(tables, {widest})));
  }
  // Photo
  for (const auto& f : photo::kFormats) w.push_back(toggle(f.label));
  w.push_back(text(kPhotoMonitorNote));
  w.push_back(row({button("Choose folder..."), button("Open folder"), button("Use default")}));
  w.push_back(toggle(kPhotoCopyLabel));
  w.push_back(text(kPhotoCopyNote));
  // Extras
  w.push_back(text(online_view::kLockedText));
  w.push_back(text(kLoadProfileNote));
  w.push_back(row({display::MenuPx(kExtrasButtonWidth, ImGui::GetFontSize()), text("Unlocked")}));
  w.push_back(text(kWipeQuestion));
  w.push_back(row({button("Yes, wipe unlocks"), button("Cancel")}));
  w.push_back(text("Waiting for the game to save..."));
  w.push_back(toggle("Vanilla DoA4 content only"));  // kVanillaNote beside it is wrapped: not measured
  w.push_back(row({text("Applies after a restart"), button("Restart now")}));
  for (const tweaks::Tweak& t : tweaks::AllTweaks()) w.push_back(toggle(t.label));
  for (const bool running : {false, true}) w.push_back(text(AlphaRestartNote(running)));  // the "Restart now" button: above
  for (const char* t : extras_copies::kRestartNote) w.push_back(text(t));  // under the extra-costume boxes
  w.push_back(button(extras_copies::kRestartButton));  // CalcTextSize hides the "##extrascopies" part
  w.push_back(toggle("Age:"));
  w.push_back(display::MenuPx(kBustAgeSliderWidth, ImGui::GetFontSize()));  // "##bust_age": its label draws no text
  for (const std::string& note : host_.suits_notes) w.push_back(text(note));
  // Online
  online_view::In in;
  if (host_.online.state) in = host_.online.state(false);
  w.push_back(OnlineTab::WidestRow(in, online_view::Describe(in),
                                   host_.extras ? UnsavedUnlocksWarning(*host_.extras) : nullptr));
  w.push_back(button(CloseLabel()));  // under every tab
  float widest = 0;
  for (float x : w) widest = std::max(widest, x);
  return widest;
}

// The Game tab's first part: display mode, Show FPS, render scale, anti-aliasing, texture filtering, performance.
void MenuDialog::DrawVideoSettings() {
  ImGui::SeparatorText("Display mode");
  DrawDisplayRows();

  bool show_fps = rex::cvar::Query<bool>("doa4_show_fps");
  if (ImGui::Checkbox((ShowFpsLabel() + "###show_fps").c_str(), &show_fps)) {
    if (SetPresentationSetting("doa4_show_fps", show_fps ? "true" : "false", false) && host_.online.shown_changed) {
      host_.online.shown_changed();
    }
  }

  bool show_hitboxes = rex::cvar::Query<bool>("doa4_show_hitboxes");
  ImGui::BeginDisabled(!host_.guest);
  if (ImGui::Checkbox("Show hitboxes / hurtboxes (F10)###show_hitboxes", &show_hitboxes)) {
    if (SetPresentationSetting("doa4_show_hitboxes", show_hitboxes ? "true" : "false", false) &&
        host_.set_hitboxes && host_.defer) {
      host_.defer([fn = host_.set_hitboxes, show_hitboxes] { fn(show_hitboxes); });
    }
  }
  ImGui::EndDisabled();
  ImGui::TextDisabled("Red = hitbox, yellow = hurtbox. Local only (never shown to other players online).");

  ImGui::SeparatorText("Render scale");
  int& saved_scale = *host_.saved_scale;
  for (int scale = 1; scale <= int(graphics::kRenderScales.size()); ++scale) {
    if (ImGui::RadioButton(graphics::kRenderScales[scale - 1], saved_scale == scale) &&
        saved_scale != scale) {
      // resolution_scale is read once at start-up: save it for the next start
      // without changing the running value.
      std::string error =
          SaveTomlKey(host_.config_path, "resolution_scale", std::to_string(scale));
      if (error.empty()) {
        saved_scale = scale;
        status_.clear();
      } else {
        status_ = "Could not save settings: " + error;
      }
    }
  }
  if (saved_scale != host_.running_scale) {
    ImGui::TextColored(kNoteColor, "Applies after a restart (running at x%d).",
                       host_.running_scale);
    ImGui::BeginDisabled(Locked(online_view::Control::kVideoRestart));
    if (ImGui::Button("Restart now")) {
      Restart(online_view::Control::kVideoRestart);
    }
    ImGui::EndDisabled();
    if (Locked(online_view::Control::kVideoRestart)) {
      ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
    }
    if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
      ImGui::TextColored(kErrorColor, "%s", warning);
    }
  }

  ImGui::SeparatorText("Frame rate");
  if (host_.saved_frame_rate) {
    int& saved_fps = *host_.saved_frame_rate;
    const int cur_idx = graphics::FrameRateIndex(saved_fps);
    ImGui::PushID("fps_cap");
    for (int i = 0; i < int(graphics::kFrameRates.size()); ++i) {
      if (ImGui::RadioButton(graphics::kFrameRates[i].label, cur_idx == i) && cur_idx != i) {
        std::string error = SaveTomlKey(host_.config_path, "unlocked_frame_rate", graphics::kFrameRates[i].value);
        if (error.empty()) {
          saved_fps = std::atoi(graphics::kFrameRates[i].value);
          status_.clear();
        } else {
          status_ = "Could not save settings: " + error;
        }
      }
    }
    ImGui::PopID();
    if (saved_fps != 60 && rex::cvar::Query<bool>("present_vsync")) {
      ImGui::TextColored(kNoteColor, "Turn VSync off above for 120+ FPS (active in offline fights).");
    } else if (saved_fps != 60) {
      ImGui::TextColored(kNoteColor, "Active in offline fights; auto-adapts to GPU headroom.");
    }
    if (saved_fps != host_.running_frame_rate) {
      ImGui::TextColored(kNoteColor, "Applies after a restart (running at %s).",
                         graphics::FrameRateShortName(host_.running_frame_rate));
      ImGui::BeginDisabled(Locked(online_view::Control::kVideoRestart));
      if (ImGui::Button("Restart now##fps")) {
        Restart(online_view::Control::kVideoRestart);
      }
      ImGui::EndDisabled();
      if (Locked(online_view::Control::kVideoRestart)) {
        ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
      }
      if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
        ImGui::TextColored(kErrorColor, "%s", warning);
      }
    }
  }

  ImGui::SeparatorText("Anti-aliasing");
  ImGui::PushID("aa");
  const int aa = graphics::AntiAliasingIndex(rex::cvar::Query<std::string>("swap_post_effect"));
  for (int i = 0; i < int(graphics::kAntiAliasing.size()); ++i) {
    if (i) ImGui::SameLine();
    if (ImGui::RadioButton(graphics::kAntiAliasing[i].label, aa == i) && aa != i &&
        SaveThenSet("swap_post_effect", graphics::kAntiAliasing[i].value, true) &&
        host_.set_post_effect) {
      host_.set_post_effect(i);
    }
  }
  ImGui::PopID();
  for (const char* line : kAntiAliasingNote) ImGui::TextDisabled("%s", line);

  ImGui::SeparatorText("Texture filtering");
  ImGui::PushID("aniso");
  const int32_t aniso = rex::cvar::Query<int32_t>("anisotropic_override");
  const int row = graphics::TextureFilteringIndex(aniso);
  for (int i = 0; i < int(graphics::kTextureFiltering.size()); ++i) {
    if (i) ImGui::SameLine();
    if (ImGui::RadioButton(graphics::kTextureFiltering[i].label, row == i) && row != i) {
      // Read by the SDK each time a texture is bound: no further call needed.
      SaveThenSet("anisotropic_override", graphics::kTextureFiltering[i].value, false);
    }
  }
  ImGui::PopID();
  if (row < 0) {
    ImGui::TextColored(kNoteColor, "Custom (%d) set in dead_or_alive_4.toml.", aniso);
  }
  for (const char* line : kTextureFilteringNote) ImGui::TextDisabled("%s", line);

  // gpu_upload_prefetch is read by the SDK at every swap: no further call needed. The hand-off carries the host's value to
  // the joiner, so in a session the box shows the value in effect and is locked (drawn disabled; no other menu code acts on
  // kGpuUploads). The SDK's F4 settings overlay and the DOA4_GX test switch can still set the cvar in a session.
  ImGui::SeparatorText("Performance");
  bool prefetch = rex::cvar::Query<bool>("gpu_upload_prefetch");
  const bool uploads_locked = Locked(online_view::Control::kGpuUploads);
  ImGui::BeginDisabled(uploads_locked);
  if (ImGui::Checkbox(kGpuUploadsLabel, &prefetch)) {
    SaveThenSet("gpu_upload_prefetch", prefetch ? "true" : "false", false);
  }
  ImGui::EndDisabled();
  if (uploads_locked) {
    ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
  }
  for (const char* line : kGpuUploadsNote) ImGui::TextDisabled("%s", line);
}

// The Game tab's speakers part: the Speakers choice (its own separator) and the Output device block.
void MenuDialog::DrawSpeakerSettings() {
  // Master volume (audio_volume, read by the audio driver for every chunk it plays): a drag is heard at
  // once and the value is written to the settings file when the drag ends. It changes only this PC's
  // output, so it stays usable in an online session; there it is set in memory only, like every other
  // setting near a session (the session restores the settings file at its end).
  ImGui::SeparatorText("Volume");
  ImGui::PushID("volume");
  int volume = rex::cvar::Query<int32_t>("audio_volume");
  ImGui::SetNextItemWidth(display::MenuPx(kVolumeSliderWidth, ImGui::GetFontSize()));
  if (ImGui::SliderInt("##volume", &volume, rex::apu::kVolumePercentMin, rex::apu::kVolumePercentMax,
                       "%d %%", ImGuiSliderFlags_AlwaysClamp)) {
    if (!rex::cvar::SetFlagByName("audio_volume", std::to_string(volume))) {
      status_ = fmt::format("Could not set audio_volume to {}.", volume);
    }
  }
  if (ImGui::IsItemDeactivatedAfterEdit() && !SessionLocked()) {
    std::string error = SaveTomlKey(host_.config_path, "audio_volume",
                                    std::to_string(rex::cvar::Query<int32_t>("audio_volume")));
    if (error.empty()) {
      status_.clear();
      REXLOG_INFO("[doa4][UI] audio_volume = {} saved", rex::cvar::Query<int32_t>("audio_volume"));
    } else {
      status_ = "Could not save settings: " + error;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Reset")) {
    SetPresentationSetting("audio_volume", std::to_string(rex::apu::kVolumePercentDefault), false);
  }
  ImGui::PopID();
  if (SessionLocked()) ImGui::TextColored(kNoteColor, "%s", kVolumeSessionNote);
  // The output speed follower (audio_follow_speed, read by the audio driver for every chunk it plays): this PC's own
  // output, so not locked in a session; near one it is set in memory only (SetPresentationSetting).
  bool follow_speed = rex::cvar::Query<bool>("audio_follow_speed");
  if (ImGui::Checkbox(kFollowSpeedLabel, &follow_speed)) {
    // Near a session SetPresentationSetting writes no saved line: this one records the flip (the session's own
    // "aspeed switch:" line has the value it started with).
    const bool locked = SessionLocked();
    if (SetPresentationSetting("audio_follow_speed", follow_speed ? "true" : "false", false)) {
      if (auto* audio = REX_INTERFACE(rex::netplay::IAudioTitleControl)) {
        audio->SetSpeedFollowEnabled(follow_speed);
      }
      if (locked) {
        REXLOG_INFO("[doa4][UI] audio_follow_speed = {} (this session only, not saved)", follow_speed);
      }
    }
  }
  ImGui::TextDisabled("%s", kFollowSpeedNote);
  if (SessionLocked()) ImGui::TextColored(kNoteColor, "%s", kFollowSpeedSessionNote);

  ImGui::SeparatorText("Speakers");
  if (!host_.saved_speakers) return;
  std::string& saved = *host_.saved_speakers;
  const int row = speakers::ChoiceIndex(saved);
  for (int i = 0; i < int(speakers::kChoices.size()); ++i) {
    if (i) ImGui::SameLine();
    if (ImGui::RadioButton(speakers::kChoices[i].label, row == i) && row != i) {
      // The audio driver reads audio_speakers once, when it opens: save it for
      // the next start without changing the running value.
      std::string error = SaveTomlKey(host_.config_path, "audio_speakers",
                                      TomlString(speakers::kChoices[i].value));
      if (error.empty()) {
        saved = speakers::kChoices[i].value;
        status_.clear();
      } else {
        status_ = "Could not save settings: " + error;
      }
    }
  }
  if (speakers::ChoiceIndex(saved) != speakers::ChoiceIndex(host_.running_speakers)) {
    ImGui::TextColored(kNoteColor, "Applies after a restart (running on %s).",
                       speakers::kChoices[speakers::ChoiceIndex(host_.running_speakers)].label);
    ImGui::BeginDisabled(Locked(online_view::Control::kAudioRestart));
    if (ImGui::Button("Restart now")) {
      Restart(online_view::Control::kAudioRestart);
    }
    ImGui::EndDisabled();
    if (Locked(online_view::Control::kAudioRestart)) {
      ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
    }
    if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
      ImGui::TextColored(kErrorColor, "%s", warning);
    }
  }
  for (const char* line : kSpeakersNote) ImGui::TextDisabled("%s", line);

  ImGui::SeparatorText("Output device");
  rex::netplay::AudioOutputInfo info{};
  if (auto* audio = REX_INTERFACE(rex::netplay::IAudioTitleControl)) {
    info = audio->GetOutputInfo();
  }
  ImGui::TextWrapped("%s", speakers::DescribeOutput(info.device_channels, info.stream_channels).c_str());
  if (info.stream_channels != 0) {
    ImGui::TextWrapped("The game is sending: %s.", info.stream_channels == 2 ? "stereo" : "5.1");
  }
  const std::string hint =
      speakers::Hint(info.device_channels, info.stream_channels, host_.running_speakers);
  if (!hint.empty()) ImGui::TextWrapped("%s", hint.c_str());
}

void MenuDialog::DrawControlsTab() {
  DrawPadSection();
  ImGui::Spacing();
  ImGui::SeparatorText("What the buttons do");
  if (ImGui::BeginTable("button_notes", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
    ImGui::TableSetupColumn("Button", ImGuiTableColumnFlags_WidthFixed, display::MenuPx(kTableFirstColumnWidth, ImGui::GetFontSize()));
    ImGui::TableSetupColumn("Action");
    for (const auto& note : kButtonNotes) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(note[0]);
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(note[1]);
    }
    ImGui::EndTable();
  }
  ImGui::TextDisabled("%s", kButtonNotesNote);
  ImGui::Spacing();
  DrawKeyboardSection();
  ImGui::Spacing();
  DrawHotkeysSection();
}

void MenuDialog::DrawPadSection() {
  ImGui::SeparatorText("Controller");
  for (int slot = 0; slot < 4; ++slot) {
    if (slot) ImGui::SameLine();
    std::string label = fmt::format("Player {}", slot + 1);
    if (ImGui::RadioButton(label.c_str(), slot_ == slot) && slot_ != slot) {
      slot_ = slot;
      pad_connected_ = false;
      if (listen_ == Listen::kPad) listen_ = Listen::kNone;
    }
  }
  // Issue #25: this slot's rumble on or off (SDK hid.pad_vibration_pN). Saved at once; turning it off
  // through IHidTitleControl immediately sends zero motor speeds to stop any active rumble on that slot.
  rex::netplay::IHidTitleControl* hid = HidControl();
  {
    const std::string_view cvar = kPadVibrationCvars[slot_];
    bool vibration = hid ? hid->GetSlotVibration(static_cast<uint32_t>(slot_)) : rex::cvar::Query<bool>(cvar);
    const std::string label = fmt::format("Vibration (Player {})", slot_ + 1);
    if (ImGui::Checkbox(label.c_str(), &vibration)) {
      if (hid) (void)hid->SetSlotVibration(static_cast<uint32_t>(slot_), vibration);
      SetAndSave(cvar, vibration ? "true" : "false", false);
    }
  }

  const rex::netplay::RawPadReading reading =
      hid ? hid->GetRawPadState(static_cast<uint32_t>(slot_)) : rex::netplay::RawPadReading{};
  if (reading.status != rex::netplay::RawPadStatus::kBusy) {  // busy: keep last frame's answer
    pad_connected_ = reading.status == rex::netplay::RawPadStatus::kOk;
    if (pad_connected_ && listen_ == Listen::kPad) {
      PollPadListen(reading.state);
    }
  }
  const bool connected = pad_connected_ && reading.status == rex::netplay::RawPadStatus::kOk;
  if (!pad_connected_) {
    ImGui::TextDisabled("%s", kNoControllerNote);
  }

  const PadRemap remap = CurrentRemap(slot_, hid);
  if (ImGui::BeginTable("pad", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
    ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthFixed, display::MenuPx(kTableFirstColumnWidth, ImGui::GetFontSize()));
    ImGui::TableSetupColumn("Driven by");
    for (size_t row = 0; row < rex::hid::kPadControlCount; ++row) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(kPadLabels[row]);
      ImGui::TableNextColumn();
      ImGui::PushID(static_cast<int>(row));
      const bool listening = listen_ == Listen::kPad && listen_row_ == row;
      const char* text = listening ? kPadListenText
                                   : kPadLabels[static_cast<size_t>(remap.source[row])];
      if (ImGui::Button(text, ImVec2(-FLT_MIN, 0.0f)) && !listening) {
        StartPadListen(row, connected ? &reading.state : nullptr);
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  std::string reset = fmt::format("Reset Player {}", slot_ + 1);
  if (ImGui::Button(reset.c_str())) {
    listen_ = Listen::kNone;
    if (hid) (void)hid->SetPadRemap(static_cast<uint32_t>(slot_), PadRemap{});
    SetAndSave(kPadRemapCvars[slot_], "", true);
  }
}

void MenuDialog::DrawKeyboardSection() {
  ImGui::SeparatorText("Keyboard");
  bool mnk_mode = rex::cvar::Query<bool>("mnk_mode");
  if (ImGui::Checkbox(kKeyboardLabel, &mnk_mode)) {
    SetAndSave("mnk_mode", mnk_mode ? "true" : "false", false);
  }
  rex::netplay::IHidTitleControl* hid = HidControl();
  const int32_t user =
      hid ? static_cast<int32_t>(hid->GetKeyboardUserIndex()) : rex::cvar::Query<int32_t>("mnk_user_index");
  ImGui::TextUnformatted("Keyboard is");
  for (int32_t slot = 0; slot < 4; ++slot) {
    ImGui::SameLine();
    std::string label = fmt::format("P{}##kbd", slot + 1);
    if (ImGui::RadioButton(label.c_str(), user == slot) && user != slot) {
      if (hid) (void)hid->SetKeyboardUserIndex(static_cast<uint32_t>(slot));
      SetAndSave("mnk_user_index", std::to_string(slot), false);
    }
  }

  if (ImGui::BeginTable("keys", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
    ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthFixed, display::MenuPx(kTableFirstColumnWidth, ImGui::GetFontSize()));
    ImGui::TableSetupColumn("Key");
    for (size_t row = 0; row < kKeyRows.size(); ++row) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(kKeyRows[row].label);
      ImGui::TableNextColumn();
      ImGui::PushID(static_cast<int>(100 + row));
      const bool listening = listen_ == Listen::kKey && listen_row_ == row;
      std::string key = QueryKeybind(kKeyRows[row].cvar);
      std::string text = listening ? kKeyListenText
                                   : (key.empty() ? "(none)" : key);
      // P1.C4: the pad's navigation skips the key buttons (a key is pressed on the keyboard); the mouse still clicks
      ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
      const bool clicked = ImGui::Button(text.c_str(), ImVec2(-FLT_MIN, 0.0f));
      ImGui::PopItemFlag();
      if (clicked && !listening) {
        listen_ = Listen::kKey;
        listen_row_ = row;
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (ImGui::Button("Reset keyboard")) {
    listen_ = Listen::kNone;
    // A hotkey holding a restored key gets (none), except the menu's: that Keyboard row gets (none) instead (K5).
    ApplyOutcome(hotkeys::ResetKeyboard(CurrentTables(), KeyboardDefaults()));
  }
}

void MenuDialog::DrawHotkeysSection() {
  ImGui::SeparatorText("Hotkeys");
  if (ImGui::BeginTable("hotkeys", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
    ImGui::TableSetupColumn("Hotkey", ImGuiTableColumnFlags_WidthFixed, HotkeyLabelWidth());
    ImGui::TableSetupColumn("Key");
    const ImGuiStyle& style = ImGui::GetStyle();
    const float clear_w = ImGui::CalcTextSize(kHotkeysClear).x + style.FramePadding.x * 2;
    for (size_t row = 0; row < hotkeys::kHotkeys.size(); ++row) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(hotkeys::kHotkeys[row].label);
      ImGui::TableNextColumn();
      ImGui::PushID(static_cast<int>(200 + row));
      const bool listening = listen_ == Listen::kHotkey && listen_row_ == row;
      const std::string key = HotkeyKey(row);
      const std::string text = listening ? kHotkeyListenText : (key.empty() ? "(none)" : key);
      // Every key button leaves room for Clear, so the column lines up (the menu row draws none: it cannot be cleared).
      const float key_w = std::max(1.0f, ImGui::GetContentRegionAvail().x - clear_w - style.ItemSpacing.x);
      ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);  // P1.C4, as the Keyboard table's; Clear stays reachable
      const bool clicked = ImGui::Button(text.c_str(), ImVec2(key_w, 0.0f));
      ImGui::PopItemFlag();
      if (clicked && !listening) {
        listen_ = Listen::kHotkey;
        listen_row_ = row;
      }
      if (row != hotkeys::kMenu) {
        ImGui::SameLine();
        if (ImGui::Button(kHotkeysClear)) {
          listen_ = Listen::kNone;
          ApplyOutcome(hotkeys::Assign(CurrentTables(), {hotkeys::Table::kHotkeys, row}, ""));
        }
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (ImGui::Button(kResetHotkeys)) {
    listen_ = Listen::kNone;
    // A Keyboard row holding a restored key gets (none) (K5).
    ApplyOutcome(hotkeys::ResetHotkeys(CurrentTables()));
  }
}

void MenuDialog::DrawExtrasTab() {
  // In an online session nothing here may touch the player's real save or the guest's tables (spec 6).
  const bool extras_locked = Locked(online_view::Control::kExtras);
  // Vanilla mode as this process latched it at start-up (doa4_vanilla.h); the box below changes the saved setting only.
  const bool vanilla_running = vanilla::Running();
  ImGui::SeparatorText("Extras");
  if (extras_locked) ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
  {
    bool saved = rex::cvar::Query<bool>("doa4_vanilla_only");
    ImGui::BeginDisabled(extras_locked);
    if (ImGui::Checkbox("Vanilla DoA4 content only", &saved)) {
      // The doa4_skip_intro writer: the cvar and the toml key, nothing else; it applies at the next start.
      if (SetPresentationSetting("doa4_vanilla_only", saved ? "true" : "false", false)) {
        REXLOG_INFO("[doa4][VANILLA] doa4_vanilla_only = {}: saved for the next start", saved);
      }
    }
    ImGui::EndDisabled();
    // What the box does, beside it (the user's words, 2026-11-23). Grey and wrapped: it follows the window's width and
    // is not measured by WidestRow, so it never widens the menu.
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", kVanillaNote);
    ImGui::PopStyleColor();
    // The same note and "Restart now" as the Alpha-152 box: while the saved setting differs from the running one.
    // On the line below the box (its own line, since the note above takes the rest of the box's line).
    if (rex::cvar::Query<bool>("doa4_vanilla_only") != vanilla_running) {
      ImGui::TextColored(kNoteColor, "Applies after a restart");
      ImGui::SameLine();
      ImGui::BeginDisabled(extras_locked);
      if (ImGui::Button("Restart now##vanilla")) {
        Restart(online_view::Control::kExtras);
      }
      ImGui::EndDisabled();
      if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
        ImGui::TextColored(kErrorColor, "%s", warning);
      }
    }
  }

  ImGui::SeparatorText("Unlocks");
  const std::optional<uint32_t> profile =
      host_.guest ? unlocks::FindProfile(*host_.guest) : std::nullopt;
  if (!profile) {
    ImGui::TextDisabled("%s", kLoadProfileNote);
  }
  for (const UnlockRow& row : kUnlockRows) {
    const bool done = profile && unlocks::IsUnlocked(*host_.guest, *profile, row.what);
    ImGui::BeginDisabled(!profile || done || extras_locked);
    if (ImGui::Button(row.label, ImVec2(display::MenuPx(kExtrasButtonWidth, ImGui::GetFontSize()), 0.0f)) &&
        !(host_.refuse && host_.refuse(std::string("unlock ") + row.label, &status_))) {
      std::string error;
      if (UnlockWithBackup(*host_.guest, *profile, row.what, host_.save_dir, host_.backup_root,
                           BackupStamp(), host_.extras, &error)) {
        status_.clear();
        REXLOG_INFO("[doa4][EXTRAS] {}: {}", row.label, host_.extras->last_change);
      } else {
        status_ = error;
        REXLOG_ERROR("[doa4][EXTRAS] {}: {}", row.label, error);
      }
    }
    ImGui::EndDisabled();
    if (done) {
      ImGui::SameLine();
      ImGui::TextColored(kDoneColor, "Unlocked");
    }
    if (row.what == unlocks::Unlock::kStages) {
      ImGui::Indent();
      ImGui::TextWrapped(
          "Also unlocks characters, costumes and voices, and records one Story clear for each "
          "Story character (shown in Records).");
      ImGui::Unindent();
    }
  }

  DrawWipeUnlocks(profile, extras_locked);

  ExtrasState& state = *host_.extras;
  if (!state.last_change.empty()) {
    ImGui::Spacing();
    ImGui::TextWrapped("%s", state.last_change.c_str());
  }
  if (state.waiting_for_save) {
    ImGui::TextColored(kNoteColor, "Waiting for the game to save...");
    ImGui::TextWrapped(
        "Change any Options setting, or finish a mode, to save now. Re-enter character or "
        "stage select to see the change.");
  } else if (state.saved) {
    ImGui::TextColored(kDoneColor, "Saved.");
  }
  if (!state.backup.empty()) {
    ImGui::TextWrapped("Backup of your save from before the first unlock: %s",
                       Utf8(state.backup).c_str());
  } else if (!state.backup_note.empty()) {
    ImGui::TextWrapped("%s", state.backup_note.c_str());
  }
  if (!state.wipe_backup.empty()) {
    ImGui::TextWrapped("Backup of your save from just before the wipe: %s", Utf8(state.wipe_backup).c_str());
  }

  ImGui::SeparatorText("Game tweaks");
  const bool rpo_room_locked = host_.rpo_in_room && host_.rpo_in_room();
  for (const size_t i : tweaks::kMenuOrder) {
    const tweaks::Tweak& tweak = tweaks::AllTweaks()[i];
    if (i == tweaks::kHelenaOpera) {
      ImGui::SeparatorText("Extra costumes");
      ImGui::TextWrapped(
          "Added after each character's own costumes. Turning one on also unlocks that character's other costumes. "
          "Re-enter character select to see the change.");
      if (rpo_room_locked) {
        ImGui::TextColored(kNoteColor, "Leave the DOA ONLINE room to change extra costumes.");
      }
    }
    bool on = rex::cvar::Query<bool>(tweak.cvar);
    // A live tweak is applied to guest memory; an at-load-only one (Alpha-152) is only saved, for the next start.
    const bool rpo_costume_locked = !tweak.additions.empty() && rpo_room_locked;
    ImGui::BeginDisabled((!tweak.at_load_only && !host_.guest) || extras_locked || rpo_costume_locked);
    if (ImGui::Checkbox(tweak.label, &on)) {
      SetTweak(i, on);
    }
    ImGui::EndDisabled();
    // The game copies her select cell once at boot: the box changes the saved setting, the running game keeps its own.
    // The running state is asked now, not when the menu was built (before the load it is not known: no note).
    const tweaks::RestartNote note =
        i == tweaks::kAlpha152
            ? tweaks::RestartNoteFor(rex::cvar::Query<bool>(tweak.cvar),
                                     host_.running_alpha152 ? host_.running_alpha152() : std::nullopt)
            : tweaks::RestartNote::kNone;
    if (note != tweaks::RestartNote::kNone) {
      ImGui::TextColored(kNoteColor, "%s", AlphaRestartNote(note == tweaks::RestartNote::kRunningWith));
      ImGui::BeginDisabled(extras_locked);
      if (ImGui::Button("Restart now##alpha152")) {
        Restart(online_view::Control::kExtras);
      }
      ImGui::EndDisabled();
      if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
        ImGui::TextColored(kErrorColor, "%s", warning);
      }
    }
  }
  // Directly under the extra-costume boxes (the loop's last rows): the restart note, always shown, and "Restart now"
  // while a box is on now that was off at start (its reflection and shadow copies are built only at start-up,
  // doa4_extras_copies.h). Both values are asked each draw: this menu may be built before the load.
  for (const char* line : extras_copies::kRestartNote) ImGui::TextDisabled("%s", line);
  {
    const int at_start = host_.extras_copies_at_start ? host_.extras_copies_at_start() : -1;
    const bool opera_now = rex::cvar::Query<bool>(tweaks::AllTweaks()[tweaks::kHelenaOpera].cvar);
    const bool kimonos_now = rex::cvar::Query<bool>(tweaks::AllTweaks()[tweaks::kKokoroKimonos].cvar);
    const bool christie_now = rex::cvar::Query<bool>(tweaks::AllTweaks()[tweaks::kChristieCostume].cvar);
    if (extras_copies::ShowRestartButton(at_start, opera_now, kimonos_now, christie_now)) {
      ImGui::BeginDisabled(extras_locked);
      if (ImGui::Button(extras_copies::kRestartButton)) {
        Restart(online_view::Control::kExtras);
      }
      ImGui::EndDisabled();
      if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
        ImGui::TextColored(kErrorColor, "%s", warning);
      }
    }
  }

  ImGui::SeparatorText("Physics");
  // The "Age:" box on its own line, the slider below it. Box off: retail DOA4 for every costume, the slider greyed.
  // Shown (display only; the hook latches its own): in a session (online, or a replay) the session's box and age
  // (np::SessionBust), offline this PC's saved ones through this line's rule. Locked in a session like the rest of the
  // tab (its lock note above covers it), and whenever the session's values are shown, so they are never saved here.
  if (!session_bust_) session_bust_.emplace(np::SessionBust());  // engaged even when SessionBust has nothing
  const bool session_shown = session_bust_->has_value();
  suits::bust::AgeSetting s =
      session_shown ? **session_bust_
                    : suits::bust::LineSetting(rex::cvar::Query<int32_t>("doa4_bust_age"),
                                               rex::cvar::Query<bool>("doa4_bust_age_on"));
  ImGui::BeginDisabled(extras_locked || session_shown);
  if (ImGui::Checkbox("Age:", &s.on)) SaveBustSetting(s);
  ImGui::BeginDisabled(!s.on);
  ImGui::SetNextItemWidth(display::MenuPx(kBustAgeSliderWidth, ImGui::GetFontSize()));
  if (ImGui::SliderInt("##bust_age", &s.age, 1, 99, "%d", ImGuiSliderFlags_AlwaysClamp)) {
    SetBustSetting(s);  // live while dragging; the toml is saved once, on release
  }
  if (ImGui::IsItemDeactivatedAfterEdit()) SaveBustSetting(s);
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  // After EndDisabled, so the tooltip is drawn at full strength (EndDisabled keeps the last item, the slider).
  ImGui::SetItemTooltip("Breast movement. 18 is the default amount of physics in retail DOA4.");

  ImGui::SeparatorText("DOAX2 swimsuits");
  ImGui::TextWrapped("%s", host_.suits_summary.empty() ? "DOAX2 swimsuits: none imported" : host_.suits_summary.c_str());
  for (const std::string& note : host_.suits_notes) ImGui::TextColored(kErrorColor, "%s", note.c_str());
  ImGui::TextWrapped("Imported suits come after each character's own and extra costumes.");
  DrawSuitsImport();
  DrawDoa2uImport();
}

// The import (Plan 3, Task 6): choose, import with progress and cancel, the result, and "Restart now" after one that
// changed the folder. The flow is the app's (it keeps running with the menu closed); this only draws it.
void MenuDialog::DrawSuitsImport() {
  if (!host_.suits_import) return;
  suits_import::Flow& flow = *host_.suits_import;
  const MenuHost::SuitsImportInfo info = host_.suits_import_info ? host_.suits_import_info() : MenuHost::SuitsImportInfo{};
  if (!info.note.empty() && !flow.restart_needed()) {
    ImGui::TextColored(kNoteColor, "%s", info.note.c_str());
  }
  suits_import::DrawHooks hooks;
  hooks.defer = GuardedDefer();
  hooks.start_game = [] {};
  hooks.restart = [this] { Restart(online_view::Control::kUpdateRestart); };  // the session lock applies as for the update's
  hooks.start_import = [this] { StartSuitsImport(); };
  hooks.import_label = info.loaded ? "Import again..." : "Import DOAX2 swimsuits...";
  std::string why;
  const bool choosing = flow.stage() == suits_import::Stage::kChoose;
  const bool enabled = SuitsImportEnabled(&why);
  ImGui::BeginDisabled(choosing && !enabled);
  suits_import::DrawSuitImport(flow, hooks);
  ImGui::EndDisabled();
  if (choosing && !enabled && !why.empty()) ImGui::TextDisabled("%s", why.c_str());
}

// The DOA2U one-pick import (one-pick plan Task 5b), after the X2 section: the app's one flow (it keeps running with the
// menu closed, and the start-up screens share it); this only draws it.
void MenuDialog::DrawDoa2uImport() {
  if (!host_.doa2u_import) return;
  doa2u_import::Flow& flow = *host_.doa2u_import;
  const MenuHost::Doa2uImportInfo info = host_.doa2u_import_info ? host_.doa2u_import_info() : MenuHost::Doa2uImportInfo{};
  doa2u_import::DrawHooks hooks;
  hooks.defer = GuardedDefer();
  hooks.start_import = [this] { StartDoa2uImport(); };
  hooks.import_label = "Import DOA2U costumes...";
  hooks.restart = [this] { Restart(online_view::Control::kUpdateRestart); };  // the session lock applies as for the update's
  hooks.enabled = Doa2uImportEnabled(&hooks.disabled_text);
  if (!info.swap_problem.empty()) hooks.notes.push_back(info.swap_problem);
  // A ready import in this process supersedes the older-importer note (it replaces what that note is about).
  const bool ready = flow.stage() == doa2u_import::Stage::kResult && flow.result() &&
                     flow.result()->outcome == doa2u_import::Outcome::kReady;
  if (!info.reimport_note.empty() && !ready) hooks.notes.push_back(info.reimport_note);
  ImGui::Spacing();
  doa2u_import::DrawDoa2uImport(flow, hooks);
}

// online_view keeps its own copy of the vanilla text (it does not include doa4_vanilla.h): the two must agree.
static_assert(std::string_view(online_view::kDoa2uVanillaText) == std::string_view(vanilla::kOffText));

bool MenuDialog::Doa2uImportEnabled(std::string* why) const {
  online_view::Doa2uImportGate gate;
  gate.flow = host_.doa2u_import != nullptr;
  gate.windows = doa2u_import::kWindows;
  gate.busy = gate.flow && host_.doa2u_import->busy();
  gate.vanilla = vanilla::Running();
  gate.session_locked = Locked(online_view::Control::kExtras);
  std::optional<online_view::In> in;
  if (host_.online.state) in = host_.online.state(false);
  gate.online = in ? &*in : nullptr;
  gate.lobby = host_.doa2u_lobby;
  const std::string reason = online_view::Doa2uImportDisabledWhy(gate);
  if (why) *why = reason;
  return reason.empty();
}

void MenuDialog::StartDoa2uImport() {
  if (!host_.doa2u_import) return;
  std::string why;
  if (!Doa2uImportEnabled(&why)) {
    REXLOG_INFO("[doa4][DOA2U-IMPORT] import: start refused: {}", why);
    return;
  }
  const MenuHost::Doa2uImportInfo info = host_.doa2u_import_info ? host_.doa2u_import_info() : MenuHost::Doa2uImportInfo{};
  if (info.game_root.empty() || info.user_data.empty()) {
    REXLOG_INFO("[doa4][DOA2U-IMPORT] import: start refused: the game files or the user data folder is not known yet");
    return;
  }
  REXLOG_INFO("[doa4][DOA2U-IMPORT] import: game files {}, user data {}", Utf8(info.game_root), Utf8(info.user_data));
  host_.doa2u_import->Start(info.game_root, info.user_data, info.exe_folder);
}

void MenuDialog::DrawWipeUnlocks(const std::optional<uint32_t>& profile, bool locked) {
  ImGui::Spacing();
  ImGui::BeginDisabled(!profile || locked);
  if (!wipe_armed_) {
    if (ImGui::Button("Wipe unlocks...", ImVec2(display::MenuPx(kExtrasButtonWidth, ImGui::GetFontSize()), 0.0f))) wipe_armed_ = true;
  } else {
    ImGui::TextColored(kErrorColor, "%s", kWipeQuestion);
    ImGui::TextWrapped(
        "Characters, costumes, voices, stages and Story clears go back to a new save's, including ones you earned, and "
        "the extra costumes turn off. A backup is made first. Album, settings and other records stay.");
    if (ImGui::Button("Yes, wipe unlocks") && profile) {
      wipe_armed_ = false;
      WipeNow(*profile);
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) wipe_armed_ = false;
  }
  ImGui::EndDisabled();
}

void MenuDialog::WipeNow(uint32_t profile) {
  if (host_.refuse && host_.refuse("wipe unlocks", &status_)) return;
  // First: while a costume box is on its character is held unlocked at her maximum, which would undo the wipe for her.
  // A box that cannot go off (the settings file cannot be written) stops the wipe, with SetTweak's reason showing.
  for (const size_t i : {tweaks::kHelenaOpera, tweaks::kKokoroKimonos, tweaks::kChristieCostume}) {
    if (rex::cvar::Query<bool>(tweaks::AllTweaks()[i].cvar) && !SetTweak(i, false)) {
      REXLOG_ERROR("[doa4][EXTRAS] wipe unlocks: not done, {} stays on: {}", tweaks::AllTweaks()[i].cvar, status_);
      return;
    }
  }
  std::string error;
  if (!WipeWithBackup(*host_.guest, profile, host_.save_dir, host_.backup_root, BackupStamp(), host_.extras, &error)) {
    status_ = error;
    REXLOG_ERROR("[doa4][EXTRAS] wipe unlocks: {}", error);
    return;
  }
  status_.clear();
  REXLOG_INFO("[doa4][EXTRAS] wipe unlocks: {}", host_.extras->last_change);
}

void MenuDialog::TestAction(std::string_view action) {
  REXLOG_INFO("[doa4][EXTRAS] test action: {}", action);
  if (action == "wipe") {
    if (const std::optional<uint32_t> profile = host_.guest ? unlocks::FindProfile(*host_.guest) : std::nullopt) {
      WipeNow(*profile);
    }
  } else if (action == "restart") {
    Restart(online_view::Control::kUpdateRestart);
  } else if (action == "suits_import") {
    // What a click does: the source is set through the flow's pick effects (the app's return DOA4_SUITS_IMPORT_TEST without a
    // dialog), then the button's own work. Refused exactly when the button is disabled.
    const char* env = np::TestSwitch("DOA4_SUITS_IMPORT_TEST");  // starts an import that changes doax2_suits: guarded like the other test switches
    std::string why;
    if (!env || !env[0]) {
      REXLOG_INFO("[doa4][SUITS] test action suits_import: refused: DOA4_SUITS_IMPORT_TEST is not set");
    } else if (!host_.suits_import) {
      REXLOG_INFO("[doa4][SUITS] test action suits_import: refused: no import section");
    } else if (!SuitsImportEnabled(&why)) {
      REXLOG_INFO("[doa4][SUITS] test action suits_import: refused: {}", why);
    } else if (host_.suits_import->stage() != suits_import::Stage::kChoose) {
      REXLOG_INFO("[doa4][SUITS] test action suits_import: refused: the import screen is not at the choose step");
    } else {
      std::error_code ec;
      const bool folder = std::filesystem::is_directory(std::filesystem::path(env), ec);
      REXLOG_INFO("[doa4][SUITS] test action suits_import: source ({})", folder ? "folder" : "image");
      if (folder) {
        host_.suits_import->ChooseFolder();
      } else {
        host_.suits_import->ChooseImage();
      }
      StartSuitsImport();
    }
  } else if (action.rfind("language ", 0) == 0 && action.size() == 10 && action[9] >= '0' && action[9] <= '9') {
    PickLanguage(uint8_t(action[9] - '0'));  // as a pick in the dropdown: "language 2"
  } else if (action == "skip_intro 0" || action == "skip_intro 1") {
    SetSkipIntro(action.back() == '1');  // as a click on the Game tab's box
  } else if (action.rfind("tweak", 0) == 0 && action.size() == 8 && host_.guest) {  // tweak<index><0|1>, as "tweak 21"
    const size_t index = size_t(action[6] - '0');
    if (index < tweaks::AllTweaks().size()) SetTweak(index, action[7] == '1');
  }
}

void MenuDialog::DrawOnlineTab() {
  online_view::In in;
  online_view::View view;
  if (host_.online.state) {
    in = host_.online.state(true);
    view = online_view::Describe(in);
  }
  // Read release notes: after this frame, with the menu closed first, as Open session logs below (a window in front
  // stalls the UI-thread repaint). An empty url (a repo name that fails the check) leaves the button disabled; enabled
  // or not otherwise is the view's call (view.release_notes_enabled), not re-checked here.
  const std::string url = online_view::ReleasesPageUrl(DOA4_RELEASE_REPO);
  std::function<void()> open_notes;
  if (!url.empty()) {
    open_notes = [this, url] {
      REXLOG_INFO("[doa4][menu] Read release notes: {}", url);
      host_.defer([close = host_.close_menu, url] {
        if (close) close();
        photo::OpenUrl(url);
      });
    };
  }
  online_tab_.Draw(
      host_.online, in, view,
      [this](std::string_view name, std::string_view value, bool quote) { return SaveThenSet(name, value, quote); },
      [this] {
        // After this frame, with the menu closed first (Explorer in front stalls the UI-thread repaint).
        host_.defer([close = host_.close_menu, dir = host_.user_data / "netplay" / "sessions"] {
          if (close) close();
          std::error_code ec;
          std::filesystem::create_directories(dir, ec);
          photo::OpenInExplorer(dir);
        });
      },
      open_notes, [this] { Restart(online_view::Control::kUpdateRestart); }, UnsavedUnlocksWarning(*host_.extras));
}

// The Language dropdown: the game's text language. The selected row is the saved choice when it is a text id, else what the
// game is showing now (a never-saved game shows its actual language).
void MenuDialog::DrawLanguageSettings() {
  const std::optional<uint8_t> saved = language::ValidText(rex::cvar::Query<int32_t>("doa4_language"));
  std::optional<uint8_t> shown = saved;
  if (!shown && host_.guest) shown = language::ValidText(language::Read(*host_.guest).text);
  const char* preview = "";
  for (const language::Choice& choice : language::kTextChoices) {
    if (shown && choice.id == *shown) preview = choice.label;
  }
  const bool locked = Locked(online_view::Control::kLanguage);
  ImGui::BeginDisabled(locked);
  ImGui::SetNextItemWidth(display::MenuPx(kLanguageComboWidth, ImGui::GetFontSize()));
  if (ImGui::BeginCombo("##language", preview)) {
    for (const language::Choice& choice : language::kTextChoices) {
      const bool selected = shown && choice.id == *shown;
      if (ImGui::Selectable(choice.label, selected) && !selected) PickLanguage(uint8_t(choice.id));
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  if (locked) {
    ImGui::SameLine();
    ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
  }
}

// A pick in the dropdown (and the test action's): refused exactly when the dropdown is disabled; saves the choice, then asks the
// game thread to apply the text (language::RequestLiveText).
void MenuDialog::PickLanguage(uint8_t id) {
  if (online_view::Refuse(online_view::Control::kLanguage, SessionLocked(), "change language", &status_,
                          [](const std::string& line) { REXLOG_INFO("{}", line); })) {
    return;
  }
  if (!language::ValidText(id)) return;
  if (SaveThenSet("doa4_language", std::to_string(id), false)) language::RequestLiveText(id);
}

// Not locked in a session: a session skips every movie on both PCs whatever the box says (doa4_intro_skip.h).
void MenuDialog::DrawIntroSettings() {
  bool skip = rex::cvar::Query<bool>("doa4_skip_intro");
  if (ImGui::Checkbox(kSkipIntroLabel, &skip)) SetSkipIntro(skip);
  ImGui::TextDisabled("%s", kSkipIntroNote);
}

// The Discord status (doa4_discord.h): host-only, so not locked in a session; near one it is set in memory only, as the
// other presentation settings are (SetPresentationSetting).
void MenuDialog::DrawDiscordSettings() {
  bool on = rex::cvar::Query<bool>("doa4_discord_status");
  ImGui::BeginDisabled(!discord::Available());  // review2 M2: a build without the application id has no worker
  if (ImGui::Checkbox(kDiscordLabel, &on) && SetPresentationSetting("doa4_discord_status", on ? "true" : "false", false)) {
    discord::SetEnabled(on);
  }
  ImGui::EndDisabled();
  ImGui::TextDisabled("%s", DiscordNote());
}

void MenuDialog::SetSkipIntro(bool on) {
  SetPresentationSetting("doa4_skip_intro", on ? "true" : "false", false);
}

// R60. Near a session nothing is written to the config (the session restores it at its end): only in memory, as F7 does.
// Hotkeys Task 4: through the app's version (host_.set_presentation, the same rule, shared with the fullscreen hotkey); a
// failure's text goes to status_, a save clears it as SaveThenSet does. The menu's own version only without the host's.
bool MenuDialog::SetPresentationSetting(std::string_view name, std::string_view value, bool quote) {
  if (host_.set_presentation) {
    const bool locked = SessionLocked();
    std::string error = host_.set_presentation(name, value, quote);
    if (!error.empty()) {
      status_ = std::move(error);
      return false;
    }
    if (!locked) status_.clear();
    return true;
  }
  if (!SessionLocked()) return SaveThenSet(name, value, quote);
  if (rex::cvar::SetFlagByName(name, value)) return true;
  status_ = fmt::format("Could not set {} to {}.", name, value);
  return false;
}

// The display rows of the Game tab. None is locked in a session (presentation only). Every window/settings change
// goes through host_.set_screen_mode or host_.defer (UI thread, after the frame).
void MenuDialog::DrawDisplayRows() {
  rex::ui::IUISystem* ui_sys = ui();
  enum Mode { kWindowed, kBorderless, kExclusive };
  const bool fullscreen =
      ui_sys ? ui_sys->GetSettings().fullscreen.Get() : rex::cvar::Query<bool>("fullscreen");
  const bool exclusive_wish =
      ui_sys ? ui_sys->GetSettings().fullscreen_exclusive.Get() : rex::cvar::Query<bool>("fullscreen_exclusive");
  const bool exclusive_active = fullscreen && exclusive_wish;
  const Mode mode = !fullscreen ? kWindowed : exclusive_active ? kExclusive : kBorderless;

  ImGui::PushID("display_mode");
  // Hotkeys Task 4: a pick only on a frame where a radio was clicked (HK21: never the live mode as a pick, so drawing the
  // tab never clears a lost exclusive wish); the change rule is display::StepScreenMode's, which the fullscreen hotkey
  // shares (a click on Borderless while the wish is still exclusive, entry refused or lost, also clears the wish).
  std::optional<display::ScreenMode> pick;
  if (ImGui::RadioButton(kDisplayModes[0], mode == kWindowed)) pick = display::ScreenMode::kWindowed;
  if (ImGui::RadioButton(kDisplayModes[1], mode == kBorderless)) pick = display::ScreenMode::kBorderless;
#if defined(_WIN32)
  if (ImGui::RadioButton(kDisplayModes[2], mode == kExclusive)) pick = display::ScreenMode::kExclusive;  // Windows only
#endif
  const bool change =
      pick && display::StepScreenMode(pick, fullscreen, exclusive_wish, exclusive_active,
                                      rex::cvar::Query<std::string>("doa4_fullscreen_last"),
                                      kExclusiveFullscreenSupported)
                  .change;
  if (change && host_.set_screen_mode) {
    // The app's function (HK20: only for a change): the window calls, deferred, and the three saves. A failure's text to
    // status_; saved ones clear it, as SaveThenSet did for each save.
    const bool locked = SessionLocked();
    std::string error = host_.set_screen_mode(pick);
    if (!error.empty()) {
      status_ = std::move(error);
    } else if (!locked) {
      status_.clear();
    }
  } else if (change) {
    // Without the host's function (kept for safety): apply through UISettings / presentation settings.
    const bool fs = *pick != display::ScreenMode::kWindowed;
    const bool exclusive = *pick == display::ScreenMode::kExclusive;
    SetPresentationSetting("fullscreen_exclusive", exclusive ? "true" : "false", false);
    SetPresentationSetting("fullscreen", fs ? "true" : "false", false);
  }
  ImGui::TextDisabled("%s", kDisplayModeNote);
  ImGui::PopID();

  ImGui::PushID("vsync");
  bool vsync = rex::cvar::Query<bool>("present_vsync");
  if (ImGui::Checkbox("VSync", &vsync)) SetPresentationSetting("present_vsync", vsync ? "true" : "false", false);
  ImGui::TextDisabled("%s", kVsyncNote);
  ImGui::PopID();

  ImGui::PushID("output_size");
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(kOutputSizeLabel);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(display::MenuPx(kOutputSizeComboWidth, ImGui::GetFontSize()));
  if (mode == kBorderless) {
    ImGui::BeginDisabled();
    if (ImGui::BeginCombo("##size", "Desktop size")) ImGui::EndCombo();
    ImGui::EndDisabled();
  } else {
    display::OutputSizeList list;
    if (mode == kWindowed) {
      // The window's live client size is the current size; the saved one only before the window has a size.
      uint32_t w = 0, h = 0;
#if defined(_WIN32)
      if (ui_sys) {
        if (auto nw = ui_sys->GetNativeWindow();
            nw && nw->type == rex::NativeWindow::Type::kWin32 && nw->window) {
          RECT rc{};
          if (GetClientRect(static_cast<HWND>(nw->window), &rc)) {
            w = static_cast<uint32_t>(std::max<LONG>(0, rc.right - rc.left));
            h = static_cast<uint32_t>(std::max<LONG>(0, rc.bottom - rc.top));
          }
        }
      }
#endif
      if ((!w || !h) && ui_sys) {
        w = static_cast<uint32_t>(std::max<int32_t>(0, ui_sys->GetSettings().window_width.Get()));
        h = static_cast<uint32_t>(std::max<int32_t>(0, ui_sys->GetSettings().window_height.Get()));
      }
      if (!w || !h) {
        unsigned sw = 0, sh = 0;
        const std::string saved = rex::cvar::Query<std::string>("window_client_size");
        if (std::sscanf(saved.c_str(), "%ux%u", &sw, &sh) == 2) w = sw, h = sh;
      }
      list = display::WindowedSizeList(ListWindowedSizes(ui_sys), w, h);
    } else {
      list = display::ExclusiveSizeList(ExclusiveModes().modes,
                                        rex::cvar::Query<std::string>("fullscreen_exclusive_mode"));
    }
    const char* preview = list.selected >= 0 ? list.entries[size_t(list.selected)].label.c_str() : "";
    if (ImGui::BeginCombo("##size", preview)) {
      for (size_t i = 0; i < list.entries.size(); ++i) {
        const display::OutputSizeEntry& e = list.entries[i];
        ImGui::PushID(int(i));
        if (ImGui::Selectable(e.label.c_str(), int(i) == list.selected) && int(i) != list.selected) {
          if (mode == kWindowed) {
            SetPresentationSetting("window_client_size", e.value, true);
            const uint32_t w = e.width, h = e.height;
            host_.defer([ui_sys, w, h] {
              if (ui_sys) {
                (void)ui_sys->GetSettings().window_width.Set(static_cast<int32_t>(w));
                (void)ui_sys->GetSettings().window_height.Set(static_cast<int32_t>(h));
              }
            });
          } else {
            SetPresentationSetting("fullscreen_exclusive_mode", e.value, true);
            const uint32_t w = e.width, h = e.height;
            host_.defer([ui_sys, w, h] {
              if (ui_sys) {
                (void)ui_sys->GetSettings().window_width.Set(static_cast<int32_t>(w));
                (void)ui_sys->GetSettings().window_height.Set(static_cast<int32_t>(h));
              }
            });
          }
        }
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
  }
  ImGui::TextDisabled("%s", kOutputSizeNote);
  ImGui::PopID();
}

// The monitor's exclusive modes (Task 10 review I1). Enumerated via Win32 EnumDisplaySettingsW from host_.defer
// (never inside the draw), at most once per opening while exclusive is off.
void MenuDialog::EnsureExclusiveModes() {
#if defined(_WIN32)
  const bool first_frame = exclusive_modes_first_frame_;
  exclusive_modes_first_frame_ = false;
  if (!ui()) return;
  const bool exclusive_active =
      ui()->GetSettings().fullscreen.Get() && ui()->GetSettings().fullscreen_exclusive.Get();
  const display::ExclusiveModesCache& cache = ExclusiveModes();
  if (display::ExclusiveModesStep(first_frame, exclusive_modes_attempted_, cache.built, cache.from_active,
                                  exclusive_active) != display::ModesStep::kBuild) {
    return;
  }
  exclusive_modes_attempted_ = true;
  GuardedDefer()([this] {
    const wchar_t* device_name = nullptr;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (ui()) {
      if (auto nw = ui()->GetNativeWindow();
          nw && nw->type == rex::NativeWindow::Type::kWin32 && nw->window) {
        HMONITOR mon = MonitorFromWindow(static_cast<HWND>(nw->window), MONITOR_DEFAULTTONEAREST);
        if (mon && GetMonitorInfoW(mon, &mi)) {
          device_name = mi.szDevice;
        }
      }
    }
    DEVMODEW cur{};
    cur.dmSize = sizeof(cur);
    std::string desktop_text;
    if (EnumDisplaySettingsW(device_name, ENUM_CURRENT_SETTINGS, &cur)) {
      desktop_text = fmt::format("{}x{}@{}", cur.dmPelsWidth, cur.dmPelsHeight, cur.dmDisplayFrequency);
    }
    std::vector<display::ExclusiveMode> modes;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(device_name, i, &dm); ++i) {
      if (dm.dmBitsPerPel < 32 || dm.dmPelsWidth < 640 || dm.dmPelsHeight < 480) continue;
      const std::string text = fmt::format("{}x{}@{}", dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency);
      const bool dup = std::any_of(modes.begin(), modes.end(),
                                   [&](const display::ExclusiveMode& m) { return m.text == text; });
      if (!dup) {
        modes.push_back({dm.dmPelsWidth, dm.dmPelsHeight, static_cast<double>(dm.dmDisplayFrequency), text});
      }
    }
    if (modes.empty()) return;
    std::sort(modes.begin(), modes.end(), [](const display::ExclusiveMode& a, const display::ExclusiveMode& b) {
      if (a.width != b.width) return a.width > b.width;
      if (a.height != b.height) return a.height > b.height;
      return a.hz > b.hz;
    });
    const bool active_now =
        ui() && ui()->GetSettings().fullscreen.Get() && ui()->GetSettings().fullscreen_exclusive.Get();
    display::ExclusiveModesCache& c = ExclusiveModes();
    if (active_now && c.built) return;  // exclusive came on before this ran: keep the list made with it off
    c.modes = std::move(modes);
    if (active_now && !desktop_text.empty()) display::DropModeText(c.modes, desktop_text);
    c.built = true;
    c.from_active = active_now;
  });
#endif
}

void MenuDialog::DrawGameTab() {
  // Each section has its own ID scope: the video and speakers parts both have a "Restart now" button, and both show when a
  // render scale and a speakers choice are pending (ImGui's ID-conflict highlight). Wrapping at the call keeps every return
  // path of a section balanced.
  ImGui::PushID("video");
  DrawVideoSettings();
  ImGui::PopID();
  ImGui::Spacing();
  ImGui::PushID("speakers");
  DrawSpeakerSettings();
  ImGui::PopID();
  ImGui::SeparatorText("Language");
  ImGui::PushID("language");
  DrawLanguageSettings();
  ImGui::PopID();
  ImGui::SeparatorText("Start-up");
  ImGui::PushID("intro");
  DrawIntroSettings();
  ImGui::PopID();
  ImGui::SeparatorText("Discord");
  ImGui::PushID("discord");
  DrawDiscordSettings();
  ImGui::PopID();
  const gamefiles::GameTab tab = gamefiles::DescribeGameTab(
      host_.game_files, host_.game_files_from_command_line,
      PathFromUtf8(rex::cvar::Query<std::string>("doa4_game_files")));
  ImGui::SeparatorText("Game files");
  ImGui::TextWrapped("%s", Utf8(tab.now).c_str());
  if (!tab.note.empty()) ImGui::TextWrapped("%s", tab.note.c_str());
  const bool change_locked = Locked(online_view::Control::kGameChange);
  ImGui::BeginDisabled(!tab.can_change || !host_.change_game_files || change_locked);
  if (ImGui::Button("Change...") &&
      !online_view::Refuse(online_view::Control::kGameChange, SessionLocked(), "change game files", &status_,
                           [](const std::string& line) { REXLOG_INFO("{}", line); })) {
    // After this frame, with the menu closed first (the setup screen takes
    // its place; the menu must not be destroyed while it is drawing).
    host_.defer([close = host_.close_menu, change = host_.change_game_files] {
      close();
      change();
    });
  }
  ImGui::EndDisabled();
  if (change_locked) {
    ImGui::SameLine();
    ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
  }
  ImGui::SameLine();
  if (ImGui::Button("Open folder")) {
    host_.defer([close = host_.close_menu, dir = tab.now] {
      close();
      photo::OpenInExplorer(dir);
    });
  }
  ImGui::TextDisabled("%s", kGameFilesNote);
  ImGui::SeparatorText("Saves");
  ImGui::TextWrapped("%s", Utf8(host_.user_data).c_str());
}

void MenuDialog::DrawPhotoTab() {
  ImGui::SeparatorText("Save a photo");
  // The photo hotkey's current key, or how to set one when it is (none) (K4; wrapped, so WidestRow does not measure it).
  ImGui::TextWrapped("%s", hotkeys::PhotoNote(HotkeyKey(hotkeys::kPhoto)).c_str());

  ImGui::SeparatorText("Format");
  ImGui::PushID("photo_format");
  const int format =
      photo::ChoiceIndex(photo::kFormats, rex::cvar::Query<std::string>("doa4_photo_format"));
  for (int i = 0; i < int(photo::kFormats.size()); ++i) {
    if (ImGui::RadioButton(photo::kFormats[i].label, format == i) && format != i) {
      SaveThenSet("doa4_photo_format", photo::kFormats[i].value, true);
    }
  }
  ImGui::PopID();
  ImGui::TextDisabled("%s", kPhotoMonitorNote);

  ImGui::SeparatorText("Folder");
  const std::string custom = rex::cvar::Query<std::string>("doa4_photo_dir");
  const std::filesystem::path folder =
      custom.empty() ? host_.photo_default_dir
                     : std::filesystem::path(std::u8string(custom.begin(), custom.end()));
  const std::u8string shown = folder.u8string();
  ImGui::TextWrapped("%s%s", reinterpret_cast<const char*>(shown.c_str()),
                     custom.empty() ? "  (default)" : "");
  if (ImGui::Button("Choose folder...")) {
    // After this frame: the folder dialog is modal and must not run inside
    // the menu's drawing.
    void* hwnd = host_.dialog_owner;
    host_.defer([this, hwnd, folder] {
      if (std::optional<std::filesystem::path> chosen = photo::PickFolder(hwnd, folder)) {
        const std::u8string text = chosen->u8string();
        SaveThenSet("doa4_photo_dir", std::string(text.begin(), text.end()), true);
      }
    });
  }
  ImGui::SameLine();
  if (ImGui::Button("Open folder")) {
    // Close the menu first: while it is open the game is drawn from the UI
    // thread, and with Explorer in front the picture stopped until the menu
    // closed. After this frame, not inside the menu's drawing.
    host_.defer([close = host_.close_menu, folder] {
      if (close) close();
      photo::OpenInExplorer(folder);
    });
  }
  if (!custom.empty()) {
    ImGui::SameLine();
    if (ImGui::Button("Use default")) {
      SaveThenSet("doa4_photo_dir", "", true);
    }
  }

  ImGui::SeparatorText("In-game snapshots");
  bool auto_copy = rex::cvar::Query<bool>("doa4_photo_auto");
  if (ImGui::Checkbox(kPhotoCopyLabel, &auto_copy)) {
    SaveThenSet("doa4_photo_auto", auto_copy ? "true" : "false", false);
  }
  ImGui::TextDisabled("%s", kPhotoCopyNote);

  if (host_.photo_result) {
    const photo::Result result = host_.photo_result();
    if (result.serial) {
      ImGui::Spacing();
      if (result.error) {
        ImGui::TextColored(kErrorColor, "%s", result.text.c_str());
      } else {
        ImGui::TextColored(kDoneColor, "%s", result.text.c_str());
      }
    }
  }
}

bool MenuDialog::SetTweak(size_t index, bool on) {
  const tweaks::Tweak& tweak = tweaks::AllTweaks()[index];
  if (host_.refuse && host_.refuse(std::string("tweak ") + tweak.cvar, &status_)) return false;
  if (!tweak.additions.empty() && host_.rpo_in_room && host_.rpo_in_room()) {
    status_ = "Leave the DOA ONLINE room to change extra costumes.";
    REXLOG_INFO("[doa4][EXTRAS] {} refused: inside a DOA ONLINE room", tweak.cvar);
    return false;
  }
  const char* value = on ? "true" : "false";
  // A costume box changes the save: the first backup comes before anything else.
  if (on && !tweak.additions.empty()) {
    std::string backup_error;
    if (!BackupBeforeCostumeBox(host_.save_dir, host_.backup_root, BackupStamp(), host_.extras, &backup_error)) {
      status_ = backup_error;
      REXLOG_ERROR("[doa4][EXTRAS] {}: {}", tweak.cvar, backup_error);
      return false;
    }
  }
  // Saved first: when the save fails the running game keeps its state.
  std::string error = SaveTomlKey(host_.config_path, tweak.cvar, value);
  if (!error.empty()) {
    status_ = "Could not save settings: " + error;
    return false;
  }
  status_.clear();
  if (on && !tweak.additions.empty()) CostumeBoxOn(host_.extras);
  rex::cvar::SetFlagByName(tweak.cvar, value);
  if (tweak.at_load_only) {  // Alpha-152: the cvar is the saved setting; the running game is patched at load or not at all
    REXLOG_INFO("[doa4][EXTRAS] {} = {}: saved for the next start", tweak.cvar, value);
    return true;
  }
  std::string apply_error = host_.patcher->Apply(*host_.guest, index, on, host_.protect);
  if (!apply_error.empty()) {
    status_ = fmt::format("{}: {}", tweak.label, apply_error);
  } else if (!tweak.additions.empty() && host_.on_extra_costume_toggled) {
    host_.on_extra_costume_toggled();
  }
  REXLOG_INFO("[doa4][EXTRAS] {} = {}: {}", tweak.cvar, value,
              apply_error.empty() ? "applied" : apply_error);
  return true;
}

void MenuDialog::StartPadListen(size_t row, const rex::hid::PadState* pad) {
  listen_ = Listen::kPad;
  listen_row_ = row;
  // Inputs already held count only after they are released.
  pad_held_ = pad ? PressedControls(*pad) : 0;
}

void MenuDialog::PollPadListen(const rex::hid::PadState& pad) {
  const uint32_t pressed = PressedControls(pad);
  const uint32_t fresh = pressed & ~pad_held_;
  pad_held_ &= pressed;
  if (!fresh) return;
  size_t source = 0;
  while (!(fresh & (1u << source))) ++source;
  listen_ = Listen::kNone;
  AssignPad(listen_row_, source);
}

void MenuDialog::AssignPad(size_t target, size_t source) {
  rex::netplay::IHidTitleControl* hid = HidControl();
  PadRemap remap = CurrentRemap(slot_, hid);
  rex::hid::AssignPadControl(&remap, static_cast<PadControl>(target),
                             static_cast<PadControl>(source));
  if (hid) (void)hid->SetPadRemap(static_cast<uint32_t>(slot_), remap);
  SetAndSave(kPadRemapCvars[slot_], rex::hid::FormatPadRemap(remap), true);
}

void MenuDialog::ApplyOutcome(const hotkeys::Outcome& outcome) {
  if (!outcome.refusal.empty()) {
    status_ = outcome.refusal;  // K1, in red; nothing changed
    return;
  }
  // In the order given (the assigned row last), so no moment has one key on two rows. Fix 1 (M4): all or nothing; a
  // change that fails (SetAndSave sets status_; it clears it on a success) undoes the ones applied before it and
  // itself (hotkeys::ApplyAllOrUndo), so a half swap never leaves one key on two rows. The first failure's text is kept.
  const hotkeys::Tables before = CurrentTables();
  std::string failure;
  const hotkeys::ApplyResult result =
      hotkeys::ApplyAllOrUndo(before, outcome.changes, [this, &failure](const hotkeys::Change& change) {
        const char* cvar = RowCvar(change.row);
        if (!cvar) return true;
        SetAndSave(cvar, change.key, true);
        if (status_.empty()) return true;
        if (failure.empty()) failure = status_;
        return false;
      });
  if (result.failed) {
    status_ = failure + (result.undo_failed ? " Some keys could not be put back." : " Nothing was changed.");
    REXLOG_WARN("[doa4][menu] hotkeys: change {} of {} failed ({}){}", *result.failed + 1, outcome.changes.size(),
                failure, result.undo_failed ? "; an undo failed too" : "; undone");
    return;
  }
  const std::string note = hotkeys::ResetNote(CurrentTables(), outcome.cleared);  // K5
  if (!note.empty()) status_ = note;
}

void MenuDialog::OnUIEvent(const rex::ui::UIEvent& /*event*/) {}

void MenuDialog::OnInputEvent(rex::InputEvent& e) {
  if (listen_ == Listen::kNone) return;
  if (e.type == rex::InputEvent::Type::kKeyDown) {
    if (e.key == rex::VirtualKey::kEscape) {
      listen_ = Listen::kNone;  // cancels the row; the menu stays open
      e.handled = true;
      return;
    }
    if (listen_ != Listen::kKey && listen_ != Listen::kHotkey) return;
    std::string name = rex::VirtualKeyToString(e.key);
    e.handled = true;
    if (name.empty()) return;  // a key the SDK cannot name: keep listening
    const hotkeys::Table table = listen_ == Listen::kKey ? hotkeys::Table::kKeyboard : hotkeys::Table::kHotkeys;
    listen_ = Listen::kNone;
    ApplyOutcome(hotkeys::Assign(CurrentTables(), {table, listen_row_}, name));
    return;
  }
  if (e.type == rex::InputEvent::Type::kButtonDown) {
    if (listen_ == Listen::kPad || listen_ == Listen::kHotkey) {
      // A click elsewhere cancels; the click itself goes on to ImGui. A Hotkeys row never takes a mouse button (goal 6).
      listen_ = Listen::kNone;
      return;
    }
    if (listen_ != Listen::kKey) return;
    const char* name = nullptr;
    switch (e.button) {
      case rex::MouseButton::kLeft:
        name = "LMB";
        break;
      case rex::MouseButton::kRight:
        name = "RMB";
        break;
      case rex::MouseButton::kMiddle:
        name = "MMB";
        break;
      default:
        return;
    }
    e.handled = true;
    listen_ = Listen::kNone;
    ApplyOutcome(hotkeys::Assign(CurrentTables(), {hotkeys::Table::kKeyboard, listen_row_}, name));
  }
}

void MenuDialog::Restart(online_view::Control control) {
  if (online_view::Refuse(control, SessionLocked(), "restart", &status_,
                          [](const std::string& line) { REXLOG_INFO("{}", line); })) {
    return;
  }
  // The relaunch lock (one-pick spec 11.1, plan-check S9): this process ends below, which would end the DOA2U import.
  if (online_view::RefuseRelaunch(host_.doa2u_import && host_.doa2u_import->busy(), "restart", &status_,
                                  [](const std::string& line) { REXLOG_INFO("{}", line); })) {
    return;
  }
#if !defined(_WIN32)
  // np::restart::Relaunch without a handoff: the new instance waits for this one to exit
  // (DeadOrAlive4App::OnPreSetup) before it opens the save data and the shader cache.
  std::string error;
  if (!doa4::np::restart::Relaunch(nullptr, false, &error)) {
    status_ = "Restart failed (" + error + ").";
    REXLOG_ERROR("[doa4][menu] restart: {}", error);
    return;
  }
  REXLOG_INFO("[doa4][menu] restarting");
#else
  wchar_t exe[MAX_PATH];
  DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (length == 0 || length == MAX_PATH) {
    status_ = "Restart failed: cannot find the game's executable.";
    return;
  }
  std::wstring command_line = GetCommandLineW();
  STARTUPINFOW startup_info{};
  startup_info.cb = sizeof(startup_info);
  STARTUPINFOW parent{};  // the new instance starts the way this one did (a test's hidden game stays hidden)
  parent.cb = sizeof(parent);
  GetStartupInfoW(&parent);
  if (parent.dwFlags & STARTF_USESHOWWINDOW) {
    startup_info.dwFlags = STARTF_USESHOWWINDOW;
    startup_info.wShowWindow = parent.wShowWindow;
  }
  PROCESS_INFORMATION process{};
  // The new instance waits for this one to exit (DeadOrAlive4App::OnPreSetup)
  // before it opens the save data and the shader cache.
  SetEnvironmentVariableW(L"DOA4_WAIT_PID", std::to_wstring(GetCurrentProcessId()).c_str());
  BOOL created = CreateProcessW(exe, command_line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                nullptr, &startup_info, &process);
  DWORD error = GetLastError();
  SetEnvironmentVariableW(L"DOA4_WAIT_PID", nullptr);
  if (!created) {
    status_ = fmt::format("Restart failed (Windows error {}).", error);
    REXLOG_ERROR("[doa4][menu] restart: CreateProcessW failed, error {}", error);
    return;
  }
  REXLOG_INFO("[doa4][menu] restarting: new process {}", process.dwProcessId);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
#endif
  if (host_.request_close) {
    host_.defer(host_.request_close);
  } else {
    host_.defer([] { rex::app::RequestShutdown(0); });
  }
}

bool MenuDialog::SaveThenSet(std::string_view name, std::string_view value, bool quote) {
  std::string error =
      SaveTomlKey(host_.config_path, name, quote ? TomlString(value) : std::string(value));
  if (!error.empty()) {
    status_ = "Could not save settings: " + error;
    return false;
  }
  status_.clear();
  if (!rex::cvar::SetFlagByName(name, value)) {
    status_ = fmt::format("Could not set {} to {}.", name, value);
    return false;
  }
  REXLOG_INFO("[doa4][UI] {} = {} saved", name, value);
  return true;
}

void MenuDialog::SetBustSetting(suits::bust::AgeSetting s) {
  // Box first, then the age: the hook reads the age, then the box (doa4_suits_hooks.cpp AgeWanted), so no frame sees
  // the new age with the old box. On this line the old full-bust setting is never read (ruling B1).
  const char* box = s.on ? "true" : "false";
  if (!rex::cvar::SetFlagByName("doa4_bust_age_on", box)) {
    status_ = fmt::format("Could not set {} to {}.", "doa4_bust_age_on", box);
    return;  // never the new age with the old box
  }
  const std::string age = std::to_string(s.age);
  if (!rex::cvar::SetFlagByName("doa4_bust_age", age)) {
    status_ = fmt::format("Could not set {} to {}.", "doa4_bust_age", age);
  }
}

void MenuDialog::SaveBustSetting(suits::bust::AgeSetting s) {
  // Both keys in one write, so the toml never holds one key without the other. Saved first: when the
  // save fails nothing is set (a box click shows its old state next frame; a drag keeps its live age, ruling A6).
  const std::string age_text = std::to_string(s.age);
  const std::string error =
      SaveTomlKeys(host_.config_path, {{"doa4_bust_age_on", s.on ? "true" : "false"}, {"doa4_bust_age", age_text}});
  if (!error.empty()) {
    status_ = "Could not save settings: " + error;
    return;
  }
  status_.clear();
  SetBustSetting(s);
  REXLOG_INFO("[doa4][UI] doa4_bust_age_on = {}, doa4_bust_age = {} saved", s.on, s.age);
}

void MenuDialog::SetAndSave(std::string_view name, std::string_view value, bool quote) {
  bool set_ok = rex::cvar::SetFlagByName(name, value);
  if (name.starts_with("keybind_")) {
    const std::string scoped = std::string("hid.") + std::string(name);
    if (auto found = rex::GetSettingsRegistry().Find(scoped); found && *found) {
      if (rex::GetSettingsRegistry().SetText(scoped, value)) set_ok = true;
    }
  }
  if (!set_ok) {
    status_ = fmt::format("Could not set {} to {}.", name, value);
    return;
  }
  const std::string literal = quote ? TomlString(value) : std::string(value);
  std::string error = SaveTomlKey(host_.config_path, name, literal);
  status_ = error.empty() ? std::string() : "Could not save settings: " + error;
  if (error.empty() && host_.note_saved) host_.note_saved(name, literal);  // Task 2b: kept past a session's restore
}

}  // namespace doa4

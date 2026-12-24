// In-game menu (Escape): Game, Controls, Extras, Online, Friends, Photo and Achievements tabs. See doa4_menu.h.

#include "doa4_menu.h"
#include "doa4_ta_tag_all.h"
#include "doa4_vanilla.h"
#include "doa4_duplicate_costumes.h"

#include <imgui.h>
// SetFocusID, ClosePopupToLevel, IsPopupOpen(ImGuiID), ImGuiContext (quit confirm plan, HK74). Never an inline
// imgui_internal accessor (GetFocusID, GetCurrentWindow, ...): they read GImGui, a DATA export of rexruntime.dll that
// does not link from the exe; read GetCurrentContext()->... instead (HK99).
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <rex/app/app.h>
#include <rex/apu/output_gain.h>
#include <rex/apu/speaker_mode.h>
#include <rex/hid/input_system.h>
#include <rex/hid/pad_calibration.h>
#include <rex/hid/pad_remap.h>
#include <rex/hid/pad_vibration.h>
#include <rex/input_keys.h>
#include <rex/logging/log_category.h>
#include <rex/netplay/audio_control.h>
#include <rex/netplay/hid_control.h>
#include <rex/ui/style.h>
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

#include "doa4_age_sync.h"
#include "doa4_button_prompts.h"
#include "doa4_config.h"
#include "doa4_discord.h"
#include "doa4_display.h"
#include "doa4_doa2u_import_view.h"
#include "doa4_doa3_import_view.h"
#include "doa4_extras_copies.h"
#include "doa4_freecam.h"
#include "doa4_freecam_binds.h"
#include "doa4_freecam_runtime.h"
#include "doa4_gamefiles.h"
#include "doa4_graphics.h"
#include "doa4_language.h"
#include "doa4_online_chat.h"
#include "doa4_photo_win.h"
#include "doa4_portable.h"
#include "doa4_sdk.h"
#include "doa4_suits_import_view.h"
#include "doa4_speakers.h"
#include "doa4_suits_bust.h"
#include "doa4_utf8.h"
#include "net/np_restart.h"
#include "net/np_session.h"
#include "doa4_unlocks.h"
#include "doa4_ultrawide.h"
#if defined(DOA4_ROLLBACK)
// T15g fix 2 G2: the menu's guest writers (UnlockWithBackup, WipeWithBackup, the patcher's Apply) mark the window changed
#include "rollback/rb_changed.h"
#endif

namespace doa4 {

namespace {
ImFont* g_menu_font = nullptr;  // AddMenuFont's; set once at start-up on the UI thread, before any menu draws

// Draws a crisp filled 5-pointed star centered at `center` with outer radius `outer_r`.
// Uses precomputed vertices (outer radius 1.0, inner radius 0.42, -90 deg + k * 36 deg) for ASCII-only ProggyClean.
void DrawStarIcon(ImDrawList* draw, ImVec2 center, float outer_r, ImU32 fill) {
  constexpr float kVx[10] = {
      0.0f,         0.24686981f,  0.95105652f,  0.39944374f,  0.58778525f,
      0.0f,        -0.58778525f, -0.39944374f, -0.95105652f, -0.24686981f};
  constexpr float kVy[10] = {
     -1.0f,        -0.33978714f, -0.30901699f,  0.12978714f,  0.80901699f,
      0.42f,        0.80901699f,  0.12978714f, -0.30901699f, -0.33978714f};
  ImVec2 pts[10];
  for (int i = 0; i < 10; ++i) {
    pts[i] = ImVec2(center.x + kVx[i] * outer_r, center.y + kVy[i] * outer_r);
  }
  for (int i = 0; i < 10; ++i) {
    draw->AddTriangleFilled(center, pts[i], pts[(i + 1) % 10], fill);
  }
}
}  // namespace

void AddMenuFont(ImFontAtlas* atlas) {
  if (!atlas) return;
  static constexpr const char* kCandidates[] = {
#if defined(_WIN32)
      "C:\\Windows\\Fonts\\segoeui.ttf",
      "C:\\Windows\\Fonts\\arial.ttf",
      "C:\\Windows\\Fonts\\calibri.ttf",
#else
      "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
      "/usr/share/fonts/TTF/DejaVuSans.ttf",
#endif
  };
  std::error_code ec;
  const char* loaded_path = nullptr;
  for (const char* path : kCandidates) {
    if (!std::filesystem::exists(path, ec)) continue;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = true;
    g_menu_font = atlas->AddFontFromFileTTF(path, display::kMenuLargeFontPx, &cfg, atlas->GetGlyphRangesDefault());
    if (g_menu_font) {
      loaded_path = path;
      break;
    }
  }
  if (!g_menu_font) {
    ImFontConfig config;
    config.OversampleH = config.OversampleV = 1;
    config.PixelSnapH = true;
    config.SizePixels = display::kMenuLargeFontPx;
    g_menu_font = atlas->AddFontDefault(&config);
  }
  // Japanese fallback merge at the fullscreen font's size: paths and names can hold Japanese.
  if (g_menu_font) {
#if defined(_WIN32)
    static constexpr const char* kJpCandidates[] = {
        "C:\\Windows\\Fonts\\msgothic.ttc",
        "C:\\Windows\\Fonts\\meiryo.ttc",
    };
#else
    static constexpr const char* kJpCandidates[] = {
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    };
#endif
    for (const char* jp_path : kJpCandidates) {
      if (!std::filesystem::exists(jp_path, ec)) continue;
      ImFontConfig jp;
      jp.MergeMode = true;
      jp.OversampleH = 1;
      jp.OversampleV = 1;
      jp.PixelSnapH = true;
      jp.FontNo = 0;
      if (atlas->AddFontFromFileTTF(jp_path, display::kMenuLargeFontPx, &jp, atlas->GetGlyphRangesJapanese())) {
        break;
      }
    }
  }
  REXLOG_INFO("[doa4][menu] menu font: {} ({:.0f} px)",
              loaded_path ? loaded_path : (g_menu_font ? "ProggyClean" : "none (the default font, scaled)"),
              display::kMenuLargeFontPx);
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
constexpr std::array<std::string_view, 4> kPadCalibrationCvars = {
    "pad_calibration_p1", "pad_calibration_p2", "pad_calibration_p3", "pad_calibration_p4"};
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
constexpr const char* kHideDuplicateCostumesLabel = "Hide duplicate imported costumes";
constexpr const char* kHideDuplicateCostumesNote =
    "(Hides imported DOA2U/DOA3 duplicates already in DOA4, keeping DOA4 > DOA2U > DOA3; retail duplicates stay hidden even if locked)";
constexpr const char* kStoryRandomCpuCostumesLabel = "Random CPU costumes in Story Mode";
constexpr const char* kStoryRandomCpuCostumesNote =
    "CPUs use all installed costumes, variants, and Alpha-152 custom colours. Some costumes may glitch during "
    "cutscenes. Applies on the next Story run.";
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
constexpr float kDisplayModeComboWidth = 290.0f;
constexpr float kRenderScaleComboWidth = 290.0f;
constexpr float kFrameRateComboWidth = 290.0f;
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
// The Frame data display selector label, with its current cycle hotkey ("Frame data display (F2)" at default).
std::string FrameDataLabel() {
  return hotkeys::WithKey("Frame data display",
                          rex::cvar::Query<std::string>(hotkeys::kHotkeys[hotkeys::kFrameData].cvar));
}
// The menu's Close button, with the menu hotkey's current key ("Close (Esc)" at the default).
std::string CloseLabel() {
  return hotkeys::WithKey("Close", rex::cvar::Query<std::string>(hotkeys::kHotkeys[hotkeys::kMenu].cvar));
}
constexpr std::array<const char*, 2> kAntiAliasingNote = {
    "The game uses 2x MSAA; FXAA Extreme suits it best. FXAA also softens", "text a little."};
constexpr const char* kForce1xMsaaLabel = "Disable 2x MSAA (faster on low-end GPUs)";
constexpr const char* kForce1xMsaaNote = "Draws 3D scenes without MSAA. Edges look rougher, but cuts GPU load.";
constexpr const char* kForce1xMsaaRestartOn = "Applies after a restart (2x MSAA is on).";
constexpr const char* kForce1xMsaaRestartOff = "Applies after a restart (2x MSAA is off).";
constexpr std::array<const char*, 2> kTextureFilteringNote = {
    "Applies to textures as the game draws them; you may see it after the", "next screen loads."};
constexpr const char* kGpuUploadsLabel = "Batch GPU uploads (recommended)";
constexpr std::array<const char*, 4> kGpuUploadsNote = {
    "Batches GPU memory uploads each frame for smoother frame pacing and lower",
    "GPU overhead. Turn off if you notice glitches on hair or moving parts.",
    "Follows your own setting in DOA Online lobbies; Private Match 1v1 uses",
    "the host's choice."};
constexpr std::array<const char*, 2> kSpeakersNote = {
    "Automatic follows Windows: 5.1 when the speakers are set to 5.1 or more,",
    "stereo otherwise. 5.1 surround always sends six channels."};
constexpr float kVolumeSliderWidth = 260.0f;
constexpr const char* kMuteMusicLabel = "Mute BGM";
constexpr const char* kStarGitHubLabel = "Star on GitHub";
constexpr const char* kVolumeSessionNote = "In an online session the volume is kept until the game closes.";
constexpr const char* kFollowSpeedLabel = "Slow the sound with the game (online)";
constexpr const char* kFollowSpeedNote =
    "Online, when a match runs below full speed, the sound plays slower and lower instead of crackling.";
constexpr const char* kFollowSpeedSessionNote = "In an online match a change here lasts until it ends.";
constexpr float kLanguageComboWidth = 220.0f;
constexpr const char* kSkipIntroLabel = "Skip the intro at start-up";
constexpr const char* kEarnedExtrasLabel = "Earn extra and imported costumes like the game's own";
constexpr const char* kSkipIntroNote = "Starts at the title screen. Applies at the next start.";
constexpr const char* kSkippableEndingsLabel = "Story endings can be skipped the first time";
constexpr const char* kSkippableEndingsNote = "Every story ending can be skipped, even before you have seen it.";
constexpr std::array<const char*, 2> kAspectNote = {
    "Pick your screen's shape. 21:9 and 32:9 widen the 3D view over",
    "the whole screen; the HUD and menus stay 16:9, centred."};
constexpr const char* kAspectMatchNote = "Online matches always run at 16:9.";
constexpr const char* kDiscordLabel = "Show \"Playing Dead or Alive 4 Online\" on Discord";
constexpr const char* kDiscordNote = "Needs the Discord app running on this PC. Applies at once.";
constexpr const char* kDiscordNoteUnavailable = "Not available in this build yet.";
const char* DiscordNote() { return discord::Available() ? kDiscordNote : kDiscordNoteUnavailable; }
constexpr float kLocalNameFieldWidth = 220.0f;
constexpr const char* kLocalNameLabel = "Name";
constexpr const char* kLocalNameRule = "1-15 characters, this name will be used for local leaderboard entries.";
constexpr const char* kLocalNameSaved = "Saved. Applies right away to your profile and local leaderboards.";
constexpr const char* kLocalNameReset = "Reset to default (User).";
constexpr const char* kLocalNameBad =
    "Use 1-15 letters, numbers, spaces, '-', '_' or '.' (no leading, trailing or double spaces).";
constexpr const char* kGameFilesNote = "A new location is used from the next start.";
constexpr float kButtonPromptsComboWidth = 260.0f;
constexpr const char* kButtonPromptsNote =
    "Shown in menus, tutorials and the Command List. Icons by Kenney (kenney.nl, CC0).";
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

rex::hid::PadCalibration CurrentCalibration(int slot, rex::netplay::IHidTitleControl* hid) {
  if (hid) return hid->GetPadCalibration(static_cast<uint32_t>(slot));
  rex::hid::PadCalibration cal;
  rex::hid::ParsePadCalibration(rex::cvar::Query<std::string>(kPadCalibrationCvars[slot]), &cal);
  return cal;
}

double QueryGlobalDeadzone(std::string_view scoped_name) {
  if (auto found = rex::GetSettingsRegistry().Find(scoped_name); found && *found) {
    const std::string text = (*found)->GetText();
    char* end = nullptr;
    const double val = std::strtod(text.c_str(), &end);
    if (end && end != text.c_str() && std::isfinite(val)) {
      return std::clamp(val, 0.0, 0.99);
    }
  }
  return 0.0;
}

void DrawStickPreview(const char* label, const rex::hid::StickCalibration& cal, double global_dz,
                      rex::i16 raw_x, rex::i16 raw_y, bool connected,
                      const pad_cal_ui::StickSweep* sweep) {
  const float font = ImGui::GetFontSize();
  const float box_sz = display::MenuPx(96.0f, font);
  ImGui::BeginGroup();
  ImGui::TextUnformatted(label);
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(box_sz, box_sz));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p1(p0.x + box_sz, p0.y + box_sz);
  const ImVec2 center((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
  const float radius = box_sz * 0.44f;

  dl->AddRectFilled(p0, p1, IM_COL32(22, 24, 30, 220), 4.0f);
  dl->AddRect(p0, p1, IM_COL32(90, 96, 110, 180), 4.0f);
  dl->AddLine(ImVec2(center.x - radius, center.y), ImVec2(center.x + radius, center.y),
              IM_COL32(80, 86, 100, 120));
  dl->AddLine(ImVec2(center.x, center.y - radius), ImVec2(center.x, center.y + radius),
              IM_COL32(80, 86, 100, 120));
  dl->AddCircle(center, radius, IM_COL32(130, 138, 155, 200), 32, 1.2f);

  const double eff_dz =
      cal.deadzone_pct > 0 ? static_cast<double>(cal.deadzone_pct) / 100.0 : global_dz;
  if (eff_dz > 0.0) {
    const float dz_r = radius * static_cast<float>(std::min(eff_dz, 0.99));
    dl->AddCircleFilled(center, dz_r, IM_COL32(235, 165, 55, 45), 32);
    dl->AddCircle(center, dz_r, IM_COL32(235, 165, 55, 200), 32, 1.2f);
  }

  auto norm_axis = [](int16_t v) -> float {
    return v >= 0 ? static_cast<float>(v) / 32767.0f : static_cast<float>(v) / 32768.0f;
  };
  auto to_screen = [&](float nx, float ny) -> ImVec2 {
    return ImVec2(center.x + std::clamp(nx, -1.0f, 1.0f) * radius,
                  center.y - std::clamp(ny, -1.0f, 1.0f) * radius);
  };

  if (sweep != nullptr) {
    const ImVec2 tl = to_screen(norm_axis(sweep->min_x), norm_axis(sweep->max_y));
    const ImVec2 br = to_screen(norm_axis(sweep->max_x), norm_axis(sweep->min_y));
    dl->AddRect(tl, br, sweep->Ready() ? IM_COL32(80, 220, 130, 220) : IM_COL32(90, 180, 255, 210),
                0.0f, 0, 1.5f);
  }

  if (connected) {
    const ImVec2 raw_pt = to_screen(norm_axis(raw_x), norm_axis(raw_y));
    dl->AddCircleFilled(raw_pt, 3.0f, IM_COL32(150, 155, 170, 180), 12);

    rex::hid::StickAxes out = rex::hid::ApplyStickCalibration(cal, raw_x, raw_y);
    if (cal.deadzone_pct == 0 && global_dz > 0.0) {
      const double deadzone = 32767.0 * global_dz;
      if (std::hypot(static_cast<double>(out.x), static_cast<double>(out.y)) < deadzone) {
        out.x = 0;
        out.y = 0;
      }
    }
    const ImVec2 out_pt = to_screen(norm_axis(out.x), norm_axis(out.y));
    const bool active = out.x != 0 || out.y != 0;
    dl->AddCircleFilled(out_pt, 4.5f,
                        active ? IM_COL32(105, 235, 130, 255) : IM_COL32(235, 235, 240, 240), 16);
  }

  const char* state_text = cal.has_range
                               ? "Full range"
                               : ((cal.center_x != 0 || cal.center_y != 0) ? "Centered" : "Default");
  ImGui::TextDisabled("%s", state_text);
  ImGui::EndGroup();
}

void DrawTriggerBar(rex::u8 raw, rex::u8 threshold, bool connected) {
  const float font = ImGui::GetFontSize();
  const float bar_w = display::MenuPx(110.0f, font);
  const float bar_h = ImGui::GetFrameHeight();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(bar_w, bar_h));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p1(p0.x + bar_w, p0.y + bar_h);

  dl->AddRectFilled(p0, p1, IM_COL32(22, 24, 30, 220), 3.0f);
  if (connected) {
    const float frac = static_cast<float>(raw) / 255.0f;
    const rex::u8 eff_out = rex::hid::ApplyTriggerThreshold(raw, threshold);
    const bool actuated = eff_out > rex::hid::kPadTriggerThreshold;
    const ImU32 fill = actuated ? IM_COL32(95, 220, 125, 230) : IM_COL32(110, 140, 185, 190);
    if (frac > 0.0f) {
      dl->AddRectFilled(p0, ImVec2(p0.x + bar_w * frac, p1.y), fill, 3.0f);
    }
  }
  const float marker_val =
      static_cast<float>(threshold > 0 ? threshold : (rex::hid::kPadTriggerThreshold + 1));
  const float mx = p0.x + bar_w * (marker_val / 255.0f);
  dl->AddLine(ImVec2(mx, p0.y), ImVec2(mx, p1.y), IM_COL32(255, 210, 80, 240), 2.0f);
  dl->AddRect(p0, p1, IM_COL32(90, 96, 110, 180), 3.0f);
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
// either is no key name, only the same text. Generic modifier names ("Shift", "Control", "Alt") also overlap their
// left/right counterparts ("LShift"/"RShift", etc.) while left and right remain distinct from each other.
bool SameKeyName(std::string_view a, std::string_view b) {
  const rex::VirtualKey va = rex::ParseVirtualKey(a);
  const rex::VirtualKey vb = rex::ParseVirtualKey(b);
  if (va != rex::VirtualKey::kNone && vb != rex::VirtualKey::kNone) {
    if (va == vb) return true;
    auto generic_matches = [](rex::VirtualKey generic, rex::VirtualKey side) {
      return (generic == rex::VirtualKey::kShift &&
              (side == rex::VirtualKey::kLShift || side == rex::VirtualKey::kRShift)) ||
             (generic == rex::VirtualKey::kControl &&
              (side == rex::VirtualKey::kLControl || side == rex::VirtualKey::kRControl)) ||
             (generic == rex::VirtualKey::kMenu &&
              (side == rex::VirtualKey::kLMenu || side == rex::VirtualKey::kRMenu));
    };
    return generic_matches(va, vb) || generic_matches(vb, va);
  }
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

struct MenuDialog::AchievementIconCache {
  std::unordered_map<uint32_t, std::unique_ptr<ImTextureData>> textures;

  ~AchievementIconCache() {
    if (ImGui::GetCurrentContext()) {
      for (auto& [id, tex] : textures) {
        if (tex) ImGui::UnregisterUserTexture(tex.get());
      }
    }
  }

  ImTextureData* Get(uint32_t image_id, const std::function<std::vector<uint8_t>(uint32_t)>& loader) {
    if (image_id == 0 || !loader) return nullptr;
    if (auto it = textures.find(image_id); it != textures.end()) {
      return it->second.get();
    }
    std::unique_ptr<ImTextureData> tex;
    const std::vector<uint8_t> png = loader(image_id);
    if (const auto decoded = achievements::DecodePngRgba(png); decoded && decoded->width > 0 && decoded->height > 0) {
      tex = std::make_unique<ImTextureData>();
      tex->Create(ImTextureFormat_RGBA32, decoded->width, decoded->height);
      std::memcpy(tex->GetPixels(), decoded->pixels.data(), decoded->pixels.size());
      tex->UseColors = true;
      ImGui::RegisterUserTexture(tex.get());
    }
    ImTextureData* raw = tex.get();
    textures.emplace(image_id, std::move(tex));
    return raw;
  }
};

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
  achievement_icons_.reset();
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
  if (index == kTabCount - 1) {  // rightmost tab: its button's id, open or not (GetItemID after BeginTabItem), and a pending jump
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
  // On the Controls tab, suppress analog-stick menu navigation so moving the sticks to inspect the live
  // previews or test deadzones does not move the overlay focus cursor (D-pad, A/B, and LB/RB still navigate).
  const bool suppress_stick_nav = current_tab_ == 1 && !confirm_open_;
  const auto sample = [hid, suppress_stick_nav](int slot, const rex::hid::PadState& g) {
    if (suppress_stick_nav) {
      return pm::PadSample{uint16_t(g.buttons), 0, 0};
    }
    const rex::hid::PadCalibration cal = CurrentCalibration(slot, hid);
    const rex::hid::StickAxes left =
        rex::hid::ApplyStickCalibration(cal.left, g.thumb_lx, g.thumb_ly);
    return pm::PadSample{uint16_t(g.buttons), int16_t(left.x), int16_t(left.y)};
  };
  // A press on a pad that begins from no menu key down (A, B, a direction, LB, RB).
  const auto menu_key_down = [](const pm::PadSample& s) {
    return pm::AnyNavKeyDown(s) || (s.buttons & (pm::kLB | pm::kRB)) != 0;
  };
  // HK45 on every route (fix round 1): pad_menu::ListenGuard decides, once per frame and before any claim, from the
  // listen state after this frame's PollPadListen.
  pm::PadFrameIn in;
  in.listening = listen_ == Listen::kPad || listen_ == Listen::kFreeCamPad || cal_wizard_.Active();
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
      const pm::PadSample now = sample(slot, reading.state);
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
      s = sample(*drive_slot_, reading.state);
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
  friends_view::In friends_in;
  friends_view::View friends_view;
  if (host_.friends.state) {
    friends_in = host_.friends.state();
    friends_in.confirm_remove_number = friends_tab_.ConfirmRemoveNumber();
    friends_view = friends_view::Describe(friends_in);
  } else {
    friends_view.tab_label = "Friends###friends_tab";
  }
  // Task 12 fix round 2: wide enough for the widest unwrapped row of every tab (measured, WidestRow), and never narrower
  // (a constraint, so a narrower size from an earlier opening or a drag cannot cut text off); clamped to the display.
  const ImGuiStyle& style = ImGui::GetStyle();
  const float width =
      display::MenuWindowWidth(WidestRow(friends_view), style.WindowPadding.x, style.ScrollbarSize, io.DisplaySize.x);
  const float max_h = std::max(120.0f, io.DisplaySize.y - 32.0f);
  ImGui::SetNextWindowSize(ImVec2(width, 0.0f), font_changed ? ImGuiCond_Always : ImGuiCond_Appearing);
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(FLT_MAX, max_h));
  // Menu-width/height clamp: when the menu widens or grows taller (for example, expanding a collapsed section) past an
  // edge of the game window, shift it back inside. Never on a font change (that frame keeps its centring call above).
  if (font_changed) pending_y_.reset();
  if (!font_changed && last_x_ && last_y_) {
    std::optional<float> nx = display::MenuWindowXAfterWiden(*last_x_, *last_w_, *last_min_w_, width, io.DisplaySize.x);
    std::optional<float> ny = pending_y_;
    pending_y_.reset();
    if (nx || ny) {
      ImGui::SetNextWindowPos(ImVec2(nx.value_or(*last_x_), ny.value_or(*last_y_)), ImGuiCond_Always, ImVec2(0, 0));
    }
  }
  if (ImGui::Begin("DOA4###doa4_menu", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
    // Record from this opening's second drawn frame on: ImGui hides a newly created window for its first frame and
    // applies the centring pivot a frame later (imgui.cpp 1.92.5, HiddenFramesCannotSkipItems / SetWindowPosVal; no ini
    // file, imgui_drawer.cpp:121), so frame 1's position is not the centred one, and recording it and clamping on frame 2
    // would cancel the pending centring.
    if (++frames_drawn_ >= 2) {
      const float cur_x = ImGui::GetWindowPos().x;
      const float cur_y = ImGui::GetWindowPos().y;
      const float cur_w = ImGui::GetWindowSize().x;
      const float cur_h = ImGui::GetWindowSize().y;
      if (last_h_) {
        if (auto ny = display::MenuWindowYAfterGrow(cur_y, *last_h_, cur_h, io.DisplaySize.y)) {
          pending_y_ = *ny;
        }
      }
      last_x_ = cur_x;
      last_y_ = cur_y;
      last_w_ = cur_w;
      last_h_ = cur_h;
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
      CancelCalibrationWizard();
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
      } else {
        if (listen_ != Listen::kNone) {
          listen_ = Listen::kNone;  // left the tab while a row was listening
        }
        CancelCalibrationWizard();
      }
      if (TabItem("Extras", 2, steer_focus)) {
        DrawExtrasTab();
        ImGui::EndTabItem();
      }
      if (TabItem("Online", 3, steer_focus)) {
        DrawOnlineTab();
        ImGui::EndTabItem();
      }
      const char* friends_tab_label =
          !friends_view.tab_label.empty() ? friends_view.tab_label.c_str() : "Friends###friends_tab";
      if (TabItem(friends_tab_label, 4, steer_focus)) {
        DrawFriendsTab(friends_in, friends_view);
        ImGui::EndTabItem();
      } else {
        friends_tab_.ResetTransient();
      }
      if (TabItem("Photo", 5, steer_focus)) {
        DrawPhotoTab();
        ImGui::EndTabItem();
      }
      if (TabItem("Achievements", 6, steer_focus)) {
        DrawAchievementsTab();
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
    const std::string star_url = online_view::RepoPageUrl(DOA4_RELEASE_REPO);
    if (!star_url.empty()) {
      const ImGuiStyle& st = ImGui::GetStyle();
      const float icon_w = ImGui::GetFontSize();
      const float gap = st.ItemInnerSpacing.x;
      const float text_w = ImGui::CalcTextSize(kStarGitHubLabel).x;
      const float star_w = st.FramePadding.x * 2 + icon_w + gap + text_w;
      ImGui::SameLine();
      const float avail = ImGui::GetContentRegionAvail().x;
      if (avail > star_w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - star_w));
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.24f, 0.28f, 0.70f));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.32f, 0.36f, 0.44f, 0.90f));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.18f, 0.20f, 0.25f, 1.00f));
      const bool clicked = ImGui::Button("##star_github", ImVec2(star_w, 0.0f));
      const ImVec2 bmin = ImGui::GetItemRectMin();
      const ImVec2 bmax = ImGui::GetItemRectMax();
      const float mid_y = (bmin.y + bmax.y) * 0.5f;
      ImDrawList* draw = ImGui::GetWindowDrawList();
      DrawStarIcon(draw, ImVec2(bmin.x + st.FramePadding.x + icon_w * 0.5f, mid_y), icon_w * 0.46f,
                   IM_COL32(245, 200, 66, 255));
      draw->AddText(ImVec2(bmin.x + st.FramePadding.x + icon_w + gap, mid_y - ImGui::GetFontSize() * 0.5f),
                    ImGui::GetColorU32(ImGuiCol_Text), kStarGitHubLabel);
      ImGui::PopStyleColor(3);
      if (clicked) {
        REXLOG_INFO("[doa4][menu] Star on GitHub: {}", star_url);
        host_.defer([close = host_.close_menu, star_url] {
          if (close) close();
          photo::OpenUrl(star_url);
        });
      }
      ImGui::SetItemTooltip("Enjoying DOA4 Online? Click to open the GitHub repo and star the project!");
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
           host_.suits_import && host_.suits_import->busy(),
           host_.doa3_import && host_.doa3_import->busy())) {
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
float MenuDialog::WidestRow(const friends_view::View& friends_view) {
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
  w.push_back(display::MenuPx(kDisplayModeComboWidth, ImGui::GetFontSize()));
  for (const char* t : {kDisplayModeNote, kVsyncNote, kOutputSizeNote, kSkipIntroNote, kGameFilesNote,
                        kSkippableEndingsNote, kAspectMatchNote}) {
    w.push_back(text(t));
  }
  for (const char* t : kAspectNote) w.push_back(text(t));
  {
    std::vector<std::string> aspects;
    for (int i = 0; i < ultrawide::kAspectCount; ++i) {
      aspects.push_back(ultrawide::kAspectLabels[i]);
      w.push_back(text(fmt::format("Applies after a restart (running at {}).", ultrawide::kAspectLabels[i])));
    }
    w.push_back(toggles(aspects));
  }
  w.push_back(toggle("VSync"));
  w.push_back(row({text(kOutputSizeLabel), display::MenuPx(kOutputSizeComboWidth, ImGui::GetFontSize())}));
  w.push_back(row({display::MenuPx(kRenderScaleComboWidth, ImGui::GetFontSize()), text("Internal")}));
  w.push_back(row({display::MenuPx(kFrameRateComboWidth, ImGui::GetFontSize()), toggle(ShowFpsLabel())}) +
              display::MenuPx(14.0f, ImGui::GetFontSize()));
  w.push_back(row({toggle("Show hitboxes / hurtboxes (F10)"), text(FrameDataLabel()),
                   display::MenuPx(140.0f, ImGui::GetFontSize()), toggle("3D fighter tint")}));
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
  w.push_back(toggle(kForce1xMsaaLabel));
  w.push_back(text(kForce1xMsaaNote));
  w.push_back(text(kForce1xMsaaRestartOn));
  w.push_back(text(kForce1xMsaaRestartOff));
  for (const char* t : kTextureFilteringNote) w.push_back(text(t));
  w.push_back(toggle(kGpuUploadsLabel));
  for (const char* t : kGpuUploadsNote) w.push_back(text(t));
  for (const char* t : kSpeakersNote) w.push_back(text(t));
  w.push_back(text(kVolumeSessionNote));
  w.push_back(toggle(kFollowSpeedLabel));
  w.push_back(text(kFollowSpeedNote));
  w.push_back(text(kFollowSpeedSessionNote));
  w.push_back(row({display::MenuPx(kVolumeSliderWidth, ImGui::GetFontSize()), button("Reset"), toggle(kMuteMusicLabel)}));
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
  w.push_back(toggle(kSkippableEndingsLabel));
  w.push_back(toggle(kDiscordLabel));
  w.push_back(text(DiscordNote()));
  if (!rpo::live::NameFieldShown(rpo::live::Started())) {
    w.push_back(row({text(kLocalNameLabel), display::MenuPx(kLocalNameFieldWidth, ImGui::GetFontSize()),
                     button("Save##local_player_name")}));
    w.push_back(text(kLocalNameRule));
  }
  w.push_back(row({button("Change..."), text(online_view::kLockedText), button("Open folder")}));
  w.push_back(button("Move files into game folder..."));
  // Controls
  w.push_back(display::MenuPx(kButtonPromptsComboWidth, ImGui::GetFontSize()));
  w.push_back(text(kButtonPromptsNote));
  for (const prompts::Choice& c : prompts::kChoices) {
    w.push_back(text(fmt::format("Auto-detected: {}.", c.label)));
    w.push_back(text(fmt::format("Applies after a restart. Now showing: {}.", c.label)));
  }
  w.push_back(toggles(std::array<std::string, 4>{"Player 1", "Player 2", "Player 3", "Player 4"}));
  w.push_back(toggle("Vibration (Player 4)"));
  w.push_back(text(kNoControllerNote));
  w.push_back(row({button("Re-center sticks"), button("Full stick calibration..."),
                   button("Reset sticks & triggers")}));
  w.push_back(row({text("RT actuation threshold"), display::MenuPx(190.0f, ImGui::GetFontSize()),
                   display::MenuPx(110.0f, ImGui::GetFontSize())}));
  w.push_back(text(kButtonNotesNote));
  for (const auto& note : kButtonNotes) w.push_back(table(text(note[1])));
  w.push_back(table(button(kPadListenText)));
  w.push_back(table(button(kKeyListenText)));
  w.push_back(button("Reset Player 4"));
  w.push_back(toggle(kKeyboardLabel));
  w.push_back(row({text("Keyboard is"), toggle("P1##kbd"), toggle("P2##kbd"), toggle("P3##kbd"), toggle("P4##kbd")}));
  w.push_back(button("Reset keyboard"));
  // Free Camera section in Controls tab.
  w.push_back(row({toggle("Enable Free Camera (offline only)"), text("(disabled during online sessions)")}));
  w.push_back(row({text("Look sensitivity"), display::MenuPx(kVolumeSliderWidth, ImGui::GetFontSize()),
                   button("Reset")}));
  {
    const float fc_col0 = display::MenuPx(170.0f, ImGui::GetFontSize());
    w.push_back(fc_col0 + row({button(kPadListenText), button("L3+R3"), button(kHotkeysClear)}) +
                st.CellPadding.x * 4 + 1.0f);
    w.push_back(fc_col0 + row({button(kHotkeyListenText), button(kHotkeysClear)}) +
                st.CellPadding.x * 4 + 1.0f);
    w.push_back(button("Reset Free Camera controller"));
    w.push_back(button("Reset Free Camera keyboard"));
  }
  // Online Chat section in Controls tab (includes Close chat's Esc shortcut button).
  {
    const float oc_col0 = display::MenuPx(kTableFirstColumnWidth, ImGui::GetFontSize());
    w.push_back(oc_col0 + row({button(kHotkeyListenText), button("Esc"), button(kHotkeysClear)}) +
                st.CellPadding.x * 4 + 1.0f);
    w.push_back(oc_col0 + row({button("T (Auto - Keyboard mode)"), button(kHotkeysClear)}) +
                st.CellPadding.x * 4 + 1.0f);
    w.push_back(button("Reset chat keybinds"));
  }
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
  w.push_back(toggle(kHideDuplicateCostumesLabel));  // kHideDuplicateCostumesNote beside it is wrapped: not measured
  w.push_back(toggle(kStoryRandomCpuCostumesLabel));  // kStoryRandomCpuCostumesNote below it is wrapped: not measured
  w.push_back(row({text("Applies after a restart"), button("Restart now")}));
  for (const tweaks::Tweak& t : tweaks::AllTweaks()) w.push_back(toggle(t.label));
  w.push_back(toggle(kEarnedExtrasLabel));  // its note is wrapped: not measured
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
  // Friends
  w.push_back(FriendsTab::WidestRow(friends_view));
  // Achievements tab header and tab bar itself so all 7 tabs fit cleanly.
  {
    w.push_back(row({text("999 / 999 unlocked"), text("1000G / 1000G")}));
    w.push_back(row({button("Game"), button("Controls"), button("Extras"), button("Online"), button("Friends (99)"),
                     button("Photo"), button("Achievements")}));
  }
  const float star_button_w = button(kStarGitHubLabel) + ImGui::GetFontSize() + st.ItemInnerSpacing.x;
  w.push_back(row({button(CloseLabel()), star_button_w}));  // footer bar under every tab
  float widest = 0;
  for (float x : w) widest = std::max(widest, x);
  return widest;
}

// The Game tab's first part: display mode, resolution (render scale), aspect ratio, frame rate + Show FPS, anti-aliasing, texture filtering, performance.
void MenuDialog::DrawVideoSettings() {
  ImGui::SeparatorText("Display mode");
  DrawDisplayRows();

  ImGui::SeparatorText("Resolution (Render Scale)");
  int& saved_scale = *host_.saved_scale;
  const int clamped_scale = std::clamp(saved_scale, 1, int(graphics::kRenderScales.size()));
  ImGui::SetNextItemWidth(display::MenuPx(kRenderScaleComboWidth, ImGui::GetFontSize()));
  if (ImGui::BeginCombo("##render_scale", graphics::kRenderScales[clamped_scale - 1])) {
    for (int scale = 1; scale <= int(graphics::kRenderScales.size()); ++scale) {
      const bool selected = saved_scale == scale;
      if (ImGui::Selectable(graphics::kRenderScales[scale - 1], selected) && !selected) {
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
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  ImGui::TextDisabled("Internal");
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

  DrawAspectSettings();

  ImGui::SeparatorText("Frame rate");
  const auto draw_show_fps = [&]() {
    bool show_fps = rex::cvar::Query<bool>("doa4_show_fps");
    if (ImGui::Checkbox((ShowFpsLabel() + "###show_fps").c_str(), &show_fps)) {
      if (SetPresentationSetting("doa4_show_fps", show_fps ? "true" : "false", false) && host_.online.shown_changed) {
        host_.online.shown_changed();
      }
    }
  };
  if (host_.saved_frame_rate) {
    int& saved_fps = *host_.saved_frame_rate;
    const int cur_idx = graphics::FrameRateIndex(saved_fps);
    ImGui::PushID("fps_cap");
    ImGui::SetNextItemWidth(display::MenuPx(kFrameRateComboWidth, ImGui::GetFontSize()));
    if (ImGui::BeginCombo("##frame_rate", graphics::kFrameRates[cur_idx].label)) {
      for (int i = 0; i < int(graphics::kFrameRates.size()); ++i) {
        const bool selected = cur_idx == i;
        if (ImGui::Selectable(graphics::kFrameRates[i].label, selected) && !selected) {
          std::string error = SaveTomlKey(host_.config_path, "unlocked_frame_rate", graphics::kFrameRates[i].value);
          if (error.empty()) {
            saved_fps = std::atoi(graphics::kFrameRates[i].value);
            status_.clear();
          } else {
            status_ = "Could not save settings: " + error;
          }
        }
        if (selected) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    ImGui::SameLine(0.0f, display::MenuPx(14.0f, ImGui::GetFontSize()));
    draw_show_fps();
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
  } else {
    draw_show_fps();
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
  if (host_.saved_force_1x_msaa) {
    bool& saved_1x = *host_.saved_force_1x_msaa;
    bool want_1x = saved_1x;
    if (ImGui::Checkbox(kForce1xMsaaLabel, &want_1x) && want_1x != saved_1x) {
      // force_1x_msaa is read once at start-up: save it for the next start
      // without changing the running value.
      std::string error = SaveTomlKey(host_.config_path, "force_1x_msaa", want_1x ? "true" : "false");
      if (error.empty()) {
        saved_1x = want_1x;
        status_.clear();
      } else {
        status_ = "Could not save settings: " + error;
      }
    }
    ImGui::TextDisabled("%s", kForce1xMsaaNote);
    if (saved_1x != host_.running_force_1x_msaa) {
      ImGui::TextColored(kNoteColor, "%s",
                         host_.running_force_1x_msaa ? kForce1xMsaaRestartOff : kForce1xMsaaRestartOn);
      ImGui::BeginDisabled(Locked(online_view::Control::kVideoRestart));
      if (ImGui::Button("Restart now##msaa")) {
        Restart(online_view::Control::kVideoRestart);
      }
      ImGui::EndDisabled();
      if (Locked(online_view::Control::kVideoRestart)) {
        ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
      }
      if (host_.extras) {
        if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
          ImGui::TextColored(kErrorColor, "%s", warning);
        }
      }
    }
  }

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
  ImGui::SameLine();
  bool mute_music = rex::cvar::Query<bool>("doa4_mute_music");
  if (ImGui::Checkbox(kMuteMusicLabel, &mute_music)) {
    SetPresentationSetting("doa4_mute_music", mute_music ? "true" : "false", false);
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
  // Poll the selected pad before any CollapsingHeader so pad_connected_ and Free Camera pad listens stay active
  // even when the Controller section is collapsed.
  if (rex::netplay::IHidTitleControl* hid = HidControl()) {
    const rex::netplay::RawPadReading reading = hid->GetRawPadState(static_cast<uint32_t>(slot_));
    if (reading.status != rex::netplay::RawPadStatus::kBusy) {  // busy: keep last frame's answer
      pad_connected_ = reading.status == rex::netplay::RawPadStatus::kOk;
      if (pad_connected_) {
        pad_last_state_ = reading.state;
        pad_has_state_ = true;
      } else {
        pad_last_state_ = {};
        pad_has_state_ = false;
      }
      if (pad_connected_ && listen_ == Listen::kPad) {
        PollPadListen(reading.state);
      } else if (pad_connected_ && listen_ == Listen::kFreeCamPad) {
        PollFreeCamPadListen(reading.state);
      }
    }
  }

  if (ImGui::CollapsingHeader("Controller", ImGuiTreeNodeFlags_DefaultOpen)) {
    DrawPadSection();
    ImGui::Spacing();
    ImGui::SeparatorText("What the buttons do");
    if (ImGui::BeginTable("button_notes", 2,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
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
  } else {
    if (listen_ == Listen::kPad) listen_ = Listen::kNone;
    CancelCalibrationWizard();
  }

  if (ImGui::CollapsingHeader("Button prompts", ImGuiTreeNodeFlags_DefaultOpen)) {
    DrawButtonPromptsSection();
    ImGui::Spacing();
  }

  if (ImGui::CollapsingHeader("Keyboard", ImGuiTreeNodeFlags_DefaultOpen)) {
    DrawKeyboardSection();
    ImGui::Spacing();
  } else if (listen_ == Listen::kKey) {
    listen_ = Listen::kNone;
  }

  if (ImGui::CollapsingHeader("Free Camera", ImGuiTreeNodeFlags_DefaultOpen)) {
    DrawFreeCameraSection();
    ImGui::Spacing();
  } else if (listen_ == Listen::kFreeCamPad || listen_ == Listen::kFreeCamKey) {
    listen_ = Listen::kNone;
  }

  if (ImGui::CollapsingHeader("Online Chat", ImGuiTreeNodeFlags_DefaultOpen)) {
    DrawOnlineChatSection();
    ImGui::Spacing();
  } else if (listen_ == Listen::kChatOpenKey || listen_ == Listen::kChatCloseKey) {
    listen_ = Listen::kNone;
  }

  if (ImGui::CollapsingHeader("Hotkeys", ImGuiTreeNodeFlags_DefaultOpen)) {
    DrawHotkeysSection();
  } else if (listen_ == Listen::kHotkey) {
    listen_ = Listen::kNone;
  }
}

// The button prompts (doa4_button_prompts.h): read once at start-up, so a pick is saved for the next start and the
// running game keeps its pictures. Picking a specific style stops auto-swapping on future starts; picking Auto
// re-enables start-up controller detection. Host-only (only pictures change; netplay never hashes them), so the choice
// is saved in a session too, as the render scale is; only the restart is locked there.
void MenuDialog::DrawButtonPromptsSection() {
  const prompts::Setting saved = prompts::SettingFromValue(rex::cvar::Query<std::string>("doa4_button_prompts"));
  ImGui::SetNextItemWidth(display::MenuPx(kButtonPromptsComboWidth, ImGui::GetFontSize()));
  if (ImGui::BeginCombo("##button_prompts", prompts::SettingChoiceOf(saved).label)) {
    for (const prompts::SettingChoice& choice : prompts::kSettingChoices) {
      const bool selected = choice.setting == saved;
      if (ImGui::Selectable(choice.label, selected) && !selected) {
        SaveThenSet("doa4_button_prompts", choice.value, true);
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::TextDisabled("%s", kButtonPromptsNote);
  if (saved == prompts::Setting::kAuto && prompts::RunningAuto()) {
    ImGui::TextDisabled("Auto-detected: %s.", prompts::ChoiceOf(prompts::Running()).label);
  }
  if (prompts::NeedsRestart(saved, prompts::Running(), prompts::RunningAuto())) {
    ImGui::TextColored(kNoteColor, "Applies after a restart. Now showing: %s.", prompts::ChoiceOf(prompts::Running()).label);
    ImGui::BeginDisabled(Locked(online_view::Control::kVideoRestart));
    if (ImGui::Button("Restart now##prompts")) {
      Restart(online_view::Control::kVideoRestart);
    }
    ImGui::EndDisabled();
    if (Locked(online_view::Control::kVideoRestart)) {
      ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
    }
    if (host_.extras) {
      if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
        ImGui::TextColored(kErrorColor, "%s", warning);
      }
    }
  }
}

void MenuDialog::DrawPadSection() {
  for (int slot = 0; slot < 4; ++slot) {
    if (slot) ImGui::SameLine();
    std::string label = fmt::format("Player {}", slot + 1);
    if (ImGui::RadioButton(label.c_str(), slot_ == slot) && slot_ != slot) {
      slot_ = slot;
      pad_connected_ = false;
      pad_has_state_ = false;
      pad_last_state_ = {};
      if (listen_ == Listen::kPad || listen_ == Listen::kFreeCamPad) listen_ = Listen::kNone;
      CancelCalibrationWizard(true);
      cal_note_.clear();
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
  if (reading.status != rex::netplay::RawPadStatus::kBusy) {  // refresh if Player slot radio changed this frame
    pad_connected_ = reading.status == rex::netplay::RawPadStatus::kOk;
    if (pad_connected_) {
      pad_last_state_ = reading.state;
      pad_has_state_ = true;
    } else {
      pad_last_state_ = {};
      pad_has_state_ = false;
    }
  }
  const bool has_live = pad_connected_ && pad_has_state_;
  const rex::hid::PadState& display_state =
      reading.status == rex::netplay::RawPadStatus::kOk ? reading.state : pad_last_state_;
  if (!pad_connected_) {
    ImGui::TextDisabled("%s", kNoControllerNote);
  }

  DrawSticksAndTriggersSection(hid, reading.status, display_state);
  ImGui::Spacing();
  ImGui::SeparatorText("Button remapping");

  const PadRemap remap = CurrentRemap(slot_, hid);
  if (ImGui::BeginTable("pad", 2,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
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
        StartPadListen(row, has_live ? &display_state : nullptr);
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

void MenuDialog::ApplyAndSaveCalibration(rex::netplay::IHidTitleControl* hid,
                                         const rex::hid::PadCalibration& cal, bool save_toml) {
  const std::string text = rex::hid::FormatPadCalibration(cal);
  if (hid) {
    (void)hid->SetPadCalibrationText(static_cast<uint32_t>(slot_), text);
  }
  if (save_toml) {
    SetAndSave(kPadCalibrationCvars[slot_], text, true);
  }
}

void MenuDialog::CancelCalibrationWizard(bool clear_note) {
  if (cal_wizard_.Active()) {
    cal_wizard_.Cancel();
    if (clear_note) cal_note_.clear();
  }
}

void MenuDialog::DrawSticksAndTriggersSection(rex::netplay::IHidTitleControl* hid,
                                              rex::netplay::RawPadStatus pad_status,
                                              const rex::hid::PadState& raw) {
  ImGui::Spacing();
  ImGui::SeparatorText("Sticks & Triggers");

  rex::hid::PadCalibration cal = CurrentCalibration(slot_, hid);
  const bool connected = pad_connected_ && pad_has_state_;
  const double global_left_dz = QueryGlobalDeadzone("hid.left_stick_deadzone");
  const double global_right_dz = QueryGlobalDeadzone("hid.right_stick_deadzone");

  auto apply_sweep_result = [&](const pad_cal_ui::Result& res) {
    if (res.finished) {
      rex::hid::PadCalibration updated = CurrentCalibration(slot_, hid);
      const bool left_full = rex::hid::FinalizeStickRange(
          res.left.center_x, res.left.center_y, res.left.min_x, res.left.max_x, res.left.min_y,
          res.left.max_y, &updated.left);
      const bool right_full = rex::hid::FinalizeStickRange(
          res.right.center_x, res.right.center_y, res.right.min_x, res.right.max_x,
          res.right.min_y, res.right.max_y, &updated.right);
      ApplyAndSaveCalibration(hid, updated, true);
      cal = updated;
      cal_note_ok_ = true;
      if (left_full && right_full) {
        cal_note_ = "Saved full-range calibration for both sticks.";
      } else if (left_full) {
        cal_note_ = "Saved full-range calibration for Left stick (Right stick centered).";
      } else if (right_full) {
        cal_note_ = "Saved full-range calibration for Right stick (Left stick centered).";
      } else {
        cal_note_ = "Saved center calibration (rotate sticks along the edge for full-range).";
      }
    } else if (res.cancelled) {
      cal_note_ok_ = true;
      cal_note_ = pad_status == rex::netplay::RawPadStatus::kNotConnected
                      ? "Calibration cancelled: controller disconnected."
                      : "Calibration cancelled.";
    }
  };

  if (cal_wizard_.Active() && pad_status != rex::netplay::RawPadStatus::kBusy) {
    const pad_cal_ui::RawSample sample{raw.buttons, raw.thumb_lx, raw.thumb_ly, raw.thumb_rx,
                                       raw.thumb_ry};
    apply_sweep_result(cal_wizard_.Poll(sample, pad_status == rex::netplay::RawPadStatus::kOk));
  }

  const pad_cal_ui::StickSweep* left_sweep =
      cal_wizard_.CurrentStep() == pad_cal_ui::Step::kSweepRim ? &cal_wizard_.Left() : nullptr;
  const pad_cal_ui::StickSweep* right_sweep =
      cal_wizard_.CurrentStep() == pad_cal_ui::Step::kSweepRim ? &cal_wizard_.Right() : nullptr;

  DrawStickPreview("Left Stick", cal.left, global_left_dz, raw.thumb_lx, raw.thumb_ly, connected,
                   left_sweep);
  ImGui::SameLine(0.0f, display::MenuPx(24.0f, ImGui::GetFontSize()));
  DrawStickPreview("Right Stick", cal.right, global_right_dz, raw.thumb_rx, raw.thumb_ry, connected,
                   right_sweep);

  const float slider_w = display::MenuPx(190.0f, ImGui::GetFontSize());
  int ldz = static_cast<int>(cal.left.deadzone_pct);
  ImGui::SetNextItemWidth(slider_w);
  if (ImGui::SliderInt("Left stick deadzone", &ldz, 0, rex::hid::kMaxDeadzonePct,
                       ldz == 0 ? "Off" : "%d%%")) {
    cal.left.deadzone_pct = static_cast<rex::u8>(std::clamp(ldz, 0, int(rex::hid::kMaxDeadzonePct)));
    ApplyAndSaveCalibration(hid, cal, false);
  }
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    ApplyAndSaveCalibration(hid, cal, true);
  }

  int rdz = static_cast<int>(cal.right.deadzone_pct);
  ImGui::SetNextItemWidth(slider_w);
  if (ImGui::SliderInt("Right stick deadzone", &rdz, 0, rex::hid::kMaxDeadzonePct,
                       rdz == 0 ? "Off" : "%d%%")) {
    cal.right.deadzone_pct =
        static_cast<rex::u8>(std::clamp(rdz, 0, int(rex::hid::kMaxDeadzonePct)));
    ApplyAndSaveCalibration(hid, cal, false);
  }
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    ApplyAndSaveCalibration(hid, cal, true);
  }

  const bool wizard_active = cal_wizard_.Active();
  ImGui::BeginDisabled(!connected || wizard_active);
  if (ImGui::Button("Re-center sticks")) {
    rex::hid::PadCalibration updated = cal;
    const bool ok_l = rex::hid::CaptureStickCenter(raw.thumb_lx, raw.thumb_ly, &updated.left);
    const bool ok_r = rex::hid::CaptureStickCenter(raw.thumb_rx, raw.thumb_ry, &updated.right);
    if (ok_l && ok_r) {
      ApplyAndSaveCalibration(hid, updated, true);
      cal = updated;
      cal_note_ok_ = true;
      cal_note_ = "Stick centers updated.";
    } else {
      cal_note_ok_ = false;
      cal_note_ = "Release both sticks to neutral before re-centering.";
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Full stick calibration...")) {
    listen_ = Listen::kNone;
    cal_note_.clear();
    cal_wizard_.Start(raw.buttons);
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(wizard_active || cal.IsDefault());
  if (ImGui::Button("Reset sticks & triggers")) {
    ApplyAndSaveCalibration(hid, rex::hid::PadCalibration{}, true);
    cal = rex::hid::PadCalibration{};
    cal_note_ok_ = true;
    cal_note_ = "Stick and trigger calibration reset to defaults.";
  }
  ImGui::EndDisabled();

  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped(
      "Release both sticks for a quick re-center. Use Full stick calibration for very worn sticks "
      "that drift or don't reach the edges.");
  ImGui::PopStyleColor();

  if (cal_wizard_.Active()) {
    ImGui::Spacing();
    if (cal_wizard_.CurrentStep() == pad_cal_ui::Step::kHoldCenter) {
      ImGui::PushStyleColor(ImGuiCol_Text, kNoteColor);
      ImGui::TextWrapped(
          "Step 1/2: Release both sticks to their resting position, then click Next (or press A).");
      ImGui::PopStyleColor();
      ImGui::TextDisabled("Raw left: (%d, %d)   Raw right: (%d, %d)", int(raw.thumb_lx),
                          int(raw.thumb_ly), int(raw.thumb_rx), int(raw.thumb_ry));
      if (!cal_wizard_.Warning().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
        ImGui::TextWrapped("%s", cal_wizard_.Warning().c_str());
        ImGui::PopStyleColor();
      }
      ImGui::BeginDisabled(!connected);
      if (ImGui::Button("Next (A)##cal_next")) {
        const pad_cal_ui::RawSample sample{raw.buttons, raw.thumb_lx, raw.thumb_ly, raw.thumb_rx,
                                           raw.thumb_ry};
        apply_sweep_result(cal_wizard_.Advance(sample));
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Button("Cancel (B / Esc)##cal_cancel1")) {
        cal_wizard_.Cancel();
        cal_note_ok_ = true;
        cal_note_ = "Calibration cancelled.";
      }
    } else if (cal_wizard_.CurrentStep() == pad_cal_ui::Step::kSweepRim) {
      ImGui::PushStyleColor(ImGuiCol_Text, kNoteColor);
      ImGui::TextWrapped(
          "Step 2/2: Slowly rotate the sticks in full circles along the outer edge, then click "
          "Save (or press A).");
      ImGui::PopStyleColor();
      ImGui::TextColored(cal_wizard_.Left().Ready() ? kDoneColor : kNoteColor, "Left stick: %s",
                         cal_wizard_.Left().Ready() ? "Ready" : "Rotate full circle");
      ImGui::SameLine(0.0f, display::MenuPx(18.0f, ImGui::GetFontSize()));
      ImGui::TextColored(cal_wizard_.Right().Ready() ? kDoneColor : kNoteColor, "Right stick: %s",
                         cal_wizard_.Right().Ready() ? "Ready" : "Rotate full circle");
      ImGui::BeginDisabled(!connected);
      if (ImGui::Button("Save (A)##cal_save")) {
        const pad_cal_ui::RawSample sample{raw.buttons, raw.thumb_lx, raw.thumb_ly, raw.thumb_rx,
                                           raw.thumb_ry};
        apply_sweep_result(cal_wizard_.Advance(sample));
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Button("Cancel (B / Esc)##cal_cancel2")) {
        cal_wizard_.Cancel();
        cal_note_ok_ = true;
        cal_note_ = "Calibration cancelled.";
      }
    }
  } else if (!cal_note_.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, cal_note_ok_ ? kDoneColor : kErrorColor);
    ImGui::TextWrapped("%s", cal_note_.c_str());
    ImGui::PopStyleColor();
  }

  ImGui::Spacing();
  int lt = static_cast<int>(cal.left_trigger_threshold);
  ImGui::SetNextItemWidth(slider_w);
  if (ImGui::SliderInt("LT actuation threshold", &lt, 0, rex::hid::kMaxTriggerThreshold,
                       lt == 0 ? "Default" : "%d")) {
    cal.left_trigger_threshold =
        static_cast<rex::u8>(std::clamp(lt, 0, int(rex::hid::kMaxTriggerThreshold)));
    ApplyAndSaveCalibration(hid, cal, false);
  }
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    ApplyAndSaveCalibration(hid, cal, true);
  }
  ImGui::SameLine();
  DrawTriggerBar(raw.left_trigger, cal.left_trigger_threshold, connected);

  int rt = static_cast<int>(cal.right_trigger_threshold);
  ImGui::SetNextItemWidth(slider_w);
  if (ImGui::SliderInt("RT actuation threshold", &rt, 0, rex::hid::kMaxTriggerThreshold,
                       rt == 0 ? "Default" : "%d")) {
    cal.right_trigger_threshold =
        static_cast<rex::u8>(std::clamp(rt, 0, int(rex::hid::kMaxTriggerThreshold)));
    ApplyAndSaveCalibration(hid, cal, false);
  }
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    ApplyAndSaveCalibration(hid, cal, true);
  }
  ImGui::SameLine();
  DrawTriggerBar(raw.right_trigger, cal.right_trigger_threshold, connected);
}

void MenuDialog::DrawKeyboardSection() {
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

  if (ImGui::BeginTable("keys", 2,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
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
        CancelCalibrationWizard();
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

void MenuDialog::DrawFreeCameraSection() {
  const bool online_locked = SessionLocked();
  bool enabled = rex::cvar::Query<bool>("doa4_freecam_enabled");
  ImGui::BeginDisabled(online_locked);
  if (ImGui::Checkbox("Enable Free Camera (offline only)", &enabled)) {
    if (SetPresentationSetting("doa4_freecam_enabled", enabled ? "true" : "false", false)) {
      freecam::runtime::ReloadSettingsFromCvars();
      REXLOG_INFO("[doa4][FREECAM] doa4_freecam_enabled = {}", enabled);
    }
  }
  ImGui::EndDisabled();
  if (online_locked) {
    ImGui::SameLine();
    ImGui::TextDisabled("(disabled during online sessions)");
  }

  bool pause_on_enter = rex::cvar::Query<bool>("doa4_freecam_pause_on_enter");
  ImGui::BeginDisabled(online_locked);
  if (ImGui::Checkbox("Pause match on Free Camera activation", &pause_on_enter)) {
    if (SetPresentationSetting("doa4_freecam_pause_on_enter", pause_on_enter ? "true" : "false", false)) {
      freecam::runtime::ReloadSettingsFromCvars();
      REXLOG_INFO("[doa4][FREECAM] doa4_freecam_pause_on_enter = {}", pause_on_enter);
    }
  }
  ImGui::EndDisabled();

  // Look sensitivity slider (live-updating while dragging, persisted on release).
  ImGui::PushID("freecam_look_sens");
  int look_sens = rex::cvar::Query<int32_t>("doa4_freecam_look_sens");
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Look sensitivity");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(display::MenuPx(kVolumeSliderWidth, ImGui::GetFontSize()));
  if (ImGui::SliderInt("##look_sens", &look_sens, freecam::kLookSensPercentMin,
                       freecam::kLookSensPercentMax, "%d %%", ImGuiSliderFlags_AlwaysClamp)) {
    if (rex::cvar::SetFlagByName("doa4_freecam_look_sens", std::to_string(look_sens))) {
      freecam::runtime::ReloadSettingsFromCvars();
    } else {
      status_ = fmt::format("Could not set doa4_freecam_look_sens to {}.", look_sens);
    }
  }
  if (ImGui::IsItemDeactivatedAfterEdit() && !online_locked) {
    const int saved_sens = rex::cvar::Query<int32_t>("doa4_freecam_look_sens");
    std::string error = SaveTomlKey(host_.config_path, "doa4_freecam_look_sens", std::to_string(saved_sens));
    if (error.empty()) {
      status_.clear();
      REXLOG_INFO("[doa4][FREECAM] doa4_freecam_look_sens = {} saved", saved_sens);
    } else {
      status_ = "Could not save settings: " + error;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Reset")) {
    if (SetPresentationSetting("doa4_freecam_look_sens",
                               std::to_string(freecam::kLookSensPercentDefault), false)) {
      freecam::runtime::ReloadSettingsFromCvars();
    }
  }
  ImGui::PopID();

  rex::netplay::IHidTitleControl* hid = HidControl();
  const rex::netplay::RawPadReading reading =
      hid ? hid->GetRawPadState(static_cast<uint32_t>(slot_)) : rex::netplay::RawPadReading{};
  const bool pad_ok = pad_connected_ && reading.status == rex::netplay::RawPadStatus::kOk;
  const ImGuiStyle& style = ImGui::GetStyle();
  const float clear_w = ImGui::CalcTextSize(kHotkeysClear).x + style.FramePadding.x * 2;
  const float col0_w = display::MenuPx(170.0f, ImGui::GetFontSize());

  if (ImGui::CollapsingHeader("Free Camera controller bindings")) {
    freecam::PadBindTable pad_binds = freecam::runtime::GetPadBinds();
    if (ImGui::BeginTable("freecam_pad", 2,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
      ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, col0_w);
      ImGui::TableSetupColumn("Button");
      for (size_t row = 0; row < size_t(freecam::PadAction::kCount); ++row) {
        const auto act = static_cast<freecam::PadAction>(row);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(freecam::PadActionLabel(act));
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(400 + row));
        const bool listening = listen_ == Listen::kFreeCamPad && listen_row_ == row;
        const char* text = listening ? kPadListenText : freecam::PadTokenLabel(pad_binds.bind[row]);
        const bool is_toggle = act == freecam::PadAction::kToggleFreeCam;
        const float chord_w = is_toggle ? (ImGui::CalcTextSize("L3+R3").x + style.FramePadding.x * 2 + style.ItemSpacing.x) : 0.0f;
        const float btn_w = std::max(1.0f, ImGui::GetContentRegionAvail().x - clear_w - style.ItemSpacing.x - chord_w);
        if (ImGui::Button(text, ImVec2(btn_w, 0.0f)) && !listening) {
          StartFreeCamPadListen(row, pad_ok ? &reading.state : nullptr);
        }
        if (is_toggle) {
          ImGui::SameLine();
          if (ImGui::Button("L3+R3")) {
            listen_ = Listen::kNone;
            freecam::AssignPadBind(&pad_binds, act, freecam::PadToken::kL3R3Chord);
            SaveFreeCamPadBinds(pad_binds);
          }
        }
        ImGui::SameLine();
        if (ImGui::Button(kHotkeysClear)) {
          listen_ = Listen::kNone;
          freecam::AssignPadBind(&pad_binds, act, freecam::PadToken::kNone);
          SaveFreeCamPadBinds(pad_binds);
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (ImGui::Button("Reset Free Camera controller")) {
      listen_ = Listen::kNone;
      SaveFreeCamPadBinds(freecam::DefaultPadBinds());
    }
  }

  if (ImGui::CollapsingHeader("Free Camera keyboard bindings")) {
    const std::string fc_key = HotkeyKey(hotkeys::kFreeCam);
    const std::string photo_key = HotkeyKey(hotkeys::kPhoto);
    const std::string note = fmt::format(
        "Toggle Free Camera ({}) and Take Photo ({}) are in Hotkeys below. Right-mouse drag looks.",
        fc_key.empty() ? "unbound" : fc_key, photo_key.empty() ? "unbound" : photo_key);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", note.c_str());
    ImGui::PopStyleColor();
    freecam::KeyBindTable key_binds = freecam::runtime::GetKeyBinds();
    if (ImGui::BeginTable("freecam_key", 2,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
      ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, col0_w);
      ImGui::TableSetupColumn("Key");
      for (size_t row = 0; row < size_t(freecam::KeyAction::kCount); ++row) {
        const auto act = static_cast<freecam::KeyAction>(row);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(freecam::KeyActionLabel(act));
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(500 + row));
        const bool listening = listen_ == Listen::kFreeCamKey && listen_row_ == row;
        const std::string& cur = key_binds.bind[row];
        const std::string text = listening ? kHotkeyListenText : (cur.empty() ? "(none)" : cur);
        const float btn_w = std::max(1.0f, ImGui::GetContentRegionAvail().x - clear_w - style.ItemSpacing.x);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        const bool clicked = ImGui::Button(text.c_str(), ImVec2(btn_w, 0.0f));
        ImGui::PopItemFlag();
        if (clicked && !listening) {
          CancelCalibrationWizard();
          listen_ = Listen::kFreeCamKey;
          listen_row_ = row;
        }
        ImGui::SameLine();
        if (ImGui::Button(kHotkeysClear)) {
          listen_ = Listen::kNone;
          freecam::AssignKeyBind(&key_binds, act, "");
          SaveFreeCamKeyBinds(key_binds);
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (ImGui::Button("Reset Free Camera keyboard")) {
      listen_ = Listen::kNone;
      SaveFreeCamKeyBinds(freecam::DefaultKeyBinds());
    }
  }
}

void MenuDialog::DrawOnlineChatSection() {
  const ImGuiStyle& style = ImGui::GetStyle();
  const float clear_w = ImGui::CalcTextSize(kHotkeysClear).x + style.FramePadding.x * 2;
  const float esc_w = ImGui::CalcTextSize("Esc").x + style.FramePadding.x * 2;
  const float col0_w = display::MenuPx(kTableFirstColumnWidth, ImGui::GetFontSize());
  const bool mnk_mode = rex::cvar::Query<bool>("mnk_mode");
  const std::string open_cfg = rex::cvar::Query<std::string>("doa4_chat_open_key");
  const std::string close_cfg = rex::cvar::Query<std::string>("doa4_chat_close_key");
  const std::string close_resolved = online_chat::ResolveCloseChatKey(close_cfg);

  if (ImGui::BeginTable("online_chat_keys", 2,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, col0_w);
    ImGui::TableSetupColumn("Key");

    // Row 0: Open chat
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted("Open chat");
    ImGui::TableNextColumn();
    ImGui::PushID(600);
    {
      const bool listening = listen_ == Listen::kChatOpenKey;
      const std::string text = listening ? kHotkeyListenText : online_chat::OpenChatDisplayLabel(open_cfg, mnk_mode);
      const float btn_w = std::max(1.0f, ImGui::GetContentRegionAvail().x - clear_w - style.ItemSpacing.x);
      ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
      const bool clicked = ImGui::Button(text.c_str(), ImVec2(btn_w, 0.0f));
      ImGui::PopItemFlag();
      if (clicked && !listening) {
        CancelCalibrationWizard();
        listen_ = Listen::kChatOpenKey;
        listen_row_ = 0;
      }
      ImGui::SameLine();
      if (ImGui::Button(kHotkeysClear)) {
        listen_ = Listen::kNone;
        status_.clear();
        SetAndSave("doa4_chat_open_key", "none", true);
      }
    }
    ImGui::PopID();

    // Row 1: Close chat
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted("Close chat");
    ImGui::TableNextColumn();
    ImGui::PushID(601);
    {
      const bool listening = listen_ == Listen::kChatCloseKey;
      const std::string text = listening ? kHotkeyListenText
                                         : (close_resolved.empty() ? "(none)" : hotkeys::KeyText(close_resolved));
      const float btn_w =
          std::max(1.0f, ImGui::GetContentRegionAvail().x - esc_w - clear_w - style.ItemSpacing.x * 2.0f);
      ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
      const bool clicked = ImGui::Button(text.c_str(), ImVec2(btn_w, 0.0f));
      ImGui::PopItemFlag();
      if (clicked && !listening) {
        CancelCalibrationWizard();
        listen_ = Listen::kChatCloseKey;
        listen_row_ = 1;
      }
      ImGui::SameLine();
      if (ImGui::Button("Esc")) {
        listen_ = Listen::kNone;
        const std::string open_resolved = online_chat::ResolveOpenChatKey(open_cfg, mnk_mode);
        const auto check = online_chat::ValidateCloseChatKey("Escape", open_resolved, SameKeyName);
        if (check.ok) {
          status_.clear();
          SetAndSave("doa4_chat_close_key", "Escape", true);
        } else {
          status_ = check.error;
        }
      }
      ImGui::SameLine();
      if (ImGui::Button(kHotkeysClear)) {
        listen_ = Listen::kNone;
        status_.clear();
        SetAndSave("doa4_chat_close_key", "none", true);
      }
    }
    ImGui::PopID();

    ImGui::EndTable();
  }
  if (ImGui::Button("Reset Online Chat keys")) {
    listen_ = Listen::kNone;
    status_.clear();
    SetAndSave("doa4_chat_open_key", "", true);
    SetAndSave("doa4_chat_close_key", "Escape", true);
  }
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped(
      "Press Enter while typing to send (or close if empty). Default Open key switches to T when "
      "Keyboard-as-controller is enabled.");
  ImGui::PopStyleColor();
}

void MenuDialog::DrawHotkeysSection() {
  if (ImGui::BeginTable("hotkeys", 2,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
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
        CancelCalibrationWizard();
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
  {
    const bool hide_dups_running = duplicate_costumes::Running();
    bool saved = rex::cvar::Query<bool>("doa4_hide_duplicate_costumes");
    ImGui::BeginDisabled(extras_locked || vanilla_running);
    if (ImGui::Checkbox(kHideDuplicateCostumesLabel, &saved)) {
      if (SetPresentationSetting("doa4_hide_duplicate_costumes", saved ? "true" : "false", false)) {
        REXLOG_INFO("[doa4][DUPES] doa4_hide_duplicate_costumes = {}: saved for the next start", saved);
      }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", kHideDuplicateCostumesNote);
    ImGui::PopStyleColor();
    if (!vanilla_running && rex::cvar::Query<bool>("doa4_hide_duplicate_costumes") != hide_dups_running) {
      ImGui::TextColored(kNoteColor, "Applies after a restart");
      ImGui::SameLine();
      ImGui::BeginDisabled(extras_locked);
      if (ImGui::Button("Restart now##hide_dups")) {
        Restart(online_view::Control::kExtras);
      }
      ImGui::EndDisabled();
      if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
        ImGui::TextColored(kErrorColor, "%s", warning);
      }
    }
  }

  if (ImGui::CollapsingHeader("Overlays", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID("overlays");
    DrawOverlaySettings();
    ImGui::PopID();
    ImGui::Spacing();
  }

  if (ImGui::CollapsingHeader("Unlocks", ImGuiTreeNodeFlags_DefaultOpen)) {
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
#if defined(DOA4_ROLLBACK)
          // T15g fix 2 G2: a UI-thread guest write at a wall-clock moment (ApplyUnlock): the window is marked changed,
          // after the write, as SyncCostumeCounts does (T15g fix 1 F4). A false return wrote nothing (it returns before
          // ApplyUnlock, doa4_extras.cpp). A write racing an in-flight Load is not prevented (F4's cost).
          doa4::rb::NoteWindowChanged();
#endif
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
    ImGui::Spacing();
  }

  if (ImGui::CollapsingHeader("Game tweaks & Extra costumes", ImGuiTreeNodeFlags_DefaultOpen)) {
    const bool rpo_room_locked = host_.rpo_in_room && host_.rpo_in_room();
    for (const size_t i : tweaks::kMenuOrder) {
      const tweaks::Tweak& tweak = tweaks::AllTweaks()[i];
      if (i == tweaks::kHelenaOpera) {
        {
          bool story_rnd = rex::cvar::Query<bool>("doa4_story_random_cpu_costumes");
          ImGui::BeginDisabled(extras_locked || vanilla_running);
          if (ImGui::Checkbox(kStoryRandomCpuCostumesLabel, &story_rnd)) {
            if (SetPresentationSetting("doa4_story_random_cpu_costumes", story_rnd ? "true" : "false", false)) {
              REXLOG_INFO("[doa4][CPU-COSTUMES] doa4_story_random_cpu_costumes = {}", story_rnd);
            }
          }
          ImGui::EndDisabled();
          ImGui::Indent();
          ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
          ImGui::TextWrapped("%s", kStoryRandomCpuCostumesNote);
          ImGui::PopStyleColor();
          ImGui::Unindent();
        }
        ImGui::SeparatorText("Extra costumes");
        DrawEarnedExtras(extras_locked || rpo_room_locked);
        ImGui::TextWrapped("%s", unlocks::EarnedExtras()
                                     ? "Added after each character's own costumes, to be earned like them. "
                                       "Re-enter character select to see the change."
                                     : "Added after each character's own costumes. Turning one on also unlocks that "
                                       "character's other costumes. Re-enter character select to see the change.");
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
    ImGui::Spacing();
  }

  if (ImGui::CollapsingHeader("Physics", ImGuiTreeNodeFlags_DefaultOpen)) {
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
    ImGui::Spacing();
  }

  if (ImGui::CollapsingHeader("Discord", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID("discord");
    DrawDiscordSettings();
    ImGui::PopID();
    ImGui::Spacing();
  }

  if (ImGui::CollapsingHeader("Imported costumes", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::SeparatorText("DOAX2 swimsuits");
    ImGui::TextWrapped("%s", host_.suits_summary.empty() ? "DOAX2 swimsuits: none imported" : host_.suits_summary.c_str());
    for (const std::string& note : host_.suits_notes) ImGui::TextColored(kErrorColor, "%s", note.c_str());
    ImGui::TextWrapped("Imported suits come after each character's own and extra costumes.");
    DrawSuitsImport();
    DrawDoa2uImport();
    DrawDoa3Import();
  }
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
  hooks.import_label = "Import DOA2U (NTSC) costumes...";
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
  gate.doa3_import_busy = host_.doa3_import && host_.doa3_import->busy();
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

void MenuDialog::DrawDoa3Import() {
  if (!host_.doa3_import) return;
  doa3_import::Flow& flow = *host_.doa3_import;
  const MenuHost::Doa3ImportInfo info = host_.doa3_import_info ? host_.doa3_import_info() : MenuHost::Doa3ImportInfo{};
  doa3_import::DrawHooks hooks;
  hooks.defer = GuardedDefer();
  hooks.start_import = [this] { StartDoa3Import(); };
  hooks.import_label = "Import DOA3 (Japan) costumes...";
  hooks.restart = [this] { Restart(online_view::Control::kUpdateRestart); };  // the session lock applies as for the update's
  hooks.enabled = Doa3ImportEnabled(&hooks.disabled_text);
  if (!info.swap_problem.empty()) hooks.notes.push_back(info.swap_problem);
  // A ready import in this process supersedes the older-importer note (it replaces what that note is about).
  const bool ready = flow.stage() == doa3_import::Stage::kResult && flow.result() &&
                     flow.result()->outcome == doa3_import::Outcome::kReady;
  if (!info.reimport_note.empty() && !ready) hooks.notes.push_back(info.reimport_note);
  ImGui::Spacing();
  doa3_import::DrawDoa3Import(flow, hooks);
}

bool MenuDialog::Doa3ImportEnabled(std::string* why) const {
  online_view::Doa3ImportGate gate;
  gate.flow = host_.doa3_import != nullptr;
  gate.windows = doa3_import::kWindows;
  gate.busy = gate.flow && host_.doa3_import->busy();
  gate.doa2u_import_busy = host_.doa2u_import && host_.doa2u_import->busy();
  gate.vanilla = vanilla::Running();
  gate.session_locked = Locked(online_view::Control::kExtras);
  std::optional<online_view::In> in;
  if (host_.online.state) in = host_.online.state(false);
  gate.online = in ? &*in : nullptr;
  gate.lobby = host_.doa3_lobby;
  const std::string reason = online_view::Doa3ImportDisabledWhy(gate);
  if (why) *why = reason;
  return reason.empty();
}

void MenuDialog::StartDoa3Import() {
  if (!host_.doa3_import) return;
  std::string why;
  if (!Doa3ImportEnabled(&why)) {
    REXLOG_INFO("[doa4][DOA3-IMPORT] import: start refused: {}", why);
    return;
  }
  const MenuHost::Doa3ImportInfo info = host_.doa3_import_info ? host_.doa3_import_info() : MenuHost::Doa3ImportInfo{};
  if (info.game_root.empty() || info.user_data.empty()) {
    REXLOG_INFO("[doa4][DOA3-IMPORT] import: start refused: the game files or the user data folder is not known yet");
    return;
  }
  REXLOG_INFO("[doa4][DOA3-IMPORT] import: game files {}, user data {}", Utf8(info.game_root), Utf8(info.user_data));
  host_.doa3_import->Start(info.game_root, info.user_data, info.exe_folder);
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
#if defined(DOA4_ROLLBACK)
  // T15g fix 2 G2: as the unlock's (WipeUnlocks wrote; a true "nothing to wipe" wrote nothing and is marked anyway,
  // cautious). A false return wrote nothing (it returns before WipeUnlocks, doa4_extras.cpp).
  doa4::rb::NoteWindowChanged();
#endif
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

void MenuDialog::DrawFriendsTab(const friends_view::In& in, const friends_view::View& view) {
  friends_tab_.Draw(
      host_.friends, in, view,
      [this](std::string_view name, std::string_view value, bool quote) { return SaveThenSet(name, value, quote); });
}

void MenuDialog::DrawAchievementsTab() {
  const rex::ui::Style default_style{};
  const rex::ui::Style& overlay_style = ui() ? ui()->GetStyle() : default_style;
  const rex::ui::AchievementsStyle& style = overlay_style.achievements;
  const rex::ui::Metrics& metrics = overlay_style.metrics;

  const auto maybe_items = host_.list_achievements ? host_.list_achievements()
                                                   : std::optional<std::vector<achievements::Item>>{};
  if (!maybe_items) {
    achievement_icons_.reset();
    ImGui::TextUnformatted("No title is running.");
    return;
  }

  const std::vector<achievements::Item>& items = *maybe_items;
  const achievements::Summary summary = achievements::Summarize(items);

  ImGui::PushStyleColor(ImGuiCol_Text, rex::ui::ToImVec4(style.header_text));
  ImGui::Text("%d / %d unlocked", summary.unlocked, summary.total);
  ImGui::PopStyleColor();
  ImGui::SameLine();
  ImGui::TextColored(rex::ui::ToImVec4(style.badge_gamerscore), "%dG / %dG", summary.earned_gs, summary.total_gs);

  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, rex::ui::ToImVec4(style.progress_bar));
  ImGui::ProgressBar(summary.progress, ImVec2(-FLT_MIN, 6.0f), "");
  ImGui::PopStyleColor();

  ImGui::TextDisabled("Unlock progress is saved automatically");
  ImGui::Separator();
  ImGui::Spacing();

  if (items.empty()) {
    ImGui::TextDisabled("No achievements registered for this title.");
    return;
  }

  if (!achievement_icons_) achievement_icons_ = std::make_unique<AchievementIconCache>();

  const float display_h = ImGui::GetIO().DisplaySize.y;
  const float list_h = std::clamp(display_h * 0.48f, 220.0f, 440.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.item_spacing.x, style.item_spacing.y));
  if (ImGui::BeginChild("##menu_achlist", ImVec2(0.0f, list_h), false)) {
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    for (const achievements::Item& a : items) {
      const bool is_unlocked = a.unlocked;
      ImGui::PushID(static_cast<int>(a.id));

      draw_list->ChannelsSplit(2);
      draw_list->ChannelsSetCurrent(1);

      const float row_start_y = ImGui::GetCursorScreenPos().y;
      const float pad = 4.0f;
      ImGui::Dummy(ImVec2(0.0f, pad * 0.5f));

      ImTextureData* icon = achievement_icons_->Get(a.image_id, host_.load_achievement_icon);
      if (icon) {
        const rex::ui::Color tint = is_unlocked ? style.unlocked_icon_tint : style.locked_icon_tint;
        ImGui::ImageWithBg(icon->GetTexRef(), ImVec2(metrics.icon_size, metrics.icon_size),
                           ImVec2(0, 0), ImVec2(1, 1), rex::ui::ToImVec4(rex::ui::colors::kTransparent),
                           rex::ui::ToImVec4(tint));
      } else {
        ImGui::Dummy(ImVec2(metrics.icon_size, metrics.icon_size));
      }
      ImGui::SameLine();

      ImGui::BeginGroup();
      const char* marker = is_unlocked ? "[*]" : "[ ]";
      const ImVec4 title_color = rex::ui::ToImVec4(is_unlocked ? style.unlocked_title : style.locked_title);
      ImGui::TextColored(title_color, "%s", marker);
      ImGui::SameLine();
      ImGui::TextColored(rex::ui::ToImVec4(style.badge_gamerscore), "%uG", a.gamerscore);
      ImGui::SameLine();
      ImGui::TextColored(title_color, "%s", a.label.c_str());

      ImGui::PushStyleColor(ImGuiCol_Text,
                            rex::ui::ToImVec4(is_unlocked ? style.unlocked_desc : style.locked_desc));
      ImGui::TextWrapped("%s", a.description.c_str());
      ImGui::PopStyleColor();
      ImGui::EndGroup();

      ImGui::Dummy(ImVec2(0.0f, pad * 0.5f));
      const float row_end_y = ImGui::GetCursorScreenPos().y;

      if (is_unlocked) {
        draw_list->ChannelsSetCurrent(0);
        const float x0 = ImGui::GetWindowPos().x + 2.0f;
        const float x1 = x0 + ImGui::GetWindowSize().x - 4.0f;
        draw_list->AddRectFilled(ImVec2(x0, row_start_y), ImVec2(x1, row_end_y),
                                 ImGui::GetColorU32(rex::ui::ToImVec4(style.row_unlocked_bg)),
                                 metrics.row_rounding);
      }
      draw_list->ChannelsMerge();

      ImGui::Separator();
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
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

// "Earn extra costumes" (doa4_earned_extra_costumes, doa4_unlocks.h SetEarnedExtras): live, offline only. Locked near a
// session like the other Extras rows; saved like a presentation setting (host-only, never carried).
void MenuDialog::DrawEarnedExtras(bool locked) {
  bool on = rex::cvar::Query<bool>("doa4_earned_extra_costumes");
  ImGui::BeginDisabled(locked);
  if (ImGui::Checkbox(kEarnedExtrasLabel, &on) &&
      SetPresentationSetting("doa4_earned_extra_costumes", on ? "true" : "false", false)) {
    unlocks::SetEarnedExtras(on);
    REXLOG_INFO("[doa4][EXTRAS] earn extra costumes: {}", on ? "on" : "off");
  }
  ImGui::EndDisabled();
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped(
      "On: the extra costumes below, the DOAX2 swimsuits and the DOA2U and DOA3 outfits each unlock one at a time, in list "
      "order, by clearing Story Mode and Time Attack with that character, as the game's own costumes do. Turning on "
      "an extra costume no longer unlocks all of that character's costumes, or Helena herself. Costumes already "
      "unlocked stay unlocked.");
  ImGui::PopStyleColor();
}

// Not locked in a session: a session skips every movie on both PCs whatever the box says (doa4_intro_skip.h).
void MenuDialog::DrawIntroSettings() {
  bool skip = rex::cvar::Query<bool>("doa4_skip_intro");
  if (ImGui::Checkbox(kSkipIntroLabel, &skip)) SetSkipIntro(skip);
  ImGui::TextDisabled("%s", kSkipIntroNote);
  // Read live by the story-ending hook (doa4_ultrawide.h, story_skip): no restart.
  bool endings = rex::cvar::Query<bool>("doa4_skippable_endings");
  if (ImGui::Checkbox(kSkippableEndingsLabel, &endings)) {
    SetPresentationSetting("doa4_skippable_endings", endings ? "true" : "false", false);
  }
  ImGui::TextDisabled("%s", kSkippableEndingsNote);
}

// The aspect ratio (doa4_ultrawide.h): saved for the next start, like the render scale; the running process keeps the ratio
// it latched. A match process always runs 16:9, so there the choice is only shown, locked.
void MenuDialog::DrawAspectSettings() {
  namespace uw = ultrawide;
  ImGui::SeparatorText("Aspect ratio");
  ImGui::PushID("aspect");
  const uw::Aspect saved = uw::AspectFromText(rex::cvar::Query<std::string>("doa4_aspect_ratio"));
  const bool locked = SessionLocked() || !uw::Lobby();
  ImGui::BeginDisabled(locked);
  for (int i = 0; i < uw::kAspectCount; ++i) {
    if (i) ImGui::SameLine();
    const uw::Aspect a = uw::Aspect(i);
    if (ImGui::RadioButton(uw::kAspectLabels[i], saved == a) && saved != a) {
      std::string error = SaveTomlKey(host_.config_path, "doa4_aspect_ratio", TomlString(uw::kAspectLabels[i]));
      if (error.empty() && rex::cvar::SetFlagByName("doa4_aspect_ratio", uw::kAspectLabels[i])) {
        status_.clear();
        REXLOG_INFO("[doa4][UI] doa4_aspect_ratio = {} saved for the next start", uw::kAspectLabels[i]);
      } else {
        status_ = error.empty() ? std::string("Could not set the aspect ratio.") : "Could not save settings: " + error;
      }
    }
  }
  ImGui::EndDisabled();
  if (SessionLocked() && uw::Lobby()) ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
  for (const char* line : kAspectNote) ImGui::TextDisabled("%s", line);
  ImGui::TextDisabled("%s", kAspectMatchNote);
  if (uw::Lobby() && saved != uw::Running()) {
    ImGui::TextColored(kNoteColor, "Applies after a restart (running at %s).", uw::AspectText(uw::Running()));
    ImGui::BeginDisabled(Locked(online_view::Control::kVideoRestart));
    if (ImGui::Button("Restart now")) Restart(online_view::Control::kVideoRestart);
    ImGui::EndDisabled();
    if (Locked(online_view::Control::kVideoRestart)) ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
    if (host_.extras) {
      if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) ImGui::TextColored(kErrorColor, "%s", warning);
    }
  }
  ImGui::PopID();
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

void MenuDialog::DrawOverlaySettings() {
  bool show_hitboxes = rex::cvar::Query<bool>("doa4_show_hitboxes");
  const frame_data::DisplayMode fd_mode =
      frame_data::ParseDisplayMode(rex::cvar::Query<std::string>("doa4_frame_data"));

  ImGui::BeginDisabled(!host_.guest);
  if (ImGui::Checkbox("Show hitboxes / hurtboxes (F10)###show_hitboxes", &show_hitboxes)) {
    if (SetPresentationSetting("doa4_show_hitboxes", show_hitboxes ? "true" : "false", false) &&
        host_.set_hitboxes && host_.defer) {
      host_.defer([fn = host_.set_hitboxes, show_hitboxes] { fn(show_hitboxes); });
    }
  }
  ImGui::SameLine(0.0f, display::MenuPx(18.0f, ImGui::GetFontSize()));
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(FrameDataLabel().c_str());
  ImGui::SameLine();
  ImGui::SetNextItemWidth(display::MenuPx(140.0f, ImGui::GetFontSize()));
  if (ImGui::BeginCombo("##frame_data_mode", frame_data::DisplayModeLabel(fd_mode))) {
    constexpr frame_data::DisplayMode kModes[] = {
        frame_data::DisplayMode::kOff,
        frame_data::DisplayMode::kSimple,
        frame_data::DisplayMode::kDetailed,
    };
    for (frame_data::DisplayMode m : kModes) {
      const bool selected = (fd_mode == m);
      if (ImGui::Selectable(frame_data::DisplayModeLabel(m), selected) && !selected) {
        if (SetPresentationSetting("doa4_frame_data", frame_data::DisplayModeName(m), true) &&
            host_.set_frame_data && host_.defer) {
          host_.defer([fn = host_.set_frame_data, m] { fn(m); });
        }
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine(0.0f, display::MenuPx(12.0f, ImGui::GetFontSize()));
  bool fd_tint = rex::cvar::Query<bool>("doa4_frame_data_tint");
  ImGui::BeginDisabled(fd_mode == frame_data::DisplayMode::kOff);
  if (ImGui::Checkbox("3D fighter tint###frame_data_tint", &fd_tint)) {
    if (SetPresentationSetting("doa4_frame_data_tint", fd_tint ? "true" : "false", false) &&
        host_.set_frame_data_tint && host_.defer) {
      host_.defer([fn = host_.set_frame_data_tint, fd_tint] { fn(fd_tint); });
    }
  }
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  ImGui::TextDisabled("Red = hitbox, yellow = hurtbox.");
  ImGui::TextDisabled("Frame data: shows startup and +/- frame advantage (blue = plus, red = recovering).");
}

void MenuDialog::DrawPlayerNameSettings() {
  if (!local_name_seeded_) {
    local_name_seeded_ = true;
    const std::string saved = rex::cvar::Query<std::string>("doa4_player_name");
    std::snprintf(local_name_, sizeof local_name_, "%s", saved.c_str());
  }
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(kLocalNameLabel);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(display::MenuPx(kLocalNameFieldWidth, ImGui::GetFontSize()));
  const bool enter =
      ImGui::InputText("##local_player_name", local_name_, sizeof local_name_, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  const bool clicked = ImGui::Button("Save##local_player_name");
  if (enter || clicked) {
    const std::string_view candidate(local_name_);
    if (!ta_tag_all::IsValidLocalPlayerName(candidate)) {
      local_name_ok_ = false;
      local_name_note_ = kLocalNameBad;
    } else if (SetPresentationSetting("doa4_player_name", candidate, true)) {
      ta_tag_all::ApplyLocalPlayerNameLive(candidate);
      local_name_ok_ = true;
      local_name_note_ = candidate.empty() ? kLocalNameReset : kLocalNameSaved;
    } else {
      local_name_ok_ = false;
      local_name_note_ = status_.empty() ? "Could not save player name." : status_;
    }
  }
  ImGui::TextDisabled("%s", kLocalNameRule);
  if (!local_name_note_.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, local_name_ok_ ? kDoneColor : kErrorColor);
    ImGui::TextWrapped("%s", local_name_note_.c_str());
    ImGui::PopStyleColor();
  }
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
  // Hotkeys Task 4: a pick only on a frame where an option was chosen (HK21: never the live mode as a pick, so drawing the
  // tab never clears a lost exclusive wish); the change rule is display::StepScreenMode's, which the fullscreen hotkey
  // shares (picking Borderless while the wish is still exclusive, entry refused or lost, also clears the wish).
  std::optional<display::ScreenMode> pick;
  ImGui::SetNextItemWidth(display::MenuPx(kDisplayModeComboWidth, ImGui::GetFontSize()));
  if (ImGui::BeginCombo("##mode", kDisplayModes[mode])) {
    constexpr std::array<display::ScreenMode, 3> kModeValues = {
        display::ScreenMode::kWindowed,
        display::ScreenMode::kBorderless,
        display::ScreenMode::kExclusive,
    };
#if defined(_WIN32)
    constexpr int kModeCount = 3;  // Exclusive fullscreen is Windows only
#else
    constexpr int kModeCount = 2;
#endif
    for (int i = 0; i < kModeCount; ++i) {
      const bool selected = int(mode) == i;
      if (ImGui::Selectable(kDisplayModes[i], selected)) pick = kModeValues[i];
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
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
  if (ImGui::CollapsingHeader("General", ImGuiTreeNodeFlags_DefaultOpen)) {
    const auto save_fn = [this](std::string_view name, std::string_view value, bool quote) {
      return SaveThenSet(name, value, quote);
    };
    std::optional<online_view::In> online_in;
    std::optional<online_view::View> online_view_desc;
    if (host_.online.state) {
      online_in = host_.online.state(false);
      online_view_desc = online_view::Describe(*online_in);
      ImGui::SeparatorText("Updates");
      ImGui::PushID("game_updates");
      OnlineTab::DrawUpdateControls(
          host_.online, *online_in, *online_view_desc, save_fn, {},
          [this] { Restart(online_view::Control::kUpdateRestart); },
          host_.extras ? UnsavedUnlocksWarning(*host_.extras) : nullptr,
          /*show_release_notes=*/false, /*show_notice_checkbox=*/false, /*show_inline_version=*/true);
      ImGui::PopID();
    }
    ImGui::SeparatorText("Language");
    ImGui::PushID("language");
    DrawLanguageSettings();
    ImGui::PopID();
    ImGui::SeparatorText("Start-up");
    ImGui::PushID("intro");
    DrawIntroSettings();
    if (online_in && online_view_desc) {
      OnlineTab::DrawUpdateNoticeCheckbox(*online_in, *online_view_desc, save_fn);
    }
    ImGui::PopID();
    if (!rpo::live::NameFieldShown(rpo::live::Started())) {
      ImGui::SeparatorText("Player name");
      ImGui::PushID("player_name");
      DrawPlayerNameSettings();
      ImGui::PopID();
    }
    ImGui::Spacing();
  }
  if (ImGui::CollapsingHeader("Audio", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID("speakers");
    DrawSpeakerSettings();
    ImGui::PopID();
    ImGui::Spacing();
  }
  if (ImGui::CollapsingHeader("Video", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID("video");
    DrawVideoSettings();
    ImGui::PopID();
    ImGui::Spacing();
  }
  if (ImGui::CollapsingHeader("Files & Saves", ImGuiTreeNodeFlags_DefaultOpen)) {
    const std::filesystem::path raw_saved = PathFromUtf8(rex::cvar::Query<std::string>("doa4_game_files"));
    const std::filesystem::path resolved_saved = portable::ResolveSavedPath(host_.exe_dir, raw_saved);
    const std::filesystem::path normalized_now =
        host_.game_files.empty() ? host_.game_files : host_.game_files.lexically_normal();
    const gamefiles::GameTab tab = gamefiles::DescribeGameTab(
        normalized_now, host_.game_files_from_command_line, resolved_saved);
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
    const std::filesystem::path raw_saved_ud = PathFromUtf8(rex::cvar::Query<std::string>("doa4_user_data"));
    const std::filesystem::path resolved_saved_ud = portable::ResolveSavedPath(host_.exe_dir, raw_saved_ud);
    const std::filesystem::path normalized_ud_now =
        host_.user_data.empty() ? host_.user_data : host_.user_data.lexically_normal();
    const std::filesystem::path normalized_ud_saved =
        resolved_saved_ud.empty() ? resolved_saved_ud : resolved_saved_ud.lexically_normal();
    const bool ud_pending = !host_.user_data_from_command_line && !normalized_ud_saved.empty() &&
                            normalized_ud_saved != normalized_ud_now;
    const bool session_locked = Locked(online_view::Control::kGameChange);
    const bool doa2u_busy = host_.doa2u_import && host_.doa2u_import->busy();
    const bool doa3_busy = host_.doa3_import && host_.doa3_import->busy();
    const bool suits_busy = host_.suits_import && host_.suits_import->busy();
    const bool saves_change_disabled =
        host_.user_data_from_command_line || session_locked || doa2u_busy || doa3_busy || suits_busy;
    ImGui::TextWrapped("%s", Utf8(host_.user_data).c_str());
    if (host_.user_data_from_command_line) {
      ImGui::TextWrapped("%s", "Chosen on the command line (--user_data_root).");
    } else if (ud_pending) {
      ImGui::TextWrapped("Next start: %s", Utf8(normalized_ud_saved).c_str());
    }
    ImGui::BeginDisabled(saves_change_disabled);
    if (ImGui::Button("Change...##saves")) {
      const auto log_fn = [](const std::string& line) { REXLOG_INFO("{}", line); };
      if (!online_view::Refuse(online_view::Control::kGameChange, SessionLocked(), "change save folder", &status_,
                               log_fn) &&
          !online_view::RefuseRelaunch(doa2u_busy, "change save folder", &status_, log_fn, doa3_busy) &&
          !suits_busy) {
        void* hwnd = host_.dialog_owner;
        const std::filesystem::path start_dir = ud_pending ? normalized_ud_saved : host_.user_data;
        host_.defer([this, hwnd, start_dir] {
          if (std::optional<std::filesystem::path> chosen =
                  photo::PickFolder(hwnd, start_dir, L"Dead or Alive 4 - choose the save data folder")) {
            const std::string text = portable::FormatSavedPath(host_.exe_dir, *chosen);
            SaveThenSet("doa4_user_data", text, true);
          }
        });
      }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(host_.user_data.empty());
    if (ImGui::Button("Open folder##saves")) {
      host_.defer([close = host_.close_menu, dir = host_.user_data] {
        if (close) close();
        photo::OpenInExplorer(dir);
      });
    }
    ImGui::EndDisabled();
    if (ud_pending) {
      ImGui::SameLine();
      ImGui::BeginDisabled(session_locked || doa2u_busy || doa3_busy || suits_busy);
      if (ImGui::Button("Restart now##saves")) {
        Restart(online_view::Control::kUpdateRestart);
      }
      ImGui::EndDisabled();
    }
    ImGui::TextDisabled("%s", "Takes effect on next start. Existing save files are not moved.");
    if (host_.can_move_portable && host_.move_portable) {
      const bool move_disabled = session_locked || doa2u_busy || doa3_busy || suits_busy;
      ImGui::Spacing();
      ImGui::BeginDisabled(move_disabled);
      if (ImGui::Button("Move files into game folder...")) {
        const auto log_fn = [](const std::string& line) { REXLOG_INFO("{}", line); };
        if (!online_view::Refuse(online_view::Control::kGameChange, SessionLocked(), "move portable files", &status_,
                                 log_fn) &&
            !online_view::RefuseRelaunch(doa2u_busy, "move portable files", &status_, log_fn, doa3_busy) &&
            !suits_busy) {
          const std::string err = host_.move_portable();
          if (!err.empty()) {
            status_ = err;
          } else {
            status_.clear();
          }
        }
      }
      ImGui::EndDisabled();
      if (session_locked) {
        ImGui::TextColored(kNoteColor, "%s", online_view::kLockedText);
      } else if (doa2u_busy || doa3_busy || suits_busy) {
        ImGui::TextColored(kNoteColor, "%s", "Wait for the active costume import to finish.");
      }
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      ImGui::TextWrapped("%s",
                         "Restarts into the move screen so no game files are in use. Photos stay in Pictures/DOA4.");
      ImGui::PopStyleColor();
      if (host_.extras) {
        if (const char* warning = UnsavedUnlocksWarning(*host_.extras)) {
          ImGui::TextColored(kErrorColor, "%s", warning);
        }
      }
    }
  }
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
#if defined(DOA4_ROLLBACK)
  // T15g fix 2 G2: as the unlock's, on every return: an empty error wrote the patch, and one failure wrote it too
  // ("wrote, but could not make ... read-only again", doa4_tweaks.cpp TweakPatcher::Apply); the other failures return
  // before any write and are marked anyway (cautious: no reading of the error text).
  doa4::rb::NoteWindowChanged();
#endif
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
  CancelCalibrationWizard();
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

void MenuDialog::StartFreeCamPadListen(size_t row, const rex::hid::PadState* pad) {
  CancelCalibrationWizard();
  listen_ = Listen::kFreeCamPad;
  listen_row_ = row;
  pad_held_ = pad ? PressedControls(*pad) : 0;
}

void MenuDialog::PollFreeCamPadListen(const rex::hid::PadState& pad) {
  const uint32_t pressed = PressedControls(pad);
  const uint32_t fresh = pressed & ~pad_held_;
  pad_held_ &= pressed;
  if (!fresh) return;
  const uint32_t l3_bit = 1u << static_cast<size_t>(PadControl::kLS);
  const uint32_t r3_bit = 1u << static_cast<size_t>(PadControl::kRS);
  freecam::PadToken tok = freecam::PadToken::kNone;
  if ((pressed & (l3_bit | r3_bit)) == (l3_bit | r3_bit) && (fresh & (l3_bit | r3_bit))) {
    tok = freecam::PadToken::kL3R3Chord;
  } else {
    size_t source = 0;
    while (source < rex::hid::kPadControlCount && !(fresh & (1u << source))) ++source;
    if (source >= rex::hid::kPadControlCount) return;
    tok = static_cast<freecam::PadToken>(source + 1);  // PadControl 0..15 maps 1:1 to PadToken kA..kDpadRight
  }
  listen_ = Listen::kNone;
  freecam::PadBindTable binds = freecam::runtime::GetPadBinds();
  freecam::AssignPadBind(&binds, static_cast<freecam::PadAction>(listen_row_), tok);
  SaveFreeCamPadBinds(binds);
}

void MenuDialog::SaveFreeCamPadBinds(const freecam::PadBindTable& binds) {
  if (SetPresentationSetting("doa4_freecam_pad_binds", freecam::SerializePadBinds(binds), true)) {
    freecam::runtime::ReloadSettingsFromCvars();
  }
}

void MenuDialog::SaveFreeCamKeyBinds(const freecam::KeyBindTable& binds) {
  if (SetPresentationSetting("doa4_freecam_key_binds", freecam::SerializeKeyBinds(binds), true)) {
    freecam::runtime::ReloadSettingsFromCvars();
  }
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
  if (cal_wizard_.Active()) {
    if (e.type == rex::InputEvent::Type::kKeyDown && e.key == rex::VirtualKey::kEscape) {
      cal_wizard_.Cancel();
      cal_note_ok_ = true;
      cal_note_ = "Calibration cancelled.";
      e.handled = true;
    }
    return;
  }
  if (listen_ == Listen::kNone) return;
  if (e.type == rex::InputEvent::Type::kKeyDown) {
    if (e.key == rex::VirtualKey::kEscape) {
      listen_ = Listen::kNone;  // cancels the row; the menu stays open
      e.handled = true;
      return;
    }
    if (listen_ == Listen::kFreeCamKey) {
      std::string name = rex::VirtualKeyToString(e.key);
      e.handled = true;
      if (name.empty()) return;
      listen_ = Listen::kNone;
      for (size_t i = 0; i < hotkeys::kHotkeys.size(); ++i) {
        const std::string hk_key = HotkeyKey(i);
        if (!hk_key.empty() && SameKeyName(hk_key, name)) {
          status_ = fmt::format("{} is bound to {} in Hotkeys; clear or rebind it there first.",
                                name, hotkeys::kHotkeys[i].label);
          return;
        }
      }
      status_.clear();
      freecam::KeyBindTable binds = freecam::runtime::GetKeyBinds();
      if (freecam::AssignKeyBind(&binds, static_cast<freecam::KeyAction>(listen_row_), name)) {
        SaveFreeCamKeyBinds(binds);
      }
      return;
    }
    if (listen_ == Listen::kChatOpenKey || listen_ == Listen::kChatCloseKey) {
      const Listen kind = listen_;
      std::string name = rex::VirtualKeyToString(e.key);
      e.handled = true;
      if (name.empty()) return;
      listen_ = Listen::kNone;
      const bool mnk_mode = rex::cvar::Query<bool>("mnk_mode");
      if (kind == Listen::kChatOpenKey) {
        std::vector<std::pair<std::string, std::string>> globals;
        globals.reserve(hotkeys::kHotkeys.size());
        for (size_t i = 0; i < hotkeys::kHotkeys.size(); ++i) {
          globals.emplace_back(hotkeys::kHotkeys[i].label, HotkeyKey(i));
        }
        const std::string close_resolved =
            online_chat::ResolveCloseChatKey(rex::cvar::Query<std::string>("doa4_chat_close_key"));
        const auto check = online_chat::ValidateOpenChatKey(name, close_resolved, globals, SameKeyName);
        if (!check.ok) {
          status_ = check.error;
          return;
        }
        status_.clear();
        SetAndSave("doa4_chat_open_key", name, true);
      } else {
        const std::string open_resolved =
            online_chat::ResolveOpenChatKey(rex::cvar::Query<std::string>("doa4_chat_open_key"), mnk_mode);
        const auto check = online_chat::ValidateCloseChatKey(name, open_resolved, SameKeyName);
        if (!check.ok) {
          status_ = check.error;
          return;
        }
        status_.clear();
        SetAndSave("doa4_chat_close_key", name, true);
      }
      return;
    }
    if (listen_ != Listen::kKey && listen_ != Listen::kHotkey) return;
    std::string name = rex::VirtualKeyToString(e.key);
    e.handled = true;
    if (name.empty()) return;  // a key the SDK cannot name: keep listening
    const hotkeys::Table table = listen_ == Listen::kKey ? hotkeys::Table::kKeyboard : hotkeys::Table::kHotkeys;
    listen_ = Listen::kNone;
    if (table == hotkeys::Table::kKeyboard) {
      if (auto parsed = rex::ParseInputSource(name); !parsed) {
        status_ = fmt::format("Cannot bind {}: {}.", name, parsed.error().message);
        return;
      }
    }
    ApplyOutcome(hotkeys::Assign(CurrentTables(), {table, listen_row_}, name));
    return;
  }
  if (e.type == rex::InputEvent::Type::kButtonDown) {
    if (listen_ == Listen::kPad || listen_ == Listen::kHotkey ||
        listen_ == Listen::kFreeCamPad || listen_ == Listen::kFreeCamKey ||
        listen_ == Listen::kChatOpenKey || listen_ == Listen::kChatCloseKey) {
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
  // The relaunch lock (one-pick spec 11.1, plan-check S9): this process ends below, which would end a running import.
  if (online_view::RefuseRelaunch(host_.doa2u_import && host_.doa2u_import->busy(), "restart", &status_,
                                  [](const std::string& line) { REXLOG_INFO("{}", line); },
                                  host_.doa3_import && host_.doa3_import->busy())) {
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
    return;
  }
  age_sync::RequestLiveAge(suits::bust::WantedAge(s));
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

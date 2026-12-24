// In-game menu, opened and closed with Escape (bind_doa4_menu).
//
// Tabs: Game (display mode, picture, speakers, language, where the game files are), Controls (per-slot controller
// remap, keyboard binds), Photo, Extras (unlocks, game tweaks, physics), Online (hosting and joining a friend),
// Friends (friends list, presence, invites) and Achievements (earned ReXGlue SDK achievements and gamerscore).
// Every setting is applied to its cvar and saved to dead_or_alive_4.toml with doa4::SaveTomlKey; the Extras tab's
// "Age:" box and slider are saved together with doa4::SaveTomlKeys (SaveBustSetting). The game keeps running while
// the menu is open; its input is blocked (DeadOrAlive4App::OnBlocksGuestInput),
// so the game sees an untouched controller and keyboard.
//
// Owned by DeadOrAlive4App: created when opened, destroyed when closed, so the
// presenter goes back to direct GPU-thread presents as soon as it closes.

#pragma once

#include <array>
#include <optional>
#include <cstdint>
#include <vector>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include <rex/hid/pad.h>
#include <rex/hid/pad_calibration.h>
#include <rex/netplay/hid_control.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>
#include <rex/utility.h>

#include "doa4_achievements.h"
#include "doa4_display.h"
#include "doa4_doa2u_import_flow.h"
#include "doa4_doa3_import_flow.h"
#include "doa4_frame_data.h"
#include "doa4_extras.h"
#include "doa4_freecam_binds.h"
#include "doa4_friends_tab.h"
#include "doa4_friends_view.h"
#include "doa4_guest.h"
#include "doa4_hotkeys.h"
#include "doa4_online_tab.h"
#include "doa4_online_view.h"
#include "doa4_pad_calibration_ui.h"
#include "doa4_pad_menu.h"
#include "doa4_photo_service.h"
#include "doa4_sdk.h"
#include "doa4_suits_import_flow.h"
#include "doa4_suits_bust.h"
#include "doa4_tweaks.h"

struct ImFontAtlas;
typedef unsigned int ImGuiID;  // imgui.h's own typedef, repeated (identical): this header only declares ImGui's types

namespace doa4 {

// The Esc menu's fullscreen font: baked at display::kMenuLargeFontPx (18 px) using a crisp system sans-serif TrueType
// font (or ProggyClean fallback) with Japanese fallback merge, added to the atlas from OnConfigureFonts. The SDK's own
// windowed font stays 10 px. Without this font the menu falls back to the scaled default.
void AddMenuFont(ImFontAtlas* atlas);

// Whether this platform has exclusive fullscreen (DXGI, Win32 only: the Game tab's Exclusive radio exists only there). The
// exclusive_supported of display::StepScreenMode, for the menu and the app alike (Hotkeys Task 4).
#if defined(_WIN32)
inline constexpr bool kExclusiveFullscreenSupported = true;
#else
inline constexpr bool kExclusiveFullscreenSupported = false;
#endif

struct MenuHost {
  void* dialog_owner = nullptr;  // the owner of the dialogs the menu opens: the HWND, or the SDL_Window outside Windows
  std::filesystem::path config_path;  // <exe dir>/dead_or_alive_4.toml
  int running_scale = 1;              // resolution_scale the game started with
  // resolution_scale saved for the next start; owned by the app so it survives
  // the menu being closed and reopened. Changed only after a successful save.
  int* saved_scale = nullptr;
  // unlocked_frame_rate (60 / 120 / 240 / 0 = unlocked): read once at start, saved for next start.
  int running_frame_rate = 60;
  int* saved_frame_rate = nullptr;
  // force_1x_msaa (draw guest 2x MSAA targets as 1x): read once at start, saved for next start.
  bool running_force_1x_msaa = false;
  bool* saved_force_1x_msaa = nullptr;
  // Speakers (in the Game tab): audio_speakers as the game started with (the audio driver reads
  // it once, when it opens), and as last saved for the next start (owned by the
  // app like saved_scale; changed only after a successful save).
  std::string running_speakers = "auto";
  std::string* saved_speakers = nullptr;
  // Optional HID title control override; when unset, MenuDialog queries REX_INTERFACE(rex::netplay::IHidTitleControl).
  std::function<rex::netplay::IHidTitleControl*()> hid;
  // Optional close/quit request callback; when unset, MenuDialog calls rex::app::RequestShutdown(0).
  std::function<void()> request_close;
  // Called by SetAndSave after it wrote `key = value_literal` to config_path (Task 2b): the app keeps the player's own
  // controller saves so a netplay session's config restore (CheckConfigUnchanged) puts them back. May be empty.
  std::function<void(std::string_view key, std::string_view value_literal)> note_saved;
  // Runs `fn` on the UI thread after the current frame: window changes and
  // closing the menu must not happen while the menu is drawing.
  std::function<void(std::function<void()> fn)> defer;
  // Destroys the menu (called through `defer`).
  std::function<void()> close_menu;
  // Switches the running game's anti-aliasing to graphics::kAntiAliasing[index]
  // (the SDK reads swap_post_effect only at start).
  std::function<void(int index)> set_post_effect;
  // Hotkeys Task 4 (spec Part 2 P2.C1): the app's one screen-mode change (the window calls, deferred, and the fullscreen,
  // fullscreen_exclusive and doa4_fullscreen_last saves), called by the display radios with the clicked mode; the
  // fullscreen hotkey calls the same function. Returns the first failed save's text, "" on success.
  std::function<std::string(std::optional<display::ScreenMode> pick)> set_screen_mode;
  // The app's presentation save (R60: save then set; in memory only while the session lock holds). Returns the failure's
  // text, "" on success. Every MenuDialog::SetPresentationSetting goes through it.
  // Both empty (no host test builds the menu; kept for safety): the menu keeps its own versions.
  std::function<std::string(std::string_view name, std::string_view value, bool quote)> set_presentation;
  // Photo tab: the photo service's last result, and the folder photos go to
  // when doa4_photo_dir is empty.
  std::function<photo::Result()> photo_result;
  std::filesystem::path photo_default_dir;

  // Extras tab. `guest` is null until the XEX is loaded into guest memory.
  const GuestBytes* guest = nullptr;
  tweaks::TweakPatcher* patcher = nullptr;  // owned by the app
  // Alpha-152 as the game started (her tweak's bytes in guest memory since the load), or nothing while the image is not
  // loaded yet. Asked each time the tab is drawn: this menu may be built before the load, and a copy taken then would
  // stay wrong. The saved setting is the cvar doa4_alpha152, which her box changes; while the two differ the tab says
  // "Applies after a restart" (tweaks::RestartNoteFor). Unset reads as "not loaded yet".
  std::function<std::optional<bool>()> running_alpha152;
  // The extras copies (doa4_extras_copies.h): the two extra-costume boxes as the start-up build read them (bit 0 Helena's
  // opera dress, bit 1 Kokoro's kimonos: Built::boxes_at_start), or -1 until the build has run. A getter for the same
  // reason as running_alpha152. Unset reads as -1. (Task 10 draws the restart note from it.)
  std::function<int()> extras_copies_at_start;
  // DOA ONLINE custom costumes (Task 5): true while inside a DOA ONLINE room (rpo::live::CurrentSid() != 0), disabling
  // live toggles of the extra-costume boxes; and callback invoked after an extra-costume box is toggled outside a room
  // to rebuild and republish the local costume catalog.
  std::function<bool()> rpo_in_room;
  std::function<void()> on_extra_costume_toggled;
  tweaks::ProtectFn protect;
  // DOAX2 swimsuits: the import's one-line status, and each suit not loaded with why.
  std::string suits_summary;
  std::vector<std::string> suits_notes;
  // The Esc import (Plan 3, Task 6). The app owns the flow (the import survives the menu closing; the app destroys it after
  // this menu, before the runtime, at shutdown): the menu only borrows the pointer. Null: no import section.
  suits_import::Flow* suits_import = nullptr;
  // Answered by the app when asked (the menu may be built before the game paths and the runtime exist): the game files the
  // import reads, the resolved user data it writes, whether an import loaded at start (the button reads "Import again..."),
  // and the note (why the finished import could not be put in place at start, else the older-importer note; "" for neither).
  struct SuitsImportInfo {
    std::filesystem::path game_root, user_data;
    bool loaded = false;
    std::string note;
  };
  std::function<SuitsImportInfo()> suits_import_info;
  // The DOA2U one-pick import (one-pick plan Task 5b): the app's one flow, shared with the start-up screens; borrowed as
  // suits_import is (the app shuts it down after this menu). Null: no DOA2U section.
  doa2u_import::Flow* doa2u_import = nullptr;
  bool doa2u_lobby = false;  // a lobby process (the app's Doa2uLobby): the section's Start is made only there (M6)
  // Answered by the app when asked: the folders Flow::Start takes, and the two notes, computed once after the swap at start
  // (why the finished import could not be put in place; the older-importer note, doa2u_import::ReimportNote). "" for none.
  struct Doa2uImportInfo {
    std::filesystem::path game_root, user_data, exe_folder;
    std::string swap_problem, reimport_note;
  };
  std::function<Doa2uImportInfo()> doa2u_import_info;
  // The DOA3 one-pick import: the app's one flow, shared with the start-up offer; borrowed as doa2u_import is (the app
  // shuts it down after this menu). Null: no DOA3 section.
  doa3_import::Flow* doa3_import = nullptr;
  bool doa3_lobby = false;  // a lobby process (the app's Doa2uLobby): the section's Start is made only there
  struct Doa3ImportInfo {
    std::filesystem::path game_root, user_data, exe_folder;
    std::string swap_problem, reimport_note;
  };
  std::function<Doa3ImportInfo()> doa3_import_info;
  std::filesystem::path save_dir;  // the ups.dat save package folder, or empty
  // Where the one-time save backup goes: outside the folder the game lists
  // its saves from.
  std::filesystem::path backup_root;
  ExtrasState* extras = nullptr;   // owned by the app: survives closing the menu
  // Game tab: toggles the local-only live hitbox/hurtbox overlay (host-only, works online too).
  std::function<void(bool)> set_hitboxes;
  // Game tab: sets the local-only live frame data HUD mode (off / simple / detailed; works online too).
  std::function<void(frame_data::DisplayMode)> set_frame_data;
  // Game tab: toggles the local-only 3D character frame advantage tint (blue = plus, red = minus).
  std::function<void(bool)> set_frame_data_tint;
  // The Output size row's exclusive mode list (Task 10 review I1): owned by the app, so a list made while exclusive
  // fullscreen was off serves the openings made while it is on. Null: the menu keeps its own, per opening.
  display::ExclusiveModesCache* exclusive_modes = nullptr;
  // Netplay (Task 12 fix round I3): asked before an Extras action (an unlock, a tweak toggle); true = refused (in an
  // online session: *status says why, a log line is written). Empty: never refused.
  std::function<bool(std::string_view action, std::string* status)> refuse;
  // Netplay (Task 14): true while this process runs an online session or its lobby is starting one
  // (online_view::SessionLocks). Five controls read their disabled state from online_view::LockedInSession with it
  // (Extras, the Game tab's Restart now buttons, its Language dropdown and its "Change..."), and the refusal behind them reads the same
  // answer. Empty: never locked.
  std::function<bool()> session_locked;
  OnlineHost online;  // the Online tab's callbacks; empty `state` = the tab says it is unavailable
  FriendsHost friends;  // the Friends tab's callbacks; empty `state` = unavailable
  // Achievements tab: lists achievements with live unlock state (nullopt when no title is loaded) and loads PNG icon
  // bytes for an XDBF image_id.
  std::function<std::optional<std::vector<achievements::Item>>()> list_achievements;
  std::function<std::vector<uint8_t>(uint32_t image_id)> load_achievement_icon;
  // Game tab: the folder the game started from, whether --game_data_root
  // chose it, and the action that closes the menu and opens the setup screen
  // to choose another (used from the next start).
  std::filesystem::path exe_dir;
  std::filesystem::path game_files;
  bool game_files_from_command_line = false;
  std::filesystem::path user_data;  // saves and the shader cache
  bool user_data_from_command_line = false;
  std::function<void()> change_game_files;
  bool can_move_portable = false;
  std::function<std::string()> move_portable;
  // Hotkeys Task 8 (Refs #6): the pad slot (0-3) whose Guide button opened the menu (the keyboard's Guide key gives
  // mnk_user_index), or nothing when Escape or a test hook opened it. That pad drives the menu (A2), the first control
  // of the current tab gets the highlight (A4) and the Controls tab's "Player" starts on it (A5).
  std::optional<int> opened_by_pad;
};

class MenuDialog : public doa4::ui::ImGuiDialog, public rex::ui::IUIEventListener {
 public:
  MenuDialog(rex::ui::IUISystem* ui, MenuHost host);
  ~MenuDialog() override;

  bool WantsExclusiveInput() const override { return true; }

  // Logs the Online tab's state and the session locks if they changed (the same call OnDraw makes every frame). The
  // app calls it from a timer when DOA4_MENU_OPEN=1: a minimized window never paints, so OnDraw alone would not log.
  void PollNetState();
  // Whether a row is waiting for a key or a pad button, or the stick calibration is running (UI thread): the pad's Back
  // then closes nothing.
  bool Listening() const { return listen_ != Listen::kNone || cal_wizard_.Active(); }
  // Test switch DOA4_EXTRAS_REQUEST: what a click would do, without drawing. "wipe", "restart", "language N" (a pick of
  // text id N in the Language dropdown) or "tweak NB" (tweak N, B = 0 or 1).
  // "suits_import" starts the Esc import from DOA4_SUITS_IMPORT_TEST=<ASCII path> as a click on the button would.
  // "skip_intro B" (B = 0 or 1): the Game tab's "Skip the intro at start-up" box set to B.
  void TestAction(std::string_view action);

  // Fix 1 (I2): the pad whose press is closing the menu now (the app asks at close_menu): the driving pad when its last
  // sample (DrivePad, every frame after the draw) has A down. A pad's A activates a control on its press frame, so A is
  // still down when the deferred close runs; a click or a key leaves A up. `buttons`: that sample's buttons.
  struct PadPress {
    int slot;
    uint16_t buttons;
  };
  std::optional<PadPress> PadPressNow() const;

 protected:
  void OnDraw(ImGuiIO& io) override;
  void OnUIEvent(const rex::ui::UIEvent& event) override;
  void OnInputEvent(rex::InputEvent& event) override;

 private:
  // kKey: a Keyboard row listens; kHotkey: a Hotkeys row (listen_row_ is its hotkeys::kHotkeys index);
  // kFreeCamPad / kFreeCamKey: a Free Camera controller or keyboard binding row listens;
  // kChatOpenKey / kChatCloseKey: an Online Chat keyboard binding row listens.
  enum class Listen { kNone, kPad, kKey, kHotkey, kFreeCamPad, kFreeCamKey, kChatOpenKey, kChatCloseKey };

  void DrawVideoSettings();
  // The widest row any tab draws without wrapping (the window's minimum width; display::MenuWindowWidth).
  float WidestRow(const friends_view::View& friends_view);
  // The three display-mode radios, VSync and Output size (R60: never locked, memory only near a session).
  void DrawDisplayRows();
  // Keeps the exclusive mode list (ExclusiveModes()) as display::ExclusiveModesStep says: called at the top of every
  // frame the menu draws, before any radio; a build runs from host_.defer (never DXGI inside the draw).
  void EnsureExclusiveModes();
  // The app's cache (host_.exclusive_modes), or this menu's own when the app gave none.
  display::ExclusiveModesCache& ExclusiveModes() {
    return host_.exclusive_modes ? *host_.exclusive_modes : own_exclusive_modes_;
  }
  // Saves `name` then sets it; near a session (SessionLocked) only sets it in memory. The one choice every
  // presentation row and the start-up box share.
  bool SetPresentationSetting(std::string_view name, std::string_view value, bool quote);
  void DrawSpeakerSettings();
  void DrawLanguageSettings();
  // The Game tab's "Skip the intro at start-up" box (doa4_skip_intro, read at the next start; doa4_intro_skip.h).
  void DrawIntroSettings();
  void DrawAspectSettings();
  void DrawDiscordSettings();
  void DrawOverlaySettings();
  // The box's change (and the test action "skip_intro B"): saved, then set; near a session only set, as Show FPS does.
  void SetSkipIntro(bool on);
  // The dropdown's pick (and the test action "language <id>"): refused when locked, else saved, then applied live.
  void PickLanguage(uint8_t id);
  void DrawControlsTab();
  void DrawPadSection();
  void DrawButtonPromptsSection();
  void DrawKeyboardSection();
  void DrawFreeCameraSection();
  void DrawOnlineChatSection();
  // The Controls tab's last section (Hotkeys Task 5, spec Part 1): one row per hotkeys::kHotkeys entry, its key button
  // (a click listens), Clear (not on the menu row), then Reset hotkeys.
  void DrawHotkeysSection();
  void DrawExtrasTab();
  void DrawPhotoTab();
  void DrawOnlineTab();
  void DrawFriendsTab(const friends_view::In& in, const friends_view::View& view);
  void DrawAchievementsTab();
  void DrawSuitsImport();
  // The one answer behind the import button's disabled state and the test action's refusal; *why says what stops it.
  bool SuitsImportEnabled(std::string* why) const;
  // The button's work (and the test action's): Flow::Start on the game files and the user data.
  void StartSuitsImport();
  // The DOA2U section after the X2 one (one-pick spec 4.6): its enable rule is online_view::Doa2uImportDisabledWhy (N11),
  // and its Import button's work is Flow::Start on the folders of host_.doa2u_import_info.
  void DrawDoa2uImport();
  bool Doa2uImportEnabled(std::string* why) const;
  void StartDoa2uImport();
  // The DOA3 section right after DOA2U: mutually exclusive with DOA2U via online_view::Doa3ImportDisabledWhy.
  void DrawDoa3Import();
  bool Doa3ImportEnabled(std::string* why) const;
  void StartDoa3Import();
  // host_.defer, but a call queued before this menu was destroyed does nothing. The import flow is destroyed only after the
  // menu (OnShutdown), so a call that passes this check still has its flow.
  std::function<void(std::function<void()>)> GuardedDefer();
  void DrawGameTab();
  void DrawPlayerNameSettings();
  bool SessionLocked() const;
  bool Locked(online_view::Control control) const;  // LockedInSession(control, SessionLocked())
  // Logs the Online tab's state and the locks once per change (every frame the menu draws, whichever tab is shown).
  void LogNetState(const online_view::In& in, const online_view::View& view);
  // Saves the tweak's cvar; on success sets it and, for a live tweak, writes
  // or reverts its bytes. Failures go to status_; false when the setting did not change.
  bool SetTweak(size_t tweak, bool on);
  // Saves `name` first; only on success sets the cvar. Failures go to
  // status_ and leave the running game as it was. Returns whether it saved.
  bool SaveThenSet(std::string_view name, std::string_view value, bool quote);
  // The Extras tab's "Age:" box and slider, the menu's only writers of doa4_bust_age_on and doa4_bust_age.
  // SetBustSetting sets doa4_bust_age_on, then doa4_bust_age, live (the hook reads the age, then the box, so no frame
  // sees the new age with the old box). A refused set goes to status_.
  void SetBustSetting(suits::bust::AgeSetting s);
  // Saves both keys in one write (SaveTomlKeys); only on success calls SetBustSetting. A failed save goes to status_
  // and sets nothing.
  void SaveBustSetting(suits::bust::AgeSetting s);
  void StartPadListen(size_t row, const rex::hid::PadState* pad);
  void PollPadListen(const rex::hid::PadState& pad);
  void AssignPad(size_t target, size_t source);
  void StartFreeCamPadListen(size_t row, const rex::hid::PadState* pad);
  void PollFreeCamPadListen(const rex::hid::PadState& pad);
  void SaveFreeCamPadBinds(const freecam::PadBindTable& binds);
  void SaveFreeCamKeyBinds(const freecam::KeyBindTable& binds);
  void DrawSticksAndTriggersSection(rex::netplay::IHidTitleControl* hid,
                                    rex::netplay::RawPadStatus pad_status,
                                    const rex::hid::PadState& raw);
  void ApplyAndSaveCalibration(rex::netplay::IHidTitleControl* hid,
                               const rex::hid::PadCalibration& cal, bool save_toml);
  void CancelCalibrationWizard(bool clear_note = true);
  rex::netplay::IHidTitleControl* HidControl() const;
  // Applies an outcome of hotkeys::Assign / ResetHotkeys / ResetKeyboard (the Keyboard and Hotkeys rows' one route): a
  // refusal goes to status_; else each change through SetAndSave in the order given, then a non-empty
  // hotkeys::ResetNote goes to status_ (a failed save's text instead, when one failed).
  void ApplyOutcome(const hotkeys::Outcome& outcome);
  // `control` is the button's own (kVideoRestart / kAudioRestart / kUpdateRestart): refused in an online session.
  void Restart(online_view::Control control);
  // The Extras tab's wipe: a button, then a confirmation with the second press.
  void DrawWipeUnlocks(const std::optional<uint32_t>& profile, bool locked);
  void WipeNow(uint32_t profile);
  // Sets the cvar and saves it; `quote` writes the value as a TOML string.
  // Failures go to status_.
  void SetAndSave(std::string_view name, std::string_view value, bool quote);
  // Hotkeys Task 8: the pad's side of the menu, called once per drawn frame after the window (UI thread, the one
  // NavFeed writer, HK50). Reads the driving pad (host_.opened_by_pad, else the first pad pressed in this opening),
  // feeds its NavFeed events to ImGui (they apply at the next frame, HK12) and turns its LB / RB edges into the tab to
  // select at the next frame's tab bar. Feeding stops while a row listens on a pad, stays stopped after the listen until
  // a sample with no nav key down (HK45), and stops when the driving pad is unplugged (HK46).
  void DrivePad(ImGuiIO& io);
  // Adds NavFeed's events to ImGui: A = FaceDown (activate), B = FaceRight (cancel), the directions = the D-pad.
  static void FeedNav(ImGuiIO& io, const std::vector<pad_menu::NavEvent>& events);
  // BeginTabItem for tab `index`: selected when an LB / RB step asked for it; on the frame that steers the first
  // highlight (A4), the tab button is no default-focus candidate. Records the tab shown. For the Online tab (index 4)
  // also records its button's ImGui id and applies a pending kOnlineTab highlight (quit confirm plan, HK74).
  bool TabItem(const char* label, int index, bool steer_focus);
  // The quit confirm (quit confirm plan Part 2, HK73): the modal popup's body and its Quit / Cancel buttons, drawn
  // inside the menu window's Begin scope after the tab bar while confirm_open_ is set. Quit closes the game; Cancel, or
  // a pad B seen as cancel_pending_, closes only the confirm and puts the highlight back on Quit Game.
  void DrawQuitConfirm();
  // Puts the highlight on the item just submitted (Quit Game or the Online tab button) when focus_pending_ names
  // `spot`, then clears it; the nav cursor is shown only for a focus DrivePad asked for (HK82).
  void ApplyPendingFocus(pad_menu::Spot spot);

  MenuHost host_;
  rex::ScopeGuard event_listener_guard_;
  // Hotkeys Task 8 (pad driving; UI thread). The menu's tabs: Game, Controls, Extras, Online, Friends, Photo, Achievements.
  static constexpr int kTabCount = 7;
  std::optional<int> drive_slot_;                  // the pad that drives this opening (A2), once known
  std::array<pad_menu::PadSample, 4> claim_last_{};  // before a pad drives: each slot's last sample
  std::array<bool, 4> claim_seen_{};                 // ... and whether it has one (the first sample counts as held)
  pad_menu::NavFeed nav_feed_;
  uint16_t drive_last_buttons_ = 0;  // the driving pad's last sample's buttons (TabStep's prev)
  bool drive_has_last_ = false;      // false until the first sample and after an unplug: no tab step from a held LB/RB
  pad_menu::ListenGuard listen_guard_;  // HK45 on every route: a pad listen's last press is never fed (fix round 1)
  // Quit confirm plan (Refs #6). quit_nav_: the pad's way between the Online tab and Quit Game, and its B in the
  // confirm; reset with every nav_feed_.Stop(). confirm_open_: the Quit Game button asked; the popup is open exactly
  // when this is set (OnDraw). cancel_pending_: a pad B asked to cancel the confirm (DrivePad), done inside the popup
  // next frame.
  // quit_game_id_ / online_tab_id_: the ImGui ids of Quit Game and the Online tab button as last drawn (0 before).
  // focus_pending_: where the next draw puts the highlight; focus_by_pad_: DrivePad asked for it (cursor shown, HK82).
  pad_menu::QuitNav quit_nav_;
  bool confirm_open_ = false;
  bool cancel_pending_ = false;
  ImGuiID quit_game_id_ = 0, online_tab_id_ = 0;
  // the confirm popup's id in the menu window's ID stack (0 before the first drawn frame; HK96)
  ImGuiID confirm_id_ = 0;
  std::optional<pad_menu::Spot> focus_pending_;
  bool focus_by_pad_ = false;
  int current_tab_ = 0;              // the tab the tab bar showed on the last drawn frame
  std::optional<int> select_tab_;    // the tab an LB / RB edge asked for, selected at the next tab bar
  int slot_ = 0;  // controller slot shown in the Controls tab
  Listen listen_ = Listen::kNone;
  size_t listen_row_ = 0;
  uint32_t pad_held_ = 0;  // PadControl bits held since pad listening started
  bool pad_connected_ = false;  // last non-busy GetRawState answer for slot_
  rex::hid::PadState pad_last_state_{};  // last kOk GetRawState payload for slot_ (prevents kBusy flicker/zero reads)
  bool pad_has_state_ = false;
  pad_cal_ui::Wizard cal_wizard_;
  std::string cal_note_;
  bool cal_note_ok_ = true;
  double next_save_poll_ = 0.0;  // ImGui time of the next "has the game saved?" check
  bool wipe_armed_ = false;      // the first press of "Wipe unlocks..." happened
  // The Physics block's np::SessionBust(), asked once per opening (the dialog is per opening): the session's values
  // are fixed once it starts, and SessionBust logs a malformed value at every call. Unset until the Extras tab draws.
  std::optional<std::optional<suits::bust::AgeSetting>> session_bust_;
  display::ExclusiveModesCache own_exclusive_modes_;  // used only without host_.exclusive_modes
  bool exclusive_modes_first_frame_ = true;  // this opening's first drawn frame is still to come (the dialog is per opening)
  // A build was started in this opening (queued on host_.defer; whatever its outcome, the only one this opening: a failed
  // listing is tried again at the next opening, not on every frame).
  bool exclusive_modes_attempted_ = false;
  std::string status_;     // last error, shown in red
  char local_name_[16] = {};
  bool local_name_seeded_ = false;
  std::string local_name_note_;
  bool local_name_ok_ = true;
  OnlineTab online_tab_;
  FriendsTab friends_tab_;
  std::string logged_tab_line_;  // the last "[doa4][NET] tab: ..." line written
  bool logged_locks_ = false;    // the "menu: locked in session" line was written
  std::optional<bool> drawn_large_;  // the font of the last frame drawn (true: the fullscreen one); none before the first
  // The right/bottom-edge clamps (MenuWindowXAfterWiden / MenuWindowYAfterGrow): the window's position and size as ImGui
  // reported them, and the width the menu asked for, on the last recorded frame; none until frame 2 (OnDraw).
  std::optional<float> last_x_, last_y_, last_w_, last_h_, last_min_w_;
  std::optional<float> pending_y_;  // vertical shift applied on the next frame after an auto-resize grew past display_h
  int frames_drawn_ = 0;  // frames drawn inside Begin in this opening (the dialog is per opening)
  struct AchievementIconCache;
  std::unique_ptr<AchievementIconCache> achievement_icons_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);  // GuardedDefer's token; cleared by ~MenuDialog
};

}  // namespace doa4

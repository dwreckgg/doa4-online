// dead_or_alive_4 - ReXGlue Recompiled Project
//
// Customize your app by overriding virtual hooks from rex::ReXApp.

#pragma once

#include <atomic>
#include <bit>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <regex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/kernel/xam/module.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/vfs.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/graphics_system.h>
#include <rex/graphics/unlocked/scene.h>
#include <rex/ui/presenter.h>
#if defined(_WIN32)
#include <rex/ui/window_win.h>
#else
#include <rex/ui/window_sdl.h>

#include "net/np_posix.h"  // GetCurrentProcessId
#endif
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/rex_app.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/window.h>
#include <rex/ui/window_listener.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/thread_state.h>
#include <rex/system/user_module.h>
#include <rex/system/util/object_table.h>
#include <rex/system/xthread.h>

#include "doa4_button_prompts.h"
#include "doa4_config.h"
#include "doa4_cpu_info.h"
#include "doa4_diag_overlay.h"
#include "doa4_discord.h"
#include "doa4_extras.h"
#include "doa4_gamefiles.h"
#include "doa4_graphics.h"
#include "doa4_hotkeys.h"
#include "doa4_intro_skip.h"
#include "doa4_lagtrace.h"
#include "doa4_language.h"
#include "doa4_lowmem.h"
#include "doa4_alpha_colours.h"
#include "doa4_alpha_select.h"
#include "doa4_move_guard.h"
#include "doa4_teleport_light.h"
#include "doa4_net_overlay.h"
#include "doa4_online_view.h"
#include "doa4_pad_menu.h"
#include "doa4_pad_box.h"
#include "doa4_photo_hook.h"
#include "doa4_photo_notice.h"
#include "doa4_photo_service.h"
#include "doa4_photo_watch.h"
#include "doa4_update_notice.h"
#include "doa4_launcher.h"
#include "doa4_photo_win.h"
#include "doa4_menu.h"
#include "doa4_setup_dialog.h"
#include "doa4_setup_win.h"
#include "doa4_afs_overlay.h"
#include "doa4_afs_vfs.h"
#include "doa4_archive_grow.h"
#include "doa4_file_rows.h"
#include "doa2u_runtime.h"
#include "doa4_doa2u_import_flow.h"
#include "doa4_doa2u_import_swap.h"
#include "doa4_doa2u_select.h"
#include "doa4_library.h"
#include "doa4_library_layout.h"
#include "doa4_colour_costumes.h"
#include "doa4_colour_make.h"
#include "doa4_colourgen.h"
#include "doa4_display.h"
#include "doa4_extras_copies.h"
#include "doa4_suitconv_job.h"
#include "doa4_suits.h"
#include "doa4_suits_hooks.h"
#include "doa4_suits_import_flow.h"
#include "doa4_suits_import_runner.h"
#include "doa4_suits_labels.h"
#include "doa4_suits_picks.h"
#include "doa4_title_word.h"
#include "doa4_tweaks.h"
#include "doa4_unlocked_fps.h"
#include "doa4_unlocks.h"
#include "doa4_updater.h"
#include "doa4_utf8.h"
#include "doa4_vanilla.h"
#include "net/np_files.h"
#include "net/np_handoff.h"
#include "net/np_online.h"
#include "net/np_restart.h"
#include "net/np_rules.h"
#include "net/np_session.h"
#include "net/np_start_rules.h"
#include "net/np_transport.h"
#include "net/np_upnp.h"
#include "retail/rp_hash.h"
#include "retail/rp_switch.h"
#include "retail/rpo_addr.h"
#include "retail/rpo_catalog.h"
#include "retail/rpo_costume_gate.h"
#include "retail/rpo_live.h"
#include "retail/rpo_match.h"
#include "retail/rpo_ready.h"

REXCVAR_DECLARE(bool, log_noisy);
REXCVAR_DECLARE(bool, doa4_show_fps);
REXCVAR_DECLARE(bool, netplay_match_box);

inline bool CachedMnkMode() {
  static std::atomic<bool> value{false};
  static std::once_flag init;
  std::call_once(init, [] {
    value.store(rex::cvar::Query<bool>("mnk_mode"), std::memory_order_relaxed);
    rex::cvar::RegisterChangeCallback("mnk_mode", [](std::string_view, std::string_view v) {
      value.store(v == "true" || v == "1" || v == "yes", std::memory_order_relaxed);
    });
  });
  return value.load(std::memory_order_relaxed);
}

extern "C" void doa4_arm_shutdown_watchdog();       // doa4_app_hooks.cpp
extern "C" void doa4_wait_for_previous_instance();  // doa4_app_hooks.cpp
extern "C" void doa4_idle_waits_attach(rex::graphics::CommandProcessor* cp);  // doa4_idle_waits.cpp
extern "C" void doa4_file_readers_log(const char* when);  // doa4_file_readers.cpp: the file-table readers' counts
extern "C" void doa4_set_fiber_beat_enabled(bool on);     // doa4_debug_hooks.cpp: gate fiber beat/prof diagnostics

// Hotkeys Task 5, the typing gate (spec K3, HK6, HK28): an input listener between the ImGui drawer (z-order 64) and the
// SDK's binds (ReXApp, 0) and the keyboard-as-controller driver (0). The window calls the highest z-order first and stops
// at a listener that marks the event handled (sdk-hk src/ui/window.cpp PropagateEventThroughInputListeners); the drawer
// never marks a key-down handled, so it still sees every key.
// The decision is hotkeys::GateSwallows (host-tested), in this order:
// - HK35 (Task 6c): while a text field has the keyboard AND the SDK console is open, the key bound to bind_console
//   (read at each event, so a rebind is followed; a cleared or unknown name never matches) is NOT marked handled, so the
//   binds close the console even while its command field has the keyboard. The console state is the app's
//   ReXApp::IsConsoleOpen (protected, so the app sets `console_open`); it changes only in the bind's callback and at
//   shutdown, both on the UI thread, where this listener runs.
// - Otherwise, while an ImGui text field has the keyboard, every key-down is marked handled: no hotkey fires (letters may
//   be bound). Read from the window's text-input state, which the drawer keeps equal to ImGui's WantTextInput
//   (PlatformSetImeData) and clears when its last dialog goes (so a menu closed with a field focused cannot leave every
//   key swallowed).
// - Otherwise an auto-repeat of the fullscreen hotkey's key is marked handled (HK28), so a held key flips the screen
//   mode once; the cvar is read at each event, so a rebind is followed.
class TypingGate : public rex::ui::WindowInputListener {
 public:
  static constexpr size_t kZOrder = 32;  // below the drawer's 64, above the binds' and the driver's 0
  rex::ui::Window* window = nullptr;
  std::function<bool()> console_open;  // set and cleared with `window` by the app
  // Hotkeys Task 8 (HK8, P3.C3): the keyboard's Guide key. While mnk_mode is on and the gate lets the key through, a
  // key-down of keybind_guide's key (read at each event) is marked handled, so neither the binds nor the
  // keyboard-as-controller driver see it, and its first down (not an auto-repeat, 6b) calls this: the app's menu toggle
  // with the keyboard's slot. Set and cleared with `window`.
  std::function<void()> guide_key;

  void OnKeyDown(rex::ui::KeyEvent& e) override {
    namespace hk = doa4::hotkeys;
    const bool typing = window && window->IsTextInputActive();
    const bool console = typing && console_open && console_open();
    const std::string console_key =
        console ? rex::cvar::Query<std::string>(hk::kHotkeys[hk::kConsole].cvar) : std::string();
    const std::string fullscreen_key =
        typing ? std::string() : rex::cvar::Query<std::string>(hk::kHotkeys[hk::kFullscreen].cvar);
    // The SDK's own match (ProcessKeyEvent): a key name that parses, equal to the event's key.
    const auto is_event_key = [&e](std::string_view name) {
      const rex::ui::VirtualKey vk = rex::ui::ParseVirtualKey(name);
      return vk != rex::ui::VirtualKey::kNone && vk == e.virtual_key();
    };
    if (hk::GateSwallows(typing, console, console_key, fullscreen_key, e.prev_state(), is_event_key)) {
      e.set_handled(true);
      return;
    }
    // the gate is open for this key-down (6c: the same GateSwallows answer, not a second derivation)
    if (guide_key && CachedMnkMode() && is_event_key(rex::cvar::Query<std::string>("keybind_guide"))) {
      e.set_handled(true);
      if (!e.prev_state()) guide_key();  // an auto-repeat of the held key toggles nothing
    }
  }
};

class DeadOrAlive4App : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<DeadOrAlive4App>(new DeadOrAlive4App(ctx, "dead_or_alive_4",
        PPCImageConfig));
  }

  // Where the game files are: --game_data_root, else the folder the
  // first-run setup saved (doa4_game_files), else the setup screen, which
  // resumes start-up once the user has chosen. The SDK calls this after the
  // window, the ImGui drawer and the toml exist, before the runtime.
  std::optional<rex::PathConfig> OnFinalizePaths(
      const rex::PathConfig& sdk_defaults, std::function<void(rex::PathConfig)> resume) override {
    // The SDK has just titled the window with the exe's name and its build stamp; this is the first app code after that.
    if (window()) window()->SetTitle(doa4::display::kWindowTitle);
    const rex::PathConfig defaults = WithUserData(sdk_defaults);
    if (launch_refused_) {  // fix round I1: a session start that failed after a host setting was applied
      REXLOG_WARN("[doa4][NET] the runtime is not built: this process quits (the offline relaunch runs instead)");
      app_context().CallInUIThreadDeferred([this] { app_context().QuitFromUIThread(); });
      return std::nullopt;
    }
    const std::filesystem::path saved =
        doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_game_files"));
    const doa4::gamefiles::StartChoice choice =
        doa4::gamefiles::ChooseStartPath(defaults.game_data_root, saved, doa4::gamefiles::HasXex);
    if (!choice.path.empty()) {
      game_files_ = choice.path;
      game_files_from_command_line_ = choice.from_command_line;
      REXLOG_INFO("[doa4][SETUP] game files: {} ({})", doa4::Utf8(choice.path),
                  choice.from_command_line ? "--game_data_root" : "saved by the setup");
      rex::PathConfig paths = defaults;
      paths.game_data_root = choice.path;
      // An import that did not finish last time (and no session): the start-up offer. Plan 3, Task 5.
      if (drawer_ && doa4::suits_import::DecideStartup(session_.has_value(),
                                                       rex::cvar::Query<bool>("doa4_suits_import_pending"), false)
                         .offer) {
        REXLOG_INFO("[doa4][SETUP] setup screen: suits offer");
        BeginStartupSuits(doa4::suits_import::Mode::kStartOffer);
        setup_resume_ = [this, paths, resume] { OfferDoa2uOrResume(paths, resume); };  // OP6: the DOA2U offer after X2's
        OpenSetup(doa4::SetupHost::Mode::kSuitsOffer, "", nullptr);
        return std::nullopt;
      }
      if (Doa2uOfferDue()) {  // a DOA2U import that did not finish last time (one-pick spec 4.6)
        OpenDoa2uOffer(paths, resume);
        return std::nullopt;
      }
      return paths;
    }
    REXLOG_INFO("[doa4][SETUP] setup screen: {}",
                choice.reason.empty() ? std::string("no game files configured") : choice.reason);
    if (!drawer_) return defaults;  // no window to ask in: the SDK reports the missing path
    first_run_shown_ = true;  // SetUpSuits: no second offer in this process (DecideStartup)
    BeginStartupSuits(doa4::suits_import::Mode::kFirstRun);
    OpenSetup(doa4::SetupHost::Mode::kFirstRun, choice.reason,
              [this, defaults, resume](const std::filesystem::path& folder) {
                // The game files are saved first, so a kill in the middle of the import leaves them saved and the next
                // start can offer the import.
                std::string error = SaveGameFiles(folder);
                game_files_ = folder;
                rex::PathConfig paths = defaults;
                paths.game_data_root = folder;
                setup_resume_ = [this, paths, resume] { resume(paths); };
                // The DOA2U import never holds the start (one-pick N12): Start queues it until the swap at start has
                // run (S3), and that runs after the resume below, which X2's import holds until it ends (OP6).
                if (doa2u_flow_ && !doa2u_flow_->source().empty()) {
                  if (doa4::doa2u_import::StartAllowed(Doa2uLobby())) {
                    REXLOG_INFO("[doa4][SETUP] DOA2U import: starting (it waits for the swap at start)");
                    doa2u_flow_->Start(folder, UserData(), ExeFolder());
                  } else {
                    REXLOG_INFO("[doa4][SETUP] DOA2U import: not started (not a lobby process)");
                  }
                }
                if (suits_flow_ && !suits_flow_->source().empty()) {
                  // The dialog now shows the progress and, at the end, the result; its buttons (or an automatic start)
                  // call ResumeFromSetup.
                  REXLOG_INFO("[doa4][SETUP] swimsuit import: starting");
                  suits_flow_->Start(folder, UserData(), 0);
                } else {
                  app_context().CallInUIThreadDeferred([this] { ResumeFromSetup(); });
                }
                return error;
              });
    return std::nullopt;
  }

  // ---- The start-up swimsuit section (Plan 3, Task 5) ----------------------------------------------------------------
  // The app owns the import flow and the one worker thread its run_async uses. Both die on the UI thread, in this order: the
  // flow (its destructor cancels a running import once), then the worker (joined; never from the worker itself). That happens
  // when the section ends (ResumeFromSetup) and at shutdown (OnShutdown), whichever comes first.
  // The game window's handle for the dialogs it owns and the display it is on: the HWND on Windows, the SDL_Window
  // elsewhere (what doa4_photo_win.h and doa4_setup_win.h take as their owner).
  void* OwnerWindow() {
#if defined(_WIN32)
    auto* win32 = dynamic_cast<rex::ui::Win32Window*>(window());
    return win32 ? win32->hwnd() : nullptr;
#else
    auto* sdl = dynamic_cast<rex::ui::WindowSDL*>(window());
    return sdl ? sdl->sdl_window() : nullptr;
#endif
  }

  void BeginStartupSuits(doa4::suits_import::Mode mode) {
    EndStartupSuits();
    // The test script's DOAX2 source (DOA4_SETUP_TEST doax2=<path>): the pick effects return it without a dialog.
    const doa4::setup::TestScript script = doa4::setup::ParseTestScript(std::getenv("DOA4_SETUP_TEST"));
    doa4::suits_import::Effects fx;
    fx.pick_iso = [this, script](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      if (script.doax2) return script.doax2;
      return doa4::setup::PickIsoFile(OwnerWindow(), start);
    };
    fx.pick_folder = [this, script](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      if (script.doax2) return script.doax2;
      return doa4::photo::PickFolder(OwnerWindow(), start, L"Dead or Alive 4 - choose the extracted DOAX2 folder");
    };
    fx.start = [](doa4::suitconv::ImportRequest request) {
      return doa4::suits_import::StartJobRunner(std::move(request));
    };
    fx.run_async = [this](std::function<void()> work) {
      if (suits_worker_.joinable()) suits_worker_.join();  // the previous waiter has posted its result
      suits_worker_ = std::thread(std::move(work));
    };
    fx.post = [this](std::function<void()> fn) { app_context().CallInUIThread(std::move(fn)); };
    fx.save_pending = [this](bool pending) { return SaveSuitsImportPending(pending); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][SETUP] {}", line); };
    suits_flow_ = std::make_unique<doa4::suits_import::Flow>(mode, std::move(fx));
  }

  void EndStartupSuits() {
    const bool running = suits_flow_ && suits_flow_->busy();
    if (running) REXLOG_INFO("[doa4][SETUP] suits: import running at close: cancelling");
    suits_flow_.reset();  // a running import is cancelled once, here
    if (suits_worker_.joinable()) suits_worker_.join();
    if (running) REXLOG_INFO("[doa4][SETUP] suits: import stopped");
  }

  // ---- The Esc menu's swimsuit import (Plan 3, Task 6) ----------------------------------------------------------------
  // The app owns this flow (Mode::kMenu) and its own worker thread, so an import survives the menu closing. The flow is
  // created when the menu first opens (or a test action needs it). It dies on the UI thread at shutdown, after the menu and
  // before the runtime: a running import is logged and cancelled once, the flow is destroyed, then the worker is joined.
  doa4::suits_import::Flow* EnsureMenuSuitsFlow() {
    if (menu_suits_flow_) return menu_suits_flow_.get();
    // DOA4_SUITS_IMPORT_TEST (ASCII path): the pick effects return it without a dialog, as a test action's click would.
    static const auto test_source = []() -> std::optional<std::filesystem::path> {
      const char* env = doa4::np::TestSwitch("DOA4_SUITS_IMPORT_TEST");
      if (!env || !env[0]) return std::nullopt;
      return std::filesystem::path(env);
    };
    doa4::suits_import::Effects fx;
    fx.pick_iso = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      if (const auto t = test_source()) return t;
      return doa4::setup::PickIsoFile(OwnerWindow(), start);
    };
    fx.pick_folder = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      if (const auto t = test_source()) return t;
      return doa4::photo::PickFolder(OwnerWindow(), start, L"Dead or Alive 4 - choose the extracted DOAX2 folder");
    };
    fx.start = [](doa4::suitconv::ImportRequest request) {
      return doa4::suits_import::StartJobRunner(std::move(request));
    };
    fx.run_async = [this](std::function<void()> work) {
      if (menu_suits_worker_.joinable()) menu_suits_worker_.join();  // the previous waiter has posted its result
      menu_suits_worker_ = std::thread(std::move(work));
    };
    // The restart latch is also set here, in the posted callback that ended the import (UI thread), after the flow handled it;
    // UiTick re-checks it, so nothing depends on a painted frame.
    fx.post = [this](std::function<void()> fn) {
      app_context().CallInUIThread([this, fn = std::move(fn)] {
        fn();
        LatchSuitsRestart();
      });
    };
    fx.save_pending = [this](bool pending) { return SaveSuitsImportPending(pending); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][SUITS] {}", line); };
    menu_suits_flow_ = std::make_unique<doa4::suits_import::Flow>(doa4::suits_import::Mode::kMenu, std::move(fx));
    return menu_suits_flow_.get();
  }

  // UI thread. Once a menu import ended in a way that could have changed the folder (Flow::folder_may_have_changed: every
  // ending but those decided before the job's swap-state recovery), Host and Join stay off until the next start:
  // the lobby's swimsuit checksum was fixed at this start. Never cleared in this process, whatever the screen shows later.
  void LatchSuitsRestart() {
    if (suits_restart_pending_ || !menu_suits_flow_ || !menu_suits_flow_->folder_may_have_changed()) return;
    suits_restart_pending_ = true;
    REXLOG_INFO("[doa4][SUITS] restart needed: Host and Join stay off until the game restarts");
  }

  void EndMenuSuits() {
    const bool running = menu_suits_flow_ && menu_suits_flow_->busy();
    if (running) REXLOG_INFO("[doa4][SUITS] menu import running at shutdown: cancelling");
    menu_suits_flow_.reset();  // a running import is cancelled once, here
    if (menu_suits_worker_.joinable()) menu_suits_worker_.join();
    if (running) REXLOG_INFO("[doa4][SUITS] menu import stopped");
  }

  // The game files the import reads: the folder in use (the one the game runs from).
  std::filesystem::path SuitsGameRoot() {
    if (!game_files_.empty()) return game_files_;
    rex::Runtime* rt = runtime();
    return rt ? std::filesystem::absolute(rt->game_data_root()) : std::filesystem::path();
  }

  // ---- The DOA2U one-pick import (one-pick plan Task 5; doa4_doa2u_import_flow.h) ------------------------------------
  // One Flow, owned by the app and shared by the first-run screen, the start-up offer and the Esc menu's Extras tab (spec
  // 11c: closing a screen never touches it), and its one worker thread. Created at the first use by any of them. It ends
  // on the UI thread at shutdown, after the menu (EndDoa2uImport, beside EndMenuSuits): Shutdown, then the worker joined or
  // detached, then the Flow destroyed. UiTick calls Tick, which launches a Start queued until the swap at start (S3).
  doa4::doa2u_import::Flow* EnsureDoa2uFlow() {
    if (doa2u_flow_) return doa2u_flow_.get();
    doa4::doa2u_import::Effects fx;
    fx.pick_iso = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      return doa4::setup::PickIsoFile(OwnerWindow(), start);
    };
    fx.pick_folder = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      return doa4::photo::PickFolder(OwnerWindow(), start, L"Dead or Alive 4 - choose the DOA2U folder");
    };
    // A worker left running by a Shutdown that timed out may still call these two (5a fix round 1): they capture nothing.
    fx.start_job = doa4::doa2u_import::StartChildJob;
    fx.extract_disc = [](const std::filesystem::path& image, const std::filesystem::path& target,
                         std::function<bool()> cancelled, std::function<void(uint64_t, uint64_t)> progress) {
      return doa4::doa2u_import::ExtractDoa2uFiles(image, target, std::move(cancelled), std::move(progress));
    };
    fx.run_async = [this](std::function<void()> work) {
      // Never over a joinable thread: a Start runs only from kChoose or kResult, so the previous worker has posted its
      // result and is ending; the join waits for that.
      if (doa2u_worker_.joinable()) doa2u_worker_.join();
      doa2u_worker_ = std::thread(std::move(work));
    };
    // The callable queued is the Flow's own (it holds only the Flow's token): nothing of the app is added to it, since a
    // callable queued before Shutdown may run after the Flow is gone (5a re-review N2; not the X2 menu's [this, fn] wrapper).
    fx.post = [this](std::function<void()> fn) { app_context().CallInUIThread(std::move(fn)); };
    fx.save_pending = [this](bool pending) { return SaveDoa2uImportPending(pending); };
    fx.save_source = [this](const std::filesystem::path& source) { return SaveDoa2uSource(source); };
    fx.swap_done = [this] { return doa2u_swap_done_.load(); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][DOA2U-IMPORT] {}", line); };
    // The importer download (P2, P11). pin and get_importer are set together (T3-m2: a pin without get_importer would end
    // every Start in kFailed with the pending flag kept set). get_importer captures nothing (the worker may outlive the
    // app, flow.h Effects); exe_folder is what DownloadNote() reads (left empty, a release exe would always show it).
    fx.pin = doa4::doa2u_importer::GameReleasePin();
    fx.get_importer = [](const auto& exe, const auto& pin, const auto& c, const auto& p) {
      return doa4::doa2u_importer::GetImporter(exe, pin, doa4::doa2u_importer::GameDeps(), c, p);
    };
    fx.exe_folder = ExeFolder();
    doa2u_flow_ = std::make_unique<doa4::doa2u_import::Flow>(std::move(fx));
    return doa2u_flow_.get();
  }

  // What every relaunch lock reads (In::doa2u_import_busy; MenuHost::doa2u_import through online_view::RefuseRelaunch).
  // kQueued counts: a queued Start launches later in this process.
  bool Doa2uImportBusy() const { return doa2u_flow_ && doa2u_flow_->busy(); }

  static std::filesystem::path ExeFolder() { return rex::filesystem::GetExecutableFolder(); }

  // A lobby process (5b fix 1, M6): no session and no DOA4_NP record or replay run, by the rule kind_ uses. Computed here
  // because OnFinalizePaths runs before kind_ is set (OnPostLoadXexImage). Every DOA2U Start and the offer read it.
  bool Doa2uLobby() const {
    const char* np_mode = std::getenv("DOA4_NP");
    return doa4::colour_costumes::KindOf(session_.has_value(), np_mode ? np_mode : "") ==
           doa4::colour_costumes::ProcessKind::kLobby;
  }

  // The start-up offer (one-pick spec 4.6; DecideStartup: a lobby process, pending set, not the first run), after X2's (OP6).
  bool Doa2uOfferDue() {
    return drawer_ && doa4::doa2u_import::DecideStartup(Doa2uLobby(),
                                                        rex::cvar::Query<bool>("doa4_doa2u_import_pending"),
                                                        first_run_shown_)
                          .offer;
  }
  void OpenDoa2uOffer(const rex::PathConfig& paths, const std::function<void(rex::PathConfig)>& resume) {
    REXLOG_INFO("[doa4][SETUP] setup screen: DOA2U offer");
    // "Import the DOA2U costumes again" uses the saved source (doa4_doa2u_source); the screen shows it.
    EnsureDoa2uFlow()->SetSource(doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_doa2u_source")));
    setup_resume_ = [this, paths, resume] { resume(paths); };
    OpenSetup(doa4::SetupHost::Mode::kDoa2uOffer, "", nullptr);
  }
  // X2's offer ended (ResumeFromSetup has closed its screen): the DOA2U offer when it is due, else the start goes on.
  void OfferDoa2uOrResume(const rex::PathConfig& paths, const std::function<void(rex::PathConfig)>& resume) {
    if (Doa2uOfferDue()) {
      OpenDoa2uOffer(paths, resume);
    } else {
      resume(paths);
    }
  }

  // Game exit (plan-check S10; OnShutdown, after EndMenuSuits). The shutdown watchdog (doa4_app_hooks.cpp, armed at the top
  // of OnShutdown) ends the process 5 s after it was armed. This bound, plus the one X2 join that can be busy with it
  // (EndStartupSuits or EndMenuSuits: the start-up flow is gone before the menu's exists), is about 2.55 s: 1.5 s here +
  // about 1.05 s for X2 (its cancel is looked at between 4 MiB reads, with CancelSynchronousIo every 10 ms, its rename
  // retries take about a second, and its waiter polls every 50 ms). That is NOT the whole budget: OnShutdown's earlier
  // steps share the same 5 s (the updater up to 1 s mid-swap, Discord up to 0.25 s, the lobby's UPnP removal up to 2 s,
  // the photo drain up to 1.9 s), so in the worst case the watchdog ends the process before or during this step (final
  // review A m-2, OP-SDD39). The outcome is still safe: the process exit closes the ChildJob's job handle, and
  // KILL_ON_JOB_CLOSE (doa4_doa2u_import_runner.cpp) ends the importer's whole process tree; only the flow's clean-up
  // after the child (the ready marker's removal, flow.cpp DropMarker) is then skipped. A Shutdown that ends the child
  // returns within one poll (250 ms); only a disc extract blocked in a read uses the whole bound, and its worker is then
  // detached.
  static constexpr std::chrono::milliseconds kDoa2uShutdownBound{1500};
  void EndDoa2uImport() {
    if (!doa2u_flow_) return;
    const bool busy = doa2u_flow_->busy();
    if (busy) REXLOG_INFO("[doa4][DOA2U-IMPORT] import busy at shutdown: cancelling");
    const bool ended = doa2u_flow_->Shutdown(kDoa2uShutdownBound);
    if (doa2u_worker_.joinable()) {
      if (ended) {
        doa2u_worker_.join();
      } else {  // blocked in a read: it posts nothing more (Shutdown marked its run abandoned); the Job Object ends the child
        doa2u_worker_.detach();
        REXLOG_WARN("[doa4][DOA2U-IMPORT] the import's worker did not end within {} ms: detached",
                    kDoa2uShutdownBound.count());
      }
    }
    doa2u_flow_.reset();
    if (busy) REXLOG_INFO("[doa4][DOA2U-IMPORT] import stopped at shutdown (pending stays set: the next start offers it)");
  }

  // The Extras notes (5a M8): computed once, at the first ask after the swap at start has run (ReimportNote reads two
  // files), never per frame. Before the swap has run, none: doa2u_swap_problem_ is read only after doa2u_swap_done_.
  doa4::MenuHost::Doa2uImportInfo Doa2uMenuInfo() {
    if (!doa2u_notes_ready_ && doa2u_swap_done_.load()) {
      doa2u_notes_ready_ = true;
      doa2u_info_.swap_problem = doa2u_swap_problem_;
      // P10: a release exe compares with its pin's library_version, a self-built one with the bundled version.json.
      const std::optional<doa4::doa2u_importer::Pin> pin = doa4::doa2u_importer::GameReleasePin();
      doa2u_info_.reimport_note = doa4::doa2u_import::ReimportNote(
          user_data_, ExeFolder(), pin ? std::optional<int>(pin->library_version) : std::nullopt);
    }
    doa4::MenuHost::Doa2uImportInfo info = doa2u_info_;
    info.game_root = SuitsGameRoot();
    info.user_data = user_data_;  // the resolved folder (OnFinalizePaths); empty until then, as the X2 section's
    info.exe_folder = ExeFolder();
    return info;
  }

  // The start-up section is over (UI thread, after a frame): close the screen, end the import flow, resume the start.
  void ResumeFromSetup() {
    std::function<void()> resume = std::move(setup_resume_);
    setup_resume_ = nullptr;
    CloseSetup();
    EndStartupSuits();
    if (resume) {
      resume();
    } else {
      REXLOG_WARN("[doa4][SETUP] the setup section ended with no start to resume");
    }
  }

  // The save and shader-cache folder: --user_data_root, else doa4_user_data,
  // else the SDK's default (Documents\dead_or_alive_4). The SDK reads its own
  // user_data_root before the toml is loaded, so a saved folder can only be
  // applied here; the app's own readers use UserData(), never the base
  // class's user_data_root(), which keeps the pre-hook value.
  rex::PathConfig WithUserData(const rex::PathConfig& sdk) {
    rex::PathConfig paths = sdk;
    const doa4::gamefiles::UserDataChoice choice = doa4::gamefiles::ChooseUserData(
        sdk.user_data_root, !rex::cvar::Query<std::string>("user_data_root").empty(),
        doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_user_data")));
    if (choice.source == doa4::gamefiles::UserDataSource::kSaved) {
      paths.user_data_root = choice.path;
      if (rex::cvar::Query<std::string>("cache_path").empty()) {
        paths.cache_root = choice.path / "cache";  // the SDK's rule, re-applied
      }
    }
    user_data_ = paths.user_data_root;
    static constexpr const char* kSource[] = {"--user_data_root", "doa4_user_data", "default"};
    REXLOG_INFO("[doa4][SETUP] user data: {} ({}), cache {}", doa4::Utf8(user_data_),
                kSource[int(choice.source)], doa4::Utf8(paths.cache_root));
    if (session_) RedirectUserData(&paths);
    return paths;
  }

  // Netplay (Task 12): a process started for an online session runs the guest on <U>/netplay/session, a folder
  // cleared and filled with the host's save. Only the RUNTIME is redirected: user_data_ keeps <U> (the pre-redirect
  // root), which every app-side reader of UserData() reads (photos, the menu, the save backups), and the session's
  // own folders are built from it. The cache stays the player's (<U>/cache or cache_path). A folder that cannot be
  // cleared or written leaves the session off: the process starts offline on <U>.
  void RedirectUserData(rex::PathConfig* paths) {
    namespace restart = doa4::np::restart;
    const std::filesystem::path session = restart::SessionUserData(user_data_);
    std::string error;
    if (!restart::ClearFolder(session, &error) || !restart::WriteSaveFiles(session, session_->files, &error)) {
      REXLOG_WARN("[doa4][NET] WARN session: the session folder {} cannot be prepared ({}): relaunching offline",
                  doa4::Utf8(session), error);
      session_.reset();
      AbortIntoOfflineRelaunch("the session folder cannot be prepared");
      return;
    }
    size_t bytes = 0;
    for (const doa4::np::handoff::File& f : session_->files) bytes += f.data.size();
    paths->user_data_root = session;
    session_user_data_ = session;
    const std::string line =
        fmt::format("[doa4][NET] session user data: {} (save from the host: {} files, {} bytes), cache {}",
                    doa4::Utf8Generic(session), session_->files.size(), bytes, doa4::Utf8Generic(paths->cache_root));
    doa4::np::EarlyLog(line);
    // Starting rules (ruling S14 d): decided once, here, before any guest code, from the hand-off's files, which both
    // sides hold byte-equal (the host packed them, the joiner unpacked the same bytes): a save that already holds the
    // rules (the host's lobby edited its packed copy, np_start_rules.h ApplyToSaveFiles) gets no in-memory write.
    const bool armed = !doa4::np::start_rules::RulesHeld(session_->files);
    doa4::np::start_rules::ArmMemoryWrite(armed);
    doa4::np::EarlyLog(armed ? "[doa4][NET] start rules: the session's save does not hold them (no profile record, one "
                               "too short, or one whose option bytes are not at the targets): written in memory at the "
                               "first match-rule load"
                             : "[doa4][NET] start rules: the session's save holds them: no in-memory write");
  }

  const std::filesystem::path& UserData() const {
    return user_data_.empty() ? user_data_root() : user_data_;
  }

  // Esc menu, Game tab: choose another location (used from the next start).
  void ChangeGameFiles() {
    if (setup_) return;
    REXLOG_INFO("[doa4][SETUP] change screen opened");
    OpenSetup(doa4::SetupHost::Mode::kChange, "", [this](const std::filesystem::path& folder) {
      return SaveGameFiles(folder);
    });
  }

  void CloseSetup() {
    setup_open_.store(false, std::memory_order_release);
    StopSetupTestTick();  // joined before the dialog dies; the timer only posts (never waits for the UI thread), so this cannot deadlock
    setup_.reset();
  }

  // DOA4_SETUP_TEST only: a minimized window never paints, so the dialog's scripted steps also run from this timer (every
  // 100 ms, posted to the UI thread). The posted call checks setup_ on the UI thread, so one that runs after CloseSetup does nothing.
  void StartSetupTestTick() {
    static const bool switch_set = std::getenv("DOA4_SETUP_TEST") != nullptr;  // read once
    if (!switch_set || setup_test_tick_.joinable()) return;
    setup_test_tick_stop_.store(false, std::memory_order_release);
    setup_test_tick_ = std::thread([this] {
      using namespace std::chrono_literals;
      while (!setup_test_tick_stop_.load(std::memory_order_acquire)) {
        app_context().CallInUIThreadDeferred([this] {
          if (setup_) setup_->TestTick();
        });
        for (int i = 0; i < 4 && !setup_test_tick_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(25ms);
        }
      }
    });
  }
  void StopSetupTestTick() {
    setup_test_tick_stop_.store(true, std::memory_order_release);
    if (setup_test_tick_.joinable()) setup_test_tick_.join();
  }

  void OpenSetup(doa4::SetupHost::Mode mode, std::string reason,
                 std::function<std::string(const std::filesystem::path&)> done) {
    doa4::SetupHost host;
    host.mode = mode;
    host.hwnd = OwnerWindow();
    host.reason = std::move(reason);
    host.current = game_files_;
    host.defer = [this](std::function<void()> fn) {
      app_context().CallInUIThreadDeferred(std::move(fn));
    };
    host.post = [this](std::function<void()> fn) { app_context().CallInUIThread(std::move(fn)); };
    host.done = std::move(done);
    host.close = [this, mode] {
      if (mode == doa4::SetupHost::Mode::kFirstRun) {
        REXLOG_INFO("[doa4][SETUP] quit from the setup screen");
        app_context().QuitFromUIThread();
      } else {
        REXLOG_INFO("[doa4][SETUP] change screen closed");
        CloseSetup();
      }
    };
    host.log = [](const std::string& line) { REXLOG_INFO("[doa4][SETUP] {}", line); };
    if (mode != doa4::SetupHost::Mode::kChange) {  // the start-up screens carry the swimsuit section (borrowed pointer)
      host.suits = suits_flow_.get();
      host.user_data = UserData();
      host.suits_finish = [this] { ResumeFromSetup(); };
      host.suits_skip = [this] {  // "Start without swimsuits": the import is not offered again
        SaveSuitsImportPending(false);
        ResumeFromSetup();
      };
    }
    if (mode == doa4::SetupHost::Mode::kFirstRun || mode == doa4::SetupHost::Mode::kDoa2uOffer) {
      host.doa2u = EnsureDoa2uFlow();  // the DOA2U section or offer (the app's one flow, borrowed)
      host.doa2u_again = [this] {  // "Import the DOA2U costumes again": the saved source, in the background
        if (doa2u_flow_ && doa4::doa2u_import::StartAllowed(Doa2uLobby())) {
          doa2u_flow_->Start(game_files_, UserData(), ExeFolder());
        }
        ResumeFromSetup();
      };
      host.doa2u_skip = [this] {  // "Start without DOA2U costumes": pending cleared, not offered again
        SaveDoa2uImportPending(false);
        ResumeFromSetup();
      };
    }
    setup_open_.store(true, std::memory_order_release);
    setup_ = std::make_unique<doa4::SetupDialog>(drawer_, std::move(host));
    StartSetupTestTick();
  }

  // Saves the chosen folder as doa4_game_files (the file, then the cvar the
  // Game tab reads). Returns "" or the failure, which is also logged; after a
  // first-run failure the game still starts with the folder, and the setup
  // screen opens again next time. Saved with forward slashes, so the toml
  // stays readable when an older build (whose F4 "Save to config" wrote
  // strings unescaped) saves it again, and easy to edit by hand.
  std::string SaveGameFiles(const std::filesystem::path& folder) {
    const std::string text = doa4::Utf8Generic(folder);
    const std::string error =
        doa4::SaveTomlKey(ConfigPath(), "doa4_game_files", doa4::TomlString(text));
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_game_files", text);
      REXLOG_INFO("[doa4][SETUP] saved doa4_game_files = {}", text);
    } else {
      REXLOG_WARN("[doa4][SETUP] could not save doa4_game_files ({}); the setup screen will "
                  "open again next time",
                  error);
    }
    return error;
  }

  // The offer-again setting: saved like doa4_game_files. The start-up import Flow's save_pending effect (BeginStartupSuits).
  std::string SaveSuitsImportPending(bool pending) {
    const std::string error =
        doa4::SaveTomlKey(ConfigPath(), "doa4_suits_import_pending", pending ? "true" : "false");
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_suits_import_pending", pending ? "true" : "false");
      REXLOG_INFO("[doa4][SUITS] saved doa4_suits_import_pending = {}", pending ? "true" : "false");
    } else {
      REXLOG_WARN("[doa4][SUITS] could not save doa4_suits_import_pending ({})", error);
    }
    return error;
  }

  // The DOA2U import's two settings (one-pick spec 4.6), saved like doa4_suits_import_pending: the Flow's save_pending and
  // save_source effects, and the offer's "Start without DOA2U costumes". The source is saved with forward slashes, as
  // doa4_game_files is (SaveGameFiles says why).
  std::string SaveDoa2uImportPending(bool pending) {
    const std::string error =
        doa4::SaveTomlKey(ConfigPath(), "doa4_doa2u_import_pending", pending ? "true" : "false");
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_doa2u_import_pending", pending ? "true" : "false");
      REXLOG_INFO("[doa4][DOA2U-IMPORT] saved doa4_doa2u_import_pending = {}", pending ? "true" : "false");
    } else {
      REXLOG_WARN("[doa4][DOA2U-IMPORT] could not save doa4_doa2u_import_pending ({})", error);
    }
    return error;
  }
  std::string SaveDoa2uSource(const std::filesystem::path& source) {
    const std::string text = doa4::Utf8Generic(source);
    const std::string error = doa4::SaveTomlKey(ConfigPath(), "doa4_doa2u_source", doa4::TomlString(text));
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_doa2u_source", text);
      REXLOG_INFO("[doa4][DOA2U-IMPORT] saved doa4_doa2u_source = {}", text);
    } else {
      REXLOG_WARN("[doa4][DOA2U-IMPORT] could not save doa4_doa2u_source ({})", error);
    }
    return error;
  }

  std::filesystem::path ConfigPath() {
    return rex::filesystem::GetExecutableFolder() / (GetName() + ".toml");
  }

  // Override virtual hooks for customization:
  void OnPostInitLogging() override {
    // The dot-product NaN redirect is compile-time, and the build id hashes bytes, not features: this line says
    // whether this exe has it (netplay phase 1, Task 1; the gate reads it from every run's game.log).
    REXLOG_INFO("[doa4][LIFE] dot products: canonical NaN {}", doa4::np::DotProductSelfTest());
    // The netplay release identity (CMakeLists.txt: DOA4_RELEASE_*; "dev" for local builds). A [LIFE] line, so an
    // offline run still has no [NET]/[NP] line (gate S9); plan 1b reads it.
    REXLOG_INFO("[doa4][LIFE] version {} ({} releases of {})", DOA4_RELEASE_TAG, DOA4_RELEASE_CHANNEL, DOA4_RELEASE_REPO);
    // The machine's processor and memory (the GPU has its own "DXGI adapter" lines): a slowdown report needs both.
    REXLOG_INFO("[doa4][LIFE] cpu: {}", doa4::cpu_info::LogLine(doa4::cpu_info::Read()));
    // Task 12 review A Minor 1 (spec G1, "the log names the value it ignored"): a doa4_language / doa4_subtitles value in the
    // settings file the SDK did not take as written ("fr", 2.5, true). The SDK loaded this file (ConfigPath() = its
    // config_path) before logging started, so its own WARN never reached the log.
    {
      std::ifstream f(ConfigPath(), std::ios::binary);
      if (f) {
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        for (const std::string& note : doa4::language::SettingsFileNotes(text)) {
          REXLOG_INFO("[doa4][LANG] settings: {}", note);
        }
      }
    }
#if defined(_WIN32)
    // Task 10 review I4 (carry 2k): how this process was asked to show its window (a relaunch passes it on).
    {
      STARTUPINFOW si{};
      si.cb = sizeof si;
      GetStartupInfoW(&si);
      REXLOG_INFO("[doa4][LIFE] started show_window={}", (si.dwFlags & STARTF_USESHOWWINDOW) ? int(si.wShowWindow) : -1);
    }
#endif
    NetplayAtStart();
  }

  // Netplay (Task 12), before the runtime and the game's first thread: the test dir, the hand-off of a session process
  // (read, deleted, the variable cleared, its build checked, the host's guest settings applied and read back), the
  // switch gate (R22), a replay's recording rules (R21) and the pids.txt line.
  void NetplayAtStart() {
    // The start-up update notice (Task 15): the relaunch markers as this process got them, before this function clears
    // two of them and OnPreSetup the third (doa4_wait_for_previous_instance). DOA4_WAIT_PID is logged but does not count
    // (R106: alone it is a restart the player chose).
    {
      const auto set = [](const char* name) {
        const char* v = std::getenv(name);
        return v && *v;
      };
      update_relaunch_env_ = (set("DOA4_NP_HANDOFF") ? "DOA4_NP_HANDOFF " : "") +
                             std::string(set("DOA4_NP_AFTER_SESSION") ? "DOA4_NP_AFTER_SESSION " : "") +
                             (set("DOA4_WAIT_PID") ? "DOA4_WAIT_PID " : "");
      update_relaunch_ = doa4::update_notice::SessionRelaunch(std::getenv("DOA4_NP_HANDOFF"),
                                                              std::getenv("DOA4_NP_AFTER_SESSION"),
                                                              std::getenv("DOA4_WAIT_PID"), false);
    }
    if (const char* t = std::getenv("DOA4_NP_TEST_DIR"); t && *t) test_dir_ = doa4::PathFromUtf8(t);
    bool had_handoff = false;
#if defined(_WIN32)
    if (const wchar_t* h = _wgetenv(L"DOA4_NP_HANDOFF"); h && *h) {
#else
    if (const char* h = std::getenv("DOA4_NP_HANDOFF"); h && *h) {
#endif
      had_handoff = true;
      {  // carry 2b: the config file as it was before any host setting is applied
        std::error_code ec;
        std::ifstream f(ConfigPath(), std::ios::binary);
        if (f) toml_snapshot_ = std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        toml_had_ = bool(f) || std::filesystem::exists(ConfigPath(), ec);
      }
      const std::filesystem::path path(h);
#if defined(_WIN32)
      SetEnvironmentVariableW(L"DOA4_NP_HANDOFF", nullptr);  // the offline relaunch at the end must not inherit it
      _wputenv(L"DOA4_NP_HANDOFF=");
#else
      unsetenv("DOA4_NP_HANDOFF");  // the offline relaunch at the end must not inherit it
#endif
      ReadHandoff(path);
      // DOA4_NP_TEST_MENU_SAVE: TestMenuSave runs in OnCreateDialogs, after the binds are registered (fix 1, M7)
    }
    doa4::np::SetSwitchContext(session_.has_value(), !test_dir_.empty());
    doa4::np::PrepareReplayRules();
    if (!test_dir_.empty()) {
      const char* kind = (session_ || launch_refused_) ? "session" : (had_handoff || AfterSession()) ? "offline" : "lobby";
      std::error_code ec;
      std::filesystem::create_directories(test_dir_, ec);
      std::ofstream out(test_dir_ / "pids.txt", std::ios::binary | std::ios::app);
      out << "pid " << GetCurrentProcessId() << ' ' << kind << ' '
          << std::chrono::duration_cast<std::chrono::milliseconds>(
                 std::chrono::system_clock::now().time_since_epoch()).count()
          << '\n';
    }
    // fix round M2: like DOA4_WAIT_PID, the marker is for this process only (its own relaunches start clean)
#if defined(_WIN32)
    SetEnvironmentVariableW(L"DOA4_NP_AFTER_SESSION", nullptr);
    _wputenv(L"DOA4_NP_AFTER_SESSION=");
#else
    unsetenv("DOA4_NP_AFTER_SESSION");
#endif
  }

  // Fix round I1/I2: a session start that fails once a host-imposed value was applied (or once the redirect is known
  // wrong) never continues in this process: the offline relaunch (a clean process, DOA4_WAIT_PID) starts now, and this
  // process never builds the runtime (OnFinalizePaths) or never launches the module (OnPreLaunchModule).
  void AbortIntoOfflineRelaunch(const std::string& why) {
    launch_refused_ = true;
    guest_touched_ = true;
    std::string e;
    if (!RelaunchGame(nullptr, true, &e)) {
      REXLOG_ERROR("[doa4][NET] offline relaunch failed: {}", e);
    }
    REXLOG_WARN("[doa4][NET] session start aborted ({}): offline relaunch started, this process quits", why);
  }

  static bool AfterSession() {
    const char* a = std::getenv("DOA4_NP_AFTER_SESSION");
    return a && a[0] == '1';
  }

  // The hand-off of a session process: read and delete the file (one restart per hand-off), unpack, check the build,
  // apply the host's guest settings. Anything wrong: this process starts offline (the peer gives up after 60 s).
  void ReadHandoff(const std::filesystem::path& path) {
    std::vector<uint8_t> bytes;
    {
#if defined(_WIN32)
      HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (h != INVALID_HANDLE_VALUE) {
        uint8_t buf[65536];
        DWORD n = 0;
        while (::ReadFile(h, buf, sizeof buf, &n, nullptr) && n > 0) bytes.insert(bytes.end(), buf, buf + n);
        CloseHandle(h);
      }
      DeleteFileW(path.c_str());
#else
      std::ifstream in(path, std::ios::binary);
      bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      std::error_code ec;
      std::filesystem::remove(path, ec);
#endif
    }
    if (bytes.empty()) {
      doa4::np::EarlyLog(fmt::format("[doa4][NET] hand-off {} unreadable: starting offline", doa4::Utf8Generic(path)));
      return;
    }
    doa4::np::handoff::Handoff h;
    if (const std::string err = doa4::np::handoff::Unpack(bytes, &h); !err.empty()) {
      doa4::np::EarlyLog(fmt::format("[doa4][NET] hand-off {} unreadable ({}): starting offline",
                                     doa4::Utf8Generic(path), err));
      return;
    }
    const uint64_t own = doa4::np::BuildIdValue();
    if (h.build != own || own == 0) {
      doa4::np::EarlyLog(fmt::format("[doa4][NET] WARN session: the hand-off's build {:016x} is not this exe's {:016x}: "
                                     "starting offline", h.build, own));
      return;
    }
    // carry 2b: the SDK never calls rex::cvar::FinalizeInit (sdk-np1 src/core/cvar.cpp: defined, no caller), so the
    // init-only cvars (rexcrt_heap_*) can still be set here, before the runtime exists; ApplyGuestSettings validates
    // the whole text before it sets anything.
    std::string why;
    bool touched = false;
    if (!doa4::np::ApplyGuestText(h.guest_settings, &why, &touched)) {
      if (!touched) {  // refused before any set: this process is still the player's own, it starts offline
        doa4::np::EarlyLog("[doa4][NET] WARN session: the host's guest settings were refused (" + why +
                           "): the session does not start; starting offline");
        return;
      }
      doa4::np::EarlyLog("[doa4][NET] WARN session: the host's guest settings did not take (" + why +
                         ") after some were set: relaunching offline");
      AbortIntoOfflineRelaunch("guest settings");
      return;
    }
    guest_touched_ = true;
    doa4::np::EarlyLog(fmt::format("[doa4][NET] hand-off read: {}, delay {}, {} save files; the session starts",
                                   h.role == doa4::np::handoff::Role::kHost ? "host" : "joiner", int(h.delay),
                                   h.files.size()));
    session_ = std::move(h);
  }
  void OnPreSetup(rex::RuntimeConfig& config) override {
    (void)config;
    doa4_wait_for_previous_instance();  // after "Restart now" in the menu
    // Plan 1b Task 4: the game files Check for Updates renamed away (<name>.old) are no longer in use once the instance
    // that ran from them has exited; one still in use (another instance) stays for the next start. An interrupted
    // check's update_new goes too (fix round M-2); a self-built game's .dev files stay.
    doa4::updater::CleanUpAtStart(doa4::updater::ExeDir());
#if defined(_WIN32)
    // Importer download spec 4.3 "Start-up clean-up" (release exe only): an interrupted download's doa2u_download and
    // doa2u_new go, a D5 doa2u.old is put back or removed. Under the folder lock (D4), so a copy downloading from this
    // folder is left alone. The notes are logged at OnPostSetup (P13: the logger may not be ready here).
    if (doa4::doa2u_importer::GameReleasePin()) {
      doa2u_cleanup_notes_ = doa4::doa2u_importer::CleanUpAtStart(doa4::updater::ExeDir());
    }
#endif
  }
  // void OnLoadXexImage(std::string& xex_image) override {}
  void OnPostSetup() override {
    REXLOG_INFO("[doa4][LIFE] OnPostSetup: runtime ready");
    for (const std::string& note : doa2u_cleanup_notes_) {  // OnPreSetup's importer clean-up (P13); none on a clean folder
      REXLOG_INFO("[doa4][DOA2U-IMPORT] start-up clean-up: {}", note);
    }
    // Test switch: open the Game tab's change screen once the game runs (with
    // DOA4_SETUP_TEST choosing the folder), as "Change..." would.
    if (const char* change = std::getenv("DOA4_SETUP_CHANGE_TEST"); change && change[0] == '1') {
      app_context().CallInUIThreadDeferred([this] { ChangeGameFiles(); });
    }
    // NOTE: log_noisy intentionally left OFF. It was force-enabled during boot
    // bring-up to trace kernel imports; that trace is hot-path spam now and is
    // a no-op at the relwithdebinfo log level (info) anyway.
    MountDiscRoot();
    MountCacheDevice();
    SetUpTitleWord();  // after the mounts, before any guest code runs: the game reads spr.afs and sheet 3's sprite records
    SetUpButtonPrompts();  // after the title word (served over its spr.afs), before SetUpSuits (whose labels go on top)
    StartDoa2uImportTestSeam();  // before SetUpSuits: its Start waits for the DOA2U swap there (DOA4_TEST_DOA2U_IMPORT only)
    SetUpSuits();      // after the mounts and SetUpExtras (OnPostLoadXexImage), before any guest code runs
    doa4_file_readers_log("start-up");  // the readers' counts (0 before guest code) and the installed second table
    // Real online Task 12 (DOA4_RP=online only; rp_switch.h OnlineStart): the identity and the bounded sign-in, after
    // the last install of a start (SetUpSuits) and before any guest code; never in a session process
    doa4::rp::OnlineStart(UserData(), session_.has_value());
    StartThreadSnapshotter();
    StartTestLobbyWatch();  // netplay: DOA4_NP_TEST_DIR only (np_ctl.on creates the lobby)
    {
      // Idle waits (issue #4, doa4_idle_waits.cpp): the loader and GPU fence waits sleep instead of spinning. Before any
      // guest code runs; reads doa4_idle_waits once.
      rex::Runtime* rt = runtime();
      auto* graphics = rt ? dynamic_cast<rex::graphics::GraphicsSystem*>(rt->graphics_system()) : nullptr;
      auto* cp = graphics ? graphics->command_processor() : nullptr;
      doa4_idle_waits_attach(cp);

      // Photo/snapshot capture reads the rendered frame back from guest memory,
      // while normal gameplay does not read resolved render targets from the CPU.
      // In the D3D12 backend, readback_resolve="some" still runs the resolve
      // downscale compute pass (when scaled >1x), 4 barriers, and a PCIe readback
      // copy on every resolve every frame (plus pipeline stalls on new targets).
      // Keep readback_resolve="none" during normal play and toggle "some" on demand
      // on the GPU command thread only while kSnapshotStateAddress (0x831013D8) != 0,
      // unless the user explicitly configured readback_resolve.
      if (rex::cvar::HasNonDefaultValue("readback_resolve")) {
        doa4::photo::InstallReadbackCommandProcessor(nullptr, false);
        REXLOG_INFO("[doa4][GPU] readback_resolve={} (user override; on-demand toggle off)",
                    rex::cvar::Query<std::string>("readback_resolve"));
      } else {
        doa4::photo::InstallReadbackCommandProcessor(cp, cp != nullptr);
        REXLOG_INFO("[doa4][GPU] readback_resolve=none (on-demand 'some' during photo/snapshot capture)");
      }
    }
    StartUpdateNotice();  // after StartNetplaySession (np::Active is known); the check runs on its own thread
  }
  void OnPostLoadXexImage() override {
    REXLOG_INFO("[doa4][LIFE] OnPostLoadXexImage: XEX mapped into guest memory");
    // Real online Task 21 (DOA4_RP=online only; R252): the image's own costume maxima, first, before anything in this
    // process can raise them (SetUpExtras' boxes below, Apply in SetUpSuits); rpo_costume_gate.h. Nothing above writes
    // guest memory.
    if (doa4::rp::Get().mode == doa4::rp::Mode::kOnline) CaptureRetailCostumeMax();
    // Issue #27: RecompLauncher (RECOMPLAUNCHER=1) keeps the game up to date itself; the updater reads the same variable
    // through GameEnv() and refuses every check, and StartUpdateNotice stays off. Read once, before StartNetplaySession.
    launcher_ = doa4::launcher::Detected(std::getenv("RECOMPLAUNCHER"));
    if (launcher_) REXLOG_INFO("[doa4][UPDATE] started by RecompLauncher: the game's own update check is off");
    DumpGuestStrings();
    // Before any guest code allocates: keeps fighter data out of low addresses,
    // where the game's relocation test skips tables (Ryu Hayabusa / Brad Wong crash).
    doa4::ReserveLowGuestMemory(runtime() ? runtime()->memory() : nullptr);
    // What this process is for the colour costumes (doa4_colour_make.h): a match process when it was started for a
    // session (session_, read from the hand-off before the runtime existed) or DOA4_NP is set to anything; else a
    // lobby process. Decided once, here, before SetUpExtras; SetUpSuits (OnPostSetup) reads it.
    {
      const char* np_mode = std::getenv("DOA4_NP");
      kind_ = doa4::colour_costumes::KindOf(session_.has_value(), np_mode ? np_mode : "");
      np_mode_ = np_mode ? np_mode : "";  // DOA2U fix 4 (Task 6b): the same value, for the costume route
    }
    SetUpExtras();  // before any guest code runs: the tweaks patch tables read at boot
    SetUpSnapshotWatcher();  // before the first guest swap, so the swap counts start together
    // Kyoto in Bloom water (ou_runs/kyoto/REPORT.md): with asynchronous compilation the SDK skips a draw whose pipeline
    // is not created yet but still carries out the resolve after it. The canal's ripple simulation feeds each frame from
    // the last, so the one frame it meets its pipelines cold (the fall into the canal, fresh shader cache) copies
    // leftover memory into it and the water stays flat and streaked for the rest of the fight. Compile before drawing
    // instead: a short hitch the first time each new pipeline appears, until the shader cache holds it. Here, before
    // StartNetplaySession and before any guest code runs: a session's host captures this value, and the value a joiner
    // applies from the host's hand-off is the one that stays (OnPostSetup runs after this hook).
    if (rex::cvar::SetFlagByName("async_shader_compilation", "false")) {
      REXLOG_INFO("[doa4][GPU] async_shader_compilation=false (no skipped draws on a pipeline's first use)");
    } else {
      REXLOG_WARN("[doa4][GPU] failed to set async_shader_compilation cvar");
    }
    BuildExtrasCopies();     // before StartNetplaySession: its meta carries the copies' SHA-1
    StartNetplaySession();   // DOA4_NP only: record / replay / hash from the first frame
    // the retail online proof's switch (src/retail/rp_switch.h): before the game's XNetStartup. DOA4_RP=online (Task 12):
    // rpo.log under UserData()/online, or the base build in a session process (session_ is final here: the hand-off
    // was read in NetplayAtStart and a failed redirect cleared it in OnFinalizePaths)
    doa4::rp::AtStart(UserData(), session_.has_value());
    // Skip the boot intro (doa4_intro_skip.h): the start-up value, before any guest code runs; a later change in the menu applies
    // at the next start. In a session the session's movie gate decides alone.
    const bool skip_intro = rex::cvar::Query<bool>("doa4_skip_intro");
    doa4::intro_skip::Arm(skip_intro);
    REXLOG_INFO("[doa4][INTRO] skip the intro: {} (doa4_skip_intro at start-up){}", skip_intro ? "on" : "off",
                doa4::np::Active() ? "; a session runs: its movie gate decides" : "");
    // fix-filetimes: what the guest is shown as file times from here on (np_det.cpp filetimes; a [LIFE] line, so an
    // offline run says so without any [NET]/[NP] line)
    if (const uint64_t ft = rex::filesystem::Entry::fixed_timestamp()) {
      REXLOG_INFO("[doa4][LIFE] file times: every file reports {:016X}", ft);
    } else {
      REXLOG_INFO("[doa4][LIFE] file times: the real ones");
    }
  }

  // "ONLINE" under the title logo (doa4_title_word.h). Any check that fails leaves the game's own title and says why here.
  void SetUpTitleWord() {
    if (!runtime()) return;
    const std::filesystem::path game_root = std::filesystem::absolute(runtime()->game_data_root());
    uint32_t width = 0, height = 0;
    std::string error;
    // The record first: if it is not what was measured, nothing is installed at all.
    error = doa4::title_word::CheckRecord(guest_);
    std::shared_ptr<const doa4::afs::Overlay> spr;
    if (error.empty()) spr = doa4::title_word::BuildOverlay(game_root, &width, &height, &error);
    if (spr) {
      error = doa4::afs::InstallOverlays(
          *runtime()->file_system(), {{doa4::title_word::kSprArchive, spr}},
          {{doa4::title_word::kSprArchive,
            {{doa4::title_word::kSprLogoN, "spLogoN.xpr (title word)"}, {doa4::title_word::kSprLogoW, "spLogoW.xpr (title word)"}}}});
    }
    if (error.empty()) error = doa4::title_word::InstallRecord(guest_, width, height);
    if (!error.empty()) {
      REXLOG_WARN("[doa4][TITLE] no ONLINE under the logo: {}", error);
      return;
    }
    doa4::title_word::EnableWordDraw();
    title_word_line_ = doa4::title_word::FilesLine(spr.get());
    title_spr_ = spr;
    // The digest in the log lets two players' logs be compared by eye as well.
    REXLOG_INFO("[doa4][TITLE] ONLINE under the logo: {}x{} composed into spr.afs entries {} and {}, {}", width, height,
                doa4::title_word::kSprLogoN, doa4::title_word::kSprLogoW, title_word_line_.substr(0, title_word_line_.size() - 1));
  }

  // The button prompts (doa4_button_prompts.h; Esc menu > Controls): spBase.xpr and spCmdlst.xpr redrawn in the saved
  // style and served through spr.afs, on top of the title word's spr.afs when that is in place. Read once here; the menu
  // offers a restart while the saved setting differs. Anything that fails leaves the game's own Xbox buttons and says why.
  void SetUpButtonPrompts() {
    if (!runtime()) return;
    const doa4::prompts::Style style =
        doa4::prompts::FromSetting(rex::cvar::Query<std::string>("doa4_button_prompts"));
    doa4::prompts::SetRunning(style);
    if (style == doa4::prompts::Style::kXbox) return;
    const char* value = doa4::prompts::ChoiceOf(style).value;
    const std::filesystem::path game_root = std::filesystem::absolute(runtime()->game_data_root());
    std::vector<std::string> notes;
    std::string error;
    const std::shared_ptr<const doa4::afs::Overlay> spr =
        doa4::prompts::BuildOverlay(game_root, title_spr_, style, &notes, &error);
    for (const std::string& note : notes) REXLOG_WARN("[doa4][PROMPTS] {}", note);
    if (spr) {
      error = doa4::afs::InstallOverlays(
          *runtime()->file_system(), {{doa4::prompts::kSprArchive, spr}},
          {{doa4::prompts::kSprArchive,
            {{doa4::prompts::kSprBase, "spBase.xpr (button prompts)"},
             {doa4::prompts::kSprCmdlst, "spCmdlst.xpr (button prompts)"}}}});
    } else if (error.empty()) {
      error = "nothing could be redrawn";
    }
    if (!error.empty()) {
      doa4::prompts::SetRunning(doa4::prompts::Style::kXbox);
      REXLOG_WARN("[doa4][PROMPTS] {} button prompts not installed: {}; the game's own Xbox buttons", value, error);
      return;
    }
    title_spr_ = spr;  // SetUpLabels composes on top of this one
    REXLOG_INFO("[doa4][PROMPTS] {} button prompts composed into spr.afs entries {} and {}{}", value,
                doa4::prompts::kSprBase, doa4::prompts::kSprCmdlst, notes.empty() ? "" : " (in part: see above)");
  }

  // Extras copies (doa4_extras_copies.h; extras-copies plan D1, Task 9): with Helena's opera dress or Kokoro's kimonos
  // switched on, the three retail costumes are read from this PC's chrtwo.afs and given their reflection and shadow
  // copies, once, here: in every process kind (lobby, online match, record, replay; there is no hash mode), and in
  // vanilla mode too (the copies come from retail files). A replay has applied the recording's guest settings, the two
  // boxes among them, before this hook (PrepareReplayRules, from NetplayAtStart). SetUpSuits (OnPostSetup) installs the
  // result as its own first overlay attempt; StartNetplaySession puts its SHA-1 in the session's meta.
  void BuildExtrasCopies() {
    const bool opera_on = rex::cvar::Query<bool>("doa4_helena_opera");
    const bool kimonos_on = rex::cvar::Query<bool>("doa4_kokoro_kimonos");
    std::filesystem::path archive;
    if (rex::Runtime* rt = runtime()) {
      std::error_code ec;
      const std::filesystem::path root = std::filesystem::absolute(rt->game_data_root(), ec);
      archive = (ec ? rt->game_data_root() : root) / "chrtwo.afs";
    }
    {
      // The reader keeps chrtwo.afs open while it lives and is for this thread only: made, used and destroyed here
      // (never stored). With both boxes off Build never calls it, so the file is not even opened.
      const doa4::extras_copies::ReadEntry read_entry = doa4::extras_copies::ReadEntryFrom(archive);
      extras_built_ = doa4::extras_copies::Build(opera_on, kimonos_on, read_entry);
    }
    for (const std::string& line : extras_built_.log) REXLOG_INFO("[doa4][EXTRAS] {}", line);
    extras_copies_at_start_.store(static_cast<int>(extras_built_.boxes_at_start), std::memory_order_release);
  }

  // Netplay phase 0 (src/net/np_session.h): inert unless DOA4_NP is set; phase 1 (Task 12): the online session of a
  // process started from a hand-off.
  void StartNetplaySession() {
    doa4::np::Host host;
    // The extras copies' key (np::ExtrasCopiesMetaLine): their SHA-1 when copies were built, else none (the same as both
    // boxes off). Built::sha1 is "" exactly when chrtwo is empty; the decision reads chrtwo all the same (ledger X80).
    host.extras_copies_sha1 = extras_built_.chrtwo.empty() ? std::string() : extras_built_.sha1;
    REXLOG_INFO("[doa4][EXTRAS] extras copies: sha1={} built={}",
                host.extras_copies_sha1.empty() ? std::string("none") : host.extras_copies_sha1,
                extras_built_.chrtwo.size() / 2);
#ifdef DOA4_DOA2U_TEST_NP
    // DOA2U fix 4 plan P8 (Task 6b), test build only: the DOA2U library's key (np::Doa2uMetaLine, record and replay): the
    // lowercase hex SHA-1 of the bytes of <user data>/costumes/doa2u/manifest.txt (the file doa4_library.cpp ReadManifest
    // reads) as found now, before SetUpSuits installs anything, or "none" when the file is absent or cannot be read.
    host.doa2u_sha1 = "none";
    try {
      const std::filesystem::path manifest = UserData() / "costumes" / "doa2u" / "manifest.txt";
      std::error_code size_ec;
      const uintmax_t size = std::filesystem::file_size(manifest, size_ec);
      if (!size_ec) {
        std::ifstream in(manifest, std::ios::binary);
        std::string bytes(size_t(size), '\0');
        if (in && in.read(bytes.data(), std::streamsize(bytes.size())) && uintmax_t(in.gcount()) == size) {
          host.doa2u_sha1 = doa4::gamefiles::Sha1Hex(bytes.data(), bytes.size());
        }
      }
    } catch (...) {
      host.doa2u_sha1 = "none";
    }
    REXLOG_INFO("[doa4][DOA2U] test build: library manifest sha1={}", host.doa2u_sha1);
#endif
    host.capture = [this](doa4::photo::Image* image) { return CaptureFrame(image); };
    host.quit = [this] {
      app_context().CallInUIThreadDeferred([this] { app_context().QuitFromUIThread(); });
    };
    // The folder the game was loaded from (the one MountDiscRoot mounts as the disc), else the one the
    // setup chose: the session hashes its default.xex into the recording's meta.
    if (auto* rt = runtime()) host.game_data_root = std::filesystem::absolute(rt->game_data_root());
    if (host.game_data_root.empty()) host.game_data_root = game_files_;
    host.guest = guest_ready_ ? &guest_ : nullptr;  // the unlock of a session, and of a replay of one (R21)
    if (!session_) {
      doa4::np::Start(std::move(host));
      return;
    }
    StartOnlineSession(std::move(host));
  }

  void StartOnlineSession(doa4::np::Host host) {
    namespace restart = doa4::np::restart;
    // The redirect proof (#0282): the RUNTIME's user data (the root the content manager mounts), not the app's variable.
    rex::Runtime* rt = runtime();
    const std::filesystem::path runtime_ud = rt ? rt->user_data_root() : std::filesystem::path();
    if (!restart::RedirectHolds(runtime_ud, session_user_data_)) {
      REXLOG_WARN("[doa4][NET] WARN session: user data is {}, not the session folder {}: relaunching offline",
                  doa4::Utf8Generic(runtime_ud), doa4::Utf8Generic(session_user_data_));
      AbortIntoOfflineRelaunch("the user-data redirect did not take");
      return;
    }
    REXLOG_INFO("[doa4][NET] redirect verified: the runtime's user data is {}", doa4::Utf8Generic(runtime_ud));
    const bool is_host = session_->role == doa4::np::handoff::Role::kHost;
    const std::filesystem::path dir = restart::SessionDir(user_data_, test_dir_, is_host, std::time(nullptr));
    std::string error;
    if (!restart::ClearFolder(dir, &error)) {
      REXLOG_WARN("[doa4][NET] WARN session: the session folder {} cannot be prepared ({}): restarting offline",
                  doa4::Utf8Generic(dir), error);
      RelaunchOffline();
      return;
    }
    // the save an offline replay of this session starts from (the session's user data without the cache)
    {
      std::error_code ec;
      std::filesystem::create_directories(dir / "ud_start", ec);
      for (const auto& e : std::filesystem::directory_iterator(session_user_data_, ec)) {
        if (e.path().filename() == "cache") continue;
        std::filesystem::copy(e.path(), dir / "ud_start" / e.path().filename(),
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
                              ec);
      }
    }
    host.online = *session_;
    host.session_dir = dir;
    host.test_dir = test_dir_;
    host.release = DOA4_RELEASE_TAG;
    host.read_local_pad = [this](doa4::np::Pad* pad) { return ReadLocalPad(pad); };
    host.restart = [this](bool with_handoff) {
      app_context().CallInUIThreadDeferred([this, with_handoff] {
        std::string e;
        const std::filesystem::path h = restart::HandoffPath(user_data_);
        if (!RelaunchGame(with_handoff ? &h : nullptr, !with_handoff, &e)) {
          REXLOG_ERROR("[doa4][NET] relaunch failed: {}", e);
          if (with_handoff) {  // fix round M5: no hand-off is left for a later start to pick up
            std::error_code ec;
            std::filesystem::remove(h, ec);
          }
        }
        app_context().QuitFromUIThread();
      });
    };
    // the hold banner and the end banner (Task 14): posted to the UI thread, which creates / destroys the overlay
    host.overlay_changed = [this] {
      app_context().CallInUIThreadDeferred([this] { UpdateNetOverlay(); });
    };
    host.send_leave = [this](int32_t frame, doa4::np::wire::LeaveReason reason) {
      if (lobby_) lobby_->SendLeave(frame, reason);
    };
    host.leave_kept = [this] { return lobby_ && lobby_->status().leave_kept; };  // the frame-0 Leave fix
    host.transport = [this]() -> doa4::np::net::Transport* { return lobby_ ? &lobby_->transport() : nullptr; };
    host.session_refused = [this] { return lobby_ && lobby_->status().session_refused; };
    host.quit_session = [this](int32_t frame) { return lobby_ ? lobby_->QuitSession(frame, 150) : 0; };
    host.stop_transport = [this] {
      if (lobby_) lobby_->transport().Stop();
    };
    const doa4::np::handoff::Handoff h = *session_;
    doa4::np::Start(std::move(host));
    // the session lobby: exactly the hand-off's port, Wi-Fi media streaming on (session processes only)
    doa4::np::net::Config cfg = NetConfig();
    cfg.wifi_streaming = true;
    lobby_ = std::make_unique<doa4::np::online::Lobby>();
    lobby_live_.store(lobby_.get(), std::memory_order_release);
    doa4::np::online::Providers p = LobbyProviders(/*session=*/true);
    if (!lobby_->StartInSession(std::move(p), cfg, h,
                                [](int32_t frame, doa4::np::wire::LeaveReason reason) { doa4::np::PeerLeft(frame, reason); },
                                &error)) {
      doa4::np::LogLine("WARN session: could not open UDP port " + std::to_string(h.local_port) + " (" + error + ")");
      REXLOG_WARN("[doa4][NET] banner: could not open UDP port {}", h.local_port);
      doa4::np::Abort("could not open UDP port " + std::to_string(h.local_port));
    }
  }

  // InputSystem::GetState(0): what XamInputGetState returns for user 0 (the session's local pad without a test script).
  // Fix 1 (I2): GetState applies the menu-close hold (OnHoldsGuestUser(0)), so a held slot 0 is sent as a neutral pad:
  // the hold is part of this player's own input, which both games then simulate alike.
  bool ReadLocalPad(doa4::np::Pad* pad) {
    if (menu_open_.load(std::memory_order_acquire) || setup_open_.load(std::memory_order_acquire)) return false;
    rex::Runtime* rt = runtime();
    auto* input = rt ? dynamic_cast<rex::input::InputSystem*>(rt->input_system()) : nullptr;
    if (!input) return false;
    rex::input::X_INPUT_STATE state{};
    if (input->GetState(0, &state) != 0) return false;
    if (!test_dir_.empty()) {  // Hotkeys Task 8 (P3.C2, amendment S9): what GetState returned, before PadFromGuest
      const uint16_t buttons = uint16_t(state.gamepad.buttons);
      const int32_t frame = doa4::np::SessionFrame();
      if (test_inject_on_.load(std::memory_order_acquire) && test_inject_reads_logged_ < 10) {
        ++test_inject_reads_logged_;
        TestLine(fmt::format("[doa4][TEST] local pad read at frame {} while inject on: buttons 0x{:04X}", frame, buttons));
      }
      if ((buttons & doa4::pad_menu::kGuide) && test_guide_bits_logged_ < 10) {
        ++test_guide_bits_logged_;
        TestLine(fmt::format("WARN [doa4][TEST] guide bit in local pad at frame {}", frame));
      }
    }
    *pad = doa4::np::PadFromGuest(reinterpret_cast<const uint8_t*>(&state.gamepad));
    return true;
  }

  void RelaunchOffline() {
    app_context().CallInUIThreadDeferred([this] {
      std::string e;
      if (!RelaunchGame(nullptr, true, &e)) REXLOG_ERROR("[doa4][NET] relaunch failed: {}", e);
      app_context().QuitFromUIThread();
    });
  }

  // net::Config from the settings cvars and, with a test dir only, the harness switches (R11).
  doa4::np::net::Config NetConfig() const {
    namespace net = doa4::np::net;
    net::Config cfg;
    cfg.port = uint16_t(rex::cvar::Query<uint32_t>("netplay_port"));
    cfg.upnp = rex::cvar::Query<bool>("netplay_upnp");
    if (!test_dir_.empty()) {
      auto env = [](const char* n) {
        const char* v = std::getenv(n);
        return std::string(v ? v : "");
      };
      if (env("DOA4_NP_BIND") == "loopback") {
        cfg.loopback = true;
        cfg.lan_broadcast = false;
      }
      if (env("DOA4_NP_STUN") == "off") cfg.stun = false;
      if (env("DOA4_NP_UPNP") == "off") cfg.upnp = false;
      cfg.portmap = env("DOA4_NP_PORTMAP");  // PCP / NAT-PMP plan Task 2: "upnp", "pcp", "natpmp" or "" (design 4.9)
      if (!doa4::np::portmap::KnownOnly(cfg.portmap)) {
        REXLOG_WARN("[doa4][NET] DOA4_NP_PORTMAP '{}' ignored", cfg.portmap);
        cfg.portmap.clear();
      }
      cfg.sim = env("DOA4_NP_SIM");
      if (const std::string d = env("DOA4_NP_SIM_DROP"); !d.empty()) {
        if (!net::sim::ParseDrop(d, &cfg.sim_drop)) REXLOG_WARN("[doa4][NET] DOA4_NP_SIM_DROP '{}' ignored", d);
      }
    }
    if (cfg.loopback) cfg.upnp = false;  // carry 2g: no router mapping for a loopback socket
    return cfg;
  }

  // The lobby's providers (Task 9's interface). In a session process the lobby and transport log into np_log (a
  // transport WARN line fails the run).
  doa4::np::online::Providers LobbyProviders(bool session) {
    namespace online = doa4::np::online;
    namespace restart = doa4::np::restart;
    online::Providers p;
    p.build = [] { return doa4::np::BuildIdValue(); };
    p.release = DOA4_RELEASE_TAG;
    p.updates_by_launcher = launcher_;  // issue #27: local update texts name RecompLauncher
    const std::filesystem::path files_dir = game_files_;
    // title_word_line_ is set once, in OnPostSetup, before any lobby exists. The word sits in guest memory: compared here.
    p.files = [files_dir, word = title_word_line_] { return doa4::np::files::Text(doa4::np::files::Fingerprint(files_dir)) + word; };
    p.guest_settings = [] {
      return doa4::np::handoff::CaptureGuestSettings(
          [](const std::string& name) { return rex::cvar::Query<std::string>(name); });
    };
    // Lockstep port B3: the host's worker order text, read by the lobby once where it builds the hand-off (the form of the text keys
    // read elsewhere in this file, e.g. doa4_photo_dir); a session process never asks for it.
    p.worker_order = [] { return rex::cvar::Query<std::string>("netplay_worker_order"); };
    const std::filesystem::path real = user_data_;
    // Starting rules (np_start_rules.h): the hand-off carries the save with the three match options set, in this packed
    // copy only (the files on disk are never written). A record too short to edit goes unedited (logged); the session
    // then writes the rules in memory instead.
    p.save_files = [real](std::string* error) {
      std::vector<doa4::np::handoff::File> files = SaveFilesOf(real, error);
      if (error->empty()) {
        if (const std::string e = doa4::np::start_rules::ApplyToSaveFiles(&files); !e.empty()) {
          REXLOG_WARN("[doa4][NET] start rules: {}; the session writes them in memory instead", e);
        }
      }
      return files;
    };
    p.suits = suits_checksum_;  // set in SetUpSuits, before any lobby of a process that is not a session (a session sends none)
    p.handoff_path = restart::HandoffPath(user_data_);
    p.restart_into_session = [this] {
      app_context().CallInUIThreadDeferred([this] {
        std::string e;
        const std::filesystem::path h = doa4::np::restart::HandoffPath(user_data_);
        // Release plan Task 3 (DV4, S4): never relaunch out of a DOA ONLINE room, whoever asked (the backstop for a room
        // that started after the joiner's boot answer; the lobby refuses Host, Join, Start and the boot itself). No
        // hand-off is left behind; the lobby leaves kRestarting (RestartFailed), then is closed (Disconnect, queued after
        // it), so a host never sits in kHosting inside a room. The game keeps running.
        if (doa4::rpo::live::CurrentSid() != 0) {
          REXLOG_WARN("[doa4][NET] relaunch into the session refused: {}", doa4::np::online::kRetailRoomText);
          std::error_code ec;
          std::filesystem::remove(h, ec);
          if (lobby_) {
            lobby_->RestartFailed(doa4::np::online::kRetailRoomText);
            lobby_->Disconnect();
          }
          return;
        }
        if (doa4::np::restart::TestNoRestart(!test_dir_.empty(), std::getenv("DOA4_NP_TEST_NO_RESTART"))) {
          // Task 15 carry f (gate S8d): the harness's lobby-only peer. It said yes but stays a lobby, so the other
          // game's session Hello reaches a lobby; no hand-off is left behind for a later start.
          REXLOG_INFO("[doa4][NET] test: DOA4_NP_TEST_NO_RESTART=1: not restarting into the session (staying a lobby)");
          std::error_code ec;
          std::filesystem::remove(h, ec);
          // final review R1-1: a lobby in kRestarting stays silent to a session Hello, so this lobby leaves that state
          // to answer as the lobby it stays (kSession), as the gate expects
          if (lobby_) lobby_->RestartFailed("DOA4_NP_TEST_NO_RESTART");
          return;
        }
        if (!RelaunchGame(&h, false, &e)) {
          REXLOG_ERROR("[doa4][NET] relaunch into the session failed: {}", e);
          std::error_code ec;
          std::filesystem::remove(h, ec);  // fix round M5
        }
        app_context().QuitFromUIThread();
      });
    };
    // Release plan Task 3 (DV4): inside a DOA ONLINE room (a pending one counts) the lobby refuses Host, Join and Start,
    // and the joiner the host's Start. Called on the lobby's I/O thread under the lobby mutex: CurrentSid() takes the
    // rooms mutex, and no rooms code ever takes the lobby's (the only order is lobby mutex -> rooms mutex). A session
    // process never starts the mode, so it answers false there.
    p.retail_room = [] { return doa4::rpo::live::CurrentSid() != 0; };
    p.events_path = user_data_ / "netplay" / "events.txt";
    p.test_dir = test_dir_;
    if (!test_dir_.empty()) {
      for (const char* n : {"DOA4_NP_SEED", "DOA4_NP_DELAY", "DOA4_NP_TEST_BUILD_SALT", "DOA4_NP_TEST_FILES_SALT"}) {
        if (const char* v = std::getenv(n); v && *v) p.test[n] = v;
      }
    }
    if (session) {
      p.log = [](const std::string& line) { doa4::np::LogLine(line); };
    } else {
      p.log = [](const std::string& line) { REXLOG_INFO("{}", line); };
    }
    // Plan 1b Task 4 (fix round I-1/I-3): the in-game updater behind the lobby's seam
    p.updater.start = [this](bool confirm) { return doa4::updater::Start(UpdateRequest(confirm)); };
    p.updater.refuse = [](const std::string& why) { doa4::updater::Refuse(why); };
    p.updater.message = [] { return doa4::updater::Message(); };
    p.updater.busy = [] { return doa4::updater::Busy(); };
    p.updater.restart_pending = [] { return doa4::updater::RestartPending(); };
    return p;
  }

  // A Check for Updates request (the Online tab's button, or np_ctl.on "update"): its log lines go to game.log, and just
  // before the swap the updater asks again whether this game is still offline (fix round I-1). The question runs on the
  // updater's thread: it reads the lobby through lobby_live_ (set once, when the lobby is created) and its thread-safe
  // status(); OnShutdown stops the updater first, so the question is never asked after the lobby is gone.
  doa4::updater::Request UpdateRequest(bool confirm) {
    doa4::updater::Request r;
    r.log = [](const std::string& line) { REXLOG_INFO("{}", line); };
    r.may_swap = [this] {
      if (InOnlineSession()) return false;
      const doa4::np::online::Lobby* l = lobby_live_.load(std::memory_order_acquire);
      return !l || l->status().state == doa4::np::online::State::kOffline;
    };
    r.confirm = confirm;
    // Task 15: the button's answer refreshes the start-up notice's memory (UI thread, PollUpdateNotice)
    r.done = [](const doa4::updater::Result& res) {
      doa4::update_notice::Post({true, res.found, res.tag});
    };
    return r;
  }

  // ---- the DOA2U import's test seam (one-pick plan Task 5b; inert unless set, one log line when used) ----
  //   DOA4_TEST_DOA2U_IMPORT=<source>  in a lobby process, at start: the Extras import from that folder or disc image (an
  //                                    ASCII path, as DOA4_SUITS_IMPORT_TEST), as choosing it and pressing Import would.
  // Read through np::TestSwitch, as DOA4_SUITS_IMPORT_TEST is: nothing in an online session without DOA4_NP_TEST_DIR, and
  // refused in a record or replay run. OnPostSetup calls it before SetUpSuits, so the Start is queued and the first UiTick
  // after the swap at start launches it (S3 in the game).
  void StartDoa2uImportTestSeam() {
    const char* source = doa4::np::TestSwitch("DOA4_TEST_DOA2U_IMPORT");
    if (!source || !*source) return;
    if (!doa4::doa2u_import::StartAllowed(Doa2uLobby())) {  // the rule kind_ uses, as every DOA2U Start (M6)
      REXLOG_INFO("[doa4][DOA2U-IMPORT] TEST SEAM: DOA4_TEST_DOA2U_IMPORT={} refused: not a lobby process", source);
      return;
    }
    doa4::doa2u_import::Flow* flow = EnsureDoa2uFlow();
    flow->SetSource(std::filesystem::path(source));
    const bool started = flow->Start(SuitsGameRoot(), UserData(), ExeFolder());
    REXLOG_INFO("[doa4][DOA2U-IMPORT] TEST SEAM: DOA4_TEST_DOA2U_IMPORT={}: {}", source,
                !started ? "refused: " + flow->refusal()
                : flow->stage() == doa4::doa2u_import::Stage::kQueued ? std::string("queued until the swap at start")
                                                                      : std::string("ended at once (see the result)"));
  }

  // ---- the start-up update notice (update G7, Task 15; doa4_update_notice.h) ----
  // Test seam (inert unless set; one log line each when used; never set by the game or its launcher):
  //   DOA4_TEST_UPDATE_TAG=<tag>    the running tag for the notice and its check, instead of DOA4_RELEASE_TAG
  //   DOA4_TEST_UPDATE_FEED=<file>  the release list is read from that file instead of GitHub; "fail" = no answer
  // The decision is made here, once (OnPostSetup); the check (updater::CheckOnly: the list only, never a download) runs
  // on its own thread; its answer reaches PollUpdateNotice through update_notice::Post.
  void StartUpdateNotice() {
    if (launcher_) {  // issue #27: no notice and no check (the cvar's own "off" text is not used here)
      REXLOG_INFO("[doa4][UPDATE] start-up notice: off (started by RecompLauncher)");
      return;
    }
    namespace un = doa4::update_notice;
    std::string running = DOA4_RELEASE_TAG;
    if (const char* t = std::getenv("DOA4_TEST_UPDATE_TAG"); t && *t) {
      running = t;
      REXLOG_INFO("[doa4][UPDATE] TEST SEAM: running tag {} (DOA4_TEST_UPDATE_TAG; the build's is {})", running,
                  DOA4_RELEASE_TAG);
    }
    const bool netplay = doa4::np::Active();
    const bool relaunch = update_relaunch_ || netplay;
    const bool enabled = rex::cvar::Query<bool>("doa4_update_notice");
    const std::string remembered = un::ReadMemory(user_data_);  // <U> itself, also in a session process (never redirected)
    update_remembered_ = remembered;
    const un::StartPlan plan =
        un::AtStart(enabled, running, doa4::np::rules::IsDevBuild(running), relaunch, remembered);
    std::string relaunch_text;
    if (relaunch || !update_relaunch_env_.empty())  // the markers seen (DOA4_WAIT_PID alone: a normal start, R106)
      relaunch_text = " [" + update_relaunch_env_ + (netplay ? "netplay session" : "") + "]";
    REXLOG_INFO("[doa4][UPDATE] start-up notice: {}{} (doa4_update_notice {}, running {}, remembered {})", plan.why,
                relaunch_text, enabled ? "on" : "off", running, remembered.empty() ? "none" : remembered);
    if (plan.clear_memory) SetUpdateMemory("");
    if (!plan.show.empty()) update_notice_tag_ = plan.show;
    if (!plan.check) return;
    doa4::updater::Env env = doa4::updater::GameEnv();
    env.current = running;
    auto get = env.get;
    if (const char* f = std::getenv("DOA4_TEST_UPDATE_FEED"); f && *f) {
      const std::string feed = f;
      REXLOG_INFO("[doa4][UPDATE] TEST SEAM: the release list comes from {} (DOA4_TEST_UPDATE_FEED), not GitHub", feed);
      get = [feed](const std::string&, bool, const doa4::updater::Sink& sink, std::string* error) {
        if (feed == "fail") {
          *error = "TEST SEAM: no answer";
          return false;
        }
        std::ifstream in(doa4::PathFromUtf8(feed), std::ios::binary);
        const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!in && body.empty()) {
          *error = "TEST SEAM: cannot read " + feed;
          return false;
        }
        return sink(body.data(), body.size());
      };
    }
    // every request the start-up check makes is logged (the evidence that a start asked, or did not)
    env.get = [get](const std::string& url, bool api, const doa4::updater::Sink& sink, std::string* error) {
      REXLOG_INFO("[doa4][UPDATE] start-up check: GET {}", url);
      return get(url, api, sink, error);
    };
    const bool started = doa4::updater::StartCheckOnly(std::move(env), [](const doa4::updater::Result& r) {
      REXLOG_INFO("[doa4][UPDATE] start-up check: {}", r.message);
      doa4::update_notice::Post({false, r.found, r.tag});
    });
    if (!started) REXLOG_WARN("[doa4][UPDATE] start-up check: could not start");
  }

  // The memory file in the user-data folder (<U>/update_notice.txt); never written in an online session (R51): a process
  // started for one (session_, guest_touched_: also after an aborted start) or any netplay session running (np::Active).
  void SetUpdateMemory(const std::string& tag) {
    if (session_.has_value() || guest_touched_ || doa4::np::Active()) {
      REXLOG_INFO("[doa4][UPDATE] notice memory not written (a session process): {}", tag.empty() ? "clear" : tag);
      return;
    }
    const std::string error = doa4::update_notice::WriteMemory(user_data_, tag);
    if (!error.empty()) {
      REXLOG_WARN("[doa4][UPDATE] notice memory: {}", error);
      return;
    }
    update_remembered_ = tag;
    REXLOG_INFO("[doa4][UPDATE] notice memory: {}", tag.empty() ? "cleared" : tag);
  }

  // UiTick: answers that arrived, then the title watch. The notice shows while PRESS START is drawn and goes for the rest of
  // the run with the Start press on the title (R103: the attract only hides it until the title is back).
  void PollUpdateNotice() {
    namespace un = doa4::update_notice;
    for (const un::Arrival& a : un::TakeArrivals()) {
      const un::MemoryPlan p = a.from_button ? un::RefreshFromButton(a.found, a.tag, update_remembered_)
                                             : un::AfterCheck(a.found, a.tag, update_remembered_);
      // issue #27: under RecompLauncher every check asks nothing and answers kUpdatesText (found stays kFailed,
      // doa4_updater.cpp CheckAndUpdate / CheckOnly); say so rather than "no answer". launcher_ is read, not
      // updater::Message(): the arrival carries no message and the shared one may already hold a later answer.
      if (launcher_ && a.found == doa4::updater::Found::kFailed)
        REXLOG_INFO("[doa4][UPDATE] {}: refused (started by RecompLauncher)",
                    a.from_button ? "Check for Updates" : "start-up check");
      else
        REXLOG_INFO("[doa4][UPDATE] {}: {}", a.from_button ? "Check for Updates" : "start-up check", p.why);
      if (p.write) SetUpdateMemory(p.memory);
      if (!p.show.empty()) {
        if (update_title_ended_) {
          REXLOG_INFO("[doa4][UPDATE] notice: {} not shown (Start was pressed on the title before the answer came)",
                      p.show);
        } else {
          update_notice_tag_ = p.show;
        }
      }
    }
    un::TitleWatch& w = un::Title();
    const uint32_t now = doa4::intro_skip::Swaps();
    // R105: a press on the title is pending until the next screen's own sprite confirms it (the hook logs that sprite)
    const bool pending = w.Pending(now);
    if (pending != update_title_pending_) {
      update_title_pending_ = pending;
      if (update_title_lines_ < 32) {
        ++update_title_lines_;
        if (pending) {
          REXLOG_INFO("[doa4][UPDATE] title: press at swap {} pending (swap {}): the notice hides until it is confirmed "
                      "or cancelled", w.PressSwap() - 1, now);
        } else if (!w.Ended()) {
          REXLOG_INFO("[doa4][UPDATE] title: press at swap {} cancelled at swap {} (PRESS START last drawn at swap {})",
                      w.PressSwap() - 1, now, w.LastVisibleSwap() - 1);
        }
      }
    }
    if (!update_title_ended_ && w.Ended()) {
      update_title_ended_ = true;
      REXLOG_INFO("[doa4][UPDATE] title: Start pressed on the title at swap {}, confirmed by sprite {:#x}, PRESS START last "
                  "drawn at swap {} (now {}; {} visible, {} hidden submissions): the notice ends for this run",
                  w.PressSwap() - 1, w.ConfirmSprite(), w.LastVisibleSwap() - 1, now, w.VisibleCount(), w.HiddenCount());
    }
    // PRESS START's own comings and goings (the attract), logged whether or not there is a notice (capped)
    const uint32_t last = w.LastVisibleSwap();
    const bool drawn = last != 0 && (now <= last - 1 || now - (last - 1) <= un::kGapSwaps);
    if (drawn != update_title_drawn_) {
      update_title_drawn_ = drawn;
      if (update_title_lines_ < 32) {
        ++update_title_lines_;
        REXLOG_INFO("[doa4][UPDATE] title: PRESS START {} at swap {} (last drawn at swap {})", drawn ? "on screen" : "gone",
                    now, w.LastVisibleSwap() - 1);
      }
    }
    const bool shown = !update_notice_tag_.empty() && !update_title_ended_ && w.DrawnNow(now);
    if (shown != update_notice_shown_) {
      update_notice_shown_ = shown;
      if (shown) {
        REXLOG_INFO("[doa4][UPDATE] notice: shown \"{}\" (swap {})", un::DisplayText(update_notice_tag_), now);
      } else {
        REXLOG_INFO("[doa4][UPDATE] notice: hidden (swap {})", now);
      }
      UpdateNetOverlay();
    }
  }

  // The host's save: every file below <U>/B13EBABEBABEBABE/544307D1/, named from <U> with '/' separators.
  static std::vector<doa4::np::handoff::File> SaveFilesOf(const std::filesystem::path& real, std::string* error) {
    std::vector<doa4::np::handoff::File> out;
    const std::filesystem::path root = real / "B13EBABEBABEBABE" / "544307D1";
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
      *error = "no save folder " + doa4::Utf8Generic(root);
      return out;
    }
    for (auto it = std::filesystem::recursive_directory_iterator(root, ec); !ec && it != std::filesystem::recursive_directory_iterator();
         it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      doa4::np::handoff::File f;
      f.name = std::string(doa4::np::handoff::kSavePrefix) +
               doa4::Utf8Generic(std::filesystem::relative(it->path(), root, ec));
      std::ifstream in(it->path(), std::ios::binary);
      f.data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      out.push_back(std::move(f));
    }
    if (ec) *error = "cannot list " + doa4::Utf8Generic(root);
    return out;
  }

  // With a test dir (DOA4_NP_TEST_DIR), in a process that is not a session: the harness drives the lobby through
  // np_ctl.on. status.txt says "offline" at once (np_pair waits for it); the lobby is created when the first request
  // file arrives (spec 4: no socket before that), and its own I/O thread polls from then on.
  void StartTestLobbyWatch() {
    if (test_dir_.empty() || session_) return;
    {
      const std::string text = "state=offline\nport=0\npeer_port=0\nping=0.0\ndelay=" +
                               std::to_string(rex::cvar::Query<int32_t>("netplay_delay")) +
                               "\ncan_start=0\nevent=\nrefusal=none\n";
      const std::filesystem::path tmp = test_dir_ / "status.tmp", dst = test_dir_ / "status.txt";
      {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << text;
      }
#if defined(_WIN32)
      MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING);
#else
      std::error_code ec;
      std::filesystem::rename(tmp, dst, ec);  // rename(2) replaces in one step
#endif
    }
    lobby_watch_ = std::thread([this] {
      using namespace std::chrono_literals;
      while (!lobby_watch_stop_.load(std::memory_order_acquire)) {
        std::error_code ec;
        if (std::filesystem::exists(test_dir_ / "np_ctl.on", ec)) {
          app_context().CallInUIThreadDeferred([this] { EnsureLobby(); });
          return;
        }
        std::this_thread::sleep_for(100ms);
      }
    });
  }

  // The Online tab (Task 14) or the first np_ctl.on: the lobby, created once.
  void EnsureLobby() {
    if (lobby_ || session_) return;
    // Release plan Task 3 (DV3): the lobby-code lobby runs beside DOA ONLINE (Task 12's early return under the mode is
    // gone; rpo_live.h BlocksLobby says why). Inside a DOA ONLINE room the lobby refuses Host, Join and Start itself.
    lobby_ = std::make_unique<doa4::np::online::Lobby>();
    lobby_live_.store(lobby_.get(), std::memory_order_release);  // the updater's may_swap question reads it
    // DV4: a lobby waiting or about to start when this game's DOA ONLINE room starts is closed. The hook runs on the
    // guest thread that began the room, after the rooms mutex: it only posts; OnShutdown clears it (it captures this; a
    // copy taken before the clear may still post once, final review M2).
    doa4::rpo::live::SetRoomStartedHook([this] {
      app_context().CallInUIThreadDeferred([this] { CloseLobbyForRoom(); });
    });
    std::string error;
    if (!lobby_->Start(LobbyProviders(false), NetConfig(), &error)) {
      REXLOG_WARN("[doa4][NET] the lobby could not start: {}", error);
    } else {
      REXLOG_INFO("[doa4][NET] lobby started on port {}", lobby_->status().port);
      // the player's delay preference (with a test dir the harness's DOA4_NP_DELAY, read by the lobby itself, stays in charge)
      if (test_dir_.empty()) {
        lobby_->SetDelay(rex::cvar::Query<bool>("netplay_delay_auto"), rex::cvar::Query<int32_t>("netplay_delay"));
      }
    }
    UpdateNetOverlay();
  }

  // Release plan Task 3 (DV4; ruling T3-R1): on the UI thread, after a DOA ONLINE room started (rpo_live's room-started
  // hook). The sid is read again: a room that already ended (a pending create or join that failed) closes nothing. A
  // lobby closed for a pending room that then fails stays closed (the player presses Host again). One line per close.
  void CloseLobbyForRoom() {
    if (!lobby_) return;
    const bool retail_room = doa4::rpo::live::CurrentSid() != 0;
    if (!doa4::online_view::ClosesLobbyForRoom(retail_room, lobby_->status().state, InOnlineSession())) return;
    lobby_->Disconnect();
    REXLOG_INFO("[doa4][NET] lobby closed: a DOA ONLINE room started");
  }

  // ---- the Online tab, the banner (Task 14) and the match box (match-box plan Task 2) ----
  // This process runs an online session: the one predicate behind the menu locks, their refusals and the tab.
  bool InOnlineSession() const { return session_.has_value() && !launch_refused_; }
  // The menu's locks and their refusals: in a session, or the lobby is starting one (online_view::SessionLocks).
  bool SessionLocked() { return doa4::online_view::SessionLocks(OnlineViewIn(false)); }

  doa4::online_view::In OnlineViewIn(bool tab_shown) {
    doa4::online_view::In in;
    if (lobby_) {
      in.lobby = lobby_->status();
      in.lobby_open = true;
    }
    in.in_session = InOnlineSession();
    if (in.in_session) {
      const doa4::np::NetTiming t = doa4::np::LastTiming();
      in.frame = t.frame;
      in.delay = t.delay;
      in.ping_ms = t.ping_ms;
      in.frames_ahead = t.frames_ahead;
    }
    in.release = DOA4_RELEASE_TAG;
    // Only when the Online tab draws or a lobby / session exists (spec 4: an offline game that never opened the tab
    // hashes nothing); once, on the UI thread. net_build_hashes_ counts the computations (the log line below).
    if (net_build_id_ == 0 && doa4::online_view::NeedsBuildId(tab_shown, lobby_ != nullptr, in.in_session)) {
      net_build_id_ = doa4::np::BuildIdValue();
      REXLOG_INFO("[doa4][NET] build id hashed for the Online tab/lobby (computation {})", ++net_build_hashes_);
    }
    in.build = net_build_id_;
    in.update_busy = doa4::updater::Busy();  // fix round I-1: Join, Host and the button follow the updater
    in.restart_pending = doa4::updater::RestartPending();
    in.suits_import_busy = menu_suits_flow_ && menu_suits_flow_->busy();  // the Esc import runs (UI thread)
    in.suits_restart_pending = suits_restart_pending_;                    // the latch, not restart_needed()
    in.doa2u_import_busy = Doa2uImportBusy();  // the relaunch into a session would end it (one-pick S6); no latch after
    in.launcher = launcher_;  // issue #27: the launcher line in the button's place
    in.rpo_line = doa4::rpo::live::TabLine();  // Task 12: DOA4_RP=online's line (its own line since release Task 3), or ""
    in.retail_room = doa4::rpo::live::CurrentSid() != 0;  // release Task 3 (D3): Join, Host and Start off in a room
    // Release plan 3, item 6: the ping lines, only while the Online tab draws (the per-frame callers pass false)
    if (tab_shown && in.retail_room) {
      for (doa4::rpo::live::RoomPing& p : doa4::rpo::live::RoomPings()) {
        in.room_pings.push_back({std::move(p.name), p.ms});
      }
    }
    return in;
  }

  doa4::NetOverlay::Content NetOverlayContent() {
    namespace ov = doa4::online_view;
    const bool in_session = InOnlineSession();
    ov::Ending ending = ov::Ending::kNone;
    std::string reason;  // of this PC's own internal end only (BannerText reads it for kInternal alone)
    if (in_session) {
      switch (doa4::np::LastResult().end) {
        case doa4::np::live::End::kLeft: ending = ov::Ending::kLeft; break;
        case doa4::np::live::End::kPeerLeft: {  // review I2: the text follows the reason
          const doa4::np::live::FrameResult r = doa4::np::LastResult();
          ending = ov::PeerLeftEnding(r.peer_reason, r.end_frame, doa4::np::SessionRefused());
          break;
        }
        case doa4::np::live::End::kLost: ending = ov::Ending::kLost; break;
        case doa4::np::live::End::kDesync: ending = ov::Ending::kDesync; break;
        case doa4::np::live::End::kFrame0Timeout: ending = ov::Ending::kFrame0Timeout; break;
        case doa4::np::live::End::kInternal:
          // An end np::Abort made (this PC cannot build the costume tables, or its port did not open) carries a reason
          // written to be shown: it goes into this PC's banner. Every other internal end has none here (AbortReason
          // is empty: their texts are for the log) and keeps the fixed text. Nothing sends it to the other PC.
          ending = ov::Ending::kInternal;
          reason = doa4::np::AbortReason();
          break;
        case doa4::np::live::End::kWorkerOrder: ending = ov::Ending::kWorkerOrder; break;  // lockstep port B3
        case doa4::np::live::End::kNone: break;
      }
    }
    doa4::NetOverlay::Content c;
    c.banner = ov::BannerText(in_session && doa4::np::BannerWaiting(), ending, reason);
    // the match box as RefreshMatchBox last decided it, not drawn while a banner or a timed text is up (DV7)
    c.match_box = ov::MatchBoxDrawn(match_box_.text, !c.banner.empty(), net_overlay_ && net_overlay_->TimedUp());
    if (REXCVAR_GET(doa4_show_fps)) {
      c.fps = doa4::unlocked_fps::FpsText(fps_meter_.Text(), presented_rate_meter_.Rate(),
                                          rex::graphics::unlocked::ActiveRate() != 60);
    }
    if (update_notice_shown_) c.notice = doa4::update_notice::DisplayText(update_notice_tag_);
    const auto ready_hud = doa4::rpo::ready::PublishedHud(ReadyNowMs());
    c.ready_mode = static_cast<uint8_t>(ready_hud.mode);
    c.ready_peer = ready_hud.peer_name;
    c.ready_secs = ready_hud.secs_left;
    return c;
  }

  // The overlay exists only while the banner is up, the match box wants it (match_box_.overlay: the setting is on and this
  // copy fights an online match, RefreshMatchBox), the FPS line is on, the update notice or a timed text is up: while
  // any ImGui dialog exists the presenter paints from the UI thread. UI thread only.
  void UpdateNetOverlay() {
    if (net_closing_.load(std::memory_order_acquire) || !drawer_) return;
    const bool in_session = InOnlineSession();
    // the banner text is logged here, not in the overlay's OnDraw: a minimized window never paints (the harness's games)
    const std::string banner = in_session ? NetOverlayContent().banner : std::string();
    const bool want = match_box_.overlay || REXCVAR_GET(doa4_show_fps) ||
                      update_notice_shown_ ||  // Task 15: the start-up update notice on the title
                      (net_overlay_ && net_overlay_->TimedUp()) ||  // real online Task 12: a timed text is up
                      ready_hud_active_ ||
                      !banner.empty();
    if (banner != net_logged_banner_) {
      net_logged_banner_ = banner;
      if (!banner.empty()) REXLOG_INFO("[doa4][NET] overlay: banner \"{}\"", banner);
    }
    if (want && !net_overlay_) {
      net_overlay_ = std::make_unique<doa4::NetOverlay>(drawer_, [this] { return NetOverlayContent(); });
      REXLOG_INFO("[doa4][NET] overlay: shown");
    } else if (!want && net_overlay_) {
      net_overlay_.reset();
      REXLOG_INFO("[doa4][NET] overlay: hidden");
    }
  }

  // The match box (match-box plan Task 2), its one owner: builds online_view::MatchBoxIn, stores match_box_ and the log
  // state, logs a change ("[doa4][NET] match box: ..."; a minimized window never paints, so the line is the evidence)
  // and returns whether match_box_ changed. The caller then calls UpdateNetOverlay when it did. UI thread only; the
  // callers are UiTick (10 a second), F9 (ToggleNetStats) and the Online tab's checkbox (host.online.shown_changed).
  // The box (rpo::match::PublishedBox) and np::LastFightState() are as of the last frame step: while the game steps no
  // frame (a load, a hold, the Esc menu if the game pauses there) they keep the last values; CurrentSid() != 0 covers
  // leaving the room meanwhile; the look (Task 3) checks Esc menu open and loads.
  bool RefreshMatchBox() {
    namespace ov = doa4::online_view;
    namespace rm = doa4::rpo::match;
    ov::MatchBoxIn in;
    in.on = REXCVAR_GET(netplay_match_box);
    in.in_session = InOnlineSession();
    in.fight_state = doa4::np::LastFightState();
    if (in.in_session) {  // a lobby-code session (it wins: it cannot co-occur with a room match)
      const doa4::np::NetTiming t = doa4::np::LastTiming();
      in.delay = t.delay;
      in.ping_ms = ov::SessionPing(t.ping_ms);
    } else if (const std::optional<rm::BoxMatch> box = rm::PublishedBox();
               box && doa4::rpo::live::CurrentSid() != 0) {  // a DOA ONLINE room match this copy fights in
      in.room_match = true;
      in.delay = int(box->delay);
      // The ping: the largest over the other fighters (BoxPing), each found by its number in the room's ping list.
      // RoomPings() takes the rooms', the seam's and the carrier's mutexes in turn: called once per refresh (a local copy
      // the lookup reads), and only when the box can show its text.
      if (in.on && (in.fight_state == 2 || in.fight_state == 3)) {
        const std::vector<doa4::rpo::live::RoomPing> pings = doa4::rpo::live::RoomPings();
        in.ping_ms = rm::BoxPing(*box, [&pings](uint64_t id) -> std::optional<uint32_t> {
          const std::optional<uint32_t> number = doa4::rpo::NumberOfXuid(id);
          if (!number) return std::nullopt;
          for (const doa4::rpo::live::RoomPing& p : pings) {
            if (p.number == *number) return p.ms;
          }
          return std::nullopt;
        });
      }
    }
    const ov::MatchBox box = ov::DescribeMatchBox(in);
    const std::string line = ov::MatchBoxLogLine(in, box, &match_box_log_);
    if (!line.empty()) REXLOG_INFO("{}", line);
    if (box == match_box_) return false;
    match_box_ = box;
    return true;
  }

  // F9: the match box on or off (in memory only; the Online tab checkbox saves the setting). The box goes or comes at
  // once (the refresh, then the overlay).
  void ToggleNetStats() {
    const bool now = !rex::cvar::Query<bool>("netplay_match_box");
    rex::cvar::SetFlagByName("netplay_match_box", now ? "true" : "false");
    REXLOG_INFO("[doa4][NET] F9: match box {}", now ? "on" : "off");
    RefreshMatchBox();
    UpdateNetOverlay();
  }

  // F7: the FPS line (in memory only; the Game tab checkbox saves the setting).
  void ToggleFps() {
    const bool now = !rex::cvar::Query<bool>("doa4_show_fps");
    rex::cvar::SetFlagByName("doa4_show_fps", now ? "true" : "false");
    REXLOG_INFO("[doa4][UI] F7: FPS line {}", now ? "on" : "off");
    UpdateNetOverlay();
  }

  uint32_t GpuSwaps() {
    rex::Runtime* rt = runtime();
    auto* graphics = rt ? dynamic_cast<rex::graphics::GraphicsSystem*>(rt->graphics_system()) : nullptr;
    rex::graphics::CommandProcessor* processor = graphics ? graphics->command_processor() : nullptr;
    return processor ? processor->swap_count() : 0;
  }

  // Ten times a second on the UI thread: everything that follows state other parts of the game change.
  void UiTick() {
    if (net_closing_.load(std::memory_order_acquire)) return;
    UpdateCursor();
    SyncCostumeCounts();
    LatchSuitsRestart();  // the Esc import ended (a timer, not a painted frame)
    if (doa2u_flow_) doa2u_flow_->Tick();  // a DOA2U Start queued until the swap at start launches here (S3)
    PollExtrasRequest();
    SaveLanguageChoice();
    PollUpdateNotice();  // Task 15: arrived answers, the title watch (a timer: a minimized window never paints)
    PollOnlineNotice();  // real online Task 12: an offline start's text after the game's sign-in screen
    if (photo_notice_) photo_notice_->CheckExpiry();
    // match-box Task 2 (MB-T2d): before PaintOverlayDuringHold, so the hold watch sees the new content on this tick
    const bool ready_now = doa4::rpo::ready::PublishedHud(ReadyNowMs()).mode != doa4::rpo::ready::HudMode::kNone;
    const bool ready_changed = ready_now != ready_hud_active_;
    ready_hud_active_ = ready_now;
    if (RefreshMatchBox() || ready_changed) UpdateNetOverlay();
    if (REXCVAR_GET(doa4_show_fps)) {
      const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
      fps_meter_.Sample(GpuSwaps(), now);
      const bool unlocked_on = rex::graphics::unlocked::ActiveRate() != 60;
      if (unlocked_on) presented_rate_meter_.Sample(rex::graphics::unlocked::PresentedCount(), now);
      if (now >= fps_next_log_) {  // the harness's evidence: a minimized window never paints the box
        fps_next_log_ = now + 10.0;
        REXLOG_INFO("[doa4][UI] fps: {}",
                    doa4::unlocked_fps::FpsText(fps_meter_.Text(), presented_rate_meter_.Rate(), unlocked_on));
      }
    } else {
      fps_meter_ = {};  // on again later: a new window, not an average over the time it was off
      presented_rate_meter_ = {};
    }
    PaintOverlayDuringHold();
  }

  // Real online Task 12 (UI thread, every UI tick): each sign-in screen of an offline DOA4_RP=online start (rpo_live.h
  // NoteSigninUi; the game goes back to MODE SELECT) shows the start's text for kNoticeMs in the overlay; the overlay
  // goes when the text has ended and nothing else wants it. The text is logged when shown (a minimized window never
  // paints: the harness's evidence).
  void PollOnlineNotice() {
    if (!drawer_) return;
    std::string text;
    const uint32_t ms = doa4::rpo::live::kNoticeMs;
    const bool show = doa4::rpo::live::TakeNotice(&text) && !text.empty();
    if (show) {
      if (!net_overlay_) {
        net_overlay_ = std::make_unique<doa4::NetOverlay>(drawer_, [this] { return NetOverlayContent(); });
        REXLOG_INFO("[doa4][NET] overlay: shown");
      }
      net_overlay_->ShowFor(text, ms);
      online_notice_up_ = true;
      REXLOG_INFO("[doa4][RPO] notice shown for {} ms: {}", ms, text);
    } else if (online_notice_up_ && !(net_overlay_ && net_overlay_->TimedUp())) {
      online_notice_up_ = false;
      UpdateNetOverlay();  // the text has ended: the overlay stays only if something else wants it
    }
  }

  // Issue #4: the overlay is display-only (doa4_net_overlay.h), so the guest output's frames repaint it. During a hold
  // (no guest frame: "Waiting for the other player...") nothing would paint a new banner or match box text, so a paint is
  // requested while the overlay still has content it has not shown AND no guest frame came since the previous tick
  // (overlay_paint::HoldWatch): while the game runs, even slowly, its frames draw the change, and a request there would
  // only add a present that repeats the last frame. A minimized window never paints; the request is a no-op there.
  void PaintOverlayDuringHold() {
    const bool needs = net_overlay_ && net_overlay_->NeedsPaint(NetOverlayContent());
    if (!overlay_hold_.Tick(needs, GpuSwaps())) return;  // every tick, so the count stays the previous tick's
    if (overlay_hold_.StreakStarted()) REXLOG_INFO("[doa4][NET] overlay: no frame for a tick, a paint is requested");
    rex::Runtime* rt = runtime();
    auto* graphics = rt ? dynamic_cast<rex::graphics::GraphicsSystem*>(rt->graphics_system()) : nullptr;
    rex::ui::Presenter* presenter = graphics ? graphics->presenter() : nullptr;
    if (presenter) presenter->RequestUIPaintFromUIThread();
  }

  // A language picked on the game's own options screen (doa4_language_hooks.cpp notes it on the game thread, never in a
  // session or a replay): both keys saved as integers, then the cvars set to match, so the SDK's F4 "Save to config"
  // (which writes every changed cvar) keeps them. What this run applied is latched (SavedForThisRun) and does not change.
  // A process started for a session never saves (R15): session_ (the hand-off was read) or guest_touched_ (a host value
  // was applied; it stays set after an aborted start). That covers a start that fails before np::Start (ClearFolder ->
  // RelaunchOffline), where np::Online() is false and the hook's gate is open while the module runs until the quit.
  void SaveLanguageChoice() {
    const std::optional<doa4::language::Seen> seen = doa4::language::TakePendingSave();
    if (!seen) return;
    const std::string text = std::to_string(seen->text), subtitles = std::to_string(seen->subtitles);
    if (!doa4::language::SavesChoices(session_.has_value(), guest_touched_)) {
      REXLOG_INFO("[doa4][LANG] text {} subtitles {} not saved (a session process never saves)", text, subtitles);
      return;
    }
    std::string error = doa4::SaveTomlKey(ConfigPath(), "doa4_language", text);
    if (error.empty()) error = doa4::SaveTomlKey(ConfigPath(), "doa4_subtitles", subtitles);
    if (!error.empty()) {
      REXLOG_WARN("[doa4][LANG] text {} subtitles {} not saved: {}", text, subtitles, error);
      return;
    }
    rex::cvar::SetFlagByName("doa4_language", text);
    rex::cvar::SetFlagByName("doa4_subtitles", subtitles);
    REXLOG_INFO("[doa4][LANG] saved text {} subtitles {} (game options)", text, subtitles);
  }

  // Test switch: DOA4_EXTRAS_REQUEST=<file>: the file's text goes to MenuDialog::TestAction, once (a minimized window
  // never paints the menu, and a test never clicks in front of the user).
  void PollExtrasRequest() {
    static const char* const path = doa4::np::TestSwitch("DOA4_EXTRAS_REQUEST");  // what a click would do: not a player's to set online
    if (!path || !path[0]) return;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return;
    std::string action;
    {
      std::ifstream in(path);
      std::getline(in, action);
    }
    std::filesystem::remove(path, ec);
    const bool was_open = menu_ != nullptr;
    if (!was_open) ToggleMenu();
    if (menu_) menu_->TestAction(action);
    if (!was_open && menu_) CloseMenu();
  }

  void UpdateCursor() {
    rex::ui::Window* w = window();
    if (!w) return;
    doa4::display::CursorInputs in;
    in.focused = w->HasFocus();
    in.menu_open = menu_open_.load(std::memory_order_acquire);
    in.setup_open = setup_open_.load(std::memory_order_acquire);
    in.sdk_overlay_open = HasSdkOverlayOpen();
    in.mnk_mode = CachedMnkMode();
    in.xam_dialog_open = rex::kernel::xam::xeXamIsUIActive();
    const doa4::display::CursorAction action = doa4::display::DecideCursor(in);
    if (action == cursor_action_) return;
    cursor_action_ = action;
    if (action == doa4::display::CursorAction::kLeave) {
      REXLOG_INFO("[doa4][UI] cursor: left to the keyboard and mouse driver");
      return;
    }
    const bool hide = action == doa4::display::CursorAction::kHide;
    w->SetCursorVisibility(hide ? rex::ui::Window::CursorVisibility::kHidden
                                : rex::ui::Window::CursorVisibility::kVisible);
    REXLOG_INFO("[doa4][UI] cursor: {}", hide ? "hidden" : "shown");
  }

  // Keeps the save's costume counts in line with the costume tweaks: a count above a maximum (a save from while a box
  // was on) comes down, and a character with a box on stays at her maximum, since the added costumes come last. Writes
  // guest memory off the game thread, so never near a session (UnlockStep does the same at a frame boundary there) nor
  // in a record or replay run, whose guest must not change at a wall-clock moment; DOA4_EXTRAS_REQUEST is the one
  // exception, a record run standing in for an offline game because only it can take scripted pad input. Its two writes,
  // the clamp and the raise, run alike in vanilla mode and with it off (vanilla mode leaves the tweaks to their boxes).
  void SyncCostumeCounts() {
    if (!guest_ready_) return;
    static const bool offline_stand_in = doa4::np::TestSwitch("DOA4_EXTRAS_REQUEST") != nullptr;
    if (doa4::np::Active() && !offline_stand_in) return;
    if (SessionLocked()) return;
    const std::optional<uint32_t> loaded = doa4::unlocks::FindLoadedRecord(guest_);
    if (!loaded) return;
    if (int n = doa4::unlocks::ClampCostumeCounts(guest_, *loaded)) {
      REXLOG_INFO("[doa4][EXTRAS] {} costume count(s) above the maximum lowered", n);
    }
    if (!doa4::unlocks::FindProfile(guest_)) return;
    for (const doa4::tweaks::Tweak& tweak : doa4::tweaks::AllTweaks()) {
      if (tweak.additions.empty() || !rex::cvar::Query<bool>(tweak.cvar)) continue;
      for (const doa4::tweaks::CostumeAddition& addition : tweak.additions) {
        if (doa4::unlocks::RaiseCostumes(guest_, *loaded, addition.character)) {
          REXLOG_INFO("[doa4][EXTRAS] {}: costumes raised to the maximum for charId {:#x}", tweak.cvar,
                      addition.character);
        }
      }
    }
  }
  void OnPreLaunchModule() override {
    if (launch_refused_) {  // fix round I2: the guest never runs on the wrong user data (the module is not launched)
      REXLOG_WARN("[doa4][NET] module launch refused: the session start was aborted; this process ends now");
      if (auto l = ::rex::GetLogger()) l->flush();
#if defined(_WIN32)
      TerminateProcess(GetCurrentProcess(), 0);
#else
      _exit(0);
#endif
    }
    REXLOG_INFO("[doa4][LIFE] OnPreLaunchModule: about to spawn main guest thread");
    // Pad boxes (R13): DOA4_TEST_BOX's presses, parsed in SetUpTestSwitches, reach the InputSystem now (it exists here,
    // and no guest thread runs yet). Test dir only (SetUpTestSwitches returns before the parse without one).
    if (test_box_presses_) {
      if (rex::input::InputSystem* input = Input()) {
        const size_t n = test_box_presses_->size();
        input->SetTestBoxPresses(std::move(*test_box_presses_));
        REXLOG_INFO("[doa4][TEST] DOA4_TEST_BOX: {} presses", n);
      } else {
        REXLOG_INFO("[doa4][TEST] DOA4_TEST_BOX not applied: no input system");
      }
      test_box_presses_.reset();  // handed over (or not applicable) once; a relaunch does not re-apply
    }
    // The latency trace (DOA4_LAG_TRACE=1, doa4_lagtrace.h): on before the guest's first VdSwap.
    doa4::lagtrace::Start(rex::filesystem::GetExecutableFolder());
  }
  void OnPostLaunchModule(rex::system::XThread* thread) override {
    REXLOG_INFO("[doa4][LIFE] OnPostLaunchModule: main thread tid={} created (suspended)",
                thread ? thread->thread_id() : 0u);
  }
  void OnGuestThreadExit(rex::system::XThread* thread) override {
    REXLOG_INFO("[doa4][LIFE] OnGuestThreadExit: main thread tid={} exited",
                thread ? thread->thread_id() : 0u);
  }
  void OnShutdown() override {
    doa4_arm_shutdown_watchdog();
    // the retail proof's logs, flushed first (final review m2, LR36): the window-close path can end in the pre-existing
    // shutdown crash before the flushes after np::Shutdown below are reached, so the Live-call log's pending repeat counts
    // and the between record's held lines are written here too. The later pair then writes nothing new (the fold's rule
    // 5c: a flushed count is zero and a count of zero writes nothing; FlushBetween returns with nothing held). No log
    // open, no Writer: both return at once.
    doa4::rp::FlushLog();
    doa4::rp::hash::FlushBetween();
    doa4::lagtrace::Stop();  // the latency trace's last rows (<= 50 ms; nothing without DOA4_LAG_TRACE)
    doa4_file_readers_log("exit");  // one line: the file-table readers' counts
    // the very first step (plan 1b Task 4, fix round M-1): no further download or swap; a swap in progress (milliseconds
    // of renames) gets at most 1 s to finish, so the process never ends between two of its renames by our own exit; the
    // updater's may_swap question reads the lobby, which is stopped below
    doa4::updater::Shutdown(1000);
    // first of all (fix round M5): the menu timer posts to the UI thread and reads the lobby; <= 25 ms to join, before
    // the lobby stop and the UPnP removal spend the 5 s watchdog's budget
    menu_tick_stop_.store(true, std::memory_order_release);
    if (menu_tick_.joinable()) menu_tick_.join();
    if (ui_tick_.joinable()) ui_tick_.join();  // the same flag; it sleeps 25 ms at a time
    if (pad_tick_.joinable()) pad_tick_.join();  // the same flag; it sleeps 8 ms at a time (HK9)
    ClearTestInject("shutdown");  // seam writer (#0868): the runtime still exists here
    doa4::discord::Stop();  // the Discord status worker: <= 250 ms to join
    if (session_ || guest_touched_) CheckConfigUnchanged();  // carry 2b, while np_log is still open
    // first: the session's writer captures frames through the presenter; np::Shutdown stops the session's transport
    // before anything else (Stop is bounded by 200 ms, Task 7)
    doa4::np::Shutdown();
    // the retail proof's Live-call log (look-around fix round, LR8): its pending repeat counts reach the file at exit
    // outside a session too (a session's own Quit flushed it inside np::Shutdown above; this second flush then writes
    // nothing new; under DOA4_RP=online the log is rpo.log). No log open (DOA4_RP unset or refused): returns at once. The
    // between record (rp_between.txt, --diag)
    // beside it, in np_session.cpp Quit's order (final review m1): since B6 this is its only exit route outside a session.
    doa4::rp::FlushLog();
    doa4::rp::hash::FlushBetween();
    // np::Shutdown returns at once without a session (a lobby process): the lobby is stopped here, whenever one exists.
    // Budget under the 5 s watchdog (#0321): shot drain (1.9 s for 36 shots) + transport 200 ms + lobby 200 ms + UPnP 2 s.
    lobby_watch_stop_.store(true, std::memory_order_release);
    if (lobby_watch_.joinable()) lobby_watch_.join();
    // Release Task 3: the hook captures this. No new copy of the hook is taken after this point; a copy already
    // taken on a guest thread may still post once (final review M2).
    doa4::rpo::live::SetRoomStartedHook({});
    if (lobby_) {
      lobby_->Stop();  // idempotent: in a session process its transport is already stopped
      if (NetConfig().upnp) doa4::np::upnp::Shutdown(2000);  // Task 7's contract: the router mapping is removed
    }
    rex::ui::UnregisterBind("bind_doa4_menu");
    rex::ui::UnregisterBind("bind_doa4_photo");
    rex::ui::UnregisterBind("bind_doa4_netstats");
    rex::ui::UnregisterBind("bind_doa4_fps");
    rex::ui::UnregisterBind("bind_doa4_fullscreen");
    if (typing_gate_window_) {  // Hotkeys Task 5: before the base app destroys the ImGui drawer and the window
      typing_gate_window_->RemoveInputListener(&typing_gate_);
      typing_gate_window_ = nullptr;
      typing_gate_.window = nullptr;
      typing_gate_.console_open = nullptr;
      typing_gate_.guide_key = nullptr;
    }
    net_closing_.store(true, std::memory_order_release);
    photo_closing_.store(true, std::memory_order_release);
    doa4::photo::InstallReadbackCommandProcessor(nullptr, false);
    doa4::photo::InstallSnapshotWatcher(nullptr);  // the watcher itself lives until exit
    photo_stop_.store(true, std::memory_order_release);
    if (photo_test_thread_.joinable()) photo_test_thread_.join();
    if (photo_) {
      const size_t dropped = photo_->Stop();
      if (dropped) REXLOG_WARN("[doa4][PHOTO] {} queued photo(s) dropped at shutdown", dropped);
    }
    if (setup_) {
      // Before the base app destroys the ImGui drawer; also cancels a running
      // extraction and waits for its clean-up.
      REXLOG_INFO("[doa4][SETUP] setup screen closed at shutdown");
      CloseSetup();
    }
    StopSetupTestTick();  // before the dialog dies (CloseSetup stops it too; this covers a path with no dialog)
    EndStartupSuits();  // quit while the setup screen runs an import: cancel it once, then join its waiter
    photo_notice_.reset();  // before the base app destroys the ImGui drawer
    net_overlay_.reset();   // likewise
    menu_.reset();  // before the base app destroys the ImGui drawer
    EndMenuSuits();  // after the menu (its deferred calls are guarded by it), before the runtime: cancel once, destroy, join
    EndDoa2uImport();  // after the menu and the setup screen (they borrow it): Shutdown under its bound, join or detach, destroy
    rex::ui::UnregisterBind("bind_doa4_diag");
    diag_overlay_.reset();  // before the base app destroys the ImGui drawer
    {
      std::lock_guard<std::mutex> lk(snap_mu_);
      snap_stop_.store(true, std::memory_order_release);
    }
    snap_cv_.notify_all();
    if (snap_thread_.joinable()) snap_thread_.join();
    extras_stop_.store(true, std::memory_order_release);
    gfx_stop_.store(true, std::memory_order_release);
    if (gfx_test_thread_.joinable()) gfx_test_thread_.join();
    if (extras_thread_.joinable()) extras_thread_.join();
  }
  // void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {}

  // The diagnostics overlay is off until F6 (bind_doa4_diag) or
  // DOA4_DIAG_OVERLAY=1 turns it on: while any ImGui dialog exists the
  // presenter paints from the UI thread (every guest frame waits for a UI
  // repaint, and the UI repaints continuously), instead of presenting each
  // frame straight from the GPU thread.
  // The Esc menu's 13 px font (doa4_menu.h AddMenuFont), added after the SDK's own fonts (its default stays the first).
  void OnConfigureFonts(ImFontAtlas* atlas) override { doa4::AddMenuFont(atlas); }
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    if (!drawer) return;
    // PortBind (Hotkeys Task 8, HK49): each port bind's callback is also kept by name for DOA4_TEST_HOTKEY.
    rex::ui::RegisterBind("bind_doa4_diag", "F6", "Toggle DOA4 diagnostics overlay",
                          PortBind("bind_doa4_diag", [this, drawer] { ToggleDiagOverlay(drawer); }));
    const char* env = std::getenv("DOA4_DIAG_OVERLAY");
    if (env && env[0] == '1') ToggleDiagOverlay(drawer);
    rex::ui::RegisterBind("bind_doa4_netstats", "F9", "Show the online ping and input delay",
                          PortBind("bind_doa4_netstats", [this] { ToggleNetStats(); }));
    rex::ui::RegisterBind("bind_doa4_fps", "F7", "Show frames per second",
                          PortBind("bind_doa4_fps", [this] { ToggleFps(); }));
    // Audio diagnostics: the player presses F8 when they hear the glitch; the line carries the session frame,
    // so it lines up with the 'adiag:' lines in np_log.txt.
    // In an online session it also asks for the trace file (np_trace.h): the last 12 s, frame by frame.
    rex::ui::RegisterBind("bind_doa4_audiomark", "F8", "Mark a glitch in the online session log",
                          PortBind("bind_doa4_audiomark", [] {
      const int32_t f = doa4::np::SessionFrame();
      if (f >= 0) {
        doa4::np::LogLine("adiag: MARK - the player pressed F8 at frame " + std::to_string(f));
        doa4::np::RequestTraceMark();
      } else {
        REXLOG_INFO("[doa4][NP] adiag: MARK - F8 pressed outside an online session");
      }
    }));

    drawer_ = drawer;
    running_scale_ = rex::cvar::Query<int32_t>("resolution_scale");
    saved_scale_ = running_scale_;
    running_frame_rate_ = rex::cvar::Query<int32_t>("unlocked_frame_rate");
    saved_frame_rate_ = running_frame_rate_;
    running_speakers_ = rex::cvar::Query<std::string>("audio_speakers");
    saved_speakers_ = running_speakers_;
    REXLOG_INFO("[doa4][UI] resolution_scale {} fullscreen {} swap_post_effect {} "
                "anisotropic_override {}",
                running_scale_, rex::cvar::Query<bool>("fullscreen"),
                rex::cvar::Query<std::string>("swap_post_effect"),
                rex::cvar::Query<int32_t>("anisotropic_override"));
    // Pad boxes (spec 6.4, Review Focus 5): while a XAM message box is open and the menu is closed, Escape / Return on
    // this bind belong to the box (ImGui sees every key first, PB1), so the bind stands down instead of opening the menu
    // over it. With the menu open, the key still closes it. The key test reads the bind's current key with the SDK's
    // own parse (ProcessKeyEvent's); the Guide button and the keyboard Guide key are unchanged.
    rex::ui::RegisterBind("bind_doa4_menu", "Escape", "Toggle DOA4 menu",
                          PortBind("bind_doa4_menu", [this] {
      const rex::ui::VirtualKey key = rex::ui::ParseVirtualKey(
          rex::cvar::Query<std::string>(doa4::hotkeys::kHotkeys[doa4::hotkeys::kMenu].cvar));
      const bool escape_or_return = key == rex::ui::VirtualKey::kEscape || key == rex::ui::VirtualKey::kReturn;
      if (doa4::pad_box::MenuKeyStandsDown(rex::kernel::xam::xeXamIsUIActive(), menu_ != nullptr, escape_or_return)) {
        REXLOG_INFO("[doa4][UI] menu key stood down: a message box is open");
        return;
      }
      ToggleMenu();
    }));
    // Hotkeys Task 4 (spec Part 2): fullscreen <-> windowed, through the function the Game tab's display radios call.
    // Bind callbacks run on the UI thread (the SDK's ReXApp::OnKeyDown -> ProcessKeyEvent); the window calls are deferred.
    rex::ui::RegisterBind("bind_doa4_fullscreen", "F11", "Toggle fullscreen / windowed",
                          PortBind("bind_doa4_fullscreen", [this] {
      // a setup screen is up (first run, Change game files, or the suits offer): ignored, as the menu's Escape is
      if (setup_ || !window()) return;
      const std::string error = ApplyScreenMode(std::nullopt);
      if (!error.empty()) REXLOG_WARN("[doa4][UI] fullscreen hotkey: {}", error);
    }));
    const char* menu_env = std::getenv("DOA4_MENU_OPEN");  // for tests
    if (menu_env && menu_env[0] == '1') {
      ToggleMenu();
      // test hook: the tab and lock log lines come from a timer (a minimized window never paints the menu)
      menu_tick_ = std::thread([this] {
        using namespace std::chrono_literals;
        while (!menu_tick_stop_.load(std::memory_order_acquire)) {
          app_context().CallInUIThreadDeferred([this] {
            if (menu_) menu_->PollNetState();
          });
          // 250 ms in 25 ms slices: OnShutdown joins this thread first and must not wait a whole period (M5)
          for (int i = 0; i < 10 && !menu_tick_stop_.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(25ms);
          }
        }
      });
    }
    UpdateNetOverlay();  // the FPS line (doa4_show_fps on) from the start; the match box follows from the first UiTick
    doa4::discord::Start();  // the Discord status (doa4_discord.h), when doa4_discord_status is on
    ui_tick_ = std::thread([this] {
      using namespace std::chrono_literals;
      while (!menu_tick_stop_.load(std::memory_order_acquire)) {
        app_context().CallInUIThreadDeferred([this] { UiTick(); });
        for (int i = 0; i < 4 && !menu_tick_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(25ms);
        }
      }
    });
    StartGfxTest();
    SetUpPhotos();
    // Hotkeys Task 5: every bind is registered now (the SDK's three before this call, the port's seven above and in
    // SetUpPhotos), so the saved keys go on them; then the typing gate.
    const std::string config_text = ReapplySavedHotkeys();
    // Escape opening the menu cannot also be the keyboard's Start (the SDK default for keyboard-as-controller): Start's
    // Escape becomes Return in memory, never saved, whether or not mnk_mode is on, so turning keyboard play on later
    // cannot clash. HK31 + fix 1 (I1), decided after the re-apply (hotkeys::StartTakesReturn): while the menu is on
    // Escape, and whatever the menu's key when the file does not set keybind_start (the unsaved SDK default is no
    // choice; the Keyboard table showed Return before the restart). A saved Start stays; a menu on Return keeps it (K5).
    if (doa4::hotkeys::StartTakesReturn(
            config_text, rex::cvar::Query<std::string>(doa4::hotkeys::kHotkeys[doa4::hotkeys::kMenu].cvar),
            rex::cvar::Query<std::string>("keybind_start"), SameKeyName) &&
        rex::cvar::SetFlagByName("keybind_start", "Return")) {
      REXLOG_INFO("[doa4][UI] keybind_start Escape -> Return (not saved; the menu's key is {})",
                  rex::cvar::Query<std::string>(doa4::hotkeys::kHotkeys[doa4::hotkeys::kMenu].cvar));
    }
    // Fix 1 (M7): the test save runs once every bind is registered (SetUpPhotos above), so a bind name can be saved.
    TestMenuSave();
    if (rex::ui::Window* w = window()) {
      typing_gate_.window = w;
      typing_gate_.console_open = [this] { return IsConsoleOpen(); };  // protected in ReXApp: made in this member
      // HK8: the keyboard's Guide key (UI thread, as the gate). Fix 1 (M2): no driving slot, as Escape: the keyboard has
      // no raw pad state (only the SDL driver answers GetRawState), so the first pad pressed takes the menu over (A2).
      typing_gate_.guide_key = [this] { ToggleMenu(); };
      w->AddInputListener(&typing_gate_, TypingGate::kZOrder);
      typing_gate_window_ = w;
    }
    // Hotkeys Task 8: the test switches (every port bind is registered now), then the 16 ms pad poll (HK9): it posts
    // PadTick to the UI thread every 16 ms in two 8 ms slices, stops on menu_tick_stop_ and is joined in OnShutdown.
    SetUpTestSwitches();
    pad_tick_ = std::thread([this] {
      using namespace std::chrono_literals;
      while (!menu_tick_stop_.load(std::memory_order_acquire)) {
        app_context().CallInUIThreadDeferred([this] { PadTick(); });
        for (int i = 0; i < 2 && !menu_tick_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(8ms);
        }
      }
    });
  }

  // Hotkeys Task 8 (HK49): keeps a port bind's callback under its name (the RegisterBind call's own literal, which the
  // np_handoff host test's bind census reads) and returns it for RegisterBind, so DOA4_TEST_HOTKEY presses a bind
  // through the very function a key press runs.
  std::function<void()> PortBind(std::string_view name, std::function<void()> callback) {
    port_binds_[std::string(name)] = callback;
    return callback;
  }

  // The InputSystem, or null before the runtime exists.
  rex::input::InputSystem* Input() {
    rex::Runtime* rt = runtime();
    return rt ? dynamic_cast<rex::input::InputSystem*>(rt->input_system()) : nullptr;
  }

  // HK9 (UI thread, every 16 ms): the Guide button of every pad slot, and the test switches. Reads no ImGui state (#1032):
  // the menu draws no frame while it is closed. While the menu is open, its own draw reads the driving pad (HK50).
  void PadTick() {
    using rex::X_RESULT;  // the X_ERROR_* macros name it unqualified (rex/system/xtypes.h)
    if (menu_tick_stop_.load(std::memory_order_acquire)) return;  // OnShutdown has begun: a call posted before the join
    rex::input::InputSystem* input = Input();
    if (input) {
      rex::ui::Window* w = window();
      const bool focus = w && w->HasFocus();  // K7, P3.C4: Guide acts only while the game window has focus
      for (int slot = 0; slot < 4; ++slot) {
        rex::input::X_INPUT_STATE raw{};
        const X_RESULT r = input->GetRawState(uint32_t(slot), &raw);
        if (close_hold_.Holds(slot)) {  // fix 1 (I2): the close hold ends when this slot's buttons are all up (bounded)
          namespace pm = doa4::pad_menu;
          close_hold_.Step(slot, r == X_ERROR_SUCCESS ? pm::PadRead::kOk : r == X_ERROR_BUSY ? pm::PadRead::kBusy
                                                                                               : pm::PadRead::kGone,
                           uint16_t(raw.gamepad.buttons));
          if (!close_hold_.Holds(slot)) {
            PublishCloseHold();
            REXLOG_INFO("[doa4][UI] pad slot {} live again after the menu closed", slot);
          }
        }
        if (r == X_ERROR_BUSY) continue;  // keep the last state (the watch is not stepped)
        if (r != X_ERROR_SUCCESS) {       // HK46: unplugged: a re-plug with Guide held never toggles (HK42)
          guide_watch_[slot] = doa4::pad_menu::GuideWatch{};
          continue;
        }
        const bool guide = (uint16_t(raw.gamepad.buttons) & doa4::pad_menu::kGuide) != 0;
        if (guide_watch_[slot].Step(guide, focus)) GuideToggle(slot);
      }
    }
    TestSwitchTick(input);
  }

  // A Guide press edge on `slot` (A2): opens the menu driven by that pad, or closes it (a pad listen in progress is
  // cancelled with it, HK11). The test switch's synthetic edge comes here too.
  void GuideToggle(int slot) { ToggleMenu(slot); }

  // DOA4_TEST_GUIDE and DOA4_TEST_HOTKEY (HK13, test dir only; evaluated in PadTick while an online session runs, HK47).
  // Read once here, on the UI thread.
  void SetUpTestSwitches() {
    if (test_dir_.empty()) return;
    if (const char* t = std::getenv("DOA4_TEST_GUIDE"); t && *t) {
      if (const std::optional<doa4::pad_menu::TestGuide> g = doa4::pad_menu::ParseTestGuide(t)) {
        test_guide_.emplace(*g);
        REXLOG_INFO("[doa4][TEST] DOA4_TEST_GUIDE: inject frames [{}, {}), toggles at {} and {}", g->inject_at,
                    int64_t(g->inject_at) + g->inject_for, g->toggle_at, int64_t(g->toggle_at) + g->toggle_after);
      } else {
        REXLOG_INFO("[doa4][TEST] DOA4_TEST_GUIDE ignored: {}", t);
      }
    }
    // Pad boxes (PB14, ruling R13): presses the XAM message boxes add to the pad slot they read, from each box's first
    // drawn frame. Parsed here; this runs in SetupPresentation, before the runtime (and its InputSystem) exists, so the
    // presses are kept in test_box_presses_ and handed to the InputSystem in OnPreLaunchModule (UI thread, runtime built,
    // before the guest thread starts, so before any box can open).
    if (const char* t = std::getenv("DOA4_TEST_BOX"); t && *t) {
      test_box_presses_ = rex::input::box::ParseTestPresses(t);
      if (!test_box_presses_) REXLOG_INFO("[doa4][TEST] DOA4_TEST_BOX ignored: {}", t);
    }
    if (const char* t = std::getenv("DOA4_TEST_HOTKEY"); t && *t) {
      const std::optional<std::vector<doa4::hotkeys::HotkeyPress>> presses = doa4::hotkeys::ParseTestHotkey(t);
      if (!presses) {
        REXLOG_INFO("[doa4][TEST] DOA4_TEST_HOTKEY ignored: {}", t);
      } else {
        for (const doa4::hotkeys::HotkeyPress& p : *presses) {
          if (port_binds_.count(p.name)) {
            test_hotkeys_.push_back(TestHotkeyPress{p, false});
          } else {  // HK49: the port's own binds only
            REXLOG_INFO("[doa4][TEST] DOA4_TEST_HOTKEY ignored: {}@{}", p.name, p.frame);
          }
        }
      }
    }
  }

  // HK47: each switch event fires at the first tick whose session frame is >= its frame, once. UI thread.
  void TestSwitchTick(rex::input::InputSystem* input) {
    if (!test_guide_ && test_hotkeys_.empty()) return;
    // the session ended (Leave, abort, the end of the fight's session): the inject goes off with it (#0868)
    if (test_inject_on_.load(std::memory_order_acquire) && !doa4::np::Active()) ClearTestInject("the session ended");
    if (test_dir_.empty() || !InOnlineSession()) return;
    const int32_t frame = doa4::np::LastTiming().frame;
    if (test_guide_) {
      const doa4::pad_menu::TestGuideStep step = test_guide_->Step(frame);
      if (step.inject == doa4::pad_menu::Inject::kOn && input && doa4::np::Active()) {
        input->SetTestButtons(kTestGuideBits);  // HK39: Guide plus 0x0800 (no Xbox 360 pad control uses it)
        test_inject_on_.store(true, std::memory_order_release);
        TestLine("[doa4][TEST] guide inject on at frame " + std::to_string(frame));
      } else if (step.inject == doa4::pad_menu::Inject::kOff && ClearTestInject("")) {
        TestLine("[doa4][TEST] guide inject off at frame " + std::to_string(frame));
      }
      if (step.toggle) {
        GuideToggle(0);  // the same toggle as a pad's Guide edge
        TestLine("[doa4][TEST] guide toggle at frame " + std::to_string(frame) + " -> " + (menu_ ? "open" : "closed"));
      }
    }
    for (TestHotkeyPress& h : test_hotkeys_) {
      if (h.done || frame < h.press.frame) continue;
      h.done = true;
      TestLine("[doa4][TEST] hotkey " + h.press.name + " at frame " + std::to_string(frame));
      if (auto it = port_binds_.find(h.press.name); it != port_binds_.end() && it->second) it->second();
    }
  }

  // Seam writer (#0868): the inject's bits back to 0. Called at the inject's end, when the session ends, at every relaunch
  // and in OnShutdown; `why` non-empty logs the forced end. Does nothing without DOA4_TEST_GUIDE. Returns whether the
  // inject was on.
  bool ClearTestInject(const char* why) {
    if (!test_guide_) return false;
    const bool was_on = test_inject_on_.exchange(false, std::memory_order_acq_rel);
    if (rex::input::InputSystem* input = Input()) input->SetTestButtons(0);
    if (was_on && why && *why) {
      TestLine(std::string("[doa4][TEST] guide inject off at frame ") + std::to_string(doa4::np::SessionFrame()) +
               " (" + why + ")");
    }
    return was_on;
  }

  // A [doa4][TEST] line: the game log, and np_log while a session runs (the pair harness reads both).
  static void TestLine(const std::string& line) {
    REXLOG_INFO("{}", line);
    if (doa4::np::Active()) doa4::np::LogLine(line);
  }

  // Hotkeys Task 5 (spec P1.C1, HK16): the SDK applies dead_or_alive_4.toml before the binds exist, so a bind registered
  // later starts at its default. The file is read once here (missing = nothing to apply) and each of the ten hotkeys'
  // saved values is set as the text the SDK would have applied (hotkeys::SavedValues; the later of two values for one
  // name wins, as in the SDK). The menu row keeps Escape unless its value is a key name and not a mouse button
  // (hotkeys::MenuKeyAtStart). Then HK2: guide_button on, unless the file sets it (set, never saved). UI thread; nothing
  // else writes the file at start in parallel (every start-up writer runs on this thread, before this call).
  // HK19's same_key, as the menu's Tables use it (doa4_menu.cpp SameKeyName): one key when both names parse to one key.
  static bool SameKeyName(std::string_view a, std::string_view b) {
    return doa4::hotkeys::SameKey(a, b, [](std::string_view name) -> std::optional<int> {
      const rex::ui::VirtualKey vk = rex::ui::ParseVirtualKey(name);
      if (vk == rex::ui::VirtualKey::kNone) return std::nullopt;
      return static_cast<int>(vk);
    });
  }

  // Returns the file's text as read ("" when missing), for the Start rule after it (fix 1, I1).
  std::string ReapplySavedHotkeys() {
    std::string text;
    {
      std::ifstream f(ConfigPath(), std::ios::binary);
      if (f) text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    std::vector<std::string> names;
    for (const doa4::hotkeys::Hotkey& h : doa4::hotkeys::kHotkeys) names.emplace_back(h.cvar);
    std::vector<std::string> notes;
    const std::vector<doa4::hotkeys::SavedValue> values = doa4::hotkeys::SavedValues(text, names, &notes);
    for (const std::string& note : notes) REXLOG_INFO("[doa4][UI] {}", note);
    const std::string_view menu_cvar = doa4::hotkeys::kHotkeys[doa4::hotkeys::kMenu].cvar;
    // Fix 1 (M1): the menu's value goes last (its last value, the one the SDK kept), so MenuKeyAtStart sees the other
    // rows as the re-apply left them: a key another bind holds would fire that bind (registered first), not the menu.
    std::vector<doa4::hotkeys::SavedValue> ordered;
    std::optional<doa4::hotkeys::SavedValue> menu_value;
    for (const doa4::hotkeys::SavedValue& v : values) {
      if (v.name == menu_cvar) {
        menu_value = v;
      } else {
        ordered.push_back(v);
      }
    }
    if (menu_value) ordered.push_back(*menu_value);
    for (const doa4::hotkeys::SavedValue& v : ordered) {
      std::string value = v.text;
      std::string why;
      if (v.name == menu_cvar) {
        std::vector<std::pair<std::string, std::string>> others;
        for (size_t i = 0; i < doa4::hotkeys::kHotkeys.size(); ++i) {
          if (i == doa4::hotkeys::kMenu) continue;
          others.emplace_back(doa4::hotkeys::kHotkeys[i].cvar,
                              rex::cvar::Query<std::string>(doa4::hotkeys::kHotkeys[i].cvar));
        }
        value = doa4::hotkeys::MenuKeyAtStart(
            v.text, [](std::string_view n) { return rex::ui::ParseVirtualKey(n) != rex::ui::VirtualKey::kNone; }, &why,
            others, SameKeyName);
      }
      if (!rex::cvar::SetFlagByName(v.name, value)) {
        REXLOG_WARN("[doa4][UI] hotkey {}: could not set {}", v.name, value);
      } else if (!why.empty()) {
        REXLOG_INFO("[doa4][UI] hotkeys: {}", why);  // the menu keeps Escape (set again: a later value replaces an earlier)
      } else {
        REXLOG_INFO("[doa4][UI] hotkey {} = {} (saved)", v.name, value);
      }
    }
    if (!doa4::hotkeys::TomlSetsKey(text, "guide_button")) {
      if (rex::cvar::SetFlagByName("guide_button", "true")) {
        REXLOG_INFO("[doa4][UI] guide_button = true (the settings file does not set it; not saved)");
      } else {
        REXLOG_WARN("[doa4][UI] guide_button: could not set true");
      }
    }
    return text;
  }

  // Full-quality photos: the service, F12, the notice.
  void SetUpPhotos() {
    doa4::photo::Service::Hooks hooks;
    hooks.capture = [this](doa4::photo::Image* image) { return CaptureFrame(image); };
    hooks.monitor = [this] {
      return doa4::photo::MonitorSize(OwnerWindow());
    };
    hooks.settings = [this] { return PhotoSettings(); };
    hooks.now = [] {
      const std::time_t now = std::time(nullptr);
      std::tm local{};
#if defined(_WIN32)
      localtime_s(&local, &now);
#else
      localtime_r(&now, &local);
#endif
      return local;
    };
    hooks.on_result = [this](const doa4::photo::Result& result) {
      if (result.error) {
        REXLOG_WARN("[doa4][PHOTO] {}", result.text);
      } else {
        REXLOG_INFO("[doa4][PHOTO] {} ({})", result.text,
                    doa4::photo::PathText(result.path.parent_path()));
      }
      app_context().CallInUIThreadDeferred([this, result] { ShowPhotoNotice(result); });
    };
    photo_ = std::make_unique<doa4::photo::Service>(std::move(hooks));
    rex::ui::RegisterBind("bind_doa4_photo", "F12", "Save a full-quality photo",
                          PortBind("bind_doa4_photo", [this] { TakePhoto(); }));
    StartPhotoTest();
  }

  // Full-quality copies of in-game snapshots: the guest-swap hook
  // (doa4_photo_hook.cpp) calls the watcher after every guest swap. Installed
  // before the guest runs so its swap count matches the GPU's from the start.
  void SetUpSnapshotWatcher() {
    doa4::photo::SnapshotWatcher::Hooks hooks;
    hooks.gpu_swaps = [this]() -> uint32_t {
      return GpuSwaps();
    };
    hooks.capture = [this](doa4::photo::Image* image) { return CaptureFrame(image); };
    hooks.auto_enabled = [] { return rex::cvar::Query<bool>("doa4_photo_auto"); };
    hooks.submit = [this](doa4::photo::Image image, doa4::photo::Source source,
                          std::string suffix) {
      if (photo_) photo_->SubmitCaptured(std::move(image), source, std::move(suffix));
    };
    hooks.log = [](const std::string& line) { REXLOG_INFO("[doa4][PHOTO] {}", line); };
    hooks.sleep = [] { std::this_thread::sleep_for(std::chrono::milliseconds(1)); };
    hooks.now_ms = [] {
      return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now().time_since_epoch())
                          .count());
    };
    const char* debug = std::getenv("DOA4_PHOTO_DEBUG");
    hooks.debug = debug && debug[0] == '1';
    if (hooks.debug) REXLOG_INFO("[doa4][PHOTO] snapshot debug on (DOA4_PHOTO_DEBUG=1)");
    photo_watcher_ = std::make_unique<doa4::photo::SnapshotWatcher>(std::move(hooks));
    doa4::photo::InstallSnapshotWatcher(photo_watcher_.get());
  }

  // F12: the current frame, saved by the worker.
  void TakePhoto() {
    if (photo_) photo_->RequestHotkeyPhoto();
  }

  // The game's frame after the render scale and FXAA, before the window
  // downscale and any overlay. Callable from any thread.
  bool CaptureFrame(doa4::photo::Image* image) {
    rex::Runtime* rt = runtime();
    auto* graphics = rt ? dynamic_cast<rex::graphics::GraphicsSystem*>(rt->graphics_system())
                        : nullptr;
    rex::ui::Presenter* presenter = graphics ? graphics->presenter() : nullptr;
    rex::ui::RawImage raw;
    if (!presenter || !presenter->CaptureGuestOutput(raw)) return false;
    if (raw.stride != size_t(raw.width) * 4 ||
        raw.data.size() != size_t(raw.width) * raw.height * 4) {
      return false;
    }
    image->width = raw.width;
    image->height = raw.height;
    image->rgbx = std::move(raw.data);
    return true;
  }

  doa4::photo::Settings PhotoSettings() const {
    doa4::photo::Settings settings;
    settings.format = doa4::photo::Format(doa4::photo::ChoiceIndex(
        doa4::photo::kFormats, rex::cvar::Query<std::string>("doa4_photo_format")));
    const std::string dir = rex::cvar::Query<std::string>("doa4_photo_dir");
    settings.dir = dir.empty() ? doa4::photo::DefaultPhotoDir()
                               : std::filesystem::path(
                                     std::u8string(dir.begin(), dir.end()));
    if (settings.dir.empty()) settings.dir = UserData() / "photos";
    return settings;
  }

  void ShowPhotoNotice(const doa4::photo::Result& result) {
    if (photo_closing_.load(std::memory_order_acquire) || !drawer_) return;
    photo_notice_.reset();
    const uint64_t serial = result.serial;
    photo_notice_ = std::make_unique<doa4::PhotoNotice>(
        drawer_, result.text, result.error, [this, serial] {
          app_context().CallInUIThreadDeferred([this, serial] {
            // Only the notice this callback belongs to: a newer one may have
            // replaced it.
            if (photo_notice_serial_ == serial) photo_notice_.reset();
          });
        });
    photo_notice_serial_ = serial;
  }

  // DOA4_PHOTO_TEST=hotkey: take a photo on the UI thread through TakePhoto,
  // as F12 does, 20, 40, 60 and 80 s after start (the first seconds of attract
  // mode are black logo screens). For runtime checks only.
  void StartPhotoTest() {
    // DOA4_SUITS_PHOTOS=<start ds>:<every ds>:<count> (deciseconds): a burst of photos on the UI
    // thread through TakePhoto, for the swimsuit runs (ported from the stage-0 probe's
    // DOA4_SWIM_PHOTOS_DS). For runtime checks only.
    if (const char* suits_photos = std::getenv("DOA4_SUITS_PHOTOS")) {
      int start = 0, every = 0, count = 0;
      if (std::sscanf(suits_photos, "%d:%d:%d", &start, &every, &count) == 3 && every > 0 &&
          count > 0) {
        REXLOG_INFO("[doa4][SUITS] test: photos at {} ds, every {} ds, {} in all", start, every, count);
        photo_test_thread_ = std::thread([this, start, every, count] {
          using namespace std::chrono_literals;
          for (int shot = 0; shot < count; ++shot) {
            const int wait_ds = shot == 0 ? start : every;
            for (int i = 0; i < wait_ds && !photo_stop_.load(std::memory_order_acquire); ++i) {
              std::this_thread::sleep_for(100ms);
            }
            if (photo_stop_.load(std::memory_order_acquire)) return;
            REXLOG_INFO("[doa4][SUITS] test: photo {} of {}", shot + 1, count);
            app_context().CallInUIThreadDeferred([this] { TakePhoto(); });
          }
        });
        return;
      }
    }
    const char* env = std::getenv("DOA4_PHOTO_TEST");
    if (!env || std::string_view(env) != "hotkey") return;
    REXLOG_INFO("[doa4][PHOTO] test: hotkey photos at 20, 40, 60 and 80 s");
    photo_test_thread_ = std::thread([this] {
      using namespace std::chrono_literals;
      for (int shot = 0; shot < 4; ++shot) {
        for (int i = 0; i < 200 && !photo_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(100ms);
        }
        if (photo_stop_.load(std::memory_order_acquire)) return;
        app_context().CallInUIThreadDeferred([this] { TakePhoto(); });
      }
    });
  }

  // Live anti-aliasing switch, for the menu and DOA4_GFX_TEST: the SDK reads
  // swap_post_effect only at start, so hand the new value to the GPU thread
  // (CommandProcessor::SetDesiredSwapPostEffect; applied at the next swap).
  void SetPostEffect(int index) {
    using Effect = rex::graphics::CommandProcessor::SwapPostEffect;
    static constexpr Effect kEffects[] = {Effect::kNone, Effect::kFxaa, Effect::kFxaaExtreme};
    if (index < 0 || index >= int(doa4::graphics::kAntiAliasing.size())) return;
    const char* value = doa4::graphics::kAntiAliasing[index].value;
    rex::Runtime* rt = runtime();
    auto* graphics = rt ? dynamic_cast<rex::graphics::GraphicsSystem*>(rt->graphics_system())
                        : nullptr;
    rex::graphics::CommandProcessor* processor = graphics ? graphics->command_processor() : nullptr;
    if (!processor) {
      REXLOG_WARN("[doa4][GFX] post effect -> {}: no graphics system; applies at the next start",
                  value);
      return;
    }
    processor->SetDesiredSwapPostEffect(kEffects[index]);
    REXLOG_INFO("[doa4][GFX] post effect -> {}", value);
  }

  // DOA4_GFX_TEST=cycle: 20 s after start, switch FXAA, FXAA Extreme, Off two
  // seconds apart on the UI thread, through SetPostEffect as the menu does.
  // For runtime checks only.
  void StartGfxTest() {
    const char* env = std::getenv("DOA4_GFX_TEST");
    if (!env || std::string_view(env) != "cycle") return;
    REXLOG_INFO("[doa4][GFX] test cycle on");
    gfx_test_thread_ = std::thread([this] {
      using namespace std::chrono_literals;
      auto nap = [this](int tenths) {
        for (int i = 0; i < tenths && !gfx_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(100ms);
        }
        return !gfx_stop_.load(std::memory_order_acquire);
      };
      if (!nap(200)) return;
      for (int index : {1, 2, 0}) {
        app_context().CallInUIThreadDeferred([this, index] { SetPostEffect(index); });
        if (!nap(20)) return;
      }
    });
  }

  // R60, shared by the Esc menu (MenuHost::set_presentation) and ApplyScreenMode: save then set; while the session lock
  // holds (SessionLocked) in memory only, nothing written to the config (the session restores it at its end). Returns
  // the failure's text ("" on success), the menu's own texts (MenuDialog::SaveThenSet).
  std::string SetPresentationSetting(std::string_view name, std::string_view value, bool quote) {
    const bool locked = SessionLocked();
    if (!locked) {
      const std::string error =
          doa4::SaveTomlKey(ConfigPath(), name, quote ? doa4::TomlString(value) : std::string(value));
      if (!error.empty()) return "Could not save settings: " + error;
    }
    if (!rex::cvar::SetFlagByName(name, value)) return fmt::format("Could not set {} to {}.", name, value);
    if (!locked) {
      REXLOG_INFO("[doa4][UI] {} = {} saved", name, value);
    } else {
      REXLOG_INFO("[doa4][UI] {} = {} (this session only, not saved)", name, value);  // HK29
    }
    return {};
  }

  // Hotkeys Task 4 (spec Part 2 P2.C1): the one screen-mode change, for the Game tab's display radios (pick: the clicked
  // mode, through MenuHost::set_screen_mode) and the fullscreen hotkey (pick nullopt). UI thread (a bind callback, or the
  // menu's draw). The rule is doa4::display::StepScreenMode's; the window calls go through CallInUIThreadDeferred, after
  // the frame, in the radios' order; then fullscreen, fullscreen_exclusive and (when the step remembers a mode)
  // doa4_fullscreen_last are saved through SetPresentationSetting, all three tried. Returns the first failure's text.
  std::string ApplyScreenMode(std::optional<doa4::display::ScreenMode> pick) {
    using doa4::display::ScreenMode;
    rex::ui::Window* w = window();
    if (!w) return "Could not change the screen mode: no window.";
    const doa4::display::ScreenStep step = doa4::display::StepScreenMode(
        pick, w->IsFullscreen(), w->IsFullscreenExclusive(), w->IsFullscreenExclusiveActive(),
        rex::cvar::Query<std::string>("doa4_fullscreen_last"), doa4::kExclusiveFullscreenSupported);
    if (!step.change) return {};
    const bool fs = step.target != ScreenMode::kWindowed;
    const bool exclusive = step.target == ScreenMode::kExclusive;
    if (exclusive) {
      // Fullscreen first, then the wish: the window is in fullscreen when the exclusive entry is posted.
      app_context().CallInUIThreadDeferred([w] {
        w->SetFullscreen(true);
        w->SetFullscreenExclusive(true);
      });
    } else {
      // The wish first, so leaving exclusive (SetFullscreen(false) leaves it itself) or entering fullscreen is as asked.
      app_context().CallInUIThreadDeferred([w, fs] {
        w->SetFullscreenExclusive(false);
        w->SetFullscreen(fs);
      });
    }
    REXLOG_INFO("[doa4][UI] screen mode -> {} ({})",
                exclusive ? "exclusive" : fs ? "borderless" : "windowed", pick ? "menu" : "hotkey");
    std::string error = SetPresentationSetting("fullscreen", fs ? "true" : "false", false);
    std::string next = SetPresentationSetting("fullscreen_exclusive", exclusive ? "true" : "false", false);
    if (error.empty()) error = std::move(next);
    if (!step.remember.empty()) {
      next = SetPresentationSetting("doa4_fullscreen_last", step.remember, true);
      if (error.empty()) error = std::move(next);
    }
    return error;
  }

  // `pad_slot`: the pad slot whose Guide button asked; that pad drives the menu it opens (MenuHost::opened_by_pad), and
  // a close by it holds that pad neutral until released (I2). Escape, the keyboard's Guide key (fix 1, M2) and the
  // test hooks pass nothing.
  void ToggleMenu(std::optional<int> pad_slot = std::nullopt) {
    if (setup_) return;  // the setup screen is up: nothing else to show yet
    if (menu_) {
      // a pad listen in progress ends with the menu (HK11): nothing was assigned. A Guide press holds its pad (I2).
      CloseMenu(pad_slot ? CloseRoute::kGuide : CloseRoute::kKeyOrMouse, pad_slot);
      return;
    }
    if (!drawer_ || !window()) return;
    close_hold_.Clear();  // fix 1 (I2): an opening blocks the guest's input anyway; the next close decides again
    PublishCloseHold();
    doa4::MenuHost host;
    host.opened_by_pad = pad_slot;
    host.window = window();
    host.dialog_owner = OwnerWindow();
    host.config_path = rex::filesystem::GetExecutableFolder() / (GetName() + ".toml");
    host.running_scale = running_scale_;
    host.saved_scale = &saved_scale_;
    host.running_frame_rate = running_frame_rate_;
    host.saved_frame_rate = &saved_frame_rate_;
    host.running_speakers = running_speakers_;
    host.saved_speakers = &saved_speakers_;
    host.input = [this]() -> rex::input::InputSystem* {
      rex::Runtime* rt = runtime();
      return rt ? dynamic_cast<rex::input::InputSystem*>(rt->input_system()) : nullptr;
    };
    host.note_saved = [this](std::string_view key, std::string_view value_literal) {
      NoteSessionLocalSave(key, value_literal);
    };
    host.defer = [this](std::function<void()> fn) {
      app_context().CallInUIThreadDeferred(std::move(fn));
    };
    host.close_menu = [this] { CloseMenu(CloseRoute::kMenuControl); };  // Close and the controls that close the menu
    host.set_post_effect = [this](int index) { SetPostEffect(index); };
    host.set_screen_mode = [this](std::optional<doa4::display::ScreenMode> pick) { return ApplyScreenMode(pick); };
    host.set_presentation = [this](std::string_view name, std::string_view value, bool quote) {
      return SetPresentationSetting(name, value, quote);
    };
    host.photo_result = [this] { return photo_ ? photo_->last_result() : doa4::photo::Result{}; };
    host.photo_default_dir = doa4::photo::DefaultPhotoDir();
    if (host.photo_default_dir.empty()) host.photo_default_dir = UserData() / "photos";
    host.guest = guest_ready_ ? &guest_ : nullptr;
    host.running_alpha152 = [this]() -> std::optional<bool> {  // read when drawn: this menu may be built before the load
      const int running = running_alpha152_.load(std::memory_order_acquire);
      return running < 0 ? std::nullopt : std::optional<bool>(running != 0);
    };
    host.extras_copies_at_start = [this]() -> int {  // read when drawn, as running_alpha152: -1 until the build has run
      return extras_copies_at_start_.load(std::memory_order_acquire);
    };
    host.rpo_in_room = [] { return doa4::rpo::live::CurrentSid() != 0; };
    host.on_extra_costume_toggled = [this] { PublishRpoLocalCatalog(); };
    host.patcher = &patcher_;
    host.protect = protect_;
    host.suits_summary = suits_status_.Summary();
    host.suits_notes = suits_status_.skipped;
    host.suits_import = EnsureMenuSuitsFlow();
    host.suits_import_info = [this] {  // read when used: this menu may be built before the paths and the runtime exist
      doa4::MenuHost::SuitsImportInfo info;
      info.game_root = SuitsGameRoot();
      info.user_data = user_data_;  // the resolved folder (OnFinalizePaths); empty until then, never the SDK default
      info.loaded = !suits_status_.suits.empty();
      info.note = !suits_swap_problem_.empty() ? suits_swap_problem_
                                               : doa4::suits_import::ReimportNote(suits_status_.converter);
      return info;
    };
    host.doa2u_import = EnsureDoa2uFlow();  // the DOA2U section, after X2's (one-pick spec 4.6)
    host.doa2u_lobby = Doa2uLobby();        // its Start only in a lobby process (5b fix 1, M6)
    host.doa2u_import_info = [this] { return Doa2uMenuInfo(); };  // read when used; the notes are computed once
    host.save_dir = SaveFolder();
    host.backup_root = BackupFolder();
    host.extras = &extras_;
    host.exclusive_modes = &exclusive_modes_;
    host.refuse = [this](std::string_view action, std::string* status) {
      // the same predicate as the Extras controls' disabled state (online_view::LockedInSession)
      return doa4::online_view::Refuse(doa4::online_view::Control::kExtras, SessionLocked(), action, status,
                                       [](const std::string& line) { REXLOG_INFO("{}", line); });
    };
    host.session_locked = [this] { return SessionLocked(); };
    host.online.state = [this](bool tab_shown) { return OnlineViewIn(tab_shown); };
    host.online.host = [this] {
      EnsureLobby();
      if (lobby_) lobby_->Host(0);
    };
    host.online.join = [this](const std::string& code) {
      EnsureLobby();
      if (lobby_) lobby_->Join(code);
    };
    host.online.reach_out = [this](const std::string& code) {
      if (lobby_) lobby_->ReachOut(code);
    };
    host.online.disconnect = [this] {
      if (lobby_) lobby_->Disconnect();
    };
    host.online.start_session = [this] {
      if (lobby_) lobby_->StartSession();
    };
    host.online.leave_session = [] { doa4::np::RequestLeave(); };
    host.online.set_delay = [this](bool automatic, int frames) {
      if (lobby_) lobby_->SetDelay(automatic, frames);
    };
    host.online.shown_changed = [this] {
      RefreshMatchBox();
      UpdateNetOverlay();
    };
    // Check for Updates: a press while a self-built game has been offered a release is the confirming second press
    host.online.check_updates = [this] { doa4::updater::Start(UpdateRequest(doa4::updater::OfferPending())); };
    host.game_files = game_files_;
    host.game_files_from_command_line = game_files_from_command_line_;
    host.user_data = UserData();
    host.change_game_files = [this] { ChangeGameFiles(); };
    menu_ = std::make_unique<doa4::MenuDialog>(drawer_, std::move(host));
    menu_open_.store(true, std::memory_order_release);
    if (pad_slot) {
      REXLOG_INFO("[doa4][UI] menu opened (Guide, pad slot {})", *pad_slot);
    } else {
      REXLOG_INFO("[doa4][UI] menu opened");
    }
  }

  // Fix 1 (I2): how the menu is being closed. kKeyOrMouse: Escape, the keyboard's Guide key, the test hooks;
  // kGuide: a pad's Guide press (`guide_slot`); kMenuControl: a control in the menu (Close, Change game files, ...),
  // which a pad's A, a key or a click can press: MenuDialog::PadPressNow tells.
  enum class CloseRoute { kKeyOrMouse, kGuide, kMenuControl };

  void CloseMenu(CloseRoute route = CloseRoute::kKeyOrMouse, std::optional<int> guide_slot = std::nullopt) {
    if (!menu_) return;
    // I2: the pad whose press closes the menu still holds it down; that slot stays neutral to the guest until all its
    // buttons are up (pad_menu::CloseHold, stepped in PadTick, read by OnHoldsGuestUser).
    std::optional<int> slot;
    uint16_t buttons = 0;
    if (route == CloseRoute::kGuide && guide_slot) {
      using rex::X_RESULT;  // the X_ERROR_* macros name it unqualified (rex/system/xtypes.h)
      slot = guide_slot;
      rex::input::X_INPUT_STATE raw{};
      rex::input::InputSystem* input = Input();
      if (input && input->GetRawState(uint32_t(*slot), &raw) == X_ERROR_SUCCESS) {
        buttons = uint16_t(raw.gamepad.buttons);
      }
    } else if (route == CloseRoute::kMenuControl) {
      if (const std::optional<doa4::MenuDialog::PadPress> p = menu_->PadPressNow()) {
        slot = p->slot;
        buttons = p->buttons;
      }
    }
    close_hold_.Start(slot ? doa4::pad_menu::CloseBy::kPad : doa4::pad_menu::CloseBy::kKeyboardOrMouse, slot, buttons);
    PublishCloseHold();
    menu_open_.store(false, std::memory_order_release);
    menu_.reset();
    if (slot && close_hold_.Holds(*slot)) {
      REXLOG_INFO("[doa4][UI] menu closed (pad slot {} held neutral until its buttons 0x{:04X} are up)", *slot, buttons);
    } else {
      REXLOG_INFO("[doa4][UI] menu closed");
    }
  }

  // I2: close_hold_ (UI thread) to the flags the guest's input reads use.
  void PublishCloseHold() {
    for (int s = 0; s < 4; ++s) close_hold_flags_[s].store(close_hold_.Holds(s), std::memory_order_release);
  }

  // The game sees an untouched controller and keyboard while the menu is open
  // (the button pressed to remap something must not also act in the game).
  // Called from the guest's input polls: reads only the atomic.
  bool OnBlocksGuestInput() override {
    return menu_open_.load(std::memory_order_acquire) ||
           setup_open_.load(std::memory_order_acquire);
  }

  // Fix 1 (I2): the slot whose pad press closed the menu, until its buttons are up (bounded, pad_menu::CloseHold).
  // InputSystem::GetState asks it for every user, offline (the guest's XamInputGetState) and online (ReadLocalPad's
  // GetState(0), what this player sends as its own input). Any thread: reads only the atomics.
  bool OnHoldsGuestUser(uint32_t user_index) override {
    return user_index < 4 && close_hold_flags_[user_index].load(std::memory_order_acquire);
  }

  // Pad boxes (spec 3): B / Esc does nothing on the save-setup boxes (Select a Device, Sign In: the player picks a button);
  // every other box keeps the SDK default. Guest thread (any thread): reads only the title it is given.
  rex::input::box::BackAnswer OnMessageBoxBack(const rex::input::box::BoxInfo& info) override {
    return doa4::pad_box::IsSaveSetupTitle(info.title) ? rex::input::box::BackAnswer::Nothing()
                                                       : rex::input::box::BackAnswer::Default();
  }

  // Pad boxes (PB17, PB18): the Esc menu or a setup screen is over the XAM boxes, so they wait for it. Any thread: reads
  // only the atomics.
  bool OnAppMenuOpen() override {
    return menu_open_.load(std::memory_order_acquire) || setup_open_.load(std::memory_order_acquire);
  }

  void ToggleDiagOverlay(rex::ui::ImGuiDrawer* drawer) {
    if (diag_overlay_) {
      diag_overlay_.reset();
      doa4_set_fiber_beat_enabled(false);
      REXLOG_INFO("[doa4][UI] DiagOverlayDialog closed");
    } else {
      doa4_set_fiber_beat_enabled(true);
      diag_overlay_ = std::make_unique<doa4::DiagOverlayDialog>(drawer);
      REXLOG_INFO("[doa4][UI] DiagOverlayDialog attached");
    }
  }

  // Task 2b (the user, 2026-11-22: controller settings changed online must save): the menu reports each save it wrote;
  // only the player's own controller keys are kept. Recorded in every process (cheap); only a session process restores.
  void NoteSessionLocalSave(std::string_view key, std::string_view value_literal) {
    if (!doa4::np::handoff::IsSessionLocalKey(key)) return;
    std::lock_guard<std::mutex> lock(session_saves_mutex_);
    session_saves_.emplace_back(std::string(key), std::string(value_literal));
  }

  // DOA4_NP_TEST_MENU_SAVE=<name>=<value> (test dir only, a session process, after the host's settings are applied): the
  // save the Esc menu's SetAndSave makes (the cvar, the config line, NoteSessionLocalSave), standing in for a player's
  // click during a session, so a two-copy run can show Task 2b's keep (or, for another key, the restore). Amendment B2:
  // a value written "..." is a TOML string (the cvar gets it without the quotes); hotkeys::ParseTestMenuSave splits it.
  void TestMenuSave() {
    if (test_dir_.empty() || !session_) return;
    const char* t = std::getenv("DOA4_NP_TEST_MENU_SAVE");
    if (!t || !*t) return;
    const std::optional<doa4::hotkeys::MenuSaveSwitch> s = doa4::hotkeys::ParseTestMenuSave(t);
    if (!s) return;
    std::string error =
        rex::cvar::SetFlagByName(s->name, s->flag_value) ? std::string() : std::string("the cvar refused it");
    if (error.empty()) error = doa4::SaveTomlKey(ConfigPath(), s->name, s->toml_value);
    if (error.empty()) NoteSessionLocalSave(s->name, s->toml_value);
    // Fix 1 (M7): this runs in OnCreateDialogs, after np::Start opened np_log (OnPostLoadXexImage), so a running
    // session gets the line directly; EarlyLog's lines are only written when np_log opens.
    const std::string line =
        "[doa4][NET] test: menu save " + s->name + " = " + s->toml_value + (error.empty() ? "" : ": " + error);
    if (doa4::np::Active()) {
      TestLine(line);
    } else {
      doa4::np::EarlyLog(line);
    }
  }

  // Carry 2b: a session applies the host's guest settings to the cvars; nothing may save them into the player's config
  // (the settings overlay's "Save to config", a menu save). The file must be byte-identical after the session: if it is
  // not, the snapshot taken at OnPostInitLogging is written back and a WARN line goes to np_log (the harness fails it).
  // Task 2b: the exception is the player's own controller saves (NoteSessionLocalSave), replayed onto the snapshot.
  void CheckConfigUnchanged() {
    std::error_code ec;
    std::string now;
    bool has = false;
    {
      std::ifstream f(ConfigPath(), std::ios::binary);
      if (f) {
        has = true;
        now.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
      }
    }
    // Task 2b: the player's own controller saves made with the Esc menu during the session (IsSessionLocalKey: never a
    // carried or trusted key) are replayed onto the snapshot in save order; every other change is still undone.
    std::vector<std::pair<std::string, std::string>> kept;
    {
      std::lock_guard<std::mutex> lock(session_saves_mutex_);
      kept = session_saves_;
    }
    if (kept.empty()) {
      if (has == toml_had_ && now == toml_snapshot_) return;
      if (toml_had_) {  // fix round M3: a temp file, then a rename over the config
        const std::filesystem::path tmp = ConfigPath().wstring() + L".np_restore";
        {
          std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
          out << toml_snapshot_;
        }
#if defined(_WIN32)
        MoveFileExW(tmp.c_str(), ConfigPath().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
        std::filesystem::rename(tmp, ConfigPath(), ec);  // rename(2) replaces in one step
#endif
      } else {
        std::filesystem::remove(ConfigPath(), ec);
      }
    } else {
      const std::string expected = doa4::ConfigAfterSession(toml_had_ ? toml_snapshot_ : std::string(), kept);
      if (has && now == expected) return;  // only the player's own controller saves changed: keep them, no WARN
      const std::filesystem::path tmp = ConfigPath().wstring() + L".np_restore";
      {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << expected;
      }
#if defined(_WIN32)
      MoveFileExW(tmp.c_str(), ConfigPath().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
      std::filesystem::rename(tmp, ConfigPath(), ec);  // rename(2) replaces in one step
#endif
    }
    doa4::np::LogLine("WARN session: the config file " + doa4::Utf8Generic(ConfigPath()) +
                      " changed during the session (host-imposed settings must never be saved): restored");
  }

  // Every relaunch of the game from this process (np::restart::Relaunch has no other caller in the app). Ruling R114
  // (Task 12 review A Minor 2): a process that ran with host-imposed settings (session_ or guest_touched_, as OnShutdown's
  // check) puts the player's config back BEFORE the new process starts: that process loads the config first (the SDK's
  // rex_app.cpp LoadConfig) and waits for this one's exit only later (OnPreSetup, DOA4_WAIT_PID), so the restore at
  // OnShutdown came too late for it (the SDK's F4 "Save to config" may have written the host's values). OnShutdown keeps
  // its own call (a quit with no relaunch, and anything written after this point); with the file already restored it
  // finds it unchanged and does nothing. A killed or crashed session process still never restores (known limit).
  bool RelaunchGame(const std::filesystem::path* handoff, bool after_session, std::string* error) {
    ClearTestInject("relaunch");  // seam writer (#0868): every relaunch from this process
    if (session_ || guest_touched_) CheckConfigUnchanged();
    return doa4::np::restart::Relaunch(handoff, after_session, error);
  }

 private:
  // Netplay (Task 12)
  std::filesystem::path test_dir_;                                // DOA4_NP_TEST_DIR, or empty
  std::optional<doa4::np::handoff::Handoff> session_;             // this process was started for a session
  std::filesystem::path session_user_data_;                       // <U>/netplay/session once the runtime is redirected
  std::unique_ptr<doa4::np::online::Lobby> lobby_;                // the lobby, or the session lobby
  std::atomic<const doa4::np::online::Lobby*> lobby_live_{nullptr};  // lobby_.get() for the updater's thread (set once)
  std::thread lobby_watch_;                                       // test dir: waits for the first np_ctl.on
  std::atomic<bool> lobby_watch_stop_{false};
  std::string toml_snapshot_;
  bool toml_had_ = false;
  // Task 2b: (key, value literal) of each Esc-menu save of a session-local controller key, in save order (UI thread
  // writes, CheckConfigUnchanged reads at relaunch or shutdown).
  std::mutex session_saves_mutex_;
  std::vector<std::pair<std::string, std::string>> session_saves_;
  bool guest_touched_ = false;   // a host-imposed setting was applied in this process (fix round I1)
  bool launch_refused_ = false;  // the session start was aborted: no runtime / no module launch (I1, I2)
  // The start-up update notice (Task 15). update_relaunch_*: set once in NetplayAtStart; the rest on the UI thread.
  bool update_relaunch_ = false;        // DOA4_NP_HANDOFF / DOA4_NP_AFTER_SESSION at start-up (R106)
  bool launcher_ = false;               // RECOMPLAUNCHER=1 at start-up (issue #27): set once in OnPostLoadXexImage
  std::string update_relaunch_env_;     // which of them, for the log line
  std::string update_remembered_;       // the memory file's tag as last read or written ("" = none)
  std::string update_notice_tag_;       // the tag the notice shows ("" = none)
  bool update_title_ended_ = false;     // the Start press on the title was confirmed: the notice is gone for this run (R105)
  bool update_title_drawn_ = false;     // PRESS START on screen at the last tick (for its log lines)
  bool update_title_pending_ = false;   // a press on the title was pending at the last tick (for its log lines)
  int update_title_lines_ = 0;          // how many of those lines were logged (capped at 32)
  bool update_notice_shown_ = false;    // the overlay shows the notice now
  bool online_notice_up_ = false;       // real online Task 12: the overlay shows an offline start's text (UI thread)

  // First-run setup (doa4_setup_dialog.h): the screen while it is open, and
  // the folder the game started from.
  std::unique_ptr<doa4::SetupDialog> setup_;
  // The start-up swimsuit section (BeginStartupSuits..EndStartupSuits): the flow, its one worker thread, and the rest of
  // OnFinalizePaths that runs when the section ends.
  std::unique_ptr<doa4::suits_import::Flow> suits_flow_;
  std::thread suits_worker_;
  // The Esc menu's import (EnsureMenuSuitsFlow..EndMenuSuits): its flow, its own worker thread, and the restart latch.
  std::unique_ptr<doa4::suits_import::Flow> menu_suits_flow_;
  std::thread menu_suits_worker_;
  bool suits_restart_pending_ = false;  // UI thread; set once a menu import changed the folder, never cleared
  // The DOA2U one-pick import (EnsureDoa2uFlow..EndDoa2uImport): the one flow of all three places, its worker thread, and
  // the Extras notes computed once after the swap at start (Doa2uMenuInfo). UI thread.
  std::unique_ptr<doa4::doa2u_import::Flow> doa2u_flow_;
  std::thread doa2u_worker_;
  bool doa2u_notes_ready_ = false;
  doa4::MenuHost::Doa2uImportInfo doa2u_info_;
  // The importer download's start-up clean-up notes (doa2u_importer::CleanUpAtStart): set in OnPreSetup (release exe,
  // Windows), logged at OnPostSetup (P13).
  std::vector<std::string> doa2u_cleanup_notes_;
  std::function<void()> setup_resume_;
  std::thread setup_test_tick_;  // DOA4_SETUP_TEST only (StartSetupTestTick)
  std::atomic<bool> setup_test_tick_stop_{false};
  std::atomic<bool> setup_open_{false};  // read by the guest's input polls
  std::filesystem::path game_files_;
  std::filesystem::path user_data_;  // the resolved save folder (WithUserData)
  bool game_files_from_command_line_ = false;
  std::unique_ptr<doa4::DiagOverlayDialog> diag_overlay_;
  std::unique_ptr<doa4::NetOverlay> net_overlay_;  // the banner / match box / FPS line; exists only while one is shown
  doa4::overlay_paint::HoldWatch overlay_hold_;      // PaintOverlayDuringHold's hold detector (UI thread)
  std::atomic<bool> net_closing_{false};           // set at shutdown: no new overlay
  std::string net_logged_banner_;                  // the last banner text logged (UI thread)
  // The match box (match-box plan Task 2): what RefreshMatchBox decided last and its log state. UI thread only.
  doa4::online_view::MatchBox match_box_;
  doa4::online_view::MatchBoxLog match_box_log_;
  bool ready_hud_active_ = false;
  static uint64_t ReadyNowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
  }
  uint32_t net_build_hashes_ = 0;                  // how many times the build id was hashed (UI thread)
  std::thread menu_tick_;                          // DOA4_MENU_OPEN=1 only: polls the menu's net state
  std::atomic<bool> menu_tick_stop_{false};
  std::thread ui_tick_;                            // posts UiTick to the UI thread; stops with menu_tick_stop_
  doa4::display::FpsMeter fps_meter_;              // UI thread
  doa4::unlocked_fps::PresentedRateMeter presented_rate_meter_;  // UI thread: predicted frames/s when unlocked active
  double fps_next_log_ = 0;                        // UI thread
  // The cursor's last decision; none of the three values at first, so the first tick applies its answer.
  doa4::display::CursorAction cursor_action_ = static_cast<doa4::display::CursorAction>(-1);
  uint64_t net_build_id_ = 0;                      // np::BuildIdValue(), hashed on first use (UI thread)
  std::unique_ptr<doa4::MenuDialog> menu_;
  std::atomic<bool> menu_open_{false};
  rex::ui::ImGuiDrawer* drawer_ = nullptr;
  // Hotkeys Task 5: the typing gate (TypingGate) and the window it listens on (null until OnCreateDialogs added it).
  TypingGate typing_gate_;
  rex::ui::Window* typing_gate_window_ = nullptr;
  // Hotkeys Task 8 (Refs #6). pad_tick_ posts PadTick (HK9); guide_watch_ is one GuideWatch per pad slot (UI thread).
  std::thread pad_tick_;
  std::array<doa4::pad_menu::GuideWatch, 4> guide_watch_{};
  // Fix 1 (I2): the hold of the pad whose press closed the menu (UI thread: CloseMenu, ToggleMenu, PadTick) and its
  // published copy per slot (PublishCloseHold), which OnHoldsGuestUser reads on the guest's input threads.
  doa4::pad_menu::CloseHold close_hold_;
  std::array<std::atomic<bool>, 4> close_hold_flags_{};
  // The port's binds by name (PortBind; UI thread): DOA4_TEST_HOTKEY presses them.
  std::map<std::string, std::function<void()>, std::less<>> port_binds_;
  // The test switches (SetUpTestSwitches; test dir only). UI thread, except test_inject_on_, which ReadLocalPad reads on
  // the session thread, and the two line counts, which only ReadLocalPad (the session thread) touches.
  static constexpr uint16_t kTestGuideBits = 0x0C00;  // HK39
  std::optional<doa4::pad_menu::TestGuideSchedule> test_guide_;
  // DOA4_TEST_BOX's parsed presses (R13), from SetUpTestSwitches until OnPreLaunchModule hands them to the InputSystem.
  // UI thread only.
  std::optional<std::vector<rex::input::box::TestPress>> test_box_presses_;
  struct TestHotkeyPress {
    doa4::hotkeys::HotkeyPress press;
    bool done = false;
  };
  std::vector<TestHotkeyPress> test_hotkeys_;
  std::atomic<bool> test_inject_on_{false};
  int test_inject_reads_logged_ = 0;  // "local pad read ... while inject on" lines (at most 10)
  int test_guide_bits_logged_ = 0;    // "guide bit in local pad" lines (at most 10)
  int running_scale_ = 1;
  int saved_scale_ = 1;  // what the menu last saved for the next start
  int running_frame_rate_ = 60;
  int saved_frame_rate_ = 60;
  std::string running_speakers_ = "auto";  // audio_speakers at start (read once by the driver)
  std::string saved_speakers_ = "auto";     // what the menu last saved for the next start
  // Extras tab (doa4_unlocks.h, doa4_tweaks.h): set up at OnPostLoadXexImage.
  doa4::GuestBytes guest_;
  std::string title_word_line_ = doa4::title_word::FilesLine(nullptr);  // np_files' extra line: doa4_title_word.h
  bool guest_ready_ = false;
  // Alpha-152's bytes are in guest memory since the load: 1 or 0, and -1 until the load is over (not known yet). The saved
  // setting is the cvar. Written once by the load, read by the menu's draw (another thread).
  std::atomic<int> running_alpha152_{-1};
  // The extras copies (BuildExtrasCopies): written once in OnPostLoadXexImage before StartNetplaySession, and read later
  // by StartNetplaySession (the meta key) and SetUpSuits (OnPostSetup: the overlay attempt and the refusals), in the
  // hooks' order: the same hand-off kind_ and guest_ rely on (which thread runs each hook is the SDK's). Copies are
  // installed only when chrtwo is not empty (its "built" log lines can stay when the hash failed and nothing is: ledger
  // X80).
  doa4::extras_copies::Built extras_built_;
  // Built::boxes_at_start, or -1 until the build has run. Written once by the load, read by the menu's draw (another
  // thread), like running_alpha152_.
  std::atomic<int> extras_copies_at_start_{-1};
  // DOA ONLINE custom costumes (Task 5): captured startup retail model-0 per character, pre-Apply record counts,
  // whether extras_built_ chrtwo replacements were installed, and startup applied custom items so PublishRpoLocalCatalog
  // can rebuild and republish the local catalog both at startup and whenever an Extras box toggles outside a room.
  std::array<uint8_t, doa4::rpo::catalog::kCharCount> rpo_retail_first_model_{};
  std::array<std::array<uint8_t, doa4::rpo::catalog::kMaxRetailCostumes>, doa4::rpo::catalog::kCharCount>
      rpo_retail_models_ = [] {
        std::array<std::array<uint8_t, doa4::rpo::catalog::kMaxRetailCostumes>, doa4::rpo::catalog::kCharCount> a{};
        for (auto& row : a) row.fill(255u);
        return a;
      }();
  std::array<uint32_t, doa4::rpo::catalog::kCharCount> rpo_image_records_{};
  std::vector<doa4::rpo::gate::LocalAppliedItem> rpo_applied_items_;
  bool rpo_extras_installed_ = false;
  doa4::tweaks::TweakPatcher patcher_;
  doa4::suits::ImportStatus suits_status_;  // DOAX2 swimsuits (SetUpSuits)
  // What this process is for the colour costumes (colour_costumes::KindOf): set once in OnPostLoadXexImage, before
  // SetUpExtras; read by SetUpSuits (OnPostSetup, later). A lobby process makes the missing colour files; a match
  // process makes none and must not run without the colour entries installed. kMatch until it is set: nothing is made.
  doa4::colour_costumes::ProcessKind kind_ = doa4::colour_costumes::ProcessKind::kMatch;
  // DOA2U fix 4 plan P8 (Task 6b): DOA4_NP as kind_ read it (set beside it, OnPostLoadXexImage), "" when unset; the
  // costume route reads it (colour_costumes::LobbyCostumeRoute), with kDoa2uTestNp, the test-build switch
  // DOA4_DOA2U_TEST_NP (CMake option, test builds only; false in every other build).
  std::string np_mode_;
#ifdef DOA4_DOA2U_TEST_NP
  static constexpr bool kDoa2uTestNp = true;
#else
  static constexpr bool kDoa2uTestNp = false;
#endif
  // Set by the first-run setup screen (Task 5, OnFinalizePaths) before SetUpSuits runs.
  bool first_run_shown_ = false;
  // Why the finished import could not be put in place at this start ("" when it was, or there was none); Task 6 draws it in Extras.
  std::string suits_swap_problem_;
  // The same for the DOA2U import's swap at start (doa2u_import::CompleteSwapAtStart); Task 5 shows it in the Extras note.
  std::string doa2u_swap_problem_;
  // Set once InstallSuitsAndColours has run the DOA2U swap step (or decided it has none); Task 5 may read it from another thread.
  std::atomic<bool> doa2u_swap_done_{false};
  std::string suits_checksum_;              // suits::ImportChecksum, what this PC tells the other player; "" without an import
  // spr.afs as the title word and the button prompts serve it (SetUpLabels goes on top)
  std::shared_ptr<const doa4::afs::Overlay> title_spr_;
  doa4::tweaks::ProtectFn protect_;
  doa4::ExtrasState extras_;
  // The Esc menu's exclusive mode list (Task 10 review I1): kept across menu openings (MenuHost::exclusive_modes).
  doa4::display::ExclusiveModesCache exclusive_modes_;
  std::atomic<bool> extras_stop_{false};
  std::thread extras_thread_;  // DOA4_EXTRAS_TEST only
  std::atomic<bool> gfx_stop_{false};
  std::thread gfx_test_thread_;  // DOA4_GFX_TEST only
  std::unique_ptr<doa4::photo::Service> photo_;
  std::unique_ptr<doa4::PhotoNotice> photo_notice_;
  uint64_t photo_notice_serial_ = 0;
  std::atomic<bool> photo_closing_{false};  // set at shutdown: no new notices
  std::atomic<bool> photo_stop_{false};
  std::thread photo_test_thread_;  // DOA4_PHOTO_TEST only
  std::unique_ptr<doa4::photo::SnapshotWatcher> photo_watcher_;  // used by the swap hook
  std::mutex snap_mu_;
  std::condition_variable snap_cv_;
  std::atomic<bool> snap_stop_{false};
  std::thread snap_thread_;

  // Guest memory access for the Extras tab, the game tweaks the config turns
  // on (applied before any guest code runs, as Xenia applies patches), and the
  // DOA4_EXTRAS_TEST watcher.
  // DOAX2 swimsuits (<user data>/doax2_suits; spec section 3): the combined character archives
  // replace chrone/chrtwo/chrthree.afs behind d: and cache:, then the costume tables gain the
  // suits. Needs the mounts (OnPostSetup) and guest_ (SetUpExtras, OnPostLoadXexImage); runs
  // before any guest code. With no import, or any failure before the tables change, the game's
  // own archives and tables stay as they are.
  // A session process (the suit state read from the hand-off, ReadHandoff): kNone reads and applies no SWIMSUIT, whatever
  // this PC has. kSame and kMixed build the tables from the compiled picks, not from a manifest, so a PC with no files
  // builds the same bytes as a PC with all of them; overlays only for the picks' files this PC holds, and whatever it lacks stays
  // an empty slot the guard sends to COS. 1. An overlay that cannot be built costs this PC its suits, never the tables.
  // The colour costumes are part of the build in EVERY process, a kNone session, a record run and a replay included:
  // their seven entries are always overlaid (a slot's own file, or a stand-in of the same size) and their rows come from
  // compiled-in numbers, so both PCs of a match build equal tables whatever files each holds. A match process that
  // cannot install the entries would build other tables: it is refused, on the one exit of SetUpSuits.
  // A LOBBY process does not overlay them: it lists the slots as built-in entries of the costume library
  // (InstallLobbyCostumes, costume limit plan Task 11), and is never refused.
  struct ColourSetup {
    doa4::colour_costumes::InstallOutcome outcome = doa4::colour_costumes::InstallOutcome::kNotUsable;
    bool usable = false;                  // Load's Status::usable: the colour entries could go into the build
    std::vector<std::string> load_notes;  // Load's notes (Status::notes); when not usable, the last one says why
    std::string error, retry_error;       // the overlay install's, and the retry's without the colour entries
    bool test_unusable = false;           // DOA4_COLOURS_TEST_UNUSABLE
    bool test_unequal = false;            // DOA4_COLOURS_TEST_UNEQUAL
    // The extras copies' attempt X (InstallSuitsAndColours): installed, or dropped with X's error (extras_error set).
    // extras_installed stays false when X never ran (no copies built, or the install's early return).
    bool extras_installed = false;
    std::string extras_error;
    // The extra swimsuits' block (X040 Task 10d, a match process with extra::BlockOn true): why chrone.afs's entry count, the
    // second file table or the ptinfo move could not be set up, before any overlay was built. Empty otherwise; a lobby
    // process never sets it.
    std::string extra_block_error;
  };
  void SetUpSuits() {
    // The costume library's test switch acts in a lobby process only (InstallLobbyCostumes, ruling C76): a match process
    // says once that it ignores it, and nothing else reads it there.
    if (const char* force = std::getenv("DOA4_LIBRARY_TEST_FORCE");  // "1", the value a lobby acts on
        force && force[0] == '1' && kind_ == doa4::colour_costumes::ProcessKind::kMatch) {
      REXLOG_WARN("[doa4][LIBRARY] test switch DOA4_LIBRARY_TEST_FORCE ignored: a match process has no costume library");
    }
    ColourSetup colour;  // kNotUsable until InstallSuitsAndColours installs: also on its early return
    InstallSuitsAndColours(&colour);
    // The one exit. Every way out of the install passes here, so a match process that did not install the colour
    // entries never runs its match: an online session ends through np::Abort, a record or replay run quits with a
    // "refused: " line (np::RefuseRun). The test switch DOA4_COLOURS_TEST_UNEQUAL skips it on purpose.
    // The extras copies: a match process (online, record, replay) is refused in two more cases. (1) Its copies were
    // built but not installed (fix wave 1, the user's decision, ledger X84): its meta already carries their
    // extras_copies key (written at session start, before the install). (2) A selected costume's copies were not built
    // on this PC (Task 11 fix wave, the user's decision, ledger X99: a read error, a retail SHA-1 mismatch, a size
    // limit, the hash failing twice): it would draw the stand-in where a PC that built draws the copy, and two live PCs
    // compare no meta. A lobby process is never refused (it keeps the stand-in). One else-if chain, so RefuseRun is
    // called at most once: the colour message wins, then (1), then (2); all after the test_unequal return, so that
    // test switch skips the extras refusals too, as it skips the colour one.
    // X040 Task 10d: the extra swimsuits' block that could not be set up (extra_block_error) is the chain's FIRST branch: its
    // failure returns before any overlay is built, so the colour message would otherwise name the wrong cause. Match only.
    if (colour.test_unequal) return;
    const bool match_process = kind_ == doa4::colour_costumes::ProcessKind::kMatch;
    if (match_process && !colour.extra_block_error.empty()) {
      doa4::np::RefuseRun("the extra swimsuits' files could not be set up: " + colour.extra_block_error);
    } else if (doa4::colour_costumes::MustRefuse(kind_, colour.outcome)) {
      doa4::np::RefuseRun(doa4::colour_costumes::RefusalMessage(colour.outcome, colour.usable, colour.load_notes,
                                                                colour.error, colour.retry_error, colour.test_unusable));
    } else if (doa4::extras_copies::MustRefuseExtras(match_process, !extras_built_.chrtwo.empty(),
                                                     colour.extras_installed)) {
      doa4::np::RefuseRun(doa4::extras_copies::ExtrasRefusalMessage(colour.extras_error));
    } else if (doa4::extras_copies::MustRefuseNotBuilt(match_process, extras_built_.selected, extras_built_.built)) {
      doa4::np::RefuseRun(doa4::extras_copies::ExtrasNotBuiltMessage(extras_built_.selected, extras_built_.built));
    }
  }

  // The lobby step: makes the colour costume files this PC lacks, from its own game files, before Load reads the
  // folder (no Status is alive on it yet: a loaded file is held open without write sharing). A match process, a
  // process whose session start was refused, and a folder named by doa4_colour_costumes_dir make nothing. Runs in
  // line on the thread that runs SetUpSuits (the UI thread, before or between its messages): about half a second for
  // all seven files on four threads. Once they are made, every lobby start still checks the seven files here (a
  // SHA-1 of each, about 86 MB in all) before Load hashes them again; nothing is written then.
  void MakeColourFiles(const std::filesystem::path& colour_dir, const std::filesystem::path& game_root,
                       bool folder_overridden) {
    namespace cc = doa4::colour_costumes;
    if (!cc::ShouldMake(kind_, launch_refused_, folder_overridden)) {
      REXLOG_INFO("[doa4][COLOURS] making: off ({})",
                  kind_ != cc::ProcessKind::kLobby ? "a match process"
                  : launch_refused_               ? "the session start was refused"
                                                  : "folder override set");
      return;
    }
    cc::MakeOptions opt;
    opt.generate = [](std::string_view slot, std::span<const uint8_t> source,
                      std::string* why) -> std::optional<std::vector<uint8_t>> {
      return doa4::colourgen::Make(slot, source, why);
    };
    // Called once a call, on this thread: so the line below is written at most once in a process.
    opt.free_bytes = [](const std::filesystem::path& folder) -> uint64_t {
      std::error_code ec;
      const std::filesystem::space_info info = std::filesystem::space(folder, ec);
      const uint64_t free_bytes = cc::FreeBytesFrom(info, ec);
      if (free_bytes == UINT64_MAX) {
        REXLOG_WARN("[doa4][COLOURS] making: free space unknown ({}); not checked",
                    ec ? ec.message() : std::string("the system gave no number"));
      }
      return free_bytes;
    };
    opt.temp_tag = cc::MakeTempTag();
    opt.threads = (std::min)(4u, (std::max)(1u, std::thread::hardware_concurrency()));
    // The window says what the wait is while the files are made, and gets its own title back afterwards, also when
    // MakeMissing returned early.
    rex::ui::Window* w = window();
    const std::string title = w ? w->GetTitle() : std::string();
    bool titled = false;
    opt.on_start = [w, &title, &titled](size_t to_make) {
      REXLOG_INFO("[doa4][COLOURS] making: {} files to make", to_make);
      if (!w) return;
      titled = true;
      w->SetTitle(title + " - Preparing colour costumes");
    };
    const cc::MakeReport report = cc::MakeMissing(cc::Slots(), cc::MakeDefs(), colour_dir, game_root, guest_, opt);
    if (titled) w->SetTitle(title);
    REXLOG_INFO("[doa4][COLOURS] making: {} already made, {} made in {:.2f} s, {} not made", report.good, report.made,
                report.seconds, report.not_made);
    // Every note goes out the same way, whatever its cause, except the one that can appear for a moment when two
    // copies of the game start together.
    for (const std::string& note : report.notes) {
      if (cc::IsPassingNote(note)) {
        REXLOG_INFO("[doa4][COLOURS] {} (another copy of the game may be writing it; the next lobby start writes it)", note);
      } else {
        REXLOG_WARN("[doa4][COLOURS] {}", note);
      }
    }
  }

  void InstallSuitsAndColours(ColourSetup* colour) {
    rex::Runtime* rt = runtime();
    rex::memory::Memory* memory = rt ? rt->memory() : nullptr;
    if (!memory || !rt->file_system() || !guest_ready_) {
      REXLOG_WARN("[doa4][SUITS] no guest memory or file system; swimsuits not loaded");
      // OP-SDD8: no DOA2U swap can run in this process (SetUpSuits, called once from OnPostSetup, is this function's only
      // caller), so a queued DOA2U Start need not wait for one; the import writes only N and M.
      doa2u_swap_done_ = true;
      return;  // nothing installed (colour->outcome stays kNotUsable): SetUpSuits refuses a match process
    }
    // The load-request guard's state: the image's record counts first; the FINAL state (Apply's
    // counts, plus the empty-slot marks) replaces it below, still before any guest code runs.
    doa4::costumes::GuardState guard = doa4::costumes::ReadGuardState(guest_);
    doa4::suits::InstallGuards(guard);
    // Real online Task 21 (rule (b)) + DOA ONLINE custom costumes: read bounded image record counts before Apply moves
    // any record block out of the image (RecordCountBounded matches ReadGuardState for chars 0..23 and returns
    // Bayman's charId 24 real retail record count instead of 0).
    std::array<uint32_t, doa4::costumes::kCharCount> image_records{};
    for (uint32_t c = 0; c < doa4::costumes::kCharCount; ++c) {
      image_records[c] = doa4::costumes::RecordCountBounded(guest_, c);
    }
    std::vector<doa4::costumes::Applied> applied_records;
    const std::filesystem::path game_root = std::filesystem::absolute(rt->game_data_root());
    using doa4::np::rules::SuitSession;
    const bool session = session_.has_value();
    // The colour costumes (doa4_colour_costumes.h), first, in every process: a lobby process makes the files this PC
    // lacks (MakeColourFiles), then every process loads the seven slots (a slot without a good file gets its stand-in).
    // Their entries go into the swimsuits' overlays and their rows into the same Apply, before the suits. The line names
    // the resolved folder, so a run can check the folder it really read (plan F17).
    const std::string colour_override = rex::cvar::Query<std::string>("doa4_colour_costumes_dir");
    const std::filesystem::path colour_dir = doa4::colour_costumes::ColourFolder(UserData(), colour_override);
    MakeColourFiles(colour_dir, game_root, !colour_override.empty());
    doa4::colour_costumes::Status colours = doa4::colour_costumes::Load(colour_dir, game_root, guest_);
    REXLOG_INFO("[doa4][COLOURS] {}; folder {}", colours.Summary(), doa4::Utf8(colour_dir));
    for (const std::string& note : colours.notes) REXLOG_WARN("[doa4][COLOURS] {}", note);
    colour->load_notes = colours.notes;
    // Two test switches (np::TestSwitch: never read in an online session without a test dir), each with its own line so
    // a run can show it took effect. UNUSABLE: this process treats what Load returned as not usable (the refusal's
    // control). UNEQUAL: this process leaves the colour rows out of its tables and is not refused (the sync check's
    // control: its tables differ from the other PC's).
    if (const char* v = doa4::np::TestSwitch("DOA4_COLOURS_TEST_UNUSABLE"); v && v[0] == '1') {
      colour->test_unusable = true;
      colours.usable = false;
      REXLOG_WARN("[doa4][COLOURS] test switch DOA4_COLOURS_TEST_UNUSABLE: the colour slots count as not usable in this process");
    }
    if (const char* v = doa4::np::TestSwitch("DOA4_COLOURS_TEST_UNEQUAL"); v && v[0] == '1') {
      colour->test_unequal = true;
      REXLOG_WARN("[doa4][COLOURS] test switch DOA4_COLOURS_TEST_UNEQUAL: the colour rows stay out of this process's tables; "
                  "it is not refused");
    }
    colour->usable = colours.usable;  // after the switch: what the build below is given
    // Review Focus 2: a session process never completes a swap (s.complete_swap is false there). The hand-off's checksum names
    // the import the lobby process loaded, and the session must load that same import, so nothing may replace it here. In a
    // process that is not a session the finished import is put in place BEFORE LoadImport opens the folder (LoadImport holds
    // the current import's files open for the whole run, which blocks a swap).
    const doa4::suits_import::StartupSuits s = doa4::suits_import::DecideStartup(
        session, rex::cvar::Query<bool>("doa4_suits_import_pending"), first_run_shown_);
    if (s.complete_swap && session) {
      // Cannot happen (DecideStartup says complete_swap = !session); the rule is kept local to the call, not argued from the function.
      REXLOG_ERROR("[doa4][SUITS] a session process was asked to complete a swap; skipped");
    } else if (s.complete_swap) {
      std::error_code waiting_ec;
      if (std::filesystem::exists(UserData() / "doax2_suits.new", waiting_ec)) {
        REXLOG_INFO("[doa4][SUITS] a finished import is waiting: putting it in place (this can take a few seconds)");
      }
      const std::string why = doa4::suitconv::CompletePendingSwap(
          UserData(), [](std::string_view line) { REXLOG_INFO("[doa4][SUITS] {}", line); });
      if (!why.empty()) {
        REXLOG_WARN("[doa4][SUITS] the finished import could not be put in place: {}", why);
        suits_swap_problem_ = why;
      }
    }
    // The DOA2U one-pick import (one-pick spec 4.5): a finished import (N + its marker M) is put in place as
    // costumes/doa2u here, in the lobby process outside a session, before InstallLobbyCostumes opens that folder.
    if (!session && kind_ == doa4::colour_costumes::ProcessKind::kLobby) {
      const std::string why = doa4::doa2u_import::CompleteSwapAtStart(
          UserData(), [](const std::string& line) { REXLOG_INFO("[doa4][DOA2U] {}", line); });
      if (!why.empty()) {
        REXLOG_WARN("[doa4][DOA2U] the finished import could not be put in place: {}", why);
        doa2u_swap_problem_ = why;  // Task 5 shows it in the Extras note
      }
    }
    doa2u_swap_done_ = true;  // whatever the outcome (plan-check S3: a DOA2U Start waits for this)
    const SuitSession suit_state = session ? session_->suit_state : SuitSession::kNone;
    if (session) {
      REXLOG_INFO("[doa4][SUITS] session: the hand-off says swimsuits {}", doa4::np::rules::SuitSessionName(suit_state));
    }
    if (!session || suit_state != SuitSession::kNone) {
      suits_status_ = doa4::suits::LoadImport(UserData() / "doax2_suits", game_root, guest_);
    }
    if (session) suits_status_.suits = doa4::suits::SessionFiles(suits_status_);
    // The costume library (costume limit plan Task 10): a LOBBY process takes it from here; a match process (an online
    // session, a record run, a replay) runs the code below, the 0.3.8 path, unchanged (ruling C1), except a
    // DOA4_DOA2U_TEST_NP or DOA4_RP=online record/replay process (no session and DOA4_NP record or replay take this
    // route too, kind_ staying kMatch; colour_costumes::LobbyCostumeRoute).
    if (doa4::colour_costumes::LobbyCostumeRoute(kind_, session, np_mode_, kDoa2uTestNp, doa4::rp::Get().mode == doa4::rp::Mode::kOnline)) {
      // also installs the DOA2U packages (never in a match process, except a DOA4_DOA2U_TEST_NP (test builds only) or
      // DOA4_RP=online record/replay process)
      InstallLobbyCostumes(colour, colours, game_root, guard);
      return;
    }
    // The extra swimsuits' block (X040 Task 10d): files 1640-1687 = chrone.afs entries 73-120, in a match process when BlockOn
    // says so (in a session exactly when the hand-off says swimsuits, equal on both PCs; in a record run or a replay when the
    // import holds an extra suit). Off, nothing below allocates or installs anything for it (a session without suits stays as
    // it was). On, steps 0 and 1 run here, before attempt X, and depend on nothing this PC holds, so both PCs allocate the
    // same blocks in the same order. Step 0: chrone.afs's entry table read from the game folder, 73 entries or a failure,
    // before anything is allocated. Step 1: the second file table (48 rows, extra::SecondTable) written to a heap block,
    // chrone.afs's ptinfo moved for 121 entries (archive_grow::Grow), the table installed (file_rows::Install). Installing
    // before X is deliberate: BuildOverlays does not need the table (Fitting and Apply never look an extra pair up either);
    // MarkEmptySlots, and the game's own file reads, go through it. The cost: a later failure of X or of the block below
    // leaves the table and the moved ptinfo installed with no chrone.afs overlay; that is safe only because such a failure
    // is refused on SetUpSuits' exit (MustRefuse, MustRefuseExtras). A
    // failure of step 0 or 1 goes to extra_block_error and returns: the run is refused (the chain's first branch), never run
    // with tables the other PC does not have. Step 2 is the `extra_block` argument of the three BuildOverlays calls below.
    // File 952 (file_rows::kSafeFile, the lobby's placeholder check) is not in the block: no check of it here.
    const bool extra_block = doa4::suits::extra::BlockOn(kind_ == doa4::colour_costumes::ProcessKind::kMatch, session,
                                                         suit_state != SuitSession::kNone,
                                                         doa4::suits::AnyExtraSuit(suits_status_));
    doa4::archive_grow::Grown block_moved;
    if (extra_block) {
      std::string why;
      const std::shared_ptr<doa4::afs::FileSource> chrone =
          doa4::afs::FileSource::Open(game_root / doa4::suits::extra::kArchive);
      const std::optional<doa4::afs::Toc> toc = chrone ? doa4::afs::ReadToc(*chrone, &why) : std::nullopt;
      if (!toc) {
        colour->extra_block_error =
            "chrone.afs: " + (chrone ? why : std::string("cannot be opened in the game folder"));
      } else if (toc->count != doa4::suits::extra::kRetailEntries) {
        colour->extra_block_error = fmt::format("chrone.afs has {} entries, the extra swimsuits need {}", toc->count,
                                                doa4::suits::extra::kRetailEntries);
      } else {
        const auto block_alloc = [memory](uint32_t size) { return memory->SystemHeapAlloc(size); };
        const std::vector<uint8_t> rows = doa4::suits::extra::SecondTable();
        const uint32_t table = block_alloc(uint32_t(rows.size()));
        if (!table) {
          colour->extra_block_error = fmt::format("the second file table: no guest memory for {} bytes", rows.size());
        } else {
          // The lobby's write (InstallLobbyCostumes' second table) in one line: the one accepted copy.
          for (size_t i = 0; i < rows.size(); ++i) guest_.Write(table + uint32_t(i), rows[i]);
          const std::string grow_error = doa4::archive_grow::Grow(
              guest_, block_alloc, "chrone.afs", doa4::suits::extra::kRetailEntries + doa4::suits::extra::kFiles,
              &block_moved);
          if (!grow_error.empty()) {
            colour->extra_block_error = "the ptinfo move: " + grow_error;
          } else {
            doa4::file_rows::Install(doa4::file_rows::Second{table, doa4::suits::extra::kFiles});
          }
        }
      }
      if (!colour->extra_block_error.empty()) {
        REXLOG_ERROR("[doa4][SUITS] extra block: not set up: {}", colour->extra_block_error);
        return;  // refused on SetUpSuits' exit (extra_block_error, the chain's first branch)
      }
    }
    // The combined archives that were really put in place (empty when there are none, or when
    // installing them failed): the empty-slot marks are read through exactly these.
    std::map<std::string, std::shared_ptr<const doa4::afs::Overlay>> installed;
    bool any_applied = false;  // at least one suit or colour costume is in the costume tables: the labels are needed
    // The extras copies (BuildExtrasCopies; plan Amendment 2, extras_copies::InstallOrder is this order as a pure
    // function): ATTEMPT X, ahead of the block below and never folded into it. It builds and installs the suits, the
    // colour entries when usable, and the copies' chrtwo.afs entries. On success its outcome is what Decide gives a first
    // attempt that worked (kInstalled with colours, else kNotUsable) and the block is skipped. On failure the copies are
    // dropped (one line) and the block runs as it did before Task 9, with no extras in it: its colour retry, its Decide
    // and its Fail never see an extras failure (Decide(false, false, ...) is kFailed: an extras-only PC would be failed).
    // A match process whose X failed is refused on SetUpSuits' exit (MustRefuseExtras: its meta claims the copies).
    bool extras_installed = false;
    if (!extras_built_.chrtwo.empty()) {
      std::map<std::string, std::vector<doa4::afs::Replacement>> x_entries =
          doa4::colour_costumes::Replacements(colours, guest_);  // empty unless colours.usable
      size_t x_colour_count = 0;
      for (const auto& [archive, list] : x_entries) x_colour_count += list.size();
      x_entries["chrtwo.afs"] = extras_built_.chrtwo;  // the colours' key is avt.afs only (doa4_colour_costumes.h)
      // First-read labels: the suits', the colours' when their entries are in, and one per built copy's two entries.
      auto x_labels = doa4::suits::EntryLabels(suits_status_, guest_);
      if (colours.usable) {
        for (const auto& [archive, entries] : doa4::colour_costumes::EntryLabels(colours, guest_)) {
          x_labels[archive].insert(entries.begin(), entries.end());
        }
      }
      for (const doa4::extras_copies::Costume& c : doa4::extras_copies::Costumes()) {
        for (const doa4::afs::Replacement& r : extras_built_.chrtwo) {
          if (r.entry == c.tpr_entry || r.entry == c.cat_entry) x_labels["chrtwo.afs"][r.entry] = c.label;
        }
      }
      std::string x_error;
      auto x_overlays = doa4::suits::BuildOverlays(suits_status_, game_root, guest_, &x_error, x_entries, extra_block);
      if (!x_overlays.empty()) x_error = doa4::afs::InstallOverlays(*rt->file_system(), x_overlays, x_labels);
      if (!x_overlays.empty() && x_error.empty()) {
        extras_installed = true;
        colour->extras_installed = true;
        const doa4::colour_costumes::InstallOutcome outcome =
            doa4::colour_costumes::Decide(colours.usable, true, true, false);
        colour->outcome = outcome;  // kInstalled or kNotUsable: what the refusal on SetUpSuits' exit reads
        installed = std::move(x_overlays);
        REXLOG_INFO("[doa4][EXTRAS] installed: {} copies ({} chrtwo.afs entries overlaid)", extras_built_.chrtwo.size() / 2,
                    extras_built_.chrtwo.size());
        if (outcome == doa4::colour_costumes::InstallOutcome::kInstalled) {
          REXLOG_INFO("[doa4][COLOURS] installed: {} colour entries overlaid, beside {} swimsuits", x_colour_count,
                      suits_status_.suits.size());
        } else {
          REXLOG_INFO("[doa4][COLOURS] none installed (not usable); the swimsuits as without them");
        }
      } else {
        colour->extras_error = x_error;  // a match process is refused on SetUpSuits' exit (MustRefuseExtras)
        REXLOG_WARN("[doa4][EXTRAS] the attempt with the extras copies failed: {}; installing without them", x_error);
      }
    }
    if (extras_installed) {
      // attempt X installed everything: the block below (the attempts without the copies) is not run
    } else  // the block as it was before Task 9: no extras in it; since X040 Task 10d it also runs for the extra block alone
    if (!suits_status_.suits.empty() || colours.usable || extra_block) {
      // First-read labels: the suits' and, when their entries are in the build, the colours' (avt.afs).
      const auto labels_with = [&](bool with_colours) {
        auto labels = doa4::suits::EntryLabels(suits_status_, guest_);
        if (with_colours) {
          for (const auto& [archive, entries] : doa4::colour_costumes::EntryLabels(colours, guest_)) {
            labels[archive].insert(entries.begin(), entries.end());
          }
        }
        return labels;
      };
      const std::map<std::string, std::vector<doa4::afs::Replacement>> colour_entries =
          doa4::colour_costumes::Replacements(colours, guest_);  // empty unless colours.usable
      size_t colour_entry_count = 0;
      for (const auto& [archive, list] : colour_entries) colour_entry_count += list.size();
      std::string error;
      auto overlays = doa4::suits::BuildOverlays(suits_status_, game_root, guest_, &error, colour_entries, extra_block);
      const bool build_ok = !overlays.empty();
      if (build_ok) error = doa4::afs::InstallOverlays(*rt->file_system(), overlays, labels_with(colours.usable));
      const bool install_ok = build_ok && error.empty();
      // A failure while the colour entries were in it: they are dropped and the suits built and installed again without
      // them (InstallOverlays checks every target before it replaces any, so a failed install left nothing behind).
      bool retry_ok = false;
      std::string retry_error;
      std::map<std::string, std::shared_ptr<const doa4::afs::Overlay>> without_colours;
      // X040 Task 10d: a retry without the colours keeps the extra block (its chrone.afs overlay is still owed).
      if (colours.usable && !install_ok) {
        if (suits_status_.suits.empty() && !extra_block) {
          retry_ok = true;  // nothing else to install
        } else {
          without_colours = doa4::suits::BuildOverlays(suits_status_, game_root, guest_, &retry_error, {}, extra_block);
          if (!without_colours.empty()) {
            retry_error = doa4::afs::InstallOverlays(*rt->file_system(), without_colours, labels_with(false));
          }
          retry_ok = !without_colours.empty() && retry_error.empty();
        }
      }
      const doa4::colour_costumes::InstallOutcome outcome =
          doa4::colour_costumes::Decide(colours.usable, build_ok, install_ok, retry_ok);
      colour->outcome = outcome;  // with the two error texts, what the refusal on SetUpSuits' exit reads
      colour->error = error;
      colour->retry_error = retry_error;
      switch (outcome) {
        case doa4::colour_costumes::InstallOutcome::kInstalled:
          installed = std::move(overlays);
          REXLOG_INFO("[doa4][COLOURS] installed: {} colour entries overlaid, beside {} swimsuits", colour_entry_count,
                      suits_status_.suits.size());
          break;
        case doa4::colour_costumes::InstallOutcome::kDropped:
          installed = std::move(without_colours);
          REXLOG_WARN("[doa4][COLOURS] dropped: the overlays with the colour entries failed ({}); built and installed "
                      "again without them, {} swimsuits kept",
                      error, suits_status_.suits.size());
          break;
        case doa4::colour_costumes::InstallOutcome::kNotUsable:
          installed = std::move(overlays);
          REXLOG_INFO("[doa4][COLOURS] none installed (not usable); the swimsuits as without them");
          break;
        case doa4::colour_costumes::InstallOutcome::kFailed:
          suits_status_.Fail(colours.usable ? retry_error : error);
          REXLOG_WARN("[doa4][COLOURS] none installed: the overlays failed ({}){}", error,
                      colours.usable ? ", and again without the colour entries (" + retry_error + ")" : std::string());
          break;
      }
    }
    // X040 Task 10d: the extra block's overlay, read back from what was installed: chrone.afs with 121 entries. When nothing
    // was installed (a failure of X and of the block, kFailed) the colour refusal names the overlay error; an install
    // without that overlay is the block's failure. The one log line reads the table back from guest memory; its sha1 and
    // entries are equal on both PCs by construction, its ptinfo addresses and held count are what tell PCs apart.
    if (extra_block && !installed.empty()) {
      const auto chrone = installed.find(doa4::suits::extra::kArchive);
      const uint32_t entries = chrone == installed.end() || !chrone->second ? 0 : chrone->second->entry_count();
      if (entries != doa4::suits::extra::kRetailEntries + doa4::suits::extra::kFiles) {
        colour->extra_block_error = fmt::format("the installed chrone.afs has {} entries, the extra block needs {}", entries,
                                                doa4::suits::extra::kRetailEntries + doa4::suits::extra::kFiles);
        REXLOG_ERROR("[doa4][SUITS] extra block: {}", colour->extra_block_error);
      } else {
        const doa4::file_rows::Second second = doa4::file_rows::Installed();
        std::vector<uint8_t> table_bytes(size_t(second.count) * 4);
        for (size_t i = 0; i < table_bytes.size(); ++i) table_bytes[i] = guest_.Read(second.table + uint32_t(i));
        REXLOG_INFO("[doa4][SUITS] extra block: files {}-{} = chrone.afs entries {}-{}, table sha1 {}, ptinfo A/B "
                    "{:#010x}/{:#010x}, entries {}, {} of {} held",
                    doa4::suits::extra::kFirst, doa4::suits::extra::kFirst + doa4::suits::extra::kFiles - 1,
                    doa4::suits::extra::kRetailEntries, entries - 1,
                    doa4::gamefiles::Sha1Hex(table_bytes.data(), table_bytes.size()), block_moved.new_a, block_moved.new_b,
                    entries, doa4::suits::ExtraSuitsHeld(suits_status_), doa4::suits::extra::kFiles / 2);
      }
    }
    // What the lobby tells the other player: what this PC can really serve, boxes aside (they are the host's in a session).
    suits_checksum_ = doa4::suits::ImportChecksum(suits_status_);
    // What the tables hold. Offline, the import. In a session, the picks, on both PCs: CheckSuit reads only the tables, which the
    // host's settings made equal, so a refusal is the same on both.
    // Vanilla mode (doa4_vanilla.h) is read here, after every overlay input above was decided without it: the overlays,
    // their install and suits_checksum_ are the same with it on and off; only the rows below are left out.
    const bool vanilla = doa4::vanilla::Running();
    const doa4::colour_costumes::TableRowsChoice rows =
        doa4::colour_costumes::ChooseTableRows(kind_, vanilla, colour->outcome, colour->test_unequal);
    std::vector<doa4::suits::Suit> table_suits;
    if (session) {
      if (suit_state != SuitSession::kNone) {
        std::vector<std::string> refused;
        table_suits = doa4::costumes::Fitting(guest_, doa4::suits::PickSuits(), &refused);
        for (const std::string& r : refused) REXLOG_ERROR("[doa4][SUITS] session: pick refused: {}", r);
        REXLOG_INFO("[doa4][SUITS] session: {} picks go in the tables, this PC holds the files of {} (online checksum {})", table_suits.size(),
                    suits_status_.suits.size(), suits_checksum_.empty() ? std::string("none") : suits_checksum_);
      }
    } else if (rows.offline_suit_rows) {
      table_suits = doa4::suits::SuitsOf(suits_status_);
    } else {
      REXLOG_INFO("[doa4][VANILLA] tables: no suit rows, no colour rows (the overlays are installed as without it)");
    }
    // The colour costumes' rows (plan F10, step 4): only when their entries were installed, so no record ever names an entry
    // that is not overlaid (Installed: the gate TestNotInstalledNoExtras pins, M5-1), and only where this process has the
    // rows on (RowsOn: everywhere, except a lobby process in vanilla mode). ChooseTableRows above.
    const bool colour_rows = rows.colour_rows;
    std::vector<doa4::costumes::Extra> extras;
    if (colour_rows) extras = doa4::colour_costumes::TableExtras(colours);
    if (!table_suits.empty() || !extras.empty()) {
      const auto alloc = [memory](uint32_t size) { return memory->SystemHeapAlloc(size); };
      // The tables as they stand: the Extras boxes (SetUpExtras) went first. Per character her colour rows, then her suits.
      const doa4::costumes::ApplyResult applied = doa4::costumes::Apply(guest_, alloc, extras, table_suits);
      std::vector<doa4::suits::LoadedSuit> kept;
      for (const doa4::suits::LoadedSuit& l : suits_status_.suits) {
        bool in = false;
        for (const auto& a : applied.applied) in = in || a.label == l.suit.Label();
        if (in) {
          kept.push_back(l);
        } else {
          const auto refused = applied.refused.find(l.suit.Label());
          suits_status_.skipped.push_back(l.suit.Label() + ": " +
                                          (refused != applied.refused.end() ? refused->second
                                                                            : "its character's tables were not changed"));
        }
      }
      suits_status_.suits = std::move(kept);
      for (const std::string& e : applied.errors) REXLOG_ERROR("[doa4][SUITS] {}", e);
      std::set<std::string> colour_labels;
      for (const doa4::costumes::Extra& e : extras) {
        colour_labels.insert(e.label);
        const auto refused = applied.refused.find(e.label);
        if (refused != applied.refused.end()) REXLOG_ERROR("[doa4][COLOURS] {} refused: {}", e.label, refused->second);
      }
      for (const auto& a : applied.applied) {
        if (colour_labels.count(a.label)) {
          REXLOG_INFO("[doa4][COLOURS] {}: charId {:#x} costume #{} = model {}{}", a.label, a.character, a.costume, a.model,
                      a.replaced ? " (takes over that costume's list entry)" : "");
        } else {
          REXLOG_INFO("[doa4][SUITS] {}: charId {:#x} costume #{} = model {}", a.label, a.character,
                      a.costume, a.model);
        }
      }
      // Alpha's colour rows per model (doa4_alpha_colours.h): only her applied colour extras get one (ruling T7-R3), and
      // only when the colour entries are installed and their rows are on; her draws then write each fighter's own row
      // and put it back, in a session and a replay as offline (the row is chosen by the model the fighter loaded).
      if (colour_rows) {
        const doa4::alpha_colours::RowMap rows = doa4::alpha_colours::RowsByModel(applied.applied);
        doa4::alpha_colours::Install(rows.by_model, rows.names);
        std::string listed;
        for (uint32_t model = 0; model < rows.by_model.size(); ++model) {
          if (rows.by_model[model]) listed += (listed.empty() ? "" : ", ") + rows.names[model] + " = model " + std::to_string(model);
        }
        REXLOG_INFO("[doa4][COLOURS] Alpha-152's colour rows installed: {}", listed.empty() ? std::string("none") : listed);
      }
      // The boxes can be toggled from the menu later: each state of her box holds her suits too, and her appended colour
      // costumes; a replacing one adds no costume, so it is not carried (plan F19: costumes::AppendedModels).
      auto carried_variants = doa4::costumes::AppendedVariants(applied.applied);  // (first model, variant count) per costume
      for (const auto& [character, list] : doa4::costumes::AppendedModels(applied.applied)) {
        const std::string error = patcher_.CarrySuits(guest_, alloc, character, list, carried_variants[character]);
        if (!error.empty()) REXLOG_ERROR("[doa4][SUITS] {}", error);
      }
      // The select screen offers a girl with suits all of her costumes whatever her save's count says (the hooks on the
      // count copy's two writers), and the save's own maximum stays without the suits (RaiseCostumes, the Tatami rule).
      const doa4::costumes::SuitCounts suit_counts = doa4::costumes::CountSuits(applied.applied);
      doa4::suits::InstallSuitCounts(suit_counts);
      doa4::unlocks::SetSuitCostumes(suit_counts);
      guard = applied.guard;
      any_applied = !applied.applied.empty();
      applied_records = applied.applied;  // Task 21
    }
    PublishRpoLoadFacts(image_records, std::move(applied_records));  // Task 21: rule (b)'s facts, before any guest code
    for (size_t c = 0; c < doa4::rpo::catalog::kCharCount; ++c) rpo_image_records_[c] = image_records[c];
    // The final guard state: Apply's counts (else the image's), and every model whose body files
    // are empty slots in the archives as the game reads them (through the installed overlays).
    const std::string guard_note = doa4::suits::MarkEmptySlots(&guard, guest_, game_root, installed);
    // Every match process (a session, a record run, a replay): the two peers' logs can be compared, heap blocks
    // included, which the frame-0 .data dump does not reach. The text stays "session:" (tools and pair judges read it).
    if (kind_ == doa4::colour_costumes::ProcessKind::kMatch) {
      const std::vector<uint8_t> tables = doa4::costumes::TableBytes(guest_, guard);
      REXLOG_INFO("[doa4][SUITS] session: costume tables digest {} ({} bytes)", doa4::gamefiles::Sha1Hex(tables.data(), tables.size()),
                  tables.size());
    }
    if (!guard_note.empty()) REXLOG_WARN("[doa4][SUITS] load-request guard: {}", guard_note);
    doa4::suits::InstallGuards(guard);
    // Read back from the installed state (not from the local), so a state that was never installed shows.
    REXLOG_INFO("[doa4][SUITS] load-request guard: {} costume records point at empty slots",
                doa4::suits::InstalledEmptySlots());
    if (any_applied) SetUpLabels(memory, game_root, false);  // the match path: COS. 11-17 only (ruling C1)
    REXLOG_INFO("[doa4][SUITS] {}{}", suits_status_.Summary(),
                suits_status_.fingerprint.empty() ? std::string()
                                                  : " (manifest " + suits_status_.fingerprint + ")");
    for (const std::string& s : suits_status_.skipped) REXLOG_WARN("[doa4][SUITS] skipped {}", s);
  }

  // The costume library in a LOBBY process (costume limit plan Task 10; a match process keeps the 0.3.8 path in
  // InstallSuitsAndColours, ruling C1, except a DOA4_DOA2U_TEST_NP record/replay process (test builds only), which comes
  // here with kind_ kMatch: DOA2U fix 4 plan P8). Called by InstallSuitsAndColours once LoadImport has run: its status gives the
  // swimsuit checksum and the Extras tab's text only (no overlay is built from it, no dummy pair is replaced). In order,
  // all before any guest code runs (OnPostSetup):
  //  1. library::Load (the legacy folder doax2_suits and the sub-folders of costumes/), library::Order with the seven
  //     colour slots as `builtin` (Task 11, design 5.2: colour_costumes::LibraryEntries; listed exactly when the slots
  //     are usable, vanilla is off and DOA4_COLOURS_TEST_UNEQUAL is not set, ruling C91), so per character her slots come
  //     first and her library costumes after them (D1). Vanilla mode: no library at all (no rows, the archive is not
  //     grown, no colour slot).
  //  2. chrone.afs with the layout's appended entries (afs::Overlay::Build; a slot's body tpr is its file or its
  //     stand-in, colour_costumes::Held), the second table's rows (Layout::SecondTable; empty = the archive cannot be
  //     grown), file 952 as served is an empty slot (ruling C13), the second table's guest block, then
  //     archive_grow::Grow. Grow runs before the overlays go in: the order of every grown run of the Task 5 probe (ruling
  //     C72), and a larger zeroed ptinfo block is harmless to a retail archive.
  //  3. the overlays, joined: the extras copies (chrtwo.afs) and the grown chrone.afs; the copies drop out first, then
  //     nothing is left to retry. avt.afs is not replaced (design 5.4: its entries 373-379 are no longer the slots').
  //  4. file_rows::Install, last among the library steps (every step that can fail ran before it); then the rows, Leon's
  //     split and the split check (DOA2U Task 5), the DOA2U packages (DOA2U Task 6, below), Apply (the bounded record
  //     count, ruling C64; a character's doa2u outfits yield to her other costumes when a limit binds, ruling Q6.2), the
  //     counts, CarrySuits, SetSuitCostumes, MarkEmptySlots (through the installed overlays and the second table: an
  //     unheld or placeholder appended entry marks its model) and the guards.
  // A failure in 1-3 leaves the game as with no library: retail tables, the extras copies as today, and no colour slot
  // either (design 8, "the archive cannot be grown": plays retail; ruling C92); one log line names the step, and the
  // Extras tab's swimsuit status says so. Grown ptinfo blocks left behind by a failure after Grow stay allocated and
  // unused (accepted, ruling C72).
  // Real online Task 21 (rule (b)): under DOA4_RP=online, hands the costume gate the image's model record counts (read
  // before Apply) and this start's Apply records, before any guest code; nothing in any other mode. Both set-up routes
  // call it once: InstallLobbyCostumes (every DOA4_RP=online process is a lobby process) and the match route of
  // InstallSuitsAndColours (merge review r1 I1: 0.3.9's lobby return had left the second the only caller).
  // One exit skips it: the match route's return on an extra swimsuits' block error (X040) also skips the digest line,
  // the final InstallGuards and SetUpLabels; SetUpSuits then refuses that run (RefuseRun), so nothing reads them.
  static void PublishRpoLoadFacts(const std::array<uint32_t, doa4::costumes::kCharCount>& image_records,
                                  std::vector<doa4::costumes::Applied> applied) {
    if (doa4::rp::Get().mode != doa4::rp::Mode::kOnline) return;
    doa4::rpo::gate::LoadFacts facts;
    for (uint32_t c = 0; c < doa4::costumes::kCharCount; ++c) facts.image_records[c] = image_records[c];
    facts.applied = std::move(applied);
    size_t replacing = 0;
    for (const doa4::costumes::Applied& a : facts.applied) replacing += a.before >= 0 ? 1 : 0;
    REXLOG_INFO("[doa4][RPO] room load facts: {} Apply record(s), {} replacing a list entry",
                facts.applied.size(), replacing);
    doa4::rpo::gate::SetLoadFacts(std::move(facts));
  }

  // DOA ONLINE custom costumes (Task 5): builds this PC's binary v1 costume catalog + LocalIndex from startup retail
  // facts, currently active Extras costume boxes, and startup applied custom items, and publishes it to rpo_live.
  void PublishRpoLocalCatalog() {
    if (doa4::rp::Get().mode != doa4::rp::Mode::kOnline) return;
    const doa4::rpo::gate::RetailMax* retail_max = doa4::rpo::gate::CapturedRetailMax();
    if (!retail_max) return;
    namespace cat = doa4::rpo::catalog;
    cat::LocalStartupFacts facts;
    const auto has_chrtwo = [this](uint32_t entry) {
      for (const doa4::afs::Replacement& r : extras_built_.chrtwo) {
        if (r.entry == entry) return true;
      }
      return false;
    };
    facts.helena_opera_copies = rpo_extras_installed_ && has_chrtwo(16);
    facts.kokoro_kimonos_copies = rpo_extras_installed_ && has_chrtwo(46) && has_chrtwo(56);
    for (size_t c = 0; c < cat::kCharCount; ++c) {
      facts.retail_max[c] = c < retail_max->count ? retail_max->by_character[c] : 0;
      facts.retail_first_model[c] = rpo_retail_first_model_[c];
      facts.retail_models[c] = rpo_retail_models_[c];
      facts.image_records[c] = rpo_image_records_[c];
    }
    doa4::rpo::gate::LocalExtrasFlags flags;
    if (guest_ready_ && patcher_.captured()) {
      flags.helena_opera = patcher_.IsOn(guest_, doa4::tweaks::kHelenaOpera);
      flags.kokoro_kimonos = patcher_.IsOn(guest_, doa4::tweaks::kKokoroKimonos);
      flags.christie_costume = patcher_.IsOn(guest_, doa4::tweaks::kChristieCostume);
    } else {
      flags.helena_opera = rex::cvar::Query<bool>("doa4_helena_opera");
      flags.kokoro_kimonos = rex::cvar::Query<bool>("doa4_kokoro_kimonos");
      flags.christie_costume = rex::cvar::Query<bool>("doa4_christie_costume");
    }
    cat::Catalog local_cat = doa4::rpo::gate::BuildLocalCatalog(*retail_max, flags, rpo_applied_items_);
    std::vector<uint8_t> encoded = cat::Encode(local_cat);
    if (!local_cat.entries.empty() && encoded.empty()) {
      REXLOG_WARN("[doa4][RPO] local catalog encode failed ({} entries exceeded wire limit); publishing empty catalog",
                  local_cat.entries.size());
      local_cat.entries.clear();
    }
    cat::LocalIndex idx = cat::BuildLocalIndex(local_cat, facts);
    const size_t entry_count = local_cat.entries.size();
    const size_t encoded_bytes = encoded.size();
    doa4::rpo::live::SetLocalCatalogIndex(std::move(idx), std::move(encoded));
    REXLOG_INFO("[doa4][RPO] local catalog published: {} entries, {} bytes (opera_copies={}, kimonos_copies={})",
                entry_count, encoded_bytes, facts.helena_opera_copies, facts.kokoro_kimonos_copies);
  }

  void InstallLobbyCostumes(ColourSetup* colour, const doa4::colour_costumes::Status& colours,
                            const std::filesystem::path& game_root, doa4::costumes::GuardState guard) {
    namespace lib = doa4::library;
    namespace cc = doa4::colour_costumes;
    using doa4::costumes::kCharCount;
    // Real online Task 21 (rule (b)) + DOA ONLINE custom costumes: on this route too, a DOA4_RP=online process is
    // always a lobby process, so the facts are handed over here (merge review r1 I1). Read bounded record counts
    // BEFORE Apply moves any record block out of the image: RecordCountBounded matches guard.records for chars 0..23
    // and returns Bayman's (charId 24, last block in image) real retail count instead of 0.
    std::array<uint32_t, kCharCount> bounded_image_records{};
    for (uint32_t c = 0; c < kCharCount; ++c) {
      bounded_image_records[c] = doa4::costumes::RecordCountBounded(guest_, c);
    }
    std::vector<doa4::costumes::Applied> applied_records;
    rex::Runtime* rt = runtime();
    rex::memory::Memory* memory = rt->memory();
    const auto alloc = [memory](uint32_t size) { return memory->SystemHeapAlloc(size); };
    // What the lobby tells the other player (Hello.suits): 0.3.8's ImportChecksum of LoadImport's status. A lobby process
    // builds no swimsuit overlay, so no overlay failure clears it here.
    suits_checksum_ = doa4::suits::ImportChecksum(suits_status_);
    const bool vanilla = doa4::vanilla::Running();
    bool force = false;
    if (const char* v = doa4::np::TestSwitch("DOA4_LIBRARY_TEST_FORCE"); v && v[0] == '1') {
      force = true;
      REXLOG_WARN("[doa4][LIBRARY] test switch DOA4_LIBRARY_TEST_FORCE: every load request for a character with a held "
                  "library costume loads her first one (a lobby process)");
    }
    // Retail head parts per character (ruling C36), read once now, before Apply moves any record block. "Is a
    // placeholder" is judged on the RETAIL archives as on disk, never through an overlay (the swimsuit overlays fill
    // placeholder entries), at the file table's retail rows (no second table is installed yet).
    struct RetailArchive {
      std::shared_ptr<doa4::afs::FileSource> source;
      std::optional<doa4::afs::Toc> toc;
    };
    std::map<std::string, RetailArchive> retail;
    const auto is_placeholder = [&](uint32_t file) {
      const std::optional<doa4::costumes::FileLoc> loc = doa4::costumes::FileLocation(guest_, file);
      if (!loc) return false;
      auto it = retail.find(loc->archive);
      if (it == retail.end()) {
        RetailArchive a;
        a.source = doa4::afs::FileSource::Open(game_root / loc->archive);
        std::string why;
        if (a.source) a.toc = doa4::afs::ReadToc(*a.source, &why);
        it = retail.emplace(loc->archive, std::move(a)).first;
      }
      const RetailArchive& a = it->second;
      return a.source && a.toc && loc->entry < a.toc->count &&
             doa4::suits::ClassifySlot(*a.source, *a.toc, loc->entry) == doa4::suits::Slot::kEmpty;
    };
    std::array<std::vector<lib::HeadPair>, kCharCount> head_table;
    for (uint32_t c = 0; c < kCharCount; ++c) head_table[c] = lib::RetailHeads(guest_, c, is_placeholder);
    const std::function<std::vector<lib::HeadPair>(uint32_t)> heads = [&head_table](uint32_t c) {
      return c < kCharCount ? head_table[c] : std::vector<lib::HeadPair>{};
    };
    // Step 1.
    std::string fail_step, fail_why;  // the first step that stopped the library, and why
    const auto fail = [&](const std::string& step, const std::string& why) {
      if (fail_step.empty()) {
        fail_step = step;
        fail_why = why;
      }
    };
    // A list entry is a colour slot exactly when its source is empty (a library costume always names its source): every
    // per-entry decision below keys on this, never on a row index or a label (ruling C93).
    const auto is_slot = [](const lib::Costume& c) { return c.source.empty(); };
    const auto name_of = [](const lib::Costume& c) { return c.source.empty() ? c.label : c.source + "/" + c.label; };
    lib::Loaded loaded;
    lib::Layout layout;
    std::vector<lib::Entry> builtin;  // the colour slots given to Order (ruling C91)
    std::vector<lib::Checked> held;   // the sources AppendedEntries pairs by identity: the slots', then the library's
    if (vanilla) {
      REXLOG_INFO("[doa4][VANILLA] costume library: off (no rows, chrone.afs is not grown, no colour slot)");
    } else {
      loaded = lib::Load(UserData(), heads);
      for (const std::string& s : loaded.skipped) REXLOG_WARN("[doa4][LIBRARY] skipped {}", s);
      if (colours.usable && !colour->test_unequal) {
        builtin = cc::LibraryEntries(colours);
        held = cc::Held(colours);
      }
      held.insert(held.end(), loaded.costumes.begin(), loaded.costumes.end());
      layout = lib::Order(builtin, loaded.costumes, loaded.outfits);  // the doa2u outfits before the swimsuits (Q6.1)
      for (const std::string& s : layout.refused) REXLOG_WARN("[doa4][LIBRARY] refused {}", s);
    }
    const size_t listed = layout.list.size();
    size_t slots_listed = 0;
    for (const lib::Entry& e : layout.list) slots_listed += is_slot(e.costume) ? 1 : 0;
    const size_t library_listed_total = listed - slots_listed;
    REXLOG_INFO("[doa4][LIBRARY] {} costumes listed ({} colour slots, {} library; {} loaded, {} skipped, {} refused){}",
                listed, slots_listed, library_listed_total, loaded.costumes.size(), loaded.skipped.size(),
                layout.refused.size(), listed ? "" : "; tables and archives as retail");
    if (const std::string f2 = layout.Format2Line(loaded.outfits.size()); !f2.empty()) REXLOG_INFO("[doa4][LIBRARY] {}", f2);
    for (size_t k = 0; k < listed; ++k) {
      if (layout.list[k].outfit) {  // a format 2 outfit (DOA2U Task 6, ruling Q6.6)
        REXLOG_INFO("[doa4][LIBRARY] {}", layout.OutfitLine(k));
        continue;
      }
      const lib::Costume& c = layout.list[k].costume;
      REXLOG_INFO("[doa4][LIBRARY] k {}: {} charId {:#x} head {} files {}-{}", k, name_of(c), c.character,
                  c.head == lib::kOwnHead ? std::string("own") : std::to_string(c.head), layout.FileNumber(k, 0),
                  layout.FileNumber(k, 3));
    }
    // Step 2.
    constexpr uint8_t kChroneArchive = 3;  // the file table's archive byte for chrone.afs (costumes::FileLocation)
    std::shared_ptr<const doa4::afs::Overlay> grown;
    // The retail chrone.afs entries Build is given to replace: none, the library only appends (the "in place" line
    // counts this list).
    const std::vector<doa4::afs::Replacement> chrone_replaced;
    uint32_t chrone_count = 0, second_table = 0, second_rows = 0;
    size_t holding = 0;  // appended entries that hold bytes
    std::map<uint32_t, std::string> appended_labels;
    doa4::archive_grow::Grown moved;
    bool grew = false;
    if (listed) {
      std::string why;
      const std::shared_ptr<doa4::afs::FileSource> chrone = doa4::afs::FileSource::Open(game_root / "chrone.afs");
      const std::optional<doa4::afs::Toc> toc = chrone ? doa4::afs::ReadToc(*chrone, &why) : std::nullopt;
      std::vector<uint8_t> table_rows;
      if (!toc) {
        fail("the archive cannot be grown", "chrone.afs: " + (chrone ? why : std::string("cannot be opened in the game folder")));
      } else {
        chrone_count = toc->count;
        table_rows = layout.SecondTable(kChroneArchive, chrone_count);
        if (table_rows.empty()) {
          fail("the archive cannot be grown", layout.GrowRefusal(chrone_count));  // its count: NumberCount() (Task 4 N4)
        }
      }
      if (fail_step.empty()) {
        // The outfits' held sources are kept alive past this function by the overlay holding these entries.
        std::vector<doa4::afs::Appended> appended = layout.AppendedEntries(held, loaded.outfits);
        for (size_t i = 0; i < appended.size(); ++i) {
          if (appended[i].data) ++holding;
          appended_labels[chrone_count + uint32_t(i)] = layout.UseLabel(i);  // from layout.uses[i] (DOA2U Task 6)
        }
        grown = doa4::afs::Overlay::Build(chrone, chrone_replaced, std::move(appended), &why);
        if (!grown) fail("the archive cannot be grown", "chrone.afs: " + why);
      }
      if (fail_step.empty()) {
        // Ruling C13: a stray file number loads file 952 (file_rows::kSafeFile); it must be an empty slot as served,
        // through every replacement this process would install (a replacement of its entry, else the retail archive).
        // A lobby's only start-up replacements are the extras copies' chrtwo.afs entries (ruling C94: the colour slots
        // are appended chrone.afs entries now, never a replacement).
        std::string safe_why;
        bool safe = false;
        const std::optional<doa4::costumes::FileLoc> loc = doa4::costumes::FileLocation(guest_, doa4::file_rows::kSafeFile);
        std::shared_ptr<const doa4::afs::Source> replaced;  // the bytes a start-up replacement serves for it, if any
        bool is_replaced = false;
        if (!loc) {
          safe_why = "it has no place in the archives";
        } else {
          const auto check = [&](const std::string& archive, const std::vector<doa4::afs::Replacement>& list) {
            if (archive != loc->archive) return;
            for (const doa4::afs::Replacement& r : list) {
              if (r.entry == loc->entry) is_replaced = true, replaced = r.data;
            }
          };
          check("chrtwo.afs", extras_built_.chrtwo);
          if (is_replaced) {
            uint8_t b[16] = {};
            safe = replaced && replaced->size() == doa4::suits::kPlaceholderSize && replaced->Read(0, b, 16) &&
                   std::all_of(std::begin(b), std::end(b), [](uint8_t x) { return x == doa4::suits::kPlaceholderByte; });
            if (!safe) safe_why = "a start-up replacement serves other bytes for it";
          } else {
            safe = is_placeholder(doa4::file_rows::kSafeFile);  // the retail archive as on disk, as the heads read it
            if (!safe) safe_why = "the game folder's archive does not hold 16 bytes of 0x77 there";
          }
        }
        if (safe) {
          REXLOG_INFO("[doa4][LIBRARY] file {} ({} entry {}) as served: 16 bytes of 0x77, {}", doa4::file_rows::kSafeFile,
                      loc->archive, loc->entry, is_replaced ? "a start-up replacement" : "the game folder's archive");
        } else {
          fail("the archive cannot be grown", fmt::format("file {} is not an empty slot as served: {}",
                                                          doa4::file_rows::kSafeFile, safe_why));
        }
      }
      if (fail_step.empty()) {
        second_rows = uint32_t(table_rows.size() / 4);
        second_table = alloc(uint32_t(table_rows.size()));
        if (!second_table) {
          fail("the second file table", fmt::format("no guest memory for {} bytes", table_rows.size()));
        } else {
          for (size_t i = 0; i < table_rows.size(); ++i) guest_.Write(second_table + uint32_t(i), table_rows[i]);
        }
      }
      if (fail_step.empty()) {
        const std::string error = doa4::archive_grow::Grow(guest_, alloc, "chrone.afs", grown->entry_count(), &moved);
        if (error.empty()) {
          grew = true;
        } else {
          fail("the ptinfo move", error);
        }
      }
    }
    const bool library_ready = listed && fail_step.empty();
    // Step 3. Each attempt builds its overlays (none from the swimsuit import) and installs them together;
    // InstallOverlays checks every target before it replaces any, so a failed attempt left nothing behind.
    const doa4::suits::ImportStatus no_suits;
    std::map<std::string, std::shared_ptr<const doa4::afs::Overlay>> installed;
    size_t avt_replaced = 0;  // avt.afs entries the installed attempt replaced (design 5.4: none)
    const auto attempt = [&](bool with_copies, bool with_library, std::string* error) {
      std::map<std::string, std::vector<doa4::afs::Replacement>> entries;
      std::map<std::string, std::map<uint32_t, std::string>> labels;
      if (with_copies) {
        entries["chrtwo.afs"] = extras_built_.chrtwo;  // a lobby's only start-up replacements (ruling C94)
        for (const doa4::extras_copies::Costume& c : doa4::extras_copies::Costumes()) {
          for (const doa4::afs::Replacement& r : extras_built_.chrtwo) {
            if (r.entry == c.tpr_entry || r.entry == c.cat_entry) labels["chrtwo.afs"][r.entry] = c.label;
          }
        }
      }
      std::map<std::string, std::shared_ptr<const doa4::afs::Overlay>> overlays;
      if (!entries.empty()) {
        overlays = doa4::suits::BuildOverlays(no_suits, game_root, guest_, error, entries);
        if (overlays.empty()) return false;
      }
      if (with_library) {
        if (overlays.count("chrone.afs")) {
          *error = "chrone.afs has another start-up replacement";
          return false;
        }
        overlays.emplace("chrone.afs", grown);
        labels["chrone.afs"] = appended_labels;
      }
      *error = doa4::afs::InstallOverlays(*rt->file_system(), overlays, labels);
      if (!error->empty()) return false;
      installed = std::move(overlays);
      const auto avt = entries.find("avt.afs");
      avt_replaced = avt == entries.end() ? 0 : avt->second.size();
      return true;
    };
    bool library_installed = false;
    bool extras_installed = false;
    if (!extras_built_.chrtwo.empty()) {
      // Attempt X: the extras copies and the library (its colour slots in it).
      std::string x_error;
      if (attempt(true, library_ready, &x_error)) {
        extras_installed = true;
        colour->extras_installed = true;
        library_installed = library_ready;
        REXLOG_INFO("[doa4][EXTRAS] installed: {} copies ({} chrtwo.afs entries overlaid)", extras_built_.chrtwo.size() / 2,
                    extras_built_.chrtwo.size());
      } else {
        colour->extras_error = x_error;
        REXLOG_WARN("[doa4][EXTRAS] the attempt with the extras copies failed: {}; installing without them", x_error);
      }
    }
    if (!extras_installed && library_ready) {
      std::string error;
      const bool first_ok = attempt(false, true, &error);
      library_installed = first_ok;
      colour->error = error;
      if (!first_ok) {
        // The retry without the library (ruling C72) has nothing left to install: its colour slots go with it (C92).
        REXLOG_WARN("[doa4][LIBRARY] the overlays failed ({}); the costume library{} left out", error,
                    slots_listed ? " and its colour slots are" : " is");
        // Ruling C84 / C92: the joined install with at least one LIBRARY costume failed, as 0.3.8's lobby overlay failure
        // (kFailed, then ImportStatus::Fail): the lobby then told the other player no swimsuits. A failure with only colour
        // slots listed keeps it (0.3.8 kept its suits when only the colours dropped), and so does a library-only step
        // failing (C13, an empty SecondTable, the second table's block, Grow): the match path does not read the library.
        if (library_listed_total > 0) suits_checksum_.clear();
      }
    }
    // The colour outcome (ruling C92): installed with the library, dropped with it, or not given to it.
    colour->outcome = cc::LobbyOutcome(builtin.size(), slots_listed, library_installed);
    if (colour->outcome == cc::InstallOutcome::kInstalled) {
      REXLOG_INFO("[doa4][COLOURS] installed: {} colour slots in the costume library", slots_listed);
    } else if (colour->outcome == cc::InstallOutcome::kDropped) {
      REXLOG_WARN("[doa4][COLOURS] none installed: the costume library is not in place, and the {} colour slots were in it",
                  builtin.size());
    } else {
      REXLOG_INFO("[doa4][COLOURS] none installed ({})", vanilla                ? "vanilla mode"
                                                          : colour->test_unequal ? "the test switch DOA4_COLOURS_TEST_UNEQUAL"
                                                                                 : "not usable");
    }
    // Design 5.4: nothing replaces avt.afs entries in a lobby (the observable of ruling C94's census).
    REXLOG_INFO("[doa4][LIBRARY] avt.afs: {} entries replaced", avt_replaced);
    if (library_ready && !library_installed) fail("the overlays", colour->error.empty() ? colour->extras_error : colour->error);
    // Step 4: the second table, last; from here nothing fails for the library as a whole.
    if (library_installed) {
      doa4::file_rows::Install(doa4::file_rows::Second{second_table, second_rows});
      const doa4::file_rows::Second second = doa4::file_rows::Installed();
      REXLOG_INFO("[doa4][LIBRARY] in place: chrone.afs entries {} -> {} ({} appended, {} hold bytes); second table {} rows "
                  "at {:#010x} (files 1640-{}); ptinfo moved: table A row {} {:#010x} -> {:#010x}, table B row {} {:#010x} "
                  "-> {:#010x} ({} bytes each); {} retail entries replaced by the library",
                  chrone_count, grown->entry_count(), grown->entry_count() - chrone_count, holding, second.count,
                  second.table, 1640 + second.count - 1, moved.row_a, moved.old_a, moved.new_a, moved.row_b, moved.old_b,
                  moved.new_b, moved.bytes, chrone_replaced.size());
    }
    if (!fail_step.empty()) {
      REXLOG_WARN("[doa4][LIBRARY] not installed: {}: {}; this start runs without the costume library{}", fail_step,
                  fail_why, grew ? " (the moved ptinfo blocks stay, unused)" : "");
      suits_status_.Fail("the costume library is not installed this start (" + fail_step + ": " + fail_why + ")");
    }
    // The rows: one per list entry (Layout::TableRows: per character her colour slots, then her library costumes, D1),
    // only where this process has them on. cc::TableExtras is a match process's (ruling C93).
    const cc::TableRowsChoice rows = cc::ChooseTableRows(kind_, vanilla, colour->outcome, colour->test_unequal);
    if (vanilla) REXLOG_INFO("[doa4][VANILLA] tables: no suit rows, no colour rows (the overlays are installed as without it)");
    std::vector<doa4::costumes::Extra> extras;
    // Head-part splits (DOA2U Task 5, ruling Q5.7): Leon's split is written when a listed Leon outfit has a part, then every
    // library row is checked against the splits; a refused row is kept out of Apply and prints through its refusal line.
    std::map<std::string, std::string> split_refused;
    if (library_installed && rows.offline_suit_rows) {
      extras = layout.TableRows(heads);  // row k is list entry k
      split_refused = doa4::costumes::WriteSplitsAndCheck(guest_, layout.SplitRecords(extras));
    }
    // The DOA2U runtime's packages (DOA2U Task 6, ruling Q6.4; third-party code, see THIRD_PARTY_NOTICES.md): installed
    // once, here, on every path of a LOBBY process (a match process never comes here: an online session, a record run and
    // a replay install none, and every DOA2U hook there runs the generated body alone; except a DOA4_DOA2U_TEST_NP (test
    // builds only) or DOA4_RP=online record/replay process, which comes here and installs them), before any guest code runs. The
    // list holds the packages of the listed outfits the split check kept, under Apply's own gate (library in place, rows
    // on); otherwise it is empty and the log says "[doa4][DOA2U] no packages, native rendering active". A refused package
    // refuses every outfit that holds it, through the refused map (a split refusal keeps its own reason). Captures stay
    // off unless the file doa2u-capture.enabled is in the user data logs folder.
    const lib::Layout::PackageList packages =
        layout.Packages(UserData(), extras, split_refused, library_installed, rows.offline_suit_rows);
    const doa4::doa2u::InstallResult doa2u_result = doa4::doa2u::InstallAtStartUp(UserData() / "logs", packages.files);
    for (const auto& [name, reason] : doa2u_result.refused) REXLOG_WARN("[doa4][DOA2U] refused {}: {}", name, reason);
    REXLOG_INFO("[doa4][DOA2U] {}", lib::PackageCountLine(doa2u_result));
    for (const auto& [key, why] : lib::PackageRefusals(packages, doa2u_result)) split_refused.emplace(key, why);
    const auto slot_row = [&](size_t k) { return k < layout.list.size() && is_slot(layout.list[k].costume); };
    std::array<uint32_t, kCharCount> max_before{}, slots_per{}, library_listed{}, slots_in{}, library_in{};
    for (uint32_t c = 0; c < kCharCount; ++c) max_before[c] = guest_.Read(doa4::costumes::kMaxTable + c);
    for (size_t k = 0; k < extras.size(); ++k) ++(slot_row(k) ? slots_per : library_listed)[extras[k].character];
    bool any_applied = false;
    std::array<uint8_t, kCharCount> force_models;
    force_models.fill(255);
    doa4::doa2u_select::ClearOutfits();  // DOA2U Task 7: filled below from this call's Apply only
    if (!extras.empty()) {
      const doa4::costumes::ApplyResult applied = doa4::costumes::ApplyExcept(
          guest_, alloc, extras, split_refused, doa4::costumes::kMaxCostumesLimit, /*bounded_records=*/true,
          layout.YieldingKeys());
      for (const std::string& e : applied.errors) REXLOG_ERROR("[doa4][LIBRARY] {}", e);
      // Every refused row by name: a colour slot with 0.3.8's own line, a library costume with its source and label.
      for (size_t k = 0; k < extras.size(); ++k) {
        const auto refused = applied.refused.find(doa4::costumes::KeyOf(extras[k]));  // by source/label (ruling Q4.8)
        if (refused == applied.refused.end()) continue;
        if (slot_row(k)) {
          REXLOG_ERROR("[doa4][COLOURS] {} refused: {}", extras[k].label, refused->second);
        } else {
          const lib::Costume& c = layout.list[k].costume;
          REXLOG_ERROR("[doa4][LIBRARY] {}/{} refused: {}", c.source, c.label, refused->second);
        }
      }
      // Each Applied back to its row (cc::AppliedRows), so its line and counts follow its list entry.
      const std::vector<size_t> applied_rows = cc::AppliedRows(extras, applied.applied);
      // The select screen's outfit sizes (DOA2U Task 7, ruling Q7.1): the accepted format 2 outfits of U > 1 or R > 1,
      // keyed by their first model (doa4_doa2u_select.h). Compiled first by Task 7's build; no host test runs this line.
      for (const auto& [character, dims] : doa4::doa2u_select::DimsFromApply(applied.applied, applied_rows, layout.list))
        doa4::doa2u_select::SetOutfits(character, dims);
      for (size_t j = 0; j < applied.applied.size(); ++j) {
        const doa4::costumes::Applied& a = applied.applied[j];
        if (slot_row(applied_rows[j])) {
          if (!a.replaced) ++slots_in[a.character];
          REXLOG_INFO("[doa4][COLOURS] {}: charId {:#x} costume #{} = model {}{}", a.label, a.character, a.costume, a.model,
                      a.replaced ? " (takes over that costume's list entry)" : "");
        } else {
          ++library_in[a.character];
          // Her first library one (D8): a doa2u outfit when she has one (listed first, ruling Q6.1).
          if (force_models[a.character] == 255) force_models[a.character] = uint8_t(a.model);
          REXLOG_INFO("[doa4][LIBRARY] {}: charId {:#x} costume #{} = model {}", a.label, a.character, a.costume, a.model);
        }
      }
      // The swimsuit status for the Extras tab: the import's suits that went in (as library costumes, same labels).
      std::vector<doa4::suits::LoadedSuit> kept;
      for (const doa4::suits::LoadedSuit& l : suits_status_.suits) {
        bool in = false;
        for (const auto& a : applied.applied) in = in || a.label == l.suit.Label();
        if (in) {
          kept.push_back(l);
        } else {
          const std::string* refused = doa4::costumes::RefusedLabel(applied, extras, l.suit.Label());
          suits_status_.skipped.push_back(l.suit.Label() + ": " +
                                          (refused ? *refused : std::string("not in the tables as a library costume")));
        }
      }
      suits_status_.suits = std::move(kept);
      if (rows.colour_rows) {  // Alpha's colour rows per model, as InstallSuitsAndColours
        const doa4::alpha_colours::RowMap alpha = doa4::alpha_colours::RowsByModel(applied.applied);
        doa4::alpha_colours::Install(alpha.by_model, alpha.names);
        std::string named;
        for (uint32_t model = 0; model < alpha.by_model.size(); ++model) {
          if (alpha.by_model[model]) named += (named.empty() ? "" : ", ") + alpha.names[model] + " = model " + std::to_string(model);
        }
        REXLOG_INFO("[doa4][COLOURS] Alpha-152's colour rows installed: {}", named.empty() ? std::string("none") : named);
      }
      auto carried_variants = doa4::costumes::AppendedVariants(applied.applied);  // (first model, variant count) per costume
      for (const auto& [character, list] : doa4::costumes::AppendedModels(applied.applied)) {
        const std::string error = patcher_.CarrySuits(guest_, alloc, character, list, carried_variants[character]);
        if (!error.empty()) REXLOG_ERROR("[doa4][LIBRARY] {}", error);
      }
      const doa4::costumes::SuitCounts suit_counts = doa4::costumes::CountSuits(applied.applied);
      doa4::suits::InstallSuitCounts(suit_counts);
      doa4::unlocks::SetSuitCostumes(suit_counts);
      guard = applied.guard;
      any_applied = !applied.applied.empty();
      applied_records = applied.applied;  // Task 21
      rpo_applied_items_.clear();
      rpo_applied_items_.reserve(applied.applied.size());
      for (size_t j = 0; j < applied.applied.size() && j < applied_rows.size(); ++j) {
        const size_t k = applied_rows[j];
        if (k >= layout.list.size()) continue;
        const doa4::costumes::Applied& a = applied.applied[j];
        const lib::Entry& e = layout.list[k];
        doa4::rpo::gate::LocalAppliedItem item;
        item.character = a.character;
        item.costume = a.costume;
        item.model = a.model;
        item.replaced = a.replaced;
        if (e.outfit) {
          item.underwear = uint8_t(e.outfit->underwear);
          item.rows = uint8_t(e.outfit->parts.size());
          item.identity = e.outfit->identity;
        } else {
          item.underwear = 1;
          item.rows = 1;
          item.identity = e.costume.identity;
        }
        rpo_applied_items_.push_back(item);
      }
      // Ruling C15: every library costume in the tables is counted in the suit counts (g_suit_costumes gets the same
      // array), read back from the installed counts. Ruling C77: per character the retail maximum, the colour slots and
      // library costumes listed, each one's count in the tables (a slot taking over a list entry adds none) and the new
      // maximum (the select screen's count line may never fire in an attract run).
      const doa4::costumes::SuitCounts counted = doa4::suits::InstalledSuitCounts();
      size_t library_total = 0;
      std::string short_of;
      for (uint32_t c = 0; c < kCharCount; ++c) {
        library_total += library_in[c];
        if (counted[c] != slots_in[c] + library_in[c]) {
          short_of += fmt::format(" charId {:#x} counts {} for {} colour + {} library", c, counted[c], slots_in[c], library_in[c]);
        }
        if (slots_per[c] || library_listed[c]) {
          REXLOG_INFO("[doa4][LIBRARY] charId {:#x}: max before {} (retail, with the Extras boxes), colour slots listed {}, "
                      "library costumes listed {}, in the tables {} colour + {} library, new max {}", c,
                      max_before[c], slots_per[c], library_listed[c], slots_in[c], library_in[c],
                      guest_.Read(doa4::costumes::kMaxTable + c));
        }
      }
      if (short_of.empty()) {
        REXLOG_INFO("[doa4][LIBRARY] suit counts: all {} library costumes in the tables are counted", library_total);
      } else {
        REXLOG_ERROR("[doa4][LIBRARY] suit counts: a library costume is not counted:{}", short_of);
      }
    }
    if (force && library_installed) {
      doa4::suits::InstallLibraryForce(force_models);
      std::string named;
      for (uint32_t c = 0; c < kCharCount; ++c) {
        if (force_models[c] != 255) named += fmt::format("{}charId {:#x} model {}", named.empty() ? "" : ", ", c, force_models[c]);
      }
      REXLOG_WARN("[doa4][LIBRARY] test: load requests forced to: {}", named.empty() ? std::string("none") : named);
    } else if (force) {
      REXLOG_WARN("[doa4][LIBRARY] test: nothing forced (no library in place)");
    }
    PublishRpoLoadFacts(bounded_image_records, std::move(applied_records));  // Task 21: rule (b)'s facts, before any guest code
    // Task 5: capture startup facts and publish this PC's costume catalog + remote DOA2U dims provider before OnlineStart.
    rpo_extras_installed_ = extras_installed;
    for (size_t c = 0; c < doa4::rpo::catalog::kCharCount; ++c) rpo_image_records_[c] = bounded_image_records[c];
    PublishRpoLocalCatalog();
    if (doa4::rp::Get().mode == doa4::rp::Mode::kOnline) doa4::suits::InstallRpoRemoteDimsProvider(guest_);
    // The final guard state: Apply's counts (else the image's), and every model whose body files are empty slots in the
    // archives as the game reads them (the installed overlays, the second table's rows).
    const std::string guard_note = doa4::suits::MarkEmptySlots(&guard, guest_, game_root, installed);
    if (!guard_note.empty()) REXLOG_WARN("[doa4][SUITS] load-request guard: {}", guard_note);
    doa4::suits::InstallGuards(guard);
    REXLOG_INFO("[doa4][SUITS] load-request guard: {} costume records point at empty slots",
                doa4::suits::InstalledEmptySlots());
    if (any_applied || doa4::rp::Get().mode == doa4::rp::Mode::kOnline) {
      SetUpLabels(memory, game_root, true);  // a lobby (or DOA ONLINE room peer): + the digit cells & 15-row window (ruling C100)
    }
    LogSafeFileAsServed();  // after the last overlay install of a lobby start (SetUpLabels' spr.afs)
    REXLOG_INFO("[doa4][SUITS] {}{}", suits_status_.Summary(),
                suits_status_.fingerprint.empty() ? std::string() : " (manifest " + suits_status_.fingerprint + ")");
    for (const std::string& s : suits_status_.skipped) REXLOG_WARN("[doa4][SUITS] skipped {}", s);
  }

  // Ruling C83's observing line: file 952 (file_rows::kSafeFile) read through the installed VFS on d:
  // (\Device\Cdrom0), its TOC entry and its bytes, as the game would read them. Evidence only: nothing depends on it.
  void LogSafeFileAsServed() {
    using rex::X_STATUS;  // the X_STATUS_* codes are macros that cast to the unqualified name (as doa4_afs_vfs.cpp)
    const char* verdict = "no";
    uint64_t bytes = 0;
    const std::optional<doa4::costumes::FileLoc> loc = doa4::costumes::FileLocation(guest_, doa4::file_rows::kSafeFile);
    rex::filesystem::Entry* entry =
        loc ? runtime()->file_system()->ResolvePath(std::string("\\Device\\Cdrom0\\") + loc->archive) : nullptr;
    rex::filesystem::File* file = nullptr;
    if (entry && entry->Open(rex::filesystem::FileAccess::kGenericRead, &file) == X_STATUS_SUCCESS && file) {
      const auto read = [file](uint64_t at, std::span<uint8_t> out) {
        size_t n = 0;
        return file->ReadSync(out, size_t(at), &n) == X_STATUS_SUCCESS && n == out.size();
      };
      std::vector<uint8_t> toc(8 + 8 * (size_t(loc->entry) + 1));
      if (read(0, toc)) {
        const auto le32 = [&toc](size_t i) {
          return uint32_t(toc[i]) | uint32_t(toc[i + 1]) << 8 | uint32_t(toc[i + 2]) << 16 | uint32_t(toc[i + 3]) << 24;
        };
        if (loc->entry < le32(4)) {
          const uint32_t offset = le32(8 + 8 * size_t(loc->entry)), size = le32(12 + 8 * size_t(loc->entry));
          bytes = size;
          uint8_t b[16] = {};
          if (size == doa4::suits::kPlaceholderSize && read(offset, b) &&
              std::all_of(std::begin(b), std::end(b), [](uint8_t x) { return x == doa4::suits::kPlaceholderByte; })) {
            verdict = "yes";
          }
        }
      }
      file->Destroy();
    }
    REXLOG_INFO("[doa4][LIBRARY] file {} as served: 16 x 0x77 {} ({} bytes)", doa4::file_rows::kSafeFile, verdict, bytes);
  }

  // Costume-select labels past COS. 10 (doa4_suits_labels.h; SetUpSuits calls it only when a suit
  // was added to the tables). The labels COS. 11-17 are composed from the game folder's own
  // spChrN.xpr and spChrW.xpr and served through spr.afs on both devices, on top of the title word's
  // spr.afs when that is in place (one archive, one entry per device: the second overlay must carry
  // the first). An extended sheet-6 sprite table is installed for good (records 0-196 the original,
  // 197-203 the labels, or a blank cell if the art failed), and the costume list's ids 133-139 are
  // steered to 197-203 by the hooks. Without the extended table nothing is steered and the game draws
  // what it always did.
  // `lobby` (costume limit plan Task 12, ruling C100): a lobby process also gets the blank "COS." button and
  // the digit cells 0-9 composed into the same two files (each part independently) and records 204-253 in
  // a 254-record table (Task 14 fix 1: 215-253 the row parts). A match process (`lobby` false) composes, installs and logs exactly what it did
  // before (ruling C1: BuildLabelArt / ExtendTableFor / DescribeInstalled give the BASE bytes and text there).
  void SetUpLabels(rex::memory::Memory* memory, const std::filesystem::path& game_root, bool lobby) {
    doa4::labels::LabelArt art = doa4::labels::BuildLabelArt(game_root, lobby, title_spr_);
    if (art.overlay) {
      const std::string parts = doa4::labels::OverlayParts(art);
      const std::string installed = doa4::afs::InstallOverlays(
          *runtime()->file_system(), {{doa4::labels::kSprArchive, art.overlay}},
          {{doa4::labels::kSprArchive,
            {{doa4::labels::kSprChrN, "spChrN.xpr " + parts}, {doa4::labels::kSprChrW, "spChrW.xpr " + parts}}}});
      if (!installed.empty()) doa4::labels::NotInstalled(&art, installed);
    }
    if (art.labels_error.empty()) {
      REXLOG_INFO("[doa4][SUITS] costume labels: COS. 11-17 composed into spr.afs entries 8 (spChrN.xpr) and 9 "
                  "(spChrW.xpr){}",
                  title_spr_ ? ", over the title word's spr.afs" : "");
    } else {
      REXLOG_WARN("[doa4][SUITS] costume labels: COS. 11-17 not composed ({}); costumes past COS. 10 show a "
                  "blank label",
                  art.labels_error);
    }
    if (lobby) {
      if (art.digits_error.empty() && art.ink) {
        REXLOG_INFO("[doa4][SUITS] costume labels: digit cells composed into spr.afs entries 8 (spChrN.xpr) and 9 "
                    "(spChrW.xpr): the blank COS. button and the digits 0-9 (ink columns {})",
                    doa4::labels::DescribeInk(*art.ink));
      } else {
        REXLOG_WARN("[doa4][SUITS] costume labels: digit cells not composed ({}); records 204-253 show the blank cell",
                    art.digits_error);
      }
    }
    // Task 13 (ruling C112): a lobby draws the costume list as a 15-row window from here on, whatever happens to the
    // table below; the digit ink only when the digit cells composed and were installed (NotInstalled drops it).
    const doa4::labels::DigitInk* ink = lobby && art.digits_error.empty() && art.ink ? &*art.ink : nullptr;
    if (lobby) doa4::suits::InstallSelectWindow(ink);
    const doa4::labels::Extended extended = doa4::labels::ExtendTableFor(
        guest_, [memory](uint32_t size) { return memory->SystemHeapAlloc(size); }, lobby, art);
    if (extended.table == 0) {
      REXLOG_WARN("[doa4][SUITS] costume labels: {}; costumes past COS. 10 keep the game's own sprites",
                  extended.note);
      if (lobby) {
        REXLOG_INFO("[doa4][SUITS] costume list: {}",
                    doa4::select_window::ModeText(doa4::suits::WindowMode(guest_.ReadBe32(doa4::labels::kSheetPointer))));
      }
      return;
    }
    doa4::suits::InstallLabelTable(extended.table, extended.records);
    if (lobby) {  // read back from the installed state and the pointer word, as the drawer reads them
      REXLOG_INFO("[doa4][SUITS] costume list: {}",
                  doa4::select_window::ModeText(doa4::suits::WindowMode(guest_.ReadBe32(doa4::labels::kSheetPointer))));
    }
    if (doa4::np::Online()) {  // the block is on the heap, where the sweep does not look: the two peers' logs can be compared (np_pair)
      std::vector<uint8_t> records(size_t(extended.records) * doa4::labels::kRecordSize);
      for (uint32_t i = 0; i < records.size(); ++i) records[i] = guest_.read(extended.table + i);
      REXLOG_INFO("[doa4][SUITS] session: label table digest {} ({} bytes)", doa4::gamefiles::Sha1Hex(records.data(), records.size()),
                  records.size());
    }
    // Read back from guest memory and the installed hook state (not from the locals), so a table or
    // a hook that was never installed shows.
    REXLOG_INFO("[doa4][SUITS] costume labels: {}; ids 133-139 of the costume list {}",
                doa4::labels::DescribeInstalled(guest_, extended.original, lobby, ink),
                doa4::suits::InstalledLabelTable() == guest_.ReadBe32(doa4::labels::kSheetPointer)
                    ? "are steered to 197-203"
                    : "are NOT steered (the hooks have no table)");
  }

  // Real online Task 21 (R252): kCharCount bytes from costume_lists::kMax, as the image holds them (OnPostLoadXexImage
  // calls this under DOA4_RP=online only, before SetUpExtras), handed to the gate. Without guest memory nothing is
  // captured, and rpo_live's AtPostSetup then makes an offline start (R256). With the maxima the image's own select cells
  // (23 of 40 bytes), the stand-in record and the profile index table (unlock parity plan Task 2): without them there is
  // no maximum either, so a room never runs with half of the fixed set.
  void CaptureRetailCostumeMax() {
    rex::Runtime* rt = runtime();
    rex::memory::Memory* memory = rt ? rt->memory() : nullptr;
    std::optional<doa4::rpo::gate::RetailMax> max;
    std::optional<doa4::rpo::gate::RetailSelect> select;
    if (memory) {
      namespace gate = doa4::rpo::gate;
      const uint8_t* kmax = memory->TranslateVirtual<uint8_t*>(doa4::costume_lists::kMax);
      if (kmax) max = gate::CaptureRetailMax(std::span<const uint8_t>(kmax, doa4::costumes::kCharCount));
      for (size_t c = 0; c < doa4::rpo::catalog::kCharCount; ++c) {
        rpo_retail_models_[c].fill(255u);
        const uint32_t* list_ptr_addr =
            memory->TranslateVirtual<uint32_t*>(doa4::costumes::kListTable + 4u * uint32_t(c));
        const uint32_t list_ptr = list_ptr_addr ? rex::memory::load_and_swap<uint32_t>(list_ptr_addr) : 0;
        const uint8_t* list_bytes = list_ptr ? memory->TranslateVirtual<uint8_t*>(list_ptr) : nullptr;
        rpo_retail_first_model_[c] = list_bytes ? list_bytes[0] : 0;
        const uint32_t* var_ptr_addr =
            memory->TranslateVirtual<uint32_t*>(doa4::costumes::kVarTable + 4u * uint32_t(c));
        const uint32_t var_ptr = var_ptr_addr ? rex::memory::load_and_swap<uint32_t>(var_ptr_addr) : 0;
        const uint8_t* var_bytes = var_ptr ? memory->TranslateVirtual<uint8_t*>(var_ptr) : nullptr;
        const uint32_t rmax = (max && c < max->count) ? max->by_character[c] : 0u;
        if (list_bytes && var_bytes && rmax > 0u) {
          uint32_t list_idx = 0;
          const uint32_t limit = std::min<uint32_t>(rmax, uint32_t(doa4::rpo::catalog::kMaxRetailCostumes));
          for (uint32_t k = 0; k < limit; ++k) {
            rpo_retail_models_[c][k] = list_bytes[list_idx];
            const uint32_t v = var_bytes[k];
            if (v == 0u || list_idx + v > 255u) break;
            list_idx += v;
          }
        }
      }
      constexpr uint32_t kSelectCells = 0x82F5EF30;  // the Versus select table (24 cells; the last is filled at boot)
      constexpr size_t kImageCells = gate::kGridCells - 1;
      const uint8_t* cells = memory->TranslateVirtual<uint8_t*>(kSelectCells);
      const uint8_t* stand_in = memory->TranslateVirtual<uint8_t*>(doa4::tweaks::kSelectStandIn);
      const uint8_t* chars = memory->TranslateVirtual<uint8_t*>(doa4::unlocks::kProfileIndexToChar);
      if (cells && stand_in && chars) {
        select = gate::CaptureRetailSelect(std::span<const uint8_t>(cells, kImageCells * gate::kCellBytes),
                                           std::span<const uint8_t>(stand_in, gate::kCellBytes),
                                           std::span<const uint8_t>(chars, gate::kProfileChars));
      }
    }
    if (!select) max.reset();
    doa4::rpo::gate::SetRetailSelect(select);
    doa4::rpo::gate::SetRetailMax(max);
    if (max) {
      REXLOG_INFO("[doa4][RPO] retail max captured: {} characters", max->count);
    } else {
      REXLOG_WARN("[doa4][RPO] retail max could not be read (no guest memory): DOA ONLINE will start offline");
    }
  }

  void SetUpExtras() {
    // Vanilla mode (doa4_vanilla.h): latched once, first, before the early return below (a lobby with no guest memory still
    // latches) and before any covered reader runs. A match process latches off whatever is saved.
    doa4::vanilla::Latch(doa4::vanilla::LatchValue(kind_, rex::cvar::Query<bool>("doa4_vanilla_only")));
    rex::Runtime* rt = runtime();
    rex::memory::Memory* memory = rt ? rt->memory() : nullptr;
    if (!memory) {
      REXLOG_WARN("[doa4][EXTRAS] no guest memory; Extras tab disabled");
      return;
    }
    guest_.read = [memory](uint32_t address) {
      return *memory->TranslateVirtual<uint8_t*>(address);
    };
    guest_.write = [memory](uint32_t address, uint8_t value) {
      *memory->TranslateVirtual<uint8_t*>(address) = value;
    };
    guest_.write_be32 = [memory](uint32_t address, uint32_t value) {
#if defined(_WIN32)
      *memory->TranslateVirtual<uint32_t*>(address) = _byteswap_ulong(value);
#else
      *memory->TranslateVirtual<uint32_t*>(address) = std::byteswap(value);
#endif
    };
    protect_ = [memory](uint32_t address, uint32_t size, bool writable) {
      rex::memory::BaseHeap* heap = memory->LookupHeap(address);
      const uint32_t access =
          writable ? (rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite)
                   : rex::memory::kMemoryProtectRead;
      return heap && heap->Protect(address, size, access);
    };
    patcher_.CaptureOriginals(guest_, [memory](uint32_t size) { return memory->SystemHeapAlloc(size); });
    {  // The move-record lookup guard's empty record (doa4_move_guard.h, issue #9).
      const uint32_t block = memory->SystemHeapAlloc(doa4::move_guard::kEmptyBlockSize);
      if (block) doa4::move_guard::FillEmptyRecord(block, [this](uint32_t a, uint8_t v) { guest_.Write(a, v); });
      doa4::move_guard::Install(block);
    }
    {  // Alpha-152's teleport light block (doa4_teleport_light.h, plan D2 / ruling TC19): in every process, never
       // conditional on colour rows, the lowest free vE range bottom-up (0xE0FFF000 = physical 0x01000000 expected, just
       // above the SDK's GPU writeback); the game allocates top-down there. A failed reservation installs nothing.
      namespace tl = doa4::teleport_light;
      rex::memory::BaseHeap* heap = memory->LookupHeapByType(true, 4096);
      uint32_t address = 0;
      const bool ok = heap && heap->AllocRange(0xE0000000u, 0xFFCFFFFFu, tl::kBlockBytes, 4096,
                                               rex::memory::kMemoryAllocationReserve |
                                                   rex::memory::kMemoryAllocationCommit,
                                               rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite,
                                               false, &address);
      if (ok && address) {
        const uint32_t physical = memory->GetPhysicalAddress(address);
        tl::InstallBlock(address, physical);
        REXLOG_INFO("[doa4][COLOURS] teleport light: block {:#010x} physical {:#010x} size {:#x} ({} sets)", address,
                    physical, tl::kBlockBytes, tl::kMaxLightSets);
      } else {
        REXLOG_WARN("[doa4][COLOURS] teleport light: Part C off: the block of {:#x} bytes could not be reserved in vE "
                    "({}); the teleport light stays the game's",
                    tl::kBlockBytes, heap ? "no free range" : "no vE heap");
      }
    }
    guest_ready_ = true;
    const auto& tweaks = doa4::tweaks::AllTweaks();
    // Vanilla mode leaves out the colour and swimsuit rows only: the saved tweak boxes apply at load as with it off.
    if (doa4::vanilla::Running()) REXLOG_INFO("[doa4][VANILLA] on: colour and swimsuit rows left out; tweaks and Age follow their own boxes");
    for (size_t i = 0; i < tweaks.size(); ++i) {
      if (!rex::cvar::Query<bool>(tweaks[i].cvar)) continue;
      std::string error = patcher_.Apply(guest_, i, true, protect_);
      const bool in_memory = patcher_.IsOn(guest_, i);
      if (error.empty() && in_memory) {
        REXLOG_INFO("[doa4][EXTRAS] {} applied at load", tweaks[i].cvar);
      } else {
        REXLOG_ERROR("[doa4][EXTRAS] {} at load: {} (bytes in memory: {})", tweaks[i].cvar,
                     error.empty() ? "no error" : error, in_memory);
      }
    }
    // The load is over: the at-load-only tweak (Alpha-152) is refused from here on, in both directions, so nothing of it is
    // patched while the game runs. Her select model follows the bytes in memory, not the cvar (which the menu may change).
    patcher_.EndLoad();
    const bool running_alpha152 = patcher_.IsOn(guest_, doa4::tweaks::kAlpha152);
    doa4::alpha_select::Enable(running_alpha152);  // before any guest code: the boot copy's hook reads it
    running_alpha152_.store(running_alpha152 ? 1 : 0, std::memory_order_release);
    if (running_alpha152) {
      // Unlock parity plan Task 2 (real online): the 24th select cell's switch is hers; in a DOA ONLINE room it reads 0,
      // as on a PC without her, and 1 again outside (doa4_suits_hooks.cpp SyncSelectSwitch). Never installed without her.
      // It runs on guest threads: its own lock, and copies of what it calls (never `this`). One failed unprotect switches
      // it off (a hook that runs every frame calls it).
      doa4::suits::InstallSelectSwitchWriter([read = guest_.read, write = guest_.write,
                                              protect = protect_](uint8_t value) {
        static std::mutex mutex;
        static bool off = false, warned_open = false;  // under the mutex
        constexpr uint32_t kSwitch = doa4::suits::kSelectSwitch;
        std::lock_guard<std::mutex> lock(mutex);
        if (off) return false;
        if (read(kSwitch) == value) return true;
        if (!protect(kSwitch, 1, true)) {
          off = true;
          REXLOG_WARN("[doa4][RPO] select switch {:#010x} could not be made writable; it stays {} thread={}", kSwitch,
                      read(kSwitch), rex::thread::current_thread_system_id());
          return false;
        }
        write(kSwitch, value);
        if (!protect(kSwitch, 1, false) && !warned_open) {
          warned_open = true;
          REXLOG_WARN("[doa4][RPO] select switch {:#010x} = {}, but it could not be made read-only again thread={}", kSwitch,
                      value, rex::thread::current_thread_system_id());
        }
        return true;
      });
    }
    StartExtrasTestWatcher();
  }

  // <user_data_root>/<XUID>/544307D1/00000001/ups.dat, or empty before the
  // kernel has a profile.
  std::filesystem::path SaveFolder() const {
    auto* ks = rex::system::kernel_state();
    const uint64_t xuid = ks && ks->user_profile() ? ks->user_profile()->xuid() : 0;
    return doa4::SaveDir(UserData(), xuid);
  }

  // <user_data_root>/doa4_save_backups: outside the folder the game lists its
  // saves from (it would see a backup as a second save package).
  std::filesystem::path BackupFolder() const {
    return UserData().empty() ? std::filesystem::path()
                                    : UserData() / "doa4_save_backups";
  }

  std::string DumpProfile(uint32_t profile) const {
    std::string out;
    for (uint32_t offset = doa4::unlocks::kFirstStoryClear; offset < 0x404C; ++offset) {
      out += fmt::format("{:02x}", guest_.Read(profile + offset));
    }
    return out;
  }

  // DOA4_EXTRAS_TEST=<anything>: log every change of the profile pointer, slot
  // and FindProfile's answer. =everything: also unlock everything once, with
  // the backup, the first time a profile is found, and log the bytes before and
  // after and when the game rewrites ups.dat. For runtime checks only.
  void StartExtrasTestWatcher() {
    const char* env = std::getenv("DOA4_EXTRAS_TEST");
    if (!env || !env[0]) return;
    const bool unlock_everything = std::string_view(env) == "everything";
    REXLOG_INFO("[doa4][EXTRAS] test watcher on (DOA4_EXTRAS_TEST={})", env);
    extras_thread_ = std::thread([this, unlock_everything] {
      using namespace std::chrono_literals;
      std::string last;
      bool unlocked = false;
      bool saved_logged = false;
      doa4::ExtrasState state;  // its own: extras_ belongs to the UI thread
      while (!extras_stop_.load(std::memory_order_acquire)) {
        const uint32_t pointer = guest_.ReadBe32(doa4::unlocks::kProfilePointer);
        const uint32_t slot = guest_.ReadBe32(doa4::unlocks::kProfileSlot);
        const std::optional<uint32_t> profile = doa4::unlocks::FindProfile(guest_);
        std::string now = fmt::format("profile pointer {:#010x} slot {} -> {}", pointer, slot,
                                      profile ? fmt::format("{:#010x}", *profile) : "none");
        if (now != last) {
          REXLOG_INFO("[doa4][EXTRAS] {}", now);
          last = std::move(now);
        }
        if (unlock_everything && !unlocked && profile) {
          unlocked = true;
          REXLOG_INFO("[doa4][EXTRAS] before {}", DumpProfile(*profile));
          std::string error;
          if (doa4::UnlockWithBackup(guest_, *profile, doa4::unlocks::Unlock::kEverything,
                                     SaveFolder(), BackupFolder(), doa4::BackupStamp(),
                                     &state, &error)) {
            REXLOG_INFO("[doa4][EXTRAS] test unlock: {} backup: {}", state.last_change,
                        state.backup.empty() ? state.backup_note : doa4::Utf8(state.backup));
            REXLOG_INFO("[doa4][EXTRAS] after  {}", DumpProfile(*profile));
          } else {
            REXLOG_ERROR("[doa4][EXTRAS] test unlock: {}", error);
          }
        }
        if (unlocked && !saved_logged) {
          doa4::PollSaved(guest_, SaveFolder(), &state);
          if (state.saved) {
            saved_logged = true;
            REXLOG_INFO("[doa4][EXTRAS] the game rewrote ups.dat");
          }
        }
        for (int i = 0; i < 10 && !extras_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(100ms);
        }
      }
    });
  }

  // DOA4 accesses its data via paths like d:\chrone.afs, D:\Sound\... and
  // d:\dic\... where the disc root *is* the game data directory (NOT a
  // parent containing a DOA4\ subdir). Mount our game_data_root directly at
  // \Device\Cdrom0 and point d: there.
  void MountDiscRoot() {
    auto* rt = runtime();
    if (!rt || !rt->file_system()) return;
    std::filesystem::path game_root = std::filesystem::absolute(rt->game_data_root());
    if (game_root.empty()) {
      REXLOG_WARN("[doa4][DISC] game_data_root empty; leaving d: as-is");
      return;
    }
    const char* disc_mount = "\\Device\\Cdrom0";
    auto disc = std::make_unique<rex::filesystem::HostPathDevice>(disc_mount, game_root, true);
    if (!disc->Initialize() || !rt->file_system()->RegisterDevice(std::move(disc))) {
      REXLOG_WARN("[doa4][DISC] failed to mount {} at {}", doa4::Utf8(game_root), disc_mount);
      return;
    }
    rt->file_system()->UnregisterSymbolicLink("d:");
    rt->file_system()->RegisterSymbolicLink("d:", disc_mount);
    REXLOG_INFO("[doa4][DISC] mounted {} at {}; d: -> {} (d:\\foo == game:\\foo)",
                doa4::Utf8(game_root), disc_mount, disc_mount);
  }

  // DOA4 opens cache:\chrone.afs, cmn.afs, mot.afs, etc. and treats failure
  // as fatal (KeBugCheck(14)). On Xbox 360 these are pre-staged from the
  // game disc into the HDD cache partition; for us the original files live
  // in the game data directory, so just symlink cache: to the same place.
  void MountCacheDevice() {
    auto* rt = runtime();
    if (!rt || !rt->file_system()) return;
    rt->file_system()->RegisterSymbolicLink("cache:", "\\Device\\Harddisk0\\Partition1");
    REXLOG_INFO("[doa4][CACHE] symlinked cache: -> \\Device\\Harddisk0\\Partition1 (game data)");
  }

  static std::string ReadGuestString(uint32_t addr, size_t max_len = 128) {
    if (addr == 0) return "<null>";
    auto* ks = rex::system::kernel_state();
    if (!ks || !ks->memory()) return "<no-base>";
    auto* base = ks->memory()->virtual_membase();
    if (!base) return "<no-base>";
    std::string out;
    out.reserve(max_len);
    for (size_t i = 0; i < max_len; ++i) {
      uint8_t c = base[addr + i];
      if (c == 0) break;
      if (c < 0x20 || c > 0x7e) {
        out.push_back('?');
      } else {
        out.push_back(static_cast<char>(c));
      }
    }
    return out;
  }

  void DumpGuestStrings() {
    // Assertion string-literal triplets passed to sub_82892670 by various
    // getters. lis -32254 -> 0x82020000 base.
    auto base_addr = [](int32_t off) -> uint32_t { return 0x82020000u + (uint32_t)off; };
    struct Entry { const char* tag; uint32_t addr; };
    Entry exact[] = {
        {"828980E0.file(20808)", base_addr(20808)},
        {"828980E0.func(27924)", base_addr(27924)},
        {"828980E0.msg (28760)", base_addr(28760)},
        {"828976D8.file(20808)", base_addr(20808)},
        {"828976D8.func(28180)", base_addr(28180)},
        {"828976D8.msg (27944)", base_addr(27944)},
    };
    for (auto& e : exact) {
      REXLOG_INFO("[doa4][STR] {} @ {:#x} = '{}'", e.tag, e.addr,
                  ReadGuestString(e.addr, 200));
    }
  }

  void StartThreadSnapshotter() {
    const char* env = std::getenv("DOA4_SNAP_TRACE");
    if (!env || env[0] != '1') return;  // opt-in diagnostic only: avoids 20-min ObjectTable polling in Release
    REXLOG_INFO("[doa4][SNAP] starting host snapshotter thread");
    snap_thread_ = std::thread([this]() {
      using namespace std::chrono_literals;
      REXLOG_INFO("[doa4][SNAP] host thread alive");
      // Interruptible wait so early window close never hits the 5 s shutdown watchdog.
      auto wait_or_stop = [this](std::chrono::milliseconds dur) {
        std::unique_lock<std::mutex> lk(snap_mu_);
        return !snap_cv_.wait_for(lk, dur, [this] { return snap_stop_.load(std::memory_order_acquire); });
      };
      if (!wait_or_stop(8000ms)) return;

      auto symbolize = [](uint32_t addr) -> std::string {
        if (!addr) return "0";

        // Build (addr, name) table on first call by parsing the codegen-
        // generated init header for `DECLARE_REX_FUNC(sub_XXXXXXXX)` lines.
        // ~50k entries; one-time cost.
        static std::vector<std::pair<uint32_t, std::string>> syms;
        static std::once_flag init_once;
        std::call_once(init_once, [] {
          std::vector<std::filesystem::path> candidates = {
              "../../../generated/default/dead_or_alive_4_init.h",
              "generated/default/dead_or_alive_4_init.h",
              "E:/Downloads/doa4/rexglue-sdk/deadoralive/generated/default/"
              "dead_or_alive_4_init.h",
          };
          std::filesystem::path found;
          for (auto& c : candidates) {
            std::error_code ec;
            if (std::filesystem::exists(c, ec)) { found = c; break; }
          }
          if (found.empty()) {
            REXLOG_WARN("[doa4][SYM] init.h not found; symbols disabled");
            return;
          }
          std::ifstream in(found);
          std::string line;
          std::regex re(R"(sub_([0-9A-Fa-f]{8}))");
          while (std::getline(in, line)) {
            std::smatch m;
            if (std::regex_search(line, m, re)) {
              uint32_t a = (uint32_t)std::stoul(m[1].str(), nullptr, 16);
              syms.emplace_back(a, "sub_" + m[1].str());
            }
          }
          std::sort(syms.begin(), syms.end());
          syms.erase(std::unique(syms.begin(), syms.end(),
                                 [](auto& a, auto& b) { return a.first == b.first; }),
                     syms.end());
          REXLOG_INFO("[doa4][SYM] loaded {} symbols from {}", syms.size(),
                      found.string());
        });

        if (syms.empty()) return fmt::format("{:#x}", addr);
        // upper_bound -> first > addr; predecessor is largest <= addr.
        auto it = std::upper_bound(syms.begin(), syms.end(), addr,
                                   [](uint32_t v, auto& p) { return v < p.first; });
        if (it == syms.begin()) return fmt::format("{:#x}", addr);
        --it;
        uint32_t off = addr - it->first;
        if (off > 0x10000) return fmt::format("{:#x}", addr);  // probably not in this func
        return fmt::format("{}+{:#x}", it->second, off);
      };

      // Steady state emits one summary line per round (main guest thread's
      // PC + running count) — enough to spot a wedged main thread without the
      // 39-line-per-round flood. The full per-thread dump runs ONCE on round 0
      // to confirm every guest thread spun up, and again on demand when the
      // running-thread count collapses (likely-hang signal).
      // Sleeps end early once OnShutdown sets snap_stop_ (it joins this
      // thread, and a plain 5 s sleep held every window close for up to 5 s).
      auto nap = [&wait_or_stop] { wait_or_stop(5000ms); };
      size_t prev_running = 0;
      for (int round = 0; round < 240 && !snap_stop_.load(std::memory_order_acquire); ++round) {
        auto* ks = rex::system::kernel_state();
        auto* ot = ks ? ks->object_table() : nullptr;
        if (!ot) { nap(); continue; }
        std::vector<rex::system::object_ref<rex::system::XThread>> threads;
        try { threads = ot->GetObjectsByType<rex::system::XThread>(); }
        catch (...) { nap(); continue; }

        uint32_t main_lr = 0;
        size_t guest_total = 0, guest_running = 0;
        for (auto& t : threads) {
          if (!t || !t->is_guest_thread()) continue;
          ++guest_total;
          if (t->is_running()) ++guest_running;
          if (t->main_thread()) {
            auto* ts = t->thread_state();
            auto* pctx = ts ? ts->context() : nullptr;
            if (pctx) main_lr = (uint32_t)pctx->lr;
          }
        }

        // Full dump only on first round or when running count drops sharply.
        bool collapse = round > 0 && prev_running >= 2 && guest_running * 2 < prev_running;
        if (round == 0 || collapse) {
          REXLOG_INFO("[doa4][SNAP] full dump (round {}{}) guest={} running={}",
                      round, collapse ? ", running collapsed" : "", guest_total, guest_running);
          for (auto& t : threads) {
            if (!t || !t->is_guest_thread()) continue;
            auto* ts = t->thread_state();
            auto* pctx = ts ? ts->context() : nullptr;
            uint32_t lr = pctx ? (uint32_t)pctx->lr : 0u;
            uint32_t r1 = pctx ? (uint32_t)pctx->r1.u64 : 0u;
            REXLOG_INFO("[doa4][SNAP]  tid={:2} {}{} lr={} r1={:#x}",
                        t->thread_id(), t->main_thread() ? "M" : " ",
                        t->is_running() ? "R" : "-", symbolize(lr), r1);
          }
        } else {
          REXLOG_INFO("[doa4][SNAP] guest run={}/{} main_lr={}",
                      guest_running, guest_total, symbolize(main_lr));
        }
        prev_running = guest_running;
        nap();
      }
    });
  }
};

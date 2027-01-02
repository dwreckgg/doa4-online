// dead_or_alive_4 - ReXGlue Recompiled Project
//
// Customize your app by overriding virtual hooks from rex::app::TitleApp.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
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

#include <imgui.h>

#include <rex/app/app.h>
#include <rex/app/title_app.h>
#include <rex/apu/audio_decode.h>
#include <rex/apu/audio_system.h>
#include <rex/cli.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/file_open.h>
#include <rex/filesystem/file_system.h>
#include <rex/filesystem/xdbf.h>
#include <rex/gpu/graphics_system.h>
#include <rex/gpu/unlocked/scene.h>
#include <rex/gpu/xenos_title_control.h>
#include <rex/hid/input_system.h>
#include <rex/hid/pad.h>
#include <rex/input_keys.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/thread_state.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/logging/logger.h>
#include <rex/module.h>
#include <rex/hid/pad_calibration.h>
#include <rex/netplay/audio_control.h>
#include <rex/netplay/hid_control.h>
#include <rex/netplay/lockstep.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/platform/native_window.h>

#include "doa4_fpu_mode.h"
#include <rex/platform/thread.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>
#include <rex/utility.h>
#include <rex/xam/achievement_manager.h>
#if !defined(_WIN32)
#include "net/np_posix.h"  // GetCurrentProcessId
#endif
#if defined(DOA4_ROLLBACK)
#include "rollback/rb_main.h"   // the rollback exe's start (T10, R-6): rollback target only
#include "rollback/rb_start.h"
#include "rollback/rb_driver.h"  // T15: rb::Close, the close sequence (K3)
#include "rollback/rb_changed.h"  // T15g fix 1 F4: SyncCostumeCounts marks the window changed
#endif
#include "rollback/rb_announce.h"  // DOA4_RB_ANNOUNCE (T10h): empty in the plain target

#include "doa4_sdk.h"
#include "doa4_doa2u_stage_gate.h"
#include "doa4_doa2u_stage_library.h"
#include "doa4_doa2u_stage_thumbs.h"
#include "doa4_doa2u_stages.h"
#include "doa4_button_prompts.h"
#include "doa4_config.h"
#include "doa4_cpu_info.h"
#include "doa4_costume_filter.h"
#include "doa4_costume_moves_hooks.h"
#include "doa4_costume_filter_overlay.h"
#include "doa4_diag_overlay.h"
#include "doa4_frame_data.h"
#include "doa4_frame_data_overlay.h"
#include "doa4_frame_data_runtime.h"
#include "doa4_hitbox_overlay.h"
#include "doa4_discord.h"
#include "doa4_ta_tag_all.h"
#include "doa4_extras.h"
#include "doa4_gamefiles.h"
#include "doa4_graphics.h"
#include "doa4_hotkeys.h"
#include "doa4_intro_skip.h"
#include "doa4_jukebox_art.h"
#include "doa4_jukebox_containers.h"
#include "doa4_jukebox_import.h"
#include "doa4_jukebox_import_gate.h"
#include "doa4_jukebox_overlay.h"
#include "doa4_jukebox_runtime.h"
#include "doa4_lagtrace.h"
#include "doa4_age_sync.h"
#include "doa4_language.h"
#include "doa4_motto.h"
#include "retail/rpo_max_ping_hooks.h"
#include "doa4_lowmem.h"
#include "doa4_alpha_colours.h"
#include "doa4_alpha_select.h"
#include "doa4_move_guard.h"
#include "doa4_easy_leaderboard.h"
#include "doa4_easy_mode.h"
#include "doa4_jannlee_taunt.h"
#include "doa4_teleport_light.h"
#include "doa4_net_overlay.h"
#include "doa4_online_view.h"
#include "doa4_pad_menu.h"
#include "doa4_pad_box.h"
#include "doa4_photo_hook.h"
#include "doa4_photo_notice.h"
#include "doa4_photo_service.h"
#include "doa4_photo_watch.h"
#include "doa4_durable.h"
#include "doa4_import_notice.h"
#include "doa4_update_notice.h"
#include "doa4_launcher.h"
#include "render/doa4_native_config.h"
#include "render/doa4_native_driver.h"
#include "render/doa4_native_provider.h"
#include "doa4_photo_win.h"
#include "doa4_portable.h"
#include "doa4_portable_dialog.h"
#include "doa4_menu.h"
#include "doa4_chat_overlay.h"
#include "doa4_online_chat.h"
#include "doa4_freecam_overlay.h"
#include "doa4_freecam_runtime.h"
#include "doa4_setup_dialog.h"
#include "doa4_setup_win.h"
#include "doa4_afs_overlay.h"
#include "doa4_afs_vfs.h"
#include "doa4_archive_grow.h"
#include "doa4_doa2u_props.h"
#include "doa4_file_rows.h"
#include "doa2u_runtime.h"
#include "doa4_doa2u_import_flow.h"
#include "doa4_doa2u_import_swap.h"
#include "doa4_doa2u_stage_choice.h"
#include "doa4_doa2u_upscale_job.h"
#include "doa4_gpu_info.h"
#include "doa4_software_renderer.h"
#include "doa4_doa2u_select.h"
#include "doa4_doa3_import_disc.h"
#include "doa4_doa3_import_flow.h"
#include "doa4_doa3_import_swap.h"
#include "doa4_doa3_import_view.h"
#include "doa4_random_costume_slot.h"
#include "doa4_library.h"
#include "doa4_library_layout.h"
#include "doa4_colour_costumes.h"
#include "doa4_colour_generator.h"
#include "doa4_colour_make.h"
#include "doa4_display.h"
#include "doa4_extras_copies.h"
#include "doa4_acc_overlay.h"
#include "doa4_acc_runtime.h"
#include "doa4_suitconv_job.h"
#include "doa4_storage_compact.h"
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
#include "doa4_ultrawide.h"
#include "doa4_utf8.h"
#include "doa4_vanilla.h"
#include "doa4_duplicate_costumes.h"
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
#include "retail/rpo_chat_hooks.h"
#include "retail/rp_switch.h"
#include "retail/rpo_addr.h"
#include "retail/rpo_catalog.h"
#include "retail/rpo_costume_gate.h"
#include "retail/rpo_fight_conn_hud.h"
#include "retail/rpo_live.h"
#include "retail/rpo_match.h"
#include "retail/rpo_ready.h"
#include "retail/rpo_ready_notify.h"
#include "retail/rpo_rollback_runtime.h"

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

extern "C" void doa4_arm_shutdown_watchdog();                                 // doa4_app_hooks.cpp
extern "C" void doa4_wait_for_previous_instance();                            // doa4_app_hooks.cpp
extern "C" void doa4_idle_waits_attach(rex::gpu::IXenosTitleControl* cp);     // doa4_idle_waits.cpp
extern "C" void doa4_idle_waits_attach_native();                              // doa4_idle_waits.cpp
extern "C" void doa4_cloth_native_log();                                      // doa4_cloth_native_hooks.cpp
extern "C" void doa4_worker_native_log();                                     // doa4_worker_native_hooks.cpp
extern "C" void doa4_file_readers_log(const char* when);                      // doa4_file_readers.cpp
extern "C" void doa4_set_fiber_beat_enabled(bool on);                         // doa4_debug_hooks.cpp

class DeadOrAlive4App : public rex::app::TitleApp, public rex::ui::IUIEventListener {
 public:
  DeadOrAlive4App() : TitleApp("dead_or_alive_4", kPPCImageConfig) {}
  // An exception that leaves the main loop skips OnStop; the stages' sounds and their upscaling must not outlive the app even then.
  ~DeadOrAlive4App() override {
    EndUpscaling(kDoa2uShutdownBound);
    doa4::doa2u_stages::StopSounds();
  }

  // True while first-run setup or a start-up import offer is open before LaunchTitle().
  bool NeedsSetup() const { return needs_setup_; }

  // ---- Managed dialog & hotkey overlay helpers (v0.13 IUISystem) ----
  template <typename T>
  struct ManagedDialog {
    std::unique_ptr<T> dialog;
    rex::ScopeGuard guard;

    void Attach(rex::ui::IUISystem* ui, std::unique_ptr<T> d) {
      Reset();
      if (!ui || !d) return;
      dialog = std::move(d);
      guard = ui->AddDialog(*dialog);
    }

    void Reset() {
      guard.Reset();  // remove from IUISystem BEFORE destroying the dialog
      dialog.reset();
    }

    T* get() const { return dialog.get(); }
    T* operator->() const { return dialog.get(); }
    explicit operator bool() const { return dialog != nullptr; }
    ~ManagedDialog() { Reset(); }
  };

  class ActionOverlayDialog final : public rex::ui::DialogBase {
   public:
    explicit ActionOverlayDialog(std::function<void()> on_trigger)
        : on_trigger_(std::move(on_trigger)) {}
    bool Draw(ImGuiIO&) override { return false; }
    bool OnToggle() override {
      if (on_trigger_) on_trigger_();
      return true;  // handled: stays hidden
    }

   private:
    std::function<void()> on_trigger_;
  };

  class StartupStatusDialog final : public doa4::ui::ImGuiDialog {
   public:
    StartupStatusDialog(rex::ui::IUISystem* ui, std::string title, std::string detail, bool cancellable)
        : doa4::ui::ImGuiDialog(ui),
          title_(std::move(title)),
          detail_(std::move(detail)),
          cancellable_(cancellable),
          shown_(std::chrono::steady_clock::now()) {}

    bool WantsExclusiveInput() const override { return true; }

    void SetProgress(float fraction, std::string detail) {
      fraction_ = fraction;
      detail_ = std::move(detail);
    }

   protected:
    void OnDraw(ImGuiIO& io) override {
      const float width = (std::min)(520.0f, (std::max)(320.0f, io.DisplaySize.x - 48.0f));
      ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                              ImVec2(0.5f, 0.5f));
      ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowBgAlpha(0.92f);
      const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                                     ImGuiWindowFlags_NoNav;
      if (ImGui::Begin("##doa4_startup_status", nullptr, flags)) {
        ImGui::TextUnformatted(title_.c_str());
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(detail_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (fraction_ >= 0.0f) {
          ImGui::ProgressBar((std::clamp)(fraction_, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f));
        } else {
          const auto elapsed_ms =
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - shown_).count();
          const int dots = static_cast<int>((elapsed_ms / 400) % 4);
          std::string working = "Working";
          working.append(static_cast<size_t>(dots), '.');
          ImGui::TextDisabled("%s", working.c_str());
        }
        ImGui::Spacing();
        ImGui::TextDisabled("%s", cancellable_ ? "Please wait - closing this window will cancel safely."
                                               : "Please wait...");
      }
      ImGui::End();
    }

   private:
    std::string title_;
    std::string detail_;
    bool cancellable_ = false;
    float fraction_ = -1.0f;
    std::chrono::steady_clock::time_point shown_;
  };

  class SoftwareRendererBanner final : public doa4::ui::ImGuiDialog {
   public:
    SoftwareRendererBanner(rex::ui::IUISystem* ui, std::string title, std::string body,
                           std::function<void()> on_dismiss)
        : doa4::ui::ImGuiDialog(ui),
          title_(std::move(title)),
          body_(std::move(body)),
          on_dismiss_(std::move(on_dismiss)) {}

    bool NeedsContinuousPaint() const override { return false; }
    bool WantsExclusiveInput() const override { return false; }

   protected:
    void OnDraw(ImGuiIO& io) override {
      const float width = (std::min)(640.0f, (std::max)(340.0f, io.DisplaySize.x - 48.0f));
      ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 16.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
      ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowBgAlpha(0.92f);
      ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.96f, 0.65f, 0.14f, 0.95f));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);
      const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
      if (ImGui::Begin("##doa4_sw_renderer_warn", nullptr, flags)) {
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "%s", title_.c_str());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(body_.c_str());
        ImGui::PopTextWrapPos();
        if (!dismissed_ && ImGui::SmallButton("Dismiss")) {
          dismissed_ = true;
          if (on_dismiss_) on_dismiss_();
        }
      }
      ImGui::End();
      ImGui::PopStyleVar();
      ImGui::PopStyleColor();
    }

   private:
    std::string title_;
    std::string body_;
    std::function<void()> on_dismiss_;
    bool dismissed_ = false;
  };

  // Runs a potentially slow startup step off the UI thread while continuing to pump RunFrame() so the OS never
  // flags the window as Not Responding and closing the window can cancel cleanly.
  template <typename Fn>
  void RunStartupTaskWithPump(std::string title, std::string detail, Fn&& fn,
                              std::atomic<bool>* cancel = nullptr,
                              std::function<std::pair<float, std::string>()> poll_progress = {}) {
    if (!HasUIWindow()) {
      fn();
      return;
    }
    const bool prev_busy = startup_busy_;
    const bool prev_setup_open = setup_open_.exchange(true, std::memory_order_acq_rel);
    startup_busy_ = true;
    rex::ScopeGuard restore_guard([&] {
      startup_busy_ = prev_busy;
      setup_open_.store(prev_setup_open, std::memory_order_release);
    });

    std::atomic<bool> done{false};
    std::exception_ptr ep;
    std::thread worker([&] {
      try {
        fn();
      } catch (...) {
        ep = std::current_exception();
      }
      done.store(true, std::memory_order_release);
      PostToUI([] {});
    });
    rex::ScopeGuard join_guard([&] {
      if (cancel) cancel->store(true, std::memory_order_release);
      if (worker.joinable()) worker.join();
    });

    ManagedDialog<StartupStatusDialog> dialog;
    const auto started = std::chrono::steady_clock::now();
    constexpr auto kDialogDelay = std::chrono::milliseconds(200);
    while (!done.load(std::memory_order_acquire)) {
      const auto now = std::chrono::steady_clock::now();
      if (!dialog && !rex::app::IsShutdownRequested() && now - started >= kDialogDelay && HasUIWindow()) {
        dialog.Attach(FindUI(),
                      std::make_unique<StartupStatusDialog>(FindUI(), title, detail, cancel != nullptr));
      }
      if (dialog && poll_progress) {
        auto [frac, cur_detail] = poll_progress();
        dialog->SetProgress(frac, cur_detail.empty() ? detail : std::move(cur_detail));
      }
      if (!RunFrame()) {
        if (cancel) cancel->store(true, std::memory_order_release);
        if (!done.load(std::memory_order_acquire)) {
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
      } else if (rex::app::IsShutdownRequested()) {
        if (cancel) cancel->store(true, std::memory_order_release);
      }
    }
    if (worker.joinable()) worker.join();
    dialog.Reset();
    if (ep) std::rethrow_exception(ep);
  }

  bool AutoPackCostumeFolderAtStart(const std::filesystem::path& folder, const char* display_name,
                                    std::string* pack_err, uint64_t* before, uint64_t* after) {
    std::atomic<bool> cancel{false};
    std::mutex progress_mu;
    size_t prog_done = 0;
    size_t prog_total = 0;
    std::string prog_file;
    bool ok = false;
    const std::string title = std::string("Optimizing ") + display_name;
    const std::string initial_detail =
        std::string("Compressing ") + display_name + " for faster loading and smaller disk use...";
    RunStartupTaskWithPump(
        title, initial_detail,
        [&] {
          ok = doa4::storage_compact::PackCostumeFolderInPlace(
              folder, doa4::suits::kZPackDefaultLevel, cancel, pack_err, before, after,
              [&](size_t d, size_t t, const std::string& file) {
                std::lock_guard<std::mutex> lock(progress_mu);
                prog_done = d;
                prog_total = t;
                prog_file = file;
              });
        },
        &cancel,
        [&]() -> std::pair<float, std::string> {
          std::lock_guard<std::mutex> lock(progress_mu);
          if (prog_total == 0) return {-1.0f, initial_detail};
          const float frac = (std::min)(1.0f, static_cast<float>(prog_done) / static_cast<float>(prog_total));
          std::string line = std::to_string(prog_done) + " / " + std::to_string(prog_total) + " files";
          if (!prog_file.empty()) line += " (" + prog_file + ")";
          return {frac, std::move(line)};
        });
    return ok;
  }

  // Posts work to the UI thread (safe from any thread; no-op once UI is unavailable).
  void PostToUI(std::function<void()> fn) {
    if (rex::ui::IUISystem* u = FindUI()) {
      u->PostTask(std::move(fn));
    }
  }

  // True when the UI has an active non-headless window.
  bool HasUIWindow() {
    rex::ui::IUISystem* u = FindUI();
    return u && !u->IsHeadless() && u->HasWindow();
  }

  // True while an ImGui text input field or online chat input owns keyboard input.
  bool IsTypingText() {
    if (chat_typing_.load(std::memory_order_acquire)) return true;
    rex::ui::IUISystem* u = FindUI();
    return u && !u->IsHeadless() && u->HasWindow() && u->GetImGuiIO().WantTextInput;
  }

  // True when a XAM modal prompt is holding exclusive input (neither our menu/setup/chat nor an SDK overlay).
  bool IsXamDialogOpen() {
    rex::ui::IUISystem* u = FindUI();
    if (!u || !u->HasWindow()) return false;
    return u->IsExclusiveInputActive() &&
           !menu_open_.load(std::memory_order_acquire) &&
           !jukebox_open_.load(std::memory_order_acquire) &&
           !setup_open_.load(std::memory_order_acquire) &&
           !chat_typing_.load(std::memory_order_acquire) &&
           !u->IsAnyOverlayVisible();
  }

  // IUIEventListener: releases Free Camera mouse lock and closes online chat typing on focus loss, minimize, or close.
  void OnUIEvent(const rex::ui::UIEvent& e) override {
    if (e.GetType() == rex::ui::UIEvent::Type::kFocus) {
      rex::ui::IUISystem* ui = FindUI();
      if (!ui || !ui->IsFocused()) {
        SetFreeCamMouseLock(false);
        CloseOnlineChatTyping();
      }
    } else if (e.GetType() == rex::ui::UIEvent::Type::kMinimized ||
               e.GetType() == rex::ui::UIEvent::Type::kClosing) {
      SetFreeCamMouseLock(false);
      CloseOnlineChatTyping();
    }
  }

  void OnInputEvent(rex::InputEvent& e) override {
    if (e.handled) return;
    namespace hk = doa4::hotkeys;
    namespace oc = doa4::online_chat;
    const auto is_event_key = [&e](std::string_view name) {
      const rex::VirtualKey vk = rex::ParseVirtualKey(name);
      return vk != rex::VirtualKey::kNone && vk == e.key;
    };
    // Online match/spectator chat: Close chat key closes typing immediately without firing Escape/global hotkeys,
    // and opening printable key's paired kKeyChar (e.g. 't' in mnk_mode) is intercepted before ImGui sees it.
    if (chat_typing_.load(std::memory_order_acquire)) {
      if (e.type == rex::InputEvent::Type::kKeyChar) {
        if (chat_opening_char_.ConsumeChar(e.character, int64_t(ReadyNowMs()))) {
          e.handled = true;
        }
        return;
      }
      if (e.type == rex::InputEvent::Type::kKeyDown) {
        const std::string close_key = oc::ResolveCloseChatKey(rex::cvar::Query<std::string>("doa4_chat_close_key"));
        if (!close_key.empty() && is_event_key(close_key)) {
          e.handled = true;
          CloseOnlineChatTyping();
          return;
        }
        chat_opening_char_.OnKeyDown(rex::VirtualKeyToString(e.key), e.repeat);
      }
      return;
    }
    const bool typing = IsTypingText();
    // Online chat: Open chat key opens typing anywhere in an online room (including 3D avatar lobby,
    // character/stage select, fights, spectating, and post-match) when no modal is open and Always hide is off.
    if (e.type == rex::InputEvent::Type::kKeyDown && !e.repeat && !typing &&
        !menu_open_.load(std::memory_order_acquire) &&
        !jukebox_open_.load(std::memory_order_acquire) &&
        !setup_open_.load(std::memory_order_acquire) &&
        !IsXamDialogOpen() && !rex::cvar::Query<bool>("doa4_chat_always_hide")) {
      rex::ui::IUISystem* ui = FindUI();
      if (ui && !ui->IsAnyOverlayVisible()) {
        const auto snap = doa4::rpo::chat::Snapshot();
        if (snap.in_room) {
          const std::string open_key =
              oc::ResolveOpenChatKey(rex::cvar::Query<std::string>("doa4_chat_open_key"), CachedMnkMode());
          if (!open_key.empty() && is_event_key(open_key)) {
            e.handled = true;
            OpenOnlineChatTyping(open_key);
            return;
          }
        }
      }
    }
    if (e.type == rex::InputEvent::Type::kKeyDown && !typing && e.repeat) {
      const std::string fs_key = rex::cvar::Query<std::string>(hk::kHotkeys[hk::kFullscreen].cvar);
      if (is_event_key(fs_key)) {
        e.handled = true;
        return;
      }
    }
    if (e.type == rex::InputEvent::Type::kKeyDown && !typing && CachedMnkMode() &&
        is_event_key(rex::cvar::Query<std::string>("keybind_guide"))) {
      e.handled = true;
      if (!e.repeat) ToggleMenu();
      return;
    }
    // Free Camera keyboard & right-mouse-drag capture (active, menu closed, not typing).
    if (doa4::freecam::runtime::Active() && !menu_open_.load(std::memory_order_acquire) &&
        !jukebox_open_.load(std::memory_order_acquire) &&
        !setup_open_.load(std::memory_order_acquire) && !typing) {
      if (e.type == rex::InputEvent::Type::kKeyDown || e.type == rex::InputEvent::Type::kKeyUp) {
        // Global hotkeys (Esc menu, F1 free-cam toggle, F12 photo, F11 fullscreen, etc.) always take precedence.
        bool is_global = false;
        for (const hk::Hotkey& h : hk::kHotkeys) {
          if (is_event_key(rex::cvar::Query<std::string>(h.cvar))) {
            is_global = true;
            break;
          }
        }
        if (!is_global) {
          const std::string key_name = rex::VirtualKeyToString(e.key);
          if (doa4::freecam::runtime::HandleKeyEvent(key_name, e.type == rex::InputEvent::Type::kKeyDown, e.repeat)) {
            e.handled = true;
          }
        }
        return;
      }
      if (e.type == rex::InputEvent::Type::kButtonDown && e.button == rex::MouseButton::kRight) {
        SetFreeCamMouseLock(true);
        freecam_has_mouse_pos_ = true;
        freecam_last_mx_ = e.x;
        freecam_last_my_ = e.y;
        e.handled = true;
        return;
      }
      if (e.type == rex::InputEvent::Type::kButtonUp && e.button == rex::MouseButton::kRight) {
        SetFreeCamMouseLock(false);
        e.handled = true;
        return;
      }
      if (e.type == rex::InputEvent::Type::kMotion && freecam_rmb_down_) {
        float dx = e.dx;
        float dy = e.dy;
        if (dx == 0.0f && dy == 0.0f && freecam_has_mouse_pos_) {
          dx = e.x - freecam_last_mx_;
          dy = e.y - freecam_last_my_;
        }
        freecam_last_mx_ = e.x;
        freecam_last_my_ = e.y;
        freecam_has_mouse_pos_ = true;
        if (doa4::freecam::runtime::HandleMouseDrag(dx, dy, true)) e.handled = true;
        return;
      }
    }
  }

  // Invokes a registered DOA4 hotkey by its v0.8 bind name, respecting the typing gate.
  void InvokeHotkey(std::string_view bind_name) {
    if (IsTypingText()) return;
    if (auto it = port_binds_.find(bind_name); it != port_binds_.end() && it->second) {
      it->second();
    }
  }

  // ---- The start-up swimsuit section (Plan 3, Task 5) ----------------------------------------------------------------
  // The app owns the import flow and the one worker thread its run_async uses. Both die on the UI thread, in this order: the
  // flow (its destructor cancels a running import once), then the worker (joined; never from the worker itself). That happens
  // when the section ends (ResumeFromSetup) and at shutdown (OnStop), whichever comes first.
  // The game window's handle for the dialogs it owns and the display it is on: the HWND on Windows, the SDL_Window
  // elsewhere (what doa4_photo_win.h and doa4_setup_win.h take as their owner).
  void* OwnerWindow() {
    rex::ui::IUISystem* u = FindUI();
    if (!u || !u->HasWindow()) return nullptr;
    auto nw = u->GetNativeWindow();
    if (!nw) return nullptr;
#if defined(_WIN32)
    return nw->window;
#else
    return nw->sdl;
#endif
  }

  template <typename FlowT>
  static void RestoreRememberedSource(FlowT* flow, const char* cvar_name) {
    if (!flow) return;
    const std::string saved_str = rex::cvar::Query<std::string>(cvar_name);
    if (saved_str.empty()) return;
    const std::filesystem::path saved = doa4::PathFromUtf8(saved_str);
    std::error_code ec;
    if (std::filesystem::exists(saved, ec) && !ec) {
      flow->SetSource(saved);
      return;
    }
    const std::filesystem::path parent = saved.parent_path();
    ec.clear();
    if (!parent.empty() && std::filesystem::is_directory(parent, ec) && !ec) {
      flow->SetLastDir(parent);
    }
  }

  void RememberSuitsSource(const std::filesystem::path& source) {
    if (source.empty() || SessionLocked()) return;
    (void)SaveSuitsSource(source);
  }
  void RememberDoa2uSource(const std::filesystem::path& source) {
    if (source.empty() || SessionLocked()) return;
    (void)SaveDoa2uSource(source);
  }
  void RememberDoa3Source(const std::filesystem::path& source) {
    if (source.empty() || SessionLocked()) return;
    (void)SaveDoa3Source(source);
  }

  void BeginStartupSuits(doa4::suits_import::Mode mode) {
    EndStartupSuits();
    // The test script's DOAX2 source (DOA4_SETUP_TEST doax2=<path>): the pick effects return it without a dialog.
    const doa4::setup::TestScript script = doa4::setup::ParseTestScript(std::getenv("DOA4_SETUP_TEST"));
    doa4::suits_import::Effects fx;
    fx.pick_iso = [this, script](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      if (script.doax2) return script.doax2;
      auto picked = doa4::setup::PickIsoFile(OwnerWindow(), start, L"Choose your Dead or Alive Xtreme 2 disc image");
      if (picked) RememberSuitsSource(*picked);
      return picked;
    };
    fx.pick_folder = [this, script](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      if (script.doax2) return script.doax2;
      auto picked = doa4::photo::PickFolder(OwnerWindow(), start, L"Dead or Alive 4 - choose the extracted DOAX2 folder");
      if (picked) RememberSuitsSource(*picked);
      return picked;
    };
    fx.start = [](doa4::suitconv::ImportRequest request) {
      return doa4::suits_import::StartJobRunner(std::move(request));
    };
    fx.run_async = [this](std::function<void()> work) {
      if (suits_worker_.joinable()) suits_worker_.join();  // the previous waiter has posted its result
      suits_worker_ = std::thread(std::move(work));
    };
    fx.post = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    fx.save_pending = [this](bool pending) { return SaveSuitsImportPending(pending); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][SETUP] {}", line); };
    suits_flow_ = std::make_unique<doa4::suits_import::Flow>(mode, std::move(fx));
    RestoreRememberedSource(suits_flow_.get(), "doa4_suits_source");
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
      auto picked = doa4::setup::PickIsoFile(OwnerWindow(), start, L"Choose your Dead or Alive Xtreme 2 disc image");
      if (picked) RememberSuitsSource(*picked);
      return picked;
    };
    fx.pick_folder = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      if (const auto t = test_source()) return t;
      auto picked = doa4::photo::PickFolder(OwnerWindow(), start, L"Dead or Alive 4 - choose the extracted DOAX2 folder");
      if (picked) RememberSuitsSource(*picked);
      return picked;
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
      PostToUI([this, fn = std::move(fn)] {
        fn();
        LatchSuitsRestart();
      });
    };
    fx.save_pending = [this](bool pending) { return SaveSuitsImportPending(pending); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][SUITS] {}", line); };
    menu_suits_flow_ = std::make_unique<doa4::suits_import::Flow>(doa4::suits_import::Mode::kMenu, std::move(fx));
    RestoreRememberedSource(menu_suits_flow_.get(), "doa4_suits_source");
    return menu_suits_flow_.get();
  }

  // UI thread. Once a menu import ended in a way that could have changed the folder (Flow::folder_may_have_changed: every
  // ending but those decided before the job's swap-state recovery), Host and Join stay off until the next start:
  // the lobby's swimsuit checksum was fixed at this start. Never cleared in this process, whatever the screen shows later.
  void LatchSuitsRestart() {
    if (suits_restart_pending_ || !menu_suits_flow_ || !menu_suits_flow_->folder_may_have_changed()) return;
    suits_restart_pending_ = true;
    // Mark fresh DOAX2 import for automatic D4SPACK2 zstd compaction at next startup before LoadImport locks files.
    if (const auto& res = menu_suits_flow_->result();
        res && (res->outcome == doa4::suitconv::Outcome::kImported ||
                res->outcome == doa4::suitconv::Outcome::kImportedWithSkips ||
                res->outcome == doa4::suitconv::Outcome::kSwapPending)) {
      std::error_code ec;
      const std::filesystem::path work = UserData() / "costumes_work";
      std::filesystem::create_directories(work, ec);
      std::ofstream(work / "doax2_pack_pending", std::ios::binary | std::ios::trunc) << "1\n";
    }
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
    const std::filesystem::path p = GetTitleRuntime().GetTitlePaths().game_root.Get();
    return p.empty() ? std::filesystem::path() : std::filesystem::absolute(p);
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
      auto picked = doa4::setup::PickIsoFile(OwnerWindow(), start, L"Choose your Dead or Alive 2 Ultimate (NTSC) disc image");
      if (picked) RememberDoa2uSource(*picked);
      return picked;
    };
    fx.pick_folder = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      auto picked = doa4::photo::PickFolder(OwnerWindow(), start, L"Dead or Alive 4 - choose the DOA2U folder");
      if (picked) RememberDoa2uSource(*picked);
      return picked;
    };
    // A worker left running by a Shutdown that timed out may still call these two (5a fix round 1): they capture nothing.
    fx.start_job = doa4::doa2u_import::StartChildJob;
    fx.extract_disc = [](const std::filesystem::path& image, const std::filesystem::path& target,
                         std::function<bool()> cancelled, std::function<void(uint64_t, uint64_t)> progress) {
      return doa4::doa2u_import::ExtractDoa2uFiles(image, target, std::move(cancelled), std::move(progress));
    };
    fx.disc_bytes = doa4::doa2u_import::Doa2uExtractBytes;
    fx.run_async = [this](std::function<void()> work) {
      // Never over a joinable thread: a Start runs only from kChoose or kResult, so the previous worker has posted its
      // result and is ending; the join waits for that.
      if (doa2u_worker_.joinable()) doa2u_worker_.join();
      doa2u_worker_ = std::thread(std::move(work));
    };
    // The callable queued is the Flow's own (it holds only the Flow's token): nothing of the app is added to it, since a
    // callable queued before Shutdown may run after the Flow is gone (5a re-review N2; not the X2 menu's [this, fn] wrapper).
    fx.post = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    fx.save_pending = [this](bool pending) { return SaveDoa2uImportPending(pending); };
    fx.save_source = [this](const std::filesystem::path& source) { return SaveDoa2uSource(source); };
    fx.swap_done = [this] { return Doa2uSwapsDone(); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][DOA2U-IMPORT] {}", line); };
    // The importer download (P2, P11). pin and get_importer are set together (T3-m2: a pin without get_importer would end
    // every Start in kFailed with the pending flag kept set). get_importer captures nothing (the worker may outlive the
    // app, flow.h Effects); exe_folder is what DownloadNote() reads (left empty, a release exe would always show it).
    fx.pin = doa4::doa2u_importer::GameReleasePin();
    fx.get_importer = [](const auto& exe, const auto& pin, const auto& c, const auto& p) {
      return doa4::doa2u_importer::GetImporter(exe, pin, doa4::doa2u_importer::GameDeps(doa4::doa2u_importer::kImporterPackage), c, p);
    };
    fx.exe_folder = ExeFolder();
    fx.stop_upscaler = upscale_stopper_;  // the upscaling may begin later than this flow
    fx.wants_upscaled = [this] { return UpscalingWanted(); };
    doa2u_flow_ = std::make_unique<doa4::doa2u_import::Flow>(std::move(fx));
    RestoreRememberedSource(doa2u_flow_.get(), "doa4_doa2u_source");
    return doa2u_flow_.get();
  }

  // What every relaunch lock reads (In::doa2u_import_busy; MenuHost::doa2u_import through online_view::RefuseRelaunch).
  // kQueued counts: a queued Start launches later in this process.
  bool Doa2uImportBusy() const { return doa2u_flow_ && doa2u_flow_->busy(); }

  static std::filesystem::path ExeFolder() { return rex::platform::GetExecutableFolder(); }

  // A lobby process (5b fix 1, M6): no session and no DOA4_NP record or replay run, by the rule kind_ uses. Computed here
  // because start-up setup runs before kind_ is set (OnTitleLaunch). Every DOA2U Start and the offer read it.
  bool Doa2uLobby() const {
    const char* np_mode = std::getenv("DOA4_NP");
    return doa4::colour_costumes::KindOf(session_.has_value(), np_mode ? np_mode : "") ==
           doa4::colour_costumes::ProcessKind::kLobby;
  }

  // The start-up offer (one-pick spec 4.6; DecideStartup: a lobby process, pending set, not the first run), after X2's (OP6).
  bool Doa2uOfferDue() {
    return HasUIWindow() && doa4::doa2u_import::DecideStartup(Doa2uLobby(),
                                                              rex::cvar::Query<bool>("doa4_doa2u_import_pending"),
                                                              first_run_shown_)
                                .offer;
  }
  void OpenDoa2uOffer(const std::filesystem::path& game_root) {
    REXLOG_INFO("[doa4][SETUP] setup screen: DOA2U offer");
    // "Import the DOA2U costumes and stages again" uses the saved source (doa4_doa2u_source); the screen shows it.
    EnsureDoa2uFlow()->SetSource(doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_doa2u_source")));
    setup_resume_ = [this, game_root] { FinishStartSetup(game_root); };
    needs_setup_ = true;
    OpenSetup(doa4::SetupHost::Mode::kDoa2uOffer, "", nullptr);
  }
  // X2's offer ended (ResumeFromSetup has closed its screen): the DOA2U offer (or DOA3 if only DOA3 is due), else the
  // start goes on. If both are pending, DOA2U runs first and DOA3 stays pending for the next launch or Extras.
  void OfferDoa2uOrResume(const std::filesystem::path& game_root) {
    switch (doa4::online_view::PickStartupImportOffer(Doa2uOfferDue(), Doa3OfferDue())) {
      case doa4::online_view::StartupOffer::kDoa2u:
        OpenDoa2uOffer(game_root);
        break;
      case doa4::online_view::StartupOffer::kDoa3:
        OpenDoa3Offer(game_root);
        break;
      case doa4::online_view::StartupOffer::kNone:
        FinishStartSetup(game_root);
        break;
    }
  }
  void FinishStartSetup(const std::filesystem::path& game_root) {
    // SettingLayer::kRuntime beats SettingLayer::kCommandLine (--game_data_root), so picking a valid folder in the
    // setup screen overrides a rejected launcher argument (issue #48).
    if (auto r = GetTitleRuntime().GetTitlePaths().game_root.Set(rex::SettingLayer::kRuntime, game_root); !r) {
      REXLOG_ERROR("[doa4][SETUP] failed to set title.game_root to {}: {}", doa4::Utf8(game_root),
                   r.error().GetDescription());
      rex::app::RequestShutdown(1);
    }
    needs_setup_ = false;
  }

  // Game exit (plan-check S10; OnStop, after EndMenuSuits).
  static constexpr std::chrono::milliseconds kDoa2uShutdownBound{1500};
  void EndDoa2uImport(std::chrono::steady_clock::duration left) {
    const auto bound = std::chrono::duration_cast<std::chrono::milliseconds>(left);
    if (!doa2u_flow_) return;
    const bool busy = doa2u_flow_->busy();
    if (busy) REXLOG_INFO("[doa4][DOA2U-IMPORT] import busy at shutdown: cancelling");
    const bool ended = doa2u_flow_->Shutdown(bound);
    if (doa2u_worker_.joinable()) {
      if (ended) {
        doa2u_worker_.join();
      } else {  // blocked in a read: it posts nothing more (Shutdown marked its run abandoned); the Job Object ends the child
        doa2u_worker_.detach();
        REXLOG_WARN("[doa4][DOA2U-IMPORT] the import's worker did not end within {} ms: detached", bound.count());
      }
    }
    doa2u_flow_.reset();
    if (busy) REXLOG_INFO("[doa4][DOA2U-IMPORT] import stopped at shutdown (pending stays set: the next start offers it)");
  }

  // ---- The background upscaling of the DOA2U stages (doa4_doa2u_upscale_job.h; when, and what is shown: doa4_doa2u_stage_choice.h) ----
  // One job, in a lobby process, made at the first UiTick at which the game's memory can be read and both swaps at start have run.
  // Everything here is the UI thread's. The upscaling ends for whatever comes: nothing that locks a button or asks a question knows
  // of it (Doa2uImportBusy, QuitConfirmLines, updater::Busy).
  static bool UpscalingPossible() {
    static const bool vulkan = doa4::gpu_info::HasVulkan();
    return vulkan;
  }
  // The setting as it stands, however it was changed: on a screen of ours, in the game's settings list or in the file.
  bool UpscalingWanted() const {
    return doa4::doa2u_stages::StageTexturesOf(rex::cvar::Query<std::string>("doa4_doa2u_stage_textures")) ==
               doa4::doa2u_stages::StageTextures::kUpscaled &&
           UpscalingPossible();
  }
  bool StartUpscaling() {
    if (!doa4::doa2u_import::kWindows || !guest_ready_ || !Doa2uSwapsDone() || !Doa2uLobby()) return false;
    doa4::doa2u_upscale::UpscaleSetup setup;
    setup.exe_folder = ExeFolder();
    setup.user_data = user_data_;
    setup.game_root = SuitsGameRoot();
    setup.adapter = doa4::gpu_info::AdapterText(doa4::gpu_info::Read());
    setup.importer_pin = doa4::doa2u_importer::GameReleasePin();
    setup.upscaler_pin = doa4::doa2u_importer::UpscalerPin();
    doa4::doa2u_upscale::UpscaleEffects fx;
    // The worker may run on after this app: the first two capture nothing.
    fx.start_job = doa4::doa2u_import::StartChildJob;
    fx.get_package = [](const auto& package, const auto& exe, const auto& pin, const auto& c, const auto& p) {
      return doa4::doa2u_importer::GetPackage(package, exe, pin, doa4::doa2u_importer::GameDeps(package), c, p);
    };
    fx.run_async = [this](std::function<void()> work) { doa4::doa2u_upscale::StartAfter(upscale_worker_, std::move(work)); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][DOA2U_STAGES] {}", line); };
    REXLOG_INFO("[doa4][DOA2U_STAGES] doa2u stages: textures '{}', graphics {}, Vulkan {}",
                rex::cvar::Query<std::string>("doa4_doa2u_stage_textures"), setup.adapter, UpscalingPossible() ? "yes" : "no");
    upscale_job_ = std::make_unique<doa4::doa2u_upscale::UpscaleJob>(std::move(setup), std::move(fx));
    upscale_stopper_.Set(upscale_job_->Stopper());
    return true;
  }
  // All of the gate but other_copy.
  doa4::doa2u_upscale::UpscaleGate UpscalingGate() {
    // Not doa2u_stages::StagesAllowed, which answers another question: where the stages may be listed.
    doa4::doa2u_upscale::GateInput in;
    in.guest_ready = guest_ready_;
    if (guest_ready_) {
      in.scene = guest_.Read(doa4::unlocked_fps::kSceneStateAddr);
      in.replay = guest_.Read(doa4::unlocked_fps::kReplayFlagAddr);
      in.online_word = guest_.ReadBe32(doa4::easy_mode::kOnlineFlagAddr);
    }
    in.in_room = doa4::rpo::gate::InRoom();
    in.lobby_past_hosting = lobby_ && doa4::online_view::LobbyPastHosting(lobby_->status().state);
    // The DOAX2 swimsuit import neither uses the graphics chip nor these folders, so it may run beside this.
    in.doa2u_import = Doa2uImportBusy();
    in.doa3_import = Doa3ImportBusy();
    return doa4::doa2u_upscale::GateOf(in);
  }
  void TickUpscaling() {
    if (update_ended_upscaling_) {
      if (!doa4::doa2u_upscale::UpdateCalledOff(doa4::updater::Busy(), doa4::updater::RestartPending())) return;
      update_ended_upscaling_ = false;
      if (upscale_job_) upscale_job_->Resume();
    }
    if (!upscale_job_ && !StartUpscaling()) return;
    const auto clock = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    doa4::doa2u_upscale::UpscaleGate gate = UpscalingGate();
    gate.other_copy = upscale_lock_.Held(clock, doa4::doa2u_upscale::AskForLock(upscale_job_->state(), gate),
                                         [this] { return doa4::doa2u_upscale::StagesLockHeld(user_data_); });
    upscale_job_->Want(UpscalingWanted());
    upscale_job_->Tick(clock(), gate);
  }

  // Before this game starts itself anew (RelaunchGame, the Esc menu's Restart), and when that failed.
  void EndUpscalingForRelaunch() {
    if (upscale_job_) upscale_job_->Shutdown(kDoa2uShutdownBound);
  }
  void RelaunchCalledOff() {
    if (upscale_job_ && !update_ended_upscaling_) upscale_job_->Resume();
  }
  // On the updater's thread, just before it puts the new files in place, so that nothing of the old version works on, or starts, while
  // the game waits to be restarted as the new one. It keeps no file free: an update replaces only files directly in the game folder,
  // and the importer and the upscaler have folders of their own. The updater goes on in any case, at once when the game closes,
  // whose OnStop waits for it. TickUpscaling takes this back when the update failed.
  void EndUpscalingForUpdate() {
    doa4::doa2u_upscale::RunThereAndWait([this](std::function<void()> fn) { PostToUI(std::move(fn)); },
                                         [this] {
                                           update_ended_upscaling_ = true;
                                           if (upscale_job_) upscale_job_->Shutdown(kDoa2uShutdownBound);
                                         },
                                         [] { return doa4::updater::Cancelling(); }, kDoa2uShutdownBound + std::chrono::milliseconds(500));
  }
  // The end of the game. The import's flow may outlive the job: its Stopper then finds nothing to stop.
  void EndUpscaling(std::chrono::milliseconds bound) {
    if (!upscale_job_) return;
    const bool ended = upscale_job_->Shutdown(bound);
    if (upscale_worker_.joinable()) {
      if (ended) {
        upscale_worker_.join();
      } else {
        upscale_worker_.detach();
        REXLOG_WARN("[doa4][DOA2U_STAGES] doa2u stages: the upscaling's worker did not end within {} ms: detached", bound.count());
      }
    }
    upscale_job_.reset();
  }

  // The choice of the stages' textures, for the start-up screens and Extras (doa2u_import::DrawStageTextures).
  doa4::doa2u_upscale::ChoiceHooks StageTextures(bool extras) {
    doa4::doa2u_upscale::ChoiceHooks hooks;
    hooks.view = [this, extras](bool can_import) { return StageTexturesView(extras, can_import); };
    hooks.choose = [this](bool upscaled) { SaveStageTextures(upscaled); };
    hooks.stop = [this] {
      if (upscale_job_) upscale_job_->Stop();
    };
    hooks.try_again = [this] {
      if (upscale_job_) upscale_job_->TryAgain();
    };
    return hooks;
  }
  doa4::doa2u_upscale::ChoiceView StageTexturesView(bool extras, bool can_import) {
    doa4::doa2u_upscale::ChoiceInput in;
    in.extras = extras;
    in.supported = doa4::doa2u_import::kWindows;
    in.vulkan = UpscalingPossible();
    in.config_locked = session_.has_value();
    in.can_import = can_import;
    in.importing = Doa2uImportBusy();
    in.update_offered = doa4::doa2u_import::UpdateOffered(doa2u_info_.section);
    in.setting = rex::cvar::Query<std::string>("doa4_doa2u_stage_textures");
    in.started_with = Doa2uSwapsDone() ? stages_textures_ : std::nullopt;
    if (upscale_job_) {
      in.state = upscale_job_->state();
      in.line = upscale_job_->Line();
      in.try_again = upscale_job_->try_again_offered();
    }
    in.save_error = textures_save_error_.For(in.setting);
    // This is asked each frame, so the files are read only when they may have changed, and again when a look could not read them.
    const std::array<int, 4> key{doa2u_flow_ ? doa2u_flow_->results() : 0, int(in.importing), int(in.state), int(Doa2uSwapsDone())};
    const auto now = std::chrono::steady_clock::now();
    if (key != textures_read_for_ || (textures_read_.set.unread && doa4::doa2u_upscale::ReadAgain(now - textures_read_at_, guest_ready_, UpscalingGate()))) {
      textures_read_for_ = key;
      textures_read_at_ = now;
      const auto pin = doa4::doa2u_importer::UpscalerPin();
      textures_read_.set = doa4::doa2u_upscale::ReadNewestSet(UserData());
      textures_read_.upscaler = doa4::doa2u_importer::Decide(doa4::doa2u_importer::kUpscalerPackage, ExeFolder(), pin);
      textures_read_.upscaler_bytes = pin ? pin->zip_bytes : 0;
    }
    in.set = textures_read_.set;
    in.upscaler = textures_read_.upscaler;
    in.upscaler_bytes = textures_read_.upscaler_bytes;
    return doa4::doa2u_upscale::DescribeChoice(in);
  }
  void SaveStageTextures(bool upscaled) {
    const std::string value = upscaled ? "upscaled" : "original";
    const std::string error = doa4::SaveTomlKey(ConfigPath(), "doa4_doa2u_stage_textures", doa4::TomlString(value));
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_doa2u_stage_textures", value);
      REXLOG_INFO("[doa4][DOA2U_STAGES] saved doa4_doa2u_stage_textures = {}", value);
    } else {
      REXLOG_WARN("[doa4][DOA2U_STAGES] could not save doa4_doa2u_stage_textures ({})", error);
    }
    textures_save_error_.Set(error, rex::cvar::Query<std::string>("doa4_doa2u_stage_textures"));
    if (upscale_job_) upscale_job_->Want(UpscalingWanted());
  }

  // Both swaps at start have run, the costumes' and the stages': what a DOA2U Start waits for, and what the Extras notes read.
  bool Doa2uSwapsDone() const { return doa2u_swap_done_.load() && stages_swap_done_.load(); }

  // What Extras says beside the choice. ReadSection reads a few small files (its comment), so never per frame: once at the first
  // ask after both swaps at start (the swap problems and stages_listed_ are read only then), and once after each run that ended.
  doa4::MenuHost::Doa2uImportInfo Doa2uMenuInfo() {
    doa4::doa2u_import::Flow& flow = *EnsureDoa2uFlow();
    if (Doa2uSwapsDone() && doa2u_section_for_ != flow.results()) {
      if (!doa2u_section_for_ && flow.stage() == doa4::doa2u_import::Stage::kChoose && flow.source().empty()) {
        // The disc or folder of the last import is filled in, once, so that Clear stays cleared.
        const std::string saved = rex::cvar::Query<std::string>("doa4_doa2u_source");
        std::error_code ec;
        if (!saved.empty() && std::filesystem::exists(doa4::PathFromUtf8(saved), ec)) flow.SetSource(doa4::PathFromUtf8(saved));
      }
      doa2u_section_for_ = flow.results();
      // P10: a release exe compares with its pin's versions, a self-built one with those of the importer beside it.
      doa2u_info_.section = doa4::doa2u_import::ReadSection(
          user_data_, ExeFolder(), doa4::doa2u_importer::GameReleasePin(),
          {.swap_problem = doa2u_swap_problem_, .stages_swap_problem = stages_swap_problem_, .stages_damaged = stages_damaged_,
           .custom_stages = stages_listed_.custom},
          flow.answered());
    }
    doa4::MenuHost::Doa2uImportInfo info = doa2u_info_;
    info.game_root = SuitsGameRoot();
    info.user_data = user_data_;
    info.exe_folder = ExeFolder();
    return info;
  }

  // ---- The DOA3 one-pick import (doa4_doa3_import_flow.h; Esc -> Extras + unfinished-import offer only per Q1=A) ----
  doa4::doa3_import::Flow* EnsureDoa3Flow() {
    if (doa3_flow_) return doa3_flow_.get();
    doa4::doa3_import::Effects fx;
    fx.pick_iso = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      auto picked = doa4::setup::PickIsoFile(OwnerWindow(), start, L"Choose your Dead or Alive 3 (Japan) disc image");
      if (picked) RememberDoa3Source(*picked);
      return picked;
    };
    fx.pick_folder = [this](const std::filesystem::path& start) -> std::optional<std::filesystem::path> {
      auto picked = doa4::photo::PickFolder(OwnerWindow(), start, L"Dead or Alive 4 - choose the DOA3 folder");
      if (picked) RememberDoa3Source(*picked);
      return picked;
    };
    fx.start_job = doa4::doa3_import::StartChildJob;
    fx.extract_disc = [](const std::filesystem::path& image, const std::filesystem::path& target,
                         std::function<bool()> cancelled, std::function<void(uint64_t, uint64_t)> progress) {
      return doa4::doa3_import::ExtractDoa3Files(image, target, std::move(cancelled), std::move(progress));
    };
    fx.disc_bytes = doa4::doa3_import::Doa3ExtractBytes;
    fx.run_async = [this](std::function<void()> work) {
      if (doa3_worker_.joinable()) doa3_worker_.join();
      doa3_worker_ = std::thread(std::move(work));
    };
    fx.post = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    fx.save_pending = [this](bool pending) { return SaveDoa3ImportPending(pending); };
    fx.save_source = [this](const std::filesystem::path& source) { return SaveDoa3Source(source); };
    fx.swap_done = [this] { return doa3_swap_done_.load(); };
    fx.log = [](const std::string& line) { REXLOG_INFO("[doa4][DOA3-IMPORT] {}", line); };
    fx.pin = doa4::doa2u_importer::GameReleasePin();
    // Our own download of the same importer would have this one refused. Holds nothing of the app: the worker may run on after it.
    fx.get_importer = doa4::doa2u_upscale::StopUpscalingFirst(upscale_stopper_, [](const auto& exe, const auto& pin, const auto& c, const auto& p) {
      return doa4::doa2u_importer::GetImporter(exe, pin, doa4::doa2u_importer::GameDeps(doa4::doa2u_importer::kImporterPackage), c, p);
    });
    fx.exe_folder = ExeFolder();
    doa3_flow_ = std::make_unique<doa4::doa3_import::Flow>(std::move(fx));
    RestoreRememberedSource(doa3_flow_.get(), "doa4_doa3_source");
    return doa3_flow_.get();
  }

  bool Doa3ImportBusy() const { return doa3_flow_ && doa3_flow_->busy(); }

  bool Doa3OfferDue() {
    return HasUIWindow() && doa4::doa3_import::DecideStartup(Doa2uLobby(),
                                                              rex::cvar::Query<bool>("doa4_doa3_import_pending"),
                                                              first_run_shown_)
                                .offer;
  }

  void OpenDoa3Offer(const std::filesystem::path& game_root) {
    REXLOG_INFO("[doa4][SETUP] setup screen: DOA3 offer");
    EnsureDoa3Flow()->SetSource(doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_doa3_source")));
    setup_resume_ = [this, game_root] { FinishStartSetup(game_root); };
    needs_setup_ = true;
    OpenSetup(doa4::SetupHost::Mode::kDoa3Offer, "", nullptr);
  }

  void EndDoa3Import() {
    if (!doa3_flow_) return;
    const bool busy = doa3_flow_->busy();
    if (busy) REXLOG_INFO("[doa4][DOA3-IMPORT] import busy at shutdown: cancelling");
    const bool ended = doa3_flow_->Shutdown(kDoa2uShutdownBound);
    if (doa3_worker_.joinable()) {
      if (ended) {
        doa3_worker_.join();
      } else {
        doa3_worker_.detach();
        REXLOG_WARN("[doa4][DOA3-IMPORT] the import's worker did not end within {} ms: detached",
                    kDoa2uShutdownBound.count());
      }
    }
    doa3_flow_.reset();
    if (busy) REXLOG_INFO("[doa4][DOA3-IMPORT] import stopped at shutdown (pending stays set: the next start offers it)");
  }

  doa4::MenuHost::Doa3ImportInfo Doa3MenuInfo() {
    if (!doa3_notes_ready_ && doa3_swap_done_.load()) {
      doa3_notes_ready_ = true;
      doa3_info_.swap_problem = doa3_swap_problem_;
      // The pin's library_version is DOA2U's; DOA3's comes from the bundled version.json.
      doa3_info_.reimport_note = doa4::doa3_import::ReimportNote(
          user_data_, ExeFolder(), std::nullopt,
          doa4::doa3_import::PinConversionVersion(ExeFolder(), doa4::doa2u_importer::GameReleasePin()));
    }
    doa4::MenuHost::Doa3ImportInfo info = doa3_info_;
    info.game_root = SuitsGameRoot();
    info.user_data = user_data_;
    info.exe_folder = ExeFolder();
    return info;
  }

  // ---- Jukebox music import runners & runtime controller (Tasks 6-7) ----------------------------------
  void StartJukeboxArtBackfill() {
    StopJukeboxArtBackfill();
    jukebox_art_stop_.store(false, std::memory_order_release);
    const std::filesystem::path game_root = SuitsGameRoot();
    const std::filesystem::path user_data = UserData();
    if (user_data.empty()) return;
    struct Job {
      doa4::jukebox::Game game;
      std::filesystem::path source;
    };
    std::vector<Job> jobs;
    if (!game_root.empty()) {
      jobs.push_back({doa4::jukebox::Game::kDoa4, game_root});
    }
    auto add_remembered = [&](doa4::jukebox::Game g, const char* cvar_name) {
      const std::string saved = rex::cvar::Query<std::string>(cvar_name);
      if (saved.empty()) return;
      const std::filesystem::path p = doa4::PathFromUtf8(saved);
      std::error_code ec;
      if (std::filesystem::exists(p, ec) && !ec) {
        jobs.push_back({g, p});
      }
    };
    add_remembered(doa4::jukebox::Game::kDoa2u, "doa4_doa2u_source");
    add_remembered(doa4::jukebox::Game::kDoa3, "doa4_doa3_source");
    add_remembered(doa4::jukebox::Game::kDoaX2, "doa4_suits_source");
    if (jobs.empty()) return;

    jukebox_art_worker_ = std::thread([this, user_data, jobs = std::move(jobs)] {
      for (const Job& job : jobs) {
        if (jukebox_art_stop_.load(std::memory_order_acquire)) break;
        const bool ok = doa4::jukebox_art::EnsureGameSplashArtCached(job.game, job.source,
                                                                     user_data, false);
        if (ok) {
          REXLOG_INFO("[doa4][JUKEBOX] splash art ready for {}",
                      doa4::jukebox::GameDisplayName(job.game));
        }
      }
    });
  }

  void StopJukeboxArtBackfill() {
    jukebox_art_stop_.store(true, std::memory_order_release);
    if (jukebox_art_worker_.joinable()) {
      jukebox_art_worker_.join();
    }
  }

  void BeforeMusicSwapRelease(doa4::jukebox::Game game) {
    if (jukebox_runtime_) jukebox_runtime_->BeginGameSwap(game);
  }
  void AfterMusicSwap(doa4::jukebox::Game game) {
    if (jukebox_runtime_) jukebox_runtime_->EndGameSwap(game);
  }
  void OnMusicCatalogReloaded() {
    if (jukebox_runtime_) jukebox_runtime_->ReloadCatalog();
  }

  // Captures nothing so even a worker detached after a shutdown timeout can never touch `this`.
  static doa4::jukebox_import::DecodeCallbacks MakeJukeboxDecoders() {
    doa4::jukebox_import::DecodeCallbacks cbs;
    cbs.decode_xma = [](std::span<const uint8_t> data, uint32_t sample_rate, uint32_t channels,
                        uint32_t block_size) -> std::optional<doa4::jukebox_import::DecodedPcm16> {
      rex::apu::XmaFormat fmt;
      fmt.codec = rex::apu::XmaCodec::kXma2;
      fmt.sample_rate = sample_rate;
      fmt.channels = channels;
      fmt.block_size = block_size;
      auto res = rex::apu::DecodeXmaBuffer(data, fmt);
      if (!res) return std::nullopt;
      doa4::jukebox_import::DecodedPcm16 out;
      out.samples = std::move(res->samples);
      out.sample_rate = res->sample_rate;
      out.channels = res->channels;
      return out;
    };
    cbs.decode_mp3 = [](const std::filesystem::path& mp3_path,
                        const doa4::jukebox_import::PcmFloatSink& sink) -> bool {
      if (!sink) return false;
      std::error_code ec;
      const uint64_t file_size = std::filesystem::file_size(mp3_path, ec);
      if (ec || file_size == 0u) return false;

      std::ifstream ifs(mp3_path, std::ios::binary);
      if (!ifs.is_open()) return false;

      // Skip leading ID3v2 header bytes before feeding FFmpeg's MP3 parser to avoid "Header missing" warnings.
      size_t skip_front = 0u;
      std::array<uint8_t, 10> hdr{};
      ifs.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
      const auto hdr_read = static_cast<size_t>(ifs.gcount());
      if (hdr_read == hdr.size()) {
        const auto tags = doa4::jukebox::containers::ParseId3Tags(
            std::span<const uint8_t>(hdr.data(), hdr_read), {});
        skip_front = tags.id3v2_size;
      }
      if (skip_front >= file_size) return false;

      // Trim trailing ID3v1 ("TAG", 128 bytes) and APEv1/v2 ("APETAGEX") tags when present so EOF is not fed metadata.
      uint64_t audio_end = file_size;
      auto load_le32 = [](const uint8_t* p) -> uint32_t {
        return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
      };
      for (int pass = 0; pass < 2; ++pass) {
        bool trimmed = false;
        if (audio_end - skip_front >= 128u) {
          std::array<uint8_t, 3> tag_sig{};
          ifs.clear();
          ifs.seekg(static_cast<std::streamoff>(audio_end - 128u), std::ios::beg);
          ifs.read(reinterpret_cast<char*>(tag_sig.data()), 3);
          if (ifs.gcount() == 3 && tag_sig[0] == 'T' && tag_sig[1] == 'A' && tag_sig[2] == 'G') {
            audio_end -= 128u;
            trimmed = true;
          }
        }
        if (!trimmed && audio_end - skip_front >= 32u) {
          std::array<uint8_t, 32> ape_ftr{};
          ifs.clear();
          ifs.seekg(static_cast<std::streamoff>(audio_end - 32u), std::ios::beg);
          ifs.read(reinterpret_cast<char*>(ape_ftr.data()), static_cast<std::streamsize>(ape_ftr.size()));
          if (ifs.gcount() == static_cast<std::streamsize>(ape_ftr.size()) &&
              std::memcmp(ape_ftr.data(), "APETAGEX", 8) == 0) {
            const uint32_t version = load_le32(ape_ftr.data() + 8);
            const uint32_t tag_size = load_le32(ape_ftr.data() + 12);
            const uint32_t flags = load_le32(ape_ftr.data() + 20);
            const bool is_footer = (flags & 0x20000000u) == 0u;
            const bool has_header = (flags & 0x80000000u) != 0u;
            if ((version == 1000u || version == 2000u) && is_footer && tag_size >= 32u) {
              const uint64_t total_ape = uint64_t(tag_size) + (has_header ? 32u : 0u);
              if (total_ape <= audio_end - skip_front) {
                audio_end -= total_ape;
                trimmed = true;
              }
            }
          }
        }
        if (!trimmed) break;
      }
      if (audio_end <= skip_front) return false;

      rex::apu::Mp3StreamDecoder decoder;
      if (!decoder.Open()) return false;

      ifs.clear();
      ifs.seekg(static_cast<std::streamoff>(skip_front), std::ios::beg);
      if (!ifs) return false;

      constexpr size_t kChunkBytes = 16u * 1024u;
      std::vector<uint8_t> chunk(kChunkBytes);
      std::vector<float> pcm;
      uint32_t sample_rate = 0u;
      uint32_t channels = 0u;
      bool decoded_any = false;
      uint64_t remaining = audio_end - skip_front;

      while (remaining > 0u) {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(kChunkBytes, remaining));
        ifs.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(want));
        const auto got = static_cast<size_t>(ifs.gcount());
        if (got == 0u) return false;
        remaining -= got;
        const bool is_last_chunk = (remaining == 0u);

        pcm.clear();
        auto dec_res = decoder.DecodeBytes(std::span<const uint8_t>(chunk.data(), got), pcm, sample_rate, channels);
        if (!dec_res) {
          if (is_last_chunk && decoded_any) {
            // Tolerate trailing non-ID3v1/APEv2 metadata or junk padding after valid audio has been decoded.
            break;
          }
          return false;
        }

        if (!pcm.empty() && sample_rate > 0u && channels > 0u) {
          const size_t frames = pcm.size() / channels;
          if (frames > 0u) {
            decoded_any = true;
            if (!sink(pcm.data(), frames, sample_rate, channels)) return false;
          }
        }
      }
      return decoded_any;
    };
    return cbs;
  }

  doa4::jukebox_import::Runner* MusicRunnerFor(doa4::jukebox::Game game) {
    switch (game) {
      case doa4::jukebox::Game::kDoaX2:
        return &doax2_music_runner_;
      case doa4::jukebox::Game::kDoa2u:
        return &doa2u_music_runner_;
      case doa4::jukebox::Game::kDoa3:
        return &doa3_music_runner_;
      case doa4::jukebox::Game::kDoa4:
      case doa4::jukebox::Game::kCount:
        return nullptr;
    }
    return nullptr;
  }

  bool StartMusicImport(doa4::jukebox::Game game, const std::filesystem::path& source,
                        const std::filesystem::path& user_data,
                        std::function<void()> on_done_not_cancelled = {}) {
    doa4::jukebox_import::Runner* runner = MusicRunnerFor(game);
    if (!runner) return false;
    const char* name = doa4::jukebox::GameDisplayName(game);
    if (source.empty() || user_data.empty()) {
      REXLOG_WARN("[doa4][JUKEBOX] {} music import refused: source or user data folder is empty", name);
      return false;
    }
    doa4::jukebox_import::Runner::RunRequest req;
    req.game = game;
    req.source = source;
    req.user_data = user_data;
    if (game == doa4::jukebox::Game::kDoaX2) {
      req.decoders = MakeJukeboxDecoders();
    }
    req.before_swap_release = [this](doa4::jukebox::Game g) { BeforeMusicSwapRelease(g); };
    req.after_swap = [this, art_src = source, art_ud = user_data](doa4::jukebox::Game g) {
      AfterMusicSwap(g);
      // Best-effort copyright-safe splash art refresh from the user's own local source.
      doa4::jukebox_art::EnsureGameSplashArtCached(g, art_src, art_ud, true);
    };
    req.post = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    req.on_result = [this, name, on_done = std::move(on_done_not_cancelled)](
                        const doa4::jukebox_import::MusicResult& res) {
      if (res.outcome == doa4::jukebox_import::MusicOutcome::kReady) {
        REXLOG_INFO("[doa4][JUKEBOX] {} music import ready ({} tracks)", name, res.tracks_imported);
        OnMusicCatalogReloaded();
      } else if (res.outcome == doa4::jukebox_import::MusicOutcome::kCancelled) {
        REXLOG_INFO("[doa4][JUKEBOX] {} music import cancelled", name);
        return;
      } else {
        REXLOG_WARN("[doa4][JUKEBOX] {} music import failed: {}", name, res.detail);
      }
      if (on_done) on_done();
    };
    if (!runner->Start(std::move(req))) {
      REXLOG_WARN("[doa4][JUKEBOX] {} music import not started: already busy", name);
      return false;
    }
    REXLOG_INFO("[doa4][JUKEBOX] {} music import started from {}", name, doa4::Utf8(source));
    return true;
  }

  void StartSuitsFromUi(const std::filesystem::path& game_root, int workers, bool do_costumes, bool do_music,
                        const std::filesystem::path& source, bool is_menu) {
    if (!do_costumes && !do_music) return;
    RememberSuitsSource(source);
    auto resume_if_first_run = [this, is_menu] {
      if (!is_menu && needs_setup_) {
        PostToUI([this] { ResumeFromSetup(); });
      }
    };
    auto start_costumes = [this, game_root, workers, source, is_menu, resume_if_first_run] {
      doa4::suits_import::Flow* flow = is_menu ? menu_suits_flow_.get() : suits_flow_.get();
      if (!flow || flow->busy() || flow->stage() != doa4::suits_import::Stage::kChoose || flow->source() != source) {
        if (!flow || !flow->busy()) resume_if_first_run();
        return;
      }
      if (doa4::vanilla::Running()) {
        REXLOG_INFO("[doa4][SUITS] chained import skipped: {}", doa4::vanilla::kOffText);
        resume_if_first_run();
        return;
      }
      if (SessionLocked() || !doa4::online_view::Describe(OnlineViewIn(false)).suits_import_enabled) {
        REXLOG_INFO("[doa4][SUITS] chained import skipped: online state changed");
        resume_if_first_run();
        return;
      }
      const std::filesystem::path ud = UserData();
      if (game_root.empty() || ud.empty()) {
        REXLOG_INFO("[doa4][SUITS] import refused: game files or user data folder is not known yet");
        resume_if_first_run();
        return;
      }
      REXLOG_INFO("[doa4][SUITS] import: game files {}, user data {}", doa4::Utf8(game_root), doa4::Utf8(ud));
      flow->Start(game_root, ud, workers);
    };
    if (!do_music) {
      doax2_music_runner_.Reset();
      start_costumes();
      return;
    }
    const bool started = StartMusicImport(
        doa4::jukebox::Game::kDoaX2, source, UserData(),
        do_costumes ? std::function<void()>(std::move(start_costumes)) : std::function<void()>{});
    if (!started && !is_menu && !doax2_music_runner_.busy() && (!suits_flow_ || !suits_flow_->busy())) {
      resume_if_first_run();
    }
  }

  // Shared gate for async chained DOA2U costume starts (MenuDialog & kFirstRun) so Rule R60 holds in all lobby/session states.
  std::string Doa2uChainedImportDisabledWhy() {
    const doa4::online_view::In in = OnlineViewIn(false);
    doa4::online_view::Doa2uImportGate gate;
    gate.flow = doa2u_flow_ != nullptr;
    gate.windows = doa4::doa2u_import::kWindows;
    gate.busy = gate.flow && doa2u_flow_->busy();
    gate.doa3_import_busy = Doa3ImportBusy();
    gate.vanilla = doa4::vanilla::Running();
    gate.session_locked = doa4::online_view::LockedInSession(doa4::online_view::Control::kExtras, SessionLocked());
    gate.online = &in;
    gate.lobby = Doa2uLobby();
    return doa4::online_view::Doa2uImportDisabledWhy(gate);
  }

  void StartDoa2uFromMenu(bool do_costumes, bool do_stages, bool do_music, const std::filesystem::path& source) {
    if (!do_costumes && !do_stages && !do_music) return;
    RememberDoa2uSource(source);
    const std::filesystem::path game_root = SuitsGameRoot();
    const bool do_python = do_costumes || do_stages;
    auto start_python = [this, game_root, source, do_costumes, do_stages] {
      if (!doa2u_flow_ || doa2u_flow_->busy() || doa2u_flow_->stage() != doa4::doa2u_import::Stage::kChoose ||
          doa2u_flow_->source() != source) {
        return;
      }
      const std::string why = Doa2uChainedImportDisabledWhy();
      if (!why.empty()) {
        REXLOG_INFO("[doa4][DOA2U-IMPORT] chained import skipped: {}", why);
        return;
      }
      const std::filesystem::path ud = UserData();
      if (game_root.empty() || ud.empty()) {
        REXLOG_INFO("[doa4][DOA2U-IMPORT] import refused: game files or user data folder is not known yet");
        return;
      }
      REXLOG_INFO("[doa4][DOA2U-IMPORT] import (costumes={}, stages={}): game files {}, user data {}",
                  do_costumes, do_stages, doa4::Utf8(game_root), doa4::Utf8(ud));
      doa2u_flow_->Start(game_root, ud, ExeFolder(), do_costumes, do_stages);
    };
    if (!do_music) {
      doa2u_music_runner_.Reset();
      start_python();
      return;
    }
    StartMusicImport(doa4::jukebox::Game::kDoa2u, source, UserData(),
                     do_python ? std::function<void()>(std::move(start_python)) : std::function<void()>{});
  }

  void StartDoa3FromMenu(bool do_costumes, bool do_music, const std::filesystem::path& source) {
    if (!do_costumes && !do_music) return;
    RememberDoa3Source(source);
    const std::filesystem::path game_root = SuitsGameRoot();
    auto start_costumes = [this, game_root, source] {
      if (!doa3_flow_ || doa3_flow_->busy() || doa3_flow_->stage() != doa4::doa3_import::Stage::kChoose ||
          doa3_flow_->source() != source) {
        return;
      }
      const doa4::online_view::In in = OnlineViewIn(false);
      doa4::online_view::Doa3ImportGate gate;
      gate.flow = true;
      gate.windows = doa4::doa3_import::kWindows;
      gate.busy = doa3_flow_->busy();
      gate.doa2u_import_busy = Doa2uImportBusy();
      gate.vanilla = doa4::vanilla::Running();
      gate.session_locked = doa4::online_view::LockedInSession(doa4::online_view::Control::kExtras, SessionLocked());
      gate.online = &in;
      gate.lobby = Doa2uLobby();
      const std::string why = doa4::online_view::Doa3ImportDisabledWhy(gate);
      if (!why.empty()) {
        REXLOG_INFO("[doa4][DOA3-IMPORT] chained import skipped: {}", why);
        return;
      }
      const std::filesystem::path ud = UserData();
      if (game_root.empty() || ud.empty()) {
        REXLOG_INFO("[doa4][DOA3-IMPORT] import refused: game files or user data folder is not known yet");
        return;
      }
      REXLOG_INFO("[doa4][DOA3-IMPORT] import: game files {}, user data {}", doa4::Utf8(game_root), doa4::Utf8(ud));
      doa3_flow_->Start(game_root, ud, ExeFolder());
    };
    if (!do_music) {
      doa3_music_runner_.Reset();
      start_costumes();
      return;
    }
    StartMusicImport(doa4::jukebox::Game::kDoa3, source, UserData(),
                     do_costumes ? std::function<void()>(std::move(start_costumes)) : std::function<void()>{});
  }

  void EndJukeboxImports() {
    auto stop_one = [](const char* name, doa4::jukebox_import::Runner& runner) {
      const bool busy = runner.busy();
      if (busy) REXLOG_INFO("[doa4][JUKEBOX] {} music import running at shutdown: cancelling", name);
      const bool joined = runner.Shutdown(std::chrono::milliseconds(5000));
      if (!joined) {
        REXLOG_WARN("[doa4][JUKEBOX] {} music import worker did not stop within 5000 ms: detached", name);
      } else if (busy) {
        REXLOG_INFO("[doa4][JUKEBOX] {} music import stopped", name);
      }
    };
    stop_one("DOAX2", doax2_music_runner_);
    stop_one("DOA2U", doa2u_music_runner_);
    stop_one("DOA3", doa3_music_runner_);
    const bool sc_busy = storage_compact_runner_.busy();
    if (sc_busy) REXLOG_INFO("[doa4][STORAGE] optimizer running at shutdown: cancelling");
    storage_compact_runner_.Shutdown();
    if (sc_busy) REXLOG_INFO("[doa4][STORAGE] optimizer stopped");
  }

  void StartStorageOptimization() {
    if (storage_compact_runner_.busy() || Doa2uImportBusy() || Doa3ImportBusy() ||
        (menu_suits_flow_ && menu_suits_flow_->busy()) || doax2_music_runner_.busy() ||
        doa2u_music_runner_.busy() || doa3_music_runner_.busy()) {
      return;
    }
    const std::filesystem::path ud = UserData();
    if (ud.empty()) return;
    doa4::storage_compact::Runner::Request req;
    req.user_data = ud;
    req.decoders = MakeJukeboxDecoders();
    req.before_music_swap = [this](doa4::jukebox::Game g) { BeforeMusicSwapRelease(g); };
    req.after_music_swap = [this](doa4::jukebox::Game g) { AfterMusicSwap(g); };
    auto on_done = [this](const doa4::storage_compact::Result& res) {
      PostToUI([this, res] {
        storage_cache_valid_ = false;
        if (res.outcome == doa4::storage_compact::Outcome::kReady) {
          REXLOG_INFO("[doa4][STORAGE] {}", res.detail);
          if (res.music_changed) OnMusicCatalogReloaded();
        } else if (res.outcome == doa4::storage_compact::Outcome::kCancelled) {
          REXLOG_INFO("[doa4][STORAGE] optimization cancelled");
        } else {
          REXLOG_WARN("[doa4][STORAGE] optimization failed: {}", res.detail);
        }
      });
    };
    if (storage_compact_runner_.Start(req, std::move(on_done))) {
      REXLOG_INFO("[doa4][STORAGE] started unified storage optimization");
    }
  }

  doa4::storage_compact::StorageSummary CachedStorageSummary() {
    const uint64_t now = ReadyNowMs();
    if (!storage_cache_valid_ || (now - storage_cache_ms_) > 1500u) {
      storage_cache_ = doa4::storage_compact::InspectStorage(UserData());
      storage_cache_ms_ = now;
      storage_cache_valid_ = true;
    }
    return storage_cache_;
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

  const std::filesystem::path& UserData() const {
    if (!user_data_.empty()) return user_data_;
    static std::filesystem::path fallback;
    fallback = REX_PATHS().user_root.Get();
    return fallback;
  }

  // Esc menu, Game tab: choose another location (used from the next start).
  void ChangeGameFiles() {
    if (setup_ || portable_dialog_) return;
    REXLOG_INFO("[doa4][SETUP] change screen opened");
    OpenSetup(doa4::SetupHost::Mode::kChange, "", [this](const std::filesystem::path& folder) {
      return SaveGameFiles(folder);
    });
  }

  void CloseSetup() {
    setup_open_.store(static_cast<bool>(portable_dialog_), std::memory_order_release);
    StopSetupTestTick();  // joined before the dialog dies; the timer only posts (never waits for the UI thread), so this cannot deadlock
    setup_.Reset();
  }

  void ClosePortableDialog() {
    setup_open_.store(static_cast<bool>(setup_), std::memory_order_release);
    portable_dialog_.Reset();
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
        PostToUI([this] {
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
    rex::ui::IUISystem* ui = FindUI();
    if (!ui || !ui->HasWindow()) return;
    doa4::SetupHost host;
    host.mode = mode;
    host.hwnd = OwnerWindow();
    host.reason = std::move(reason);
    host.current = game_files_;
    host.default_extract_dir =
        doa4::portable::IsDirWritable(ExeFolder()) ? (ExeFolder() / "game") : std::filesystem::path{};
    host.defer = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    host.post = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    host.done = std::move(done);
    host.close = [this, mode] {
      if (mode == doa4::SetupHost::Mode::kFirstRun) {
        REXLOG_INFO("[doa4][SETUP] quit from the setup screen");
        needs_setup_ = false;
        rex::app::RequestShutdown(0);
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
    if (mode == doa4::SetupHost::Mode::kFirstRun || mode == doa4::SetupHost::Mode::kSuitsOffer) {
      host.suits_music = &doax2_music_runner_;
      host.suits_want_costumes = &doax2_want_costumes_;
      host.suits_want_music = &doax2_want_music_;
      host.suits_costumes_enabled = !doa4::vanilla::Running();
      host.suits_costumes_disabled_text =
          doa4::vanilla::Running() ? std::string(doa4::vanilla::kOffText) : std::string();
      host.suits_start = [this](bool do_costumes, bool do_music, const std::filesystem::path& source) {
        StartSuitsFromUi(SuitsGameRoot(), 0, do_costumes, do_music, source, /*is_menu=*/false);
      };
    }
    if (mode == doa4::SetupHost::Mode::kFirstRun || mode == doa4::SetupHost::Mode::kDoa2uOffer) {
      host.doa2u = EnsureDoa2uFlow();  // the DOA2U section or offer (the app's one flow, borrowed)
      host.stage_textures = StageTextures(false);
      host.doa2u_again = [this] {  // "Import the DOA2U costumes and stages again": the saved source, in the background
        if (doa2u_flow_ && doa4::doa2u_import::StartAllowed(Doa2uLobby())) {
          doa2u_flow_->Start(game_files_, UserData(), ExeFolder());
        }
        ResumeFromSetup();
      };
      host.doa2u_skip = [this] {  // "Start without importing": pending cleared, not offered again
        SaveDoa2uImportPending(false);
        ResumeFromSetup();
      };
    }
    if (mode == doa4::SetupHost::Mode::kFirstRun) {
      host.doa2u_music = &doa2u_music_runner_;
      host.doa2u_want_costumes = &doa2u_want_costumes_;
      host.doa2u_want_stages = &doa2u_want_stages_;
      host.doa2u_want_music = &doa2u_want_music_;
      host.doa2u_costumes_enabled = doa4::doa2u_import::kWindows && !doa4::vanilla::Running();
      host.doa2u_costumes_disabled_text =
          !doa4::doa2u_import::kWindows ? std::string(doa4::doa2u_import::kUnsupportedLine)
          : doa4::vanilla::Running()    ? std::string(doa4::vanilla::kOffText)
                                        : std::string();
    }
    if (mode == doa4::SetupHost::Mode::kDoa3Offer) {
      host.doa3 = EnsureDoa3Flow();  // the DOA3 offer only (Q1=A: omitted from kFirstRun)
      host.doa3_again = [this] {     // "Import the DOA3 costumes again": the saved source, in the background
        if (doa3_flow_ && doa4::doa3_import::StartAllowed(Doa2uLobby()) && !Doa2uImportBusy()) {
          doa3_flow_->Start(game_files_, UserData(), ExeFolder());
        }
        ResumeFromSetup();
      };
      host.doa3_skip = [this] {  // "Start without DOA3 costumes": pending cleared, not offered again
        SaveDoa3ImportPending(false);
        ResumeFromSetup();
      };
    }
    setup_open_.store(true, std::memory_order_release);
    setup_.Attach(ui, std::make_unique<doa4::SetupDialog>(ui, std::move(host)));
    StartSetupTestTick();
  }

  // Saves the chosen folder as doa4_game_files (the file, then the cvar the
  // Game tab reads). Returns "" or the failure, which is also logged; after a
  // first-run failure the game still starts with the folder, and the setup
  // screen opens again next time. Saved with forward slashes, so the toml
  // stays readable when an older build (whose F4 "Save to config" wrote
  // strings unescaped) saves it again, and easy to edit by hand.
  std::string SaveGameFiles(const std::filesystem::path& folder) {
    const std::string text = doa4::portable::FormatSavedPath(ExeFolder(), folder);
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
  std::string SaveSuitsSource(const std::filesystem::path& source) {
    const std::string text = doa4::Utf8Generic(source);
    const std::string error = doa4::SaveTomlKey(ConfigPath(), "doa4_suits_source", doa4::TomlString(text));
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_suits_source", text);
      REXLOG_INFO("[doa4][SUITS] saved doa4_suits_source = {}", text);
    } else {
      REXLOG_WARN("[doa4][SUITS] could not save doa4_suits_source ({})", error);
    }
    return error;
  }

  // The DOA2U import's two settings (one-pick spec 4.6), saved like doa4_suits_import_pending: the Flow's save_pending and
  // save_source effects, and the offer's "Start without importing". The source is saved with forward slashes, as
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

  std::string SaveDoa3ImportPending(bool pending) {
    const std::string error =
        doa4::SaveTomlKey(ConfigPath(), "doa4_doa3_import_pending", pending ? "true" : "false");
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_doa3_import_pending", pending ? "true" : "false");
      REXLOG_INFO("[doa4][DOA3-IMPORT] saved doa4_doa3_import_pending = {}", pending ? "true" : "false");
    } else {
      REXLOG_WARN("[doa4][DOA3-IMPORT] could not save doa4_doa3_import_pending ({})", error);
    }
    return error;
  }
  std::string SaveDoa3Source(const std::filesystem::path& source) {
    const std::string text = doa4::Utf8Generic(source);
    const std::string error = doa4::SaveTomlKey(ConfigPath(), "doa4_doa3_source", doa4::TomlString(text));
    if (error.empty()) {
      rex::cvar::SetFlagByName("doa4_doa3_source", text);
      REXLOG_INFO("[doa4][DOA3-IMPORT] saved doa4_doa3_source = {}", text);
    } else {
      REXLOG_WARN("[doa4][DOA3-IMPORT] could not save doa4_doa3_source ({})", error);
    }
    return error;
  }

  std::filesystem::path ConfigPath() const {
    return ExeFolder() / (std::string(GetName()) + ".toml");
  }

 protected:
  // ---- ReXGlue v0.13 TitleApp lifecycle hooks ------------------------------------------------------------------------

  rex::AppSysRequirements GetRequirements() const override {
    rex::AppSysRequirements needs = TitleApp::GetRequirements();
    needs.graphics_family = rex::GraphicsFamily::kAny;
    return needs;
  }

  void OnRegisterModules(std::vector<rex::IModule*>& modules) override {
    TitleApp::OnRegisterModules(modules);
    modules.push_back(&native_graphics_provider_);
  }

  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    // Wait for the previous instance after "Restart now" before reading config or touching update files.
    doa4_wait_for_previous_instance();
    // An update that was cut off is finished or undone here, before anything else runs; and any interrupted downloads go.
    update_start_ = doa4::updater::CleanUpAtStart(doa4::updater::ExeDir());
    if (update_start_.relaunch) StartAgainAfterRepair();
#if defined(_WIN32)
    if (doa4::doa2u_importer::GameReleasePin()) {
      doa2u_cleanup_notes_ = doa4::doa2u_importer::CleanUpAtStart(doa4::updater::ExeDir());
    }
#endif
    if (doa4::doa2u_importer::UpscalerPin()) {
      for (std::string& note : doa4::doa2u_importer::CleanUpAtStart(doa4::doa2u_importer::kUpscalerPackage, doa4::updater::ExeDir())) {
        doa2u_cleanup_notes_.push_back(std::move(note));
      }
    }
    portable_cleanup_notes_ = doa4::portable::CleanUpMigratingAtStart(ExeFolder());
    // A mistake in dead_or_alive_4.toml is repaired BEFORE anything reads the file: App::Init loads it right after this
    // function returns (SDK app.cpp), and one mistake makes it drop every setting (doa4_config.h, RepairConfigAtStart).
    config_repair_ = doa4::RepairConfigAtStart(ConfigPath());
    // Register v0.8 -> v0.13 setting aliases and DOA4 local cvars BEFORE App::Init loads dead_or_alive_4.toml and CLI.
    doa4::sdk::RegisterSettingsAndAliases();
    if (config_repair_.use_text) {
      doa4::sdk::LoadAllSettingsFromText(config_repair_.text);  // the file could not be repaired and will be ignored
    } else {
      doa4::sdk::LoadLocalCvarsFromToml(ConfigPath());
    }
    // A "move to portable" that a kill or a power cut ended: the settings must name the folder the files are in.
    for (std::string& note : doa4::portable::FinishInterruptedMove(ExeFolder(), [this](bool user_data) {
           rex::cvar::SetFlagByName(user_data ? "doa4_user_data" : "doa4_game_files", user_data ? "" : "game");
           return SaveMovedFolder(user_data);
         })) {
      portable_cleanup_notes_.push_back(std::move(note));
    }
    for (const rex::CLIOption& opt : GetCommandLine().GetOptions()) {
      if (doa4::sdk::IsLocalCvar(opt.name)) {
        rex::cvar::SetFlagByName(opt.name, opt.value ? *opt.value : "true");
      }
    }

    // DOA4 title-layer defaults (overridden by TOML, env, or CLI).
    (void)settings.SetText(rex::SettingLayer::kTitle, "ui.title", doa4::display::kWindowTitle);
    (void)settings.SetText(rex::SettingLayer::kTitle, "ui.fullscreen", "false");
    (void)settings.SetText(rex::SettingLayer::kTitle, "ui.video_mode_width", "1280");
    (void)settings.SetText(rex::SettingLayer::kTitle, "ui.video_mode_height", "720");
    (void)settings.SetText(rex::SettingLayer::kTitle, "apu.limiter", "true");
    // Metal allocates and resolves all attachments at the draw scale.
    // Keep the shared pitch and clear calculations in the same units.
#if defined(__APPLE__)
    constexpr auto scale_threshold = "0";
#else
    constexpr auto scale_threshold = "320";
#endif
    (void)settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.draw_resolution_scale_threshold",
                           scale_threshold);
    (void)settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.gpu_upload_prefetch", "true");
    // Restore 0.3.8 default: snapshots learned dynamic VBs at VdSwap and excludes them from
    // PrefetchFrameUploads so CPU workers cannot race GPU tile draws (e.g. Experimental Playground).
    (void)settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.gpu_submit_snapshot", "true");
    (void)settings.SetText(rex::SettingLayer::kTitle, "gpu.driver",
                           doa4::native_render::kDriverName);

    // Resolve the player's base user_data_ folder (CLI --user_data_root/--app.user_root, else doa4_user_data, else
    // portable <exe_dir>/user or legacy fallback) BEFORE kInitOnly freezes app.user_root and app.cache_root.
    const rex::CLIArgList& cli = GetCommandLine();
    const std::optional<std::string_view> cli_ud =
        cli.Get("app.user_root") ? cli.Get("app.user_root") : cli.Get("user_data_root");
    const bool cli_ud_set = cli_ud.has_value() && !cli_ud->empty();
    const std::optional<std::string_view> cli_cache =
        cli.Get("app.cache_root") ? cli.Get("app.cache_root")
        : cli.Get("cache_root")   ? cli.Get("cache_root")
                                  : cli.Get("cache_path");
    const bool cli_cache_set = cli_cache.has_value() && !cli_cache->empty();
    doa4::portable::UserDataInputs ud_in;
    ud_in.exe_dir = ExeFolder();
    ud_in.legacy_dir = rex::platform::GetUserFolder() / std::string(GetName());
    ud_in.cli_dir = cli_ud_set ? doa4::PathFromUtf8(*cli_ud) : std::filesystem::path{};
    ud_in.saved_dir = doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_user_data"));
    ud_in.exe_writable = doa4::portable::IsDirWritable(ud_in.exe_dir);
    ud_in.portable_has_content = doa4::portable::DirHasContent(ud_in.exe_dir / "user");
    ud_in.legacy_has_content = doa4::portable::DirHasContent(ud_in.legacy_dir);
    ud_in.prefer_legacy = doa4::launcher::Detected(std::getenv("RECOMPLAUNCHER"));
    const doa4::portable::UserDataDecision ud = doa4::portable::ResolveUserData(ud_in);
    user_data_ = ud.path;
    user_data_source_ = ud.source;
    used_legacy_fallback_ = ud.used_legacy_fallback;
    if (ud.source == doa4::gamefiles::UserDataSource::kSaved) {
      (void)REX_PATHS().user_root.Set(rex::SettingLayer::kFile, ud.path);
    } else if (ud.source == doa4::gamefiles::UserDataSource::kDefault) {
      (void)REX_PATHS().user_root.Set(rex::SettingLayer::kTitle, ud.path);
    }

    // Record relaunch markers before clearing them, and peek DOA4_NP_HANDOFF early so a valid online session can redirect
    // app.user_root to <U>/netplay/session (keeping app.cache_root at the player's cache) before kInitOnly freezes.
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
      after_session_ = AfterSession();
    }
    if (const char* t = std::getenv("DOA4_NP_TEST_DIR"); t && *t) test_dir_ = doa4::PathFromUtf8(t);

#if defined(_WIN32)
    if (const wchar_t* h = _wgetenv(L"DOA4_NP_HANDOFF"); h && *h) {
#else
    if (const char* h = std::getenv("DOA4_NP_HANDOFF"); h && *h) {
#endif
      had_handoff_ = true;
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
      unsetenv("DOA4_NP_HANDOFF");
#endif
      UnpackHandoffEarly(path, cli_cache_set);
    }

    return TitleApp::OnConfigure(settings);
  }

  rex::Result<void> OnInit() override {
    if (auto base = TitleApp::OnInit(); !base) {
      return base;
    }
    active_app_ = this;

    if (doa4::native_render::IsNativeDriverName(GetGraphics().GetDriverName())) {
      REXLOG_INFO("[doa4][NATIVE] native graphics driver active");
    }

    // Ensure audio soft limiter matches apu.limiter (DOA4 default true).
    if (auto* audio = REX_INTERFACE(rex::netplay::IAudioTitleControl)) {
      audio->SetLimiterEnabled(rex::cvar::Query<bool>("audio_limiter"));
    }

    // The dot-product NaN redirect is compile-time, and the build id hashes bytes, not features: this line says
    // whether this exe has it (netplay phase 1, Task 1; the gate reads it from every run's game.log).
    REXLOG_INFO("[doa4][LIFE] dot products: canonical NaN {}", doa4::np::DotProductSelfTest());
    // The netplay release identity (CMakeLists.txt: DOA4_RELEASE_*; "dev" for local builds).
    REXLOG_INFO("[doa4][LIFE] version {} ({} releases of {})", DOA4_RELEASE_TAG, DOA4_RELEASE_CHANNEL, DOA4_RELEASE_REPO);
    // The machine's processor and memory (the GPU has its own "DXGI adapter" lines): a slowdown report needs both.
    REXLOG_INFO("[doa4][LIFE] cpu: {}", doa4::cpu_info::LogLine(doa4::cpu_info::Read()));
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
    {
      STARTUPINFOW si{};
      si.cb = sizeof si;
      GetStartupInfoW(&si);
      REXLOG_INFO("[doa4][LIFE] started show_window={}", (si.dwFlags & STARTF_USESHOWWINDOW) ? int(si.wShowWindow) : -1);
    }
#endif
    NetplayAtStart();

    for (const std::string& note : portable_cleanup_notes_) {
      REXLOG_INFO("[doa4][PORTABLE] start-up clean-up: {}", note);
    }
    if (const char* note = std::getenv(kUpdateNoteEnv); note && *note) {  // from the process that made the repair
      REXLOG_WARN("[doa4][UPDATE] start-up: {} The game was started again.", note);
#if defined(_WIN32)
      _putenv_s(kUpdateNoteEnv, "");  // not for our own children
#else
      unsetenv(kUpdateNoteEnv);
#endif
    }
    for (const std::string& note : update_start_.notes) REXLOG_WARN("[doa4][UPDATE] start-up: {}", note);
    static constexpr const char* kSource[] = {"--user_data_root", "doa4_user_data", "default"};
    REXLOG_INFO("[doa4][SETUP] user data: {} ({}{}), cache {}", doa4::Utf8(user_data_),
                kSource[int(user_data_source_)], used_legacy_fallback_ ? ", legacy fallback" : "",
                doa4::Utf8(REX_PATHS().cache_root.Get()));

    if (launch_refused_) {
      REXLOG_WARN("[doa4][NET] the runtime is not built: this process quits (the offline relaunch runs instead)");
      rex::app::RequestShutdown(0);
      return {};
    }

    SetUpUiAndHotkeys();
    if (!update_start_.complete && !had_handoff_ && HasUIWindow() && !update_start_.notes.empty()) {
      FindUI()->ShowMessage(rex::MessageType::kError, "The update is not complete", update_start_.notes.front());
    }
    TellAboutConfigRepair();
    FinalizeStartPaths();
    return {};
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    if (auto base = TitleApp::OnTitleLaunch(title); !base) {
      return base;
    }
#if defined(DOA4_ROLLBACK)
    // Rollback exe (plan R-6): the store map and the save view go on here, after TitleState::Load initialized guest
    // memory and before TitleState::Launch starts the APU/XMA/GPU/main threads. A refusal ends the process with exit
    // code 70 and no dialog.
    if (!doa4::rb::EnableAtKernelInit(&title)) {
      doa4::rb::RefuseAndExit();
    }
#endif

    // ---- Phase 1 (OnPostLoadXexImage): XEX is mapped, before any guest code runs ----
    REXLOG_INFO("[doa4][LIFE] OnPostLoadXexImage: XEX mapped into guest memory");
    // Unmodified retail XEX costume maxima (costume_lists::kMax, 25 bytes): capture unconditionally before
    // SetUpExtras / SetUpSuits so both offline play and DOA ONLINE rooms know exact retail_max[c] for the
    // per-character RANDOM costume slot (without emitting [RPO] log lines offline).
    if (const uint8_t* kmax = title.GetMembase().TranslateVirtual<uint8_t*>(doa4::costume_lists::kMax)) {
      doa4::random_costume_slot::SetRetailMax(std::span<const uint8_t>(kmax, doa4::costumes::kCharCount));
    }
    if (doa4::rp::Get().mode == doa4::rp::Mode::kOnline) CaptureRetailCostumeMax(title);
    launcher_ = doa4::launcher::Detected(std::getenv("RECOMPLAUNCHER"));
    if (launcher_) REXLOG_INFO("[doa4][UPDATE] started by RecompLauncher: the game's own update check is off");
    DumpGuestStrings(title);
    // Keeps fighter data out of low addresses (Ryu Hayabusa / Brad Wong crash).
    doa4::ReserveLowGuestMemory(title);
    {
      const char* np_mode = std::getenv("DOA4_NP");
      kind_ = doa4::colour_costumes::KindOf(session_.has_value(), np_mode ? np_mode : "");
      np_mode_ = np_mode ? np_mode : "";
    }
    SetUpExtras(title);
    SetUpSnapshotWatcher();
    if (rex::cvar::SetFlagByName("async_shader_compilation", "false")) {
      REXLOG_INFO("[doa4][GPU] async_shader_compilation=false (no skipped draws on a pipeline's first use)");
    } else {
      REXLOG_WARN("[doa4][GPU] failed to set async_shader_compilation cvar");
    }
    BuildExtrasCopies(title);
    StartNetplaySession(title);
    doa4::rp::AtStart(UserData(), session_.has_value());
    doa4::ta_tag_all::SetLocalRecordsDir(UserData());
    doa4::easy_lb::SetStorageDir(UserData());
    doa4::ta_tag_all::SetLocalPlayerName(rex::cvar::Query<std::string>("doa4_player_name"));
    doa4::ta_tag_all::InstallLocalNameHook();
    doa4::motto::SetLocalMotto(rex::cvar::Query<std::string>("doa4_motto"));
    const bool skip_intro = rex::cvar::Query<bool>("doa4_skip_intro");
    doa4::intro_skip::Arm(skip_intro);
    REXLOG_INFO("[doa4][INTRO] skip the intro: {} (doa4_skip_intro at start-up){}", skip_intro ? "on" : "off",
                doa4::np::Active() ? "; a session runs: its movie gate decides" : "");
    auto* file_times = REX_INTERFACE(rex::netplay::IFileTimes);
    if (const uint64_t ft = file_times ? file_times->GetFixedTimestamp() : 0) {
      REXLOG_INFO("[doa4][LIFE] file times: every file reports {:016X}", ft);
    } else {
      REXLOG_INFO("[doa4][LIFE] file times: the real ones");
    }

    // ---- Phase 2 (OnPostSetup): mounts, title word, costumes, GPU/photo hooks ----
    REXLOG_INFO("[doa4][LIFE] OnPostSetup: runtime ready");
    for (const std::string& note : doa2u_cleanup_notes_) {
      REXLOG_INFO("[doa4][DOA2U-IMPORT] start-up clean-up: {}", note);
    }
    if (const char* change = std::getenv("DOA4_SETUP_CHANGE_TEST"); change && change[0] == '1') {
      PostToUI([this] { ChangeGameFiles(); });
    }
    MountCacheDevice(title);
    SetUpTitleWord(title);
    SetUpStageProcess();
    CompleteStageSwap();  // before Install, which keeps the stages' files open for the whole run
    stages_listed_ = doa4::doa2u_stages::Install(
        title.GetFileSystem(), std::filesystem::absolute(title.GetTitlePaths().game_root.Get()),
        title.GetMembase().TranslateVirtual<uint8_t*>(0), [this] { return InstalledStages(); });
    stages_swap_done_ = true;  // whatever the outcome
    doa4::rpo::live::SetLocalDoa2uStages(doa4::doa2u_stages::LocalStageDigests());
    SetUpButtonPrompts(title);  // after the title word (served over its spr.afs), before SetUpSuits (whose labels go on top)
    SetUpStageThumbs(title);    // real DOA2U Stage Select cards into Sheet 8 (spStgN/spStgW), before SetUpLabels
    StartDoa2uImportTestSeam();
    StartDoa3ImportTestSeam();
    SetUpSuits(title);
    if (rex::app::IsShutdownRequested()) {
      startup_shutdown_abort_ = true;
      return std::unexpected(rex::Error(rex::ErrorCategory::kRuntime, "startup canceled by shutdown request"));
    }
    if (!jukebox_runtime_) jukebox_runtime_ = std::make_unique<doa4::jukebox::Runtime>();
    jukebox_runtime_->Initialize(SuitsGameRoot(), UserData(), REX_INTERFACE(rex::apu::IAudioSystem));
    StartJukeboxArtBackfill();
    doa4::jukebox::SetActiveRuntime(jukebox_runtime_.get());
    doa4::jukebox::SetOpenUiCallback([this] { PostToUI([this] { OpenJukebox(); }); });
    doa4::jukebox::SetSettingsRowVisibilityCallback([this](bool want) {
      PostToUI([this, want] { SetJukeboxSettingsLabelOverlay(want); });
    });
    doa4_file_readers_log("start-up");
    doa4::rpo::live::SetFriendNoticePrefs(rex::cvar::Query<bool>("doa4_friends_notices"),
                                          rex::cvar::Query<bool>("doa4_friends_online_notices"));
    doa4::rp::OnlineStart(UserData(), session_.has_value());
    last_p2p_session_active_ = InOnlineSession();
    doa4::rpo::live::SetP2pSessionActive(last_p2p_session_active_);
    StartRetailUpnp();
    doa4::rpo::rollback::SetPeekLocalPad(
        [this](uint32_t user, doa4::rpo::rb_core::RawPadSnapshot* out) { return PeekLocalPad(user, out); });
    StartThreadSnapshotter();
    StartTestLobbyWatch();
    {
      auto* xenos = REX_INTERFACE(rex::gpu::IXenosTitleControl);
      const bool native_gfx = doa4::native_render::IsNativeDriverName(GetGraphics().GetDriverName());
      if (native_gfx) {
        doa4_idle_waits_attach_native();
      } else {
        doa4_idle_waits_attach(xenos);
      }
      doa4_cloth_native_log();
      doa4_worker_native_log();
      if (rex::cvar::HasNonDefaultValue("readback_resolve")) {
        doa4::photo::InstallReadbackCommandProcessor(nullptr, false);
        REXLOG_INFO("[doa4][GPU] readback_resolve={} (user override; on-demand toggle off)",
                    rex::cvar::Query<std::string>("readback_resolve"));
      } else {
        doa4::photo::InstallReadbackCommandProcessor(native_gfx ? nullptr : xenos,
                                                     !native_gfx && xenos != nullptr);
        if (native_gfx) {
          REXLOG_INFO("[doa4][GPU] readback_resolve=native (handled directly by doa4_native)");
        } else {
          REXLOG_INFO("[doa4][GPU] readback_resolve=none (on-demand 'some' during photo/snapshot capture)");
        }
      }
    }
#if !defined(__APPLE__)
    StartUpdateNotice();
#endif
    StartImportNotice();

    // ---- Phase 3 (OnPreLaunchModule): final guard and lagtrace before main guest thread ----
    if (launch_refused_) {
      REXLOG_WARN("[doa4][NET] module launch refused: the session start was aborted; this process ends now");
      rex::GetLogger().Flush();
#if defined(_WIN32)
      TerminateProcess(GetCurrentProcess(), 0);
#else
      _exit(0);
#endif
    }
    REXLOG_INFO("[doa4][LIFE] OnPreLaunchModule: about to spawn main guest thread");
    doa4::lagtrace::Start(ExeFolder());
    return {};
  }

  void OnRun() override {
    TitleApp::OnRun();
    doa4::rpo::rollback::Shutdown();
#if defined(DOA4_ROLLBACK)
    // T15 (ledger R214 K3): stop the rollback driver cleanly before TitleApp::OnStop unloads the title.
    doa4::rb::Close();
#endif
    // Shut down netplay BEFORE TitleApp::OnStop() unloads the title: joins writer cleanly and closes session log.
    doa4::np::Shutdown();
  }

  void ReportError(std::string_view message) override {
    if (startup_shutdown_abort_ && rex::app::IsShutdownRequested()) {
      REXLOG_INFO("[doa4][LIFE] startup canceled by shutdown request");
      return;
    }
    TitleApp::ReportError(message);
  }

  void OnStop() override {
    if (stopped_once_) return;
    stopped_once_ = true;
    active_app_ = nullptr;
    doa4_arm_shutdown_watchdog();
    doa4::rp::FlushLog();
    doa4::rp::hash::FlushBetween();
    doa4::rpo::rollback::Shutdown();
#if defined(DOA4_ROLLBACK)
    doa4::rb::Close();
#endif
    doa4::lagtrace::Stop();
    doa4_file_readers_log("exit");
    if (upscale_job_) upscale_job_->Shutdown(std::chrono::milliseconds(0));  // only asks; EndUpscaling below waits
    doa4::updater::Shutdown(1000);
    menu_tick_stop_.store(true, std::memory_order_release);
    if (menu_tick_.joinable()) menu_tick_.join();
    if (ui_tick_.joinable()) ui_tick_.join();
    if (pad_tick_.joinable()) pad_tick_.join();
    ClearTestInject("shutdown");
    doa4::discord::Stop();
    if (session_ || guest_touched_) CheckConfigUnchanged();
    doa4::np::Shutdown();
    doa4::rp::FlushLog();
    doa4::rp::hash::FlushBetween();
    lobby_watch_stop_.store(true, std::memory_order_release);
    if (lobby_watch_.joinable()) lobby_watch_.join();
    doa4::rpo::live::SetRoomStartedHook({});
    if (lobby_) lobby_->Stop();
    if ((lobby_ && NetConfig().upnp) || rpo_upnp_started_) doa4::np::upnp::Shutdown(2000);
    event_listener_guard_.Reset();
    net_closing_.store(true, std::memory_order_release);
    photo_closing_.store(true, std::memory_order_release);
    doa4::photo::InstallReadbackCommandProcessor(nullptr, false);
    doa4::photo::InstallSnapshotWatcher(nullptr);
    doa4_idle_waits_attach(nullptr);
    photo_stop_.store(true, std::memory_order_release);
    if (photo_test_thread_.joinable()) photo_test_thread_.join();
    if (photo_) {
      const size_t dropped = photo_->Stop();
      if (dropped) REXLOG_WARN("[doa4][PHOTO] {} queued photo(s) dropped at shutdown", dropped);
    }
    if (portable_dialog_) {
      REXLOG_INFO("[doa4][PORTABLE] portable merge screen closed at shutdown");
      ClosePortableDialog();
    }
    if (setup_) {
      REXLOG_INFO("[doa4][SETUP] setup screen closed at shutdown");
      CloseSetup();
    }
    StopSetupTestTick();
    EndStartupSuits();
    photo_notice_.Reset();
    sw_renderer_banner_.Reset();
    net_overlay_.Reset();
    menu_.Reset();
    // Disarm & stop music runners before shutting down Jukebox runtime and costume flows they can chain into.
    StopJukeboxArtBackfill();
    EndJukeboxImports();
    doa4::jukebox::SetOpenUiCallback(nullptr);
    doa4::jukebox::SetSettingsRowVisibilityCallback(nullptr);
    doa4::jukebox::HideSettingsRow();
    jukebox_settings_label_overlay_.Reset();
    jukebox_dialog_.Reset();
    jukebox_open_.store(false, std::memory_order_release);
    doa4::jukebox::SetActiveRuntime(nullptr);
    if (jukebox_runtime_) {
      jukebox_runtime_->Shutdown();
      jukebox_runtime_.reset();
    }
    EndMenuSuits();
    // One bound for both. The import gets what is left, which is nearly all: the two do not run beside each other.
    const auto until = std::chrono::steady_clock::now() + kDoa2uShutdownBound;
    EndUpscaling(kDoa2uShutdownBound);
    EndDoa2uImport(std::max(until - std::chrono::steady_clock::now(), std::chrono::steady_clock::duration::zero()));
    EndDoa3Import();
    diag_overlay_.Reset();
    hitbox_overlay_.Reset();
    doa4::frame_data::runtime::SetMode(doa4::frame_data::DisplayMode::kOff);
    frame_data_overlay_.Reset();
    doa4::costume_filter::SetOverlayVisibilityCallback(nullptr);
    costume_filter_overlay_.Reset();
    doa4::rpo::gate::SetRoomEnterCallback(nullptr);
    doa4::rpo::gate::SetRoomAlphaCallback({});
    doa4::rpo::live::SetCrossplayModeCallback({});
    doa4::fpu_mode::SetExact(false);
    doa4::acc_overlay::SetOverlayVisibilityCallback(nullptr);
    doa4::acc_overlay::ClearAllPanels();
    acc_overlay_.Reset();
    doa4::freecam::runtime::Shutdown();
    freecam_overlay_.Reset();
    CloseOnlineChatTyping();
    chat_overlay_.Reset();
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
    // While SDL is up, but after all that must be saved: should a sound device hang, the watchdog ends the wait.
    doa4::doa2u_stages::StopSounds();
    TitleApp::OnStop();
  }

  // The files of a cut-off update were put right under this process, which may have loaded some old and some new ones: the
  // same command line runs again, and this process ends. When that fails the game goes on as it is, and the log says so.
  void StartAgainAfterRepair() {
    std::string note;
    for (const std::string& line : update_start_.notes) note += (note.empty() ? "" : " ") + line;
#if defined(_WIN32)
    _putenv_s(kUpdateNoteEnv, note.c_str());
    const wchar_t* h = _wgetenv(L"DOA4_NP_HANDOFF");
#else
    setenv(kUpdateNoteEnv, note.c_str(), 1);
    const char* h = std::getenv("DOA4_NP_HANDOFF");
#endif
    const std::filesystem::path handoff = h ? std::filesystem::path(h) : std::filesystem::path();
    const char* after = std::getenv("DOA4_NP_AFTER_SESSION");
    std::string error;
    if (doa4::np::restart::Relaunch(handoff.empty() ? nullptr : &handoff, after && *after, &error)) {
#if defined(_WIN32)
      TerminateProcess(GetCurrentProcess(), 0);  // nothing was started yet; the new process waits for this one to be gone
#else
      _exit(0);
#endif
    }
    update_start_.notes.push_back("The game could not be started again (" + error + "): close it and start it yourself.");
  }

  // The setting that makes the game look for the saves (else: the game files) in the portable folder. "" or the error.
  std::string SaveMovedFolder(bool user_data) const {
    return user_data ? doa4::SaveTomlKey(ConfigPath(), "doa4_user_data", doa4::TomlString(""))
                     : doa4::SaveTomlKey(ConfigPath(), "doa4_game_files", doa4::TomlString("game"));
  }

  // The one message about a repaired settings file. It waits for the player's OK, except on the way into an online session,
  // where the other player is waiting: there the log has it.
  void TellAboutConfigRepair() {
    if (config_repair_.message.empty()) return;
    REXLOG_WARN("[doa4][SETUP] {}: {}", config_repair_.heading, config_repair_.message);
    if (had_handoff_ || !HasUIWindow()) return;
    FindUI()->ShowMessage(rex::MessageType::kWarning, config_repair_.heading, config_repair_.message);
  }

 public:
  // Resolves game_files_ (CLI --game_data_root/--title.game_root, else saved doa4_game_files, else portable
  // <exe_dir>/game, else first-run SetupDialog) and opens PortableDialog before LaunchTitle() when a legacy move is due.
  void FinalizeStartPaths() {
    const std::filesystem::path cli_game = GetTitleRuntime().GetTitlePaths().game_root.Get();
    const std::filesystem::path saved = doa4::portable::ResolveSavedPath(
        ExeFolder(), doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_game_files")));
    doa4::gamefiles::StartChoice choice =
        doa4::gamefiles::ChooseStartPath(cli_game, saved, doa4::gamefiles::HasXex, ExeFolder() / "game");
    if (!choice.path.empty()) {
      // Issues #39 / #48: verify default.xex SHA-1 and completeness even when --game_data_root is passed by a launcher
      // (e.g. RecompLauncher), rejecting any non-kOk verdict so shifted XEX tables never load.
      const std::filesystem::path candidate = choice.path;
      const doa4::gamefiles::Verdict verdict = doa4::gamefiles::VerifyStartChoice(
          &choice, [](const std::filesystem::path& dir) { return doa4::gamefiles::CheckFolder(dir); });
      if (verdict != doa4::gamefiles::Verdict::kOk) {
        REXLOG_ERROR("[doa4][SETUP] game files {} rejected (verdict {}): {}", doa4::Utf8(candidate), int(verdict),
                     choice.reason);
      }
    }
    doa4::portable::MergePlanInputs pin;
    pin.exe_dir = ExeFolder();
    pin.exe_writable = doa4::portable::IsDirWritable(pin.exe_dir);
    pin.user_data = user_data_;
    pin.user_data_from_cli = (user_data_source_ == doa4::gamefiles::UserDataSource::kCommandLine);
    pin.game_files = choice.path;
    pin.game_files_from_cli = choice.from_command_line;
    pin.prompt_done = rex::cvar::Query<bool>("doa4_portable_prompt_done");
    pin.merge_pending = rex::cvar::Query<bool>("doa4_portable_merge_pending");
    pin.suppressed = (!HasUIWindow() || session_.has_value() || had_handoff_ || after_session_ ||
                      doa4::launcher::Detected(std::getenv("RECOMPLAUNCHER")) ||
                      std::getenv("DOA4_NP") != nullptr || std::getenv("DOA4_SETUP_TEST") != nullptr);
    pin.free_bytes = doa4::setup::FreeBytes(pin.exe_dir);
    doa4::portable::MergePlan plan = doa4::portable::PlanMerge(pin);
    if (pin.merge_pending && !plan.should_prompt_at_startup && !pin.suppressed) {
      const std::string err = doa4::SaveTomlKey(ConfigPath(), "doa4_portable_merge_pending", "false");
      if (!err.empty()) {
        REXLOG_WARN("[doa4][PORTABLE] could not clear doa4_portable_merge_pending: {}", err);
      }
      rex::cvar::SetFlagByName("doa4_portable_merge_pending", "false");
    }
    if (plan.should_prompt_at_startup) {
      if (rex::ui::IUISystem* ui = FindUI(); ui && ui->HasWindow()) {
        REXLOG_INFO("[doa4][PORTABLE] opening portable folder merge screen ({} item(s))", plan.items.size());
        doa4::PortableHost host;
        host.exe_dir = pin.exe_dir;
        host.plan = std::move(plan);
        host.defer = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
        host.post = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
        host.log = [](const std::string& line) { REXLOG_INFO("[doa4][PORTABLE] {}", line); };
        host.save_moved = [this](bool user_data) { return SaveMovedFolder(user_data); };
        host.on_committed = [this](bool user_moved, bool game_moved) {
          if (!user_moved && !game_moved) return;
          const std::string empty_str = doa4::TomlString("");
          const std::string game_str = doa4::TomlString("game");
          const std::string legacy_text = doa4::Utf8Generic(user_data_);
          const std::string legacy_str = doa4::TomlString(legacy_text);
          std::string err;
          if (user_moved && game_moved) {
            err = doa4::SaveTomlKeys(ConfigPath(),
                                     {{"doa4_user_data", empty_str},
                                      {"doa4_game_files", game_str},
                                      {"doa4_portable_prompt_done", "true"},
                                      {"doa4_portable_merge_pending", "false"}});
          } else if (user_moved) {
            err = doa4::SaveTomlKeys(ConfigPath(),
                                     {{"doa4_user_data", empty_str},
                                      {"doa4_portable_prompt_done", "true"},
                                      {"doa4_portable_merge_pending", "false"}});
          } else if (used_legacy_fallback_) {
            err = doa4::SaveTomlKeys(ConfigPath(),
                                     {{"doa4_user_data", legacy_str},
                                      {"doa4_game_files", game_str},
                                      {"doa4_portable_prompt_done", "true"},
                                      {"doa4_portable_merge_pending", "false"}});
          } else {
            err = doa4::SaveTomlKeys(ConfigPath(),
                                     {{"doa4_game_files", game_str},
                                      {"doa4_portable_prompt_done", "true"},
                                      {"doa4_portable_merge_pending", "false"}});
          }
          if (!err.empty()) {
            REXLOG_WARN("[doa4][PORTABLE] could not save config after move (user_moved={}, game_moved={}): {}",
                        user_moved, game_moved, err);
          }
          if (user_moved) {
            rex::cvar::SetFlagByName("doa4_user_data", "");
          } else if (game_moved && used_legacy_fallback_) {
            rex::cvar::SetFlagByName("doa4_user_data", legacy_text);
          }
          if (game_moved) {
            rex::cvar::SetFlagByName("doa4_game_files", "game");
          }
          rex::cvar::SetFlagByName("doa4_portable_prompt_done", "true");
          rex::cvar::SetFlagByName("doa4_portable_merge_pending", "false");
        };
        host.finish = [this, choice, was_pending = pin.merge_pending](const doa4::PortableResult& r) {
          for (const std::string& w : r.cleanup_warnings) {
            REXLOG_WARN("[doa4][PORTABLE] cleanup warning: {}", w);
          }
          if (r.quit_requested) {
            REXLOG_INFO("[doa4][PORTABLE] quit from portable merge screen");
            if (was_pending) {
              const std::string err = doa4::SaveTomlKey(ConfigPath(), "doa4_portable_merge_pending", "false");
              if (!err.empty()) {
                REXLOG_WARN("[doa4][PORTABLE] could not clear doa4_portable_merge_pending: {}", err);
              }
              rex::cvar::SetFlagByName("doa4_portable_merge_pending", "false");
            }
            ClosePortableDialog();
            needs_setup_ = false;
            rex::app::RequestShutdown(0);
            return;
          }
          if (r.user_moved) {
            ClosePortableDialog();
            REXLOG_INFO("[doa4][PORTABLE] user data moved (game_moved={}): relaunching cleanly", r.game_moved);
            std::string relaunch_err;
            if (!RelaunchGame(nullptr, false, &relaunch_err)) {
              REXLOG_ERROR("[doa4][PORTABLE] relaunch after user move failed: {}", relaunch_err);
            }
            needs_setup_ = false;
            rex::app::RequestShutdown(0);
            return;
          }
          if (r.game_moved) {
            ClosePortableDialog();
            REXLOG_INFO("[doa4][PORTABLE] game files moved to portable folder: continuing start");
            doa4::gamefiles::StartChoice next;
            next.path = ExeFolder() / "game";
            ContinueAfterPortable(next);
            return;
          }
          if (r.kept_current) {
            const std::string legacy_text = doa4::Utf8Generic(user_data_);
            const std::string legacy_str = doa4::TomlString(legacy_text);
            const std::string err =
                used_legacy_fallback_
                    ? doa4::SaveTomlKeys(ConfigPath(),
                                         {{"doa4_user_data", legacy_str},
                                          {"doa4_portable_prompt_done", "true"},
                                          {"doa4_portable_merge_pending", "false"}})
                    : doa4::SaveTomlKeys(ConfigPath(),
                                         {{"doa4_portable_prompt_done", "true"},
                                          {"doa4_portable_merge_pending", "false"}});
            if (!err.empty()) {
              REXLOG_WARN("[doa4][PORTABLE] could not save config after keeping current folders: {}", err);
            }
            if (used_legacy_fallback_) {
              rex::cvar::SetFlagByName("doa4_user_data", legacy_text);
            }
            rex::cvar::SetFlagByName("doa4_portable_prompt_done", "true");
            rex::cvar::SetFlagByName("doa4_portable_merge_pending", "false");
            ClosePortableDialog();
            REXLOG_INFO("[doa4][PORTABLE] kept current folders: continuing start");
            ContinueAfterPortable(choice);
            return;
          }
          ClosePortableDialog();
          ContinueAfterPortable(choice);
        };
        needs_setup_ = true;
        setup_open_.store(true, std::memory_order_release);
        portable_dialog_.Attach(ui, std::make_unique<doa4::PortableDialog>(ui, std::move(host)));
        return;
      }
    }
    ContinueAfterPortable(choice);
  }

  void ContinueAfterPortable(const doa4::gamefiles::StartChoice& choice) {
    if (!choice.path.empty()) {
      game_files_ = choice.path;
      game_files_from_command_line_ = choice.from_command_line;
      REXLOG_INFO("[doa4][SETUP] game files: {} ({})", doa4::Utf8(choice.path),
                  choice.from_command_line ? "--game_data_root" : "saved by the setup");
      if (auto r = GetTitleRuntime().GetTitlePaths().game_root.Set(rex::SettingLayer::kRuntime, choice.path); !r) {
        REXLOG_ERROR("[doa4][SETUP] failed to set title.game_root to {}: {}", doa4::Utf8(choice.path),
                     r.error().GetDescription());
        rex::app::RequestShutdown(1);
        return;
      }
      // An import that did not finish last time (and no session): the start-up offer. Plan 3, Task 5.
      if (HasUIWindow() && doa4::suits_import::DecideStartup(session_.has_value(),
                                                             rex::cvar::Query<bool>("doa4_suits_import_pending"), false)
                               .offer) {
        REXLOG_INFO("[doa4][SETUP] setup screen: suits offer");
        BeginStartupSuits(doa4::suits_import::Mode::kStartOffer);
        setup_resume_ = [this, path = choice.path] { OfferDoa2uOrResume(path); };
        needs_setup_ = true;
        OpenSetup(doa4::SetupHost::Mode::kSuitsOffer, "", nullptr);
        return;
      }
      switch (doa4::online_view::PickStartupImportOffer(Doa2uOfferDue(), Doa3OfferDue())) {
        case doa4::online_view::StartupOffer::kDoa2u:
          OpenDoa2uOffer(choice.path);
          return;
        case doa4::online_view::StartupOffer::kDoa3:
          OpenDoa3Offer(choice.path);
          return;
        case doa4::online_view::StartupOffer::kNone:
          break;
      }
      needs_setup_ = false;
      return;
    }
    // Clear any rejected --game_data_root so LaunchTitle() can never boot an unverified folder (issue #48).
    (void)GetTitleRuntime().GetTitlePaths().game_root.Reset();
    REXLOG_INFO("[doa4][SETUP] setup screen: {}",
                choice.reason.empty() ? std::string("no game files configured") : choice.reason);
    if (!HasUIWindow()) {
      needs_setup_ = false;
      return;  // headless: let LaunchTitle report missing path
    }
    first_run_shown_ = true;
    needs_setup_ = true;
    BeginStartupSuits(doa4::suits_import::Mode::kFirstRun);
    OpenSetup(doa4::SetupHost::Mode::kFirstRun, choice.reason,
              [this](const std::filesystem::path& folder) {
                std::string error = SaveGameFiles(folder);
                game_files_ = folder;
                setup_resume_ = [this, folder] { FinishStartSetup(folder); };
                if (doa2u_flow_ && !doa2u_flow_->source().empty()) {
                  const bool doa2u_costumes =
                      doa2u_want_costumes_ && doa4::doa2u_import::kWindows && !doa4::vanilla::Running();
                  const bool doa2u_stages =
                      doa2u_want_stages_ && doa4::doa2u_import::kWindows && !doa4::vanilla::Running();
                  const bool doa2u_python = doa2u_costumes || doa2u_stages;
                  const bool doa2u_music = doa2u_want_music_;
                  const std::filesystem::path doa2u_src = doa2u_flow_->source();
                  if (doa2u_python && doa2u_music) {
                    REXLOG_INFO("[doa4][SETUP] DOA2U music + importer: starting music first (non-blocking)");
                    StartMusicImport(doa4::jukebox::Game::kDoa2u, doa2u_src, UserData(),
                                     [this, folder, doa2u_src, doa2u_costumes, doa2u_stages] {
                      if (!doa2u_flow_ || doa2u_flow_->busy() ||
                          doa2u_flow_->stage() != doa4::doa2u_import::Stage::kChoose ||
                          doa2u_flow_->source() != doa2u_src) {
                        return;
                      }
                      const std::string why = Doa2uChainedImportDisabledWhy();
                      if (!why.empty()) {
                        REXLOG_INFO("[doa4][SETUP] DOA2U chained import skipped: {}", why);
                        return;
                      }
                      REXLOG_INFO("[doa4][SETUP] DOA2U import (costumes={}, stages={}): starting (it waits for the swap at start)",
                                  doa2u_costumes, doa2u_stages);
                      doa2u_flow_->Start(folder, UserData(), ExeFolder(), doa2u_costumes, doa2u_stages);
                    });
                  } else if (doa2u_music) {
                    REXLOG_INFO("[doa4][SETUP] DOA2U music import: starting in background (non-blocking)");
                    StartMusicImport(doa4::jukebox::Game::kDoa2u, doa2u_src, UserData());
                  } else if (doa2u_python) {
                    if (doa4::doa2u_import::StartAllowed(Doa2uLobby())) {
                      REXLOG_INFO("[doa4][SETUP] DOA2U import (costumes={}, stages={}): starting (it waits for the swap at start)",
                                  doa2u_costumes, doa2u_stages);
                      doa2u_flow_->Start(folder, UserData(), ExeFolder(), doa2u_costumes, doa2u_stages);
                    } else {
                      REXLOG_INFO("[doa4][SETUP] DOA2U import: not started (not a lobby process)");
                    }
                  }
                }
                if (suits_flow_ && !suits_flow_->source().empty()) {
                  const bool doax2_costumes = doax2_want_costumes_ && !doa4::vanilla::Running();
                  const bool doax2_music = doax2_want_music_;
                  const std::filesystem::path doax2_src = suits_flow_->source();
                  if (doax2_costumes && doax2_music) {
                    REXLOG_INFO("[doa4][SETUP] DOAX2 music + swimsuits import: starting music first");
                    StartSuitsFromUi(folder, 0, true, true, doax2_src, /*is_menu=*/false);
                  } else if (doax2_music) {
                    REXLOG_INFO("[doa4][SETUP] DOAX2 music import: starting in background (non-blocking)");
                    StartMusicImport(doa4::jukebox::Game::kDoaX2, doax2_src, UserData());
                    PostToUI([this] { ResumeFromSetup(); });
                  } else if (doax2_costumes) {
                    REXLOG_INFO("[doa4][SETUP] swimsuit import: starting");
                    suits_flow_->Start(folder, UserData(), 0);
                  } else {
                    PostToUI([this] { ResumeFromSetup(); });
                  }
                } else {
                  PostToUI([this] { ResumeFromSetup(); });
                }
                return error;
              });
  }

  // OnConfigure step for DOA4_NP_HANDOFF: read, delete, unpack, verify build, and redirect app.user_root before kInitOnly freezes.
  void UnpackHandoffEarly(const std::filesystem::path& path, bool cli_cache_set) {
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
#if !defined(DOA4_ROLLBACK)
    if (h.rollback_window > 0) {
      doa4::np::EarlyLog(fmt::format("[doa4][NET] WARN session: the hand-off requests rollback_window={} which this build "
                                     "does not support: starting offline",
                                     unsigned(h.rollback_window)));
      return;
    }
#endif
    namespace restart = doa4::np::restart;
    const std::filesystem::path session = restart::SessionUserData(user_data_);
    std::string error;
    if (!restart::ClearFolder(session, &error) || !restart::WriteSaveFiles(session, h.files, &error)) {
      REXLOG_WARN("[doa4][NET] WARN session: the session folder {} cannot be prepared ({}): relaunching offline",
                  doa4::Utf8(session), error);
      AbortIntoOfflineRelaunch("the session folder cannot be prepared");
      rex::app::RequestShutdown(0);
      return;
    }
    size_t file_bytes = 0;
    for (const doa4::np::handoff::File& f : h.files) file_bytes += f.data.size();
    session_user_data_ = session;
    (void)REX_PATHS().user_root.Set(rex::SettingLayer::kRuntime, session);
    if (!cli_cache_set) {
      (void)REX_PATHS().cache_root.Set(rex::SettingLayer::kRuntime, user_data_ / "cache");
    }
    doa4::np::EarlyLog(fmt::format("[doa4][NET] session user data: {} (save from the host: {} files, {} bytes), cache {}",
                                   doa4::Utf8Generic(session), h.files.size(), file_bytes,
                                   doa4::Utf8Generic(REX_PATHS().cache_root.Get())));
    const bool armed = !doa4::np::start_rules::RulesHeld(h.files);
    doa4::np::start_rules::ArmMemoryWrite(armed);
    doa4::np::EarlyLog(armed ? "[doa4][NET] start rules: the session's save does not hold them (no profile record, one "
                               "too short, or one whose option bytes are not at the targets): written in memory at the "
                               "first match-rule load"
                             : "[doa4][NET] start rules: the session's save holds them: no in-memory write");
    pending_handoff_ = std::move(h);
  }

  // Netplay (Task 12), in OnInit after driver plugins loaded: apply host's guest settings from pending_handoff_,
  // set switch gate, prepare replay rules, write pids.txt, clear DOA4_NP_AFTER_SESSION.
  void NetplayAtStart() {
    if (pending_handoff_) {
      doa4::np::handoff::Handoff h = std::move(*pending_handoff_);
      pending_handoff_.reset();
      std::string why;
      bool touched = false;
      if (!doa4::np::ApplyGuestText(h.guest_settings, &why, &touched)) {
        // Because app.user_root was already redirected to <U>/netplay/session in OnConfigure, always relaunch offline cleanly.
        doa4::np::EarlyLog("[doa4][NET] WARN session: the host's guest settings did not take (" + why +
                           "): relaunching offline");
        AbortIntoOfflineRelaunch("guest settings");
      } else {
        guest_touched_ = true;
        doa4::np::EarlyLog(fmt::format("[doa4][NET] hand-off read: {}, delay {}, rollback {}, {} save files; the session starts",
                                       h.role == doa4::np::handoff::Role::kHost ? "host" : "joiner", int(h.delay),
                                       unsigned(h.rollback_window), h.files.size()));
        session_ = std::move(h);
      }
    }
    doa4::np::SetSwitchContext(session_.has_value(), !test_dir_.empty());
    doa4::np::PrepareReplayRules();
    if (!test_dir_.empty()) {
      const char* kind = (session_ || launch_refused_) ? "session" : (had_handoff_ || AfterSession()) ? "offline" : "lobby";
      std::error_code ec;
      std::filesystem::create_directories(test_dir_, ec);
      std::ofstream out(test_dir_ / "pids.txt", std::ios::binary | std::ios::app);
      out << "pid " << GetCurrentProcessId() << ' ' << kind << ' '
          << std::chrono::duration_cast<std::chrono::milliseconds>(
                 std::chrono::system_clock::now().time_since_epoch()).count()
          << '\n';
    }
#if defined(_WIN32)
    SetEnvironmentVariableW(L"DOA4_NP_AFTER_SESSION", nullptr);
    _wputenv(L"DOA4_NP_AFTER_SESSION=");
#else
    unsetenv("DOA4_NP_AFTER_SESSION");
#endif
  }
  // Fix round I1/I2: a session start that fails once a host-imposed value was applied (or once the redirect is known
  // wrong) never continues in this process: the offline relaunch (a clean process, DOA4_WAIT_PID) starts now, and this
  // process never launches the title.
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

  // "ONLINE" under the title logo (doa4_title_word.h). Any check that fails leaves the game's own title and says why here.
  void SetUpTitleWord(rex::kernel::TitleRuntime& title) {
    const std::filesystem::path game_root = std::filesystem::absolute(title.GetTitlePaths().game_root.Get());
    uint32_t width = 0, height = 0;
    std::string error;
    // The record first: if it is not what was measured, nothing is installed at all.
    error = doa4::title_word::CheckRecord(guest_);
    std::shared_ptr<const doa4::afs::Overlay> spr;
    if (error.empty()) spr = doa4::title_word::BuildOverlay(game_root, &width, &height, &error);
    if (spr) {
      error = doa4::afs::InstallOverlays(
          title.GetFileSystem(), {{doa4::title_word::kSprArchive, spr}},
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

  static doa4::prompts::PadFamily ToPromptPadFamily(rex::hid::PadType type) {
    switch (type) {
      case rex::hid::PadType::kStandard: return doa4::prompts::PadFamily::kStandard;
      case rex::hid::PadType::kX360: return doa4::prompts::PadFamily::kX360;
      case rex::hid::PadType::kXOne: return doa4::prompts::PadFamily::kXOne;
      case rex::hid::PadType::kPS3: return doa4::prompts::PadFamily::kPS3;
      case rex::hid::PadType::kPS4: return doa4::prompts::PadFamily::kPS4;
      case rex::hid::PadType::kPS5: return doa4::prompts::PadFamily::kPS5;
      case rex::hid::PadType::kSwitchPro: return doa4::prompts::PadFamily::kSwitchPro;
      case rex::hid::PadType::kSwitchJoyCon: return doa4::prompts::PadFamily::kSwitchJoyCon;
      case rex::hid::PadType::kUnknown:
      default:
        return doa4::prompts::PadFamily::kUnknown;
    }
  }

  // The button prompts (doa4_button_prompts.h; Esc menu > Controls): spBase.xpr and spCmdlst.xpr redrawn in the saved
  // style (or auto-detected from the connected controller when set to "auto") and served through spr.afs, on top of the
  // title word's spr.afs when that is in place. Read once here; picking a manual style in the menu stops auto-swapping
  // on future starts and offers a restart when it differs from the running style. Anything that fails leaves the game's
  // own Xbox buttons and says why.
  void SetUpButtonPrompts(rex::kernel::TitleRuntime& title) {
    const doa4::prompts::Setting setting =
        doa4::prompts::SettingFromValue(rex::cvar::Query<std::string>("doa4_button_prompts"));
    bool auto_mode = false;
    doa4::prompts::Style style = doa4::prompts::Style::kXbox;
    if (const std::optional<doa4::prompts::Style> manual = doa4::prompts::ManualStyle(setting)) {
      style = *manual;
    } else {
      auto_mode = true;
      bool found = false;
      if (rex::hid::IInputSystem* input = Input()) {
        for (uint32_t slot = 0; slot < rex::hid::IInputSystem::kMaxUsers; ++slot) {
          if (const auto info = input->GetPadInfo(slot)) {
            style = doa4::prompts::StyleForPad(ToPromptPadFamily(info->type), info->vendor, info->product);
            REXLOG_INFO("[doa4][PROMPTS] auto-detected controller in slot {} (type={}, vid=0x{:04x}, pid=0x{:04x}) -> {}",
                        slot + 1, int(info->type), info->vendor, info->product, doa4::prompts::ChoiceOf(style).value);
            found = true;
            break;
          }
        }
      }
      if (!found) {
        REXLOG_INFO("[doa4][PROMPTS] auto: no controller connected at start-up -> xbox");
      }
    }
    doa4::prompts::SetRunning(style, auto_mode);
    if (style == doa4::prompts::Style::kXbox) return;
    const char* value = doa4::prompts::ChoiceOf(style).value;
    const std::filesystem::path game_root = std::filesystem::absolute(title.GetTitlePaths().game_root.Get());
    std::vector<std::string> notes;
    std::string error;
    const std::shared_ptr<const doa4::afs::Overlay> spr =
        doa4::prompts::BuildOverlay(game_root, title_spr_, style, &notes, &error);
    for (const std::string& note : notes) REXLOG_WARN("[doa4][PROMPTS] {}", note);
    if (spr) {
      error = doa4::afs::InstallOverlays(
          title.GetFileSystem(), {{doa4::prompts::kSprArchive, spr}},
          {{doa4::prompts::kSprArchive,
            {{doa4::prompts::kSprBase, "spBase.xpr (button prompts)"},
             {doa4::prompts::kSprCmdlst, "spCmdlst.xpr (button prompts)"}}}});
    } else if (error.empty()) {
      error = "nothing could be redrawn";
    }
    if (!error.empty()) {
      doa4::prompts::SetRunning(doa4::prompts::Style::kXbox, auto_mode);
      REXLOG_WARN("[doa4][PROMPTS] {} button prompts not installed: {}; the game's own Xbox buttons", value, error);
      return;
    }
    title_spr_ = spr;  // SetUpLabels composes on top of this one
    REXLOG_INFO("[doa4][PROMPTS] {} button prompts composed into spr.afs entries {} and {}{}", value,
                doa4::prompts::kSprBase, doa4::prompts::kSprCmdlst, notes.empty() ? "" : " (in part: see above)");
  }

  // Real DOA2U Stage Select cards & retail-font title banners (doa4_doa2u_stage_thumbs.h): reads spStgsel.xpr from
  // the player's DOA2U copy (when configured), composes retail-font title banners from DOA4's own Sheet 8 pair-1,
  // appends them to Sheet 8 (spStgN.xpr / spStgW.xpr) over title_spr_, and extends Sheet 8's guest sprite/plane tables.
  void SetUpStageThumbs(rex::kernel::TitleRuntime& title) {
    if (stages_listed_.names.empty() || doa4::np::Online() || doa4::vanilla::Running()) return;
    const std::filesystem::path doa2u_source = doa4::PathFromUtf8(rex::cvar::Query<std::string>("doa4_doa2u_source"));
    const std::filesystem::path game_root = std::filesystem::absolute(title.GetTitlePaths().game_root.Get());
    doa4::doa2u_thumbs::ThumbBuildResult built =
        doa4::doa2u_thumbs::BuildStageThumbOverlay(game_root, doa2u_source, stages_listed_.names, title_spr_);
    if (!built.thumb_warning.empty()) {
      REXLOG_WARN("[doa4][DOA2U_STAGES] Stage Select thumbnails skipped ({}); keeping fallback cards",
                  built.thumb_warning);
    }
    if (!built.overlay || !built.error.empty()) {
      REXLOG_WARN("[doa4][DOA2U_STAGES] Stage Select Sheet 8 assets not composed ({}); keeping fallbacks",
                  built.error.empty() ? "unknown error" : built.error);
      return;
    }
    auto* memory = &static_cast<rex::kernel::GuestAddressSpace&>(title.GetGuestHeap());
    // Verify retail Sheet 8 tables BEFORE installing the VFS overlay so VFS and guest tables stay atomic.
    const uint16_t cur_entries = static_cast<uint16_t>((uint16_t(guest_.Read(doa4::doa2u_thumbs::kSheet8EntryCountAddr)) << 8) |
                                                       uint16_t(guest_.Read(doa4::doa2u_thumbs::kSheet8EntryCountAddr + 1u)));
    if (guest_.ReadBe32(doa4::doa2u_thumbs::kSheet8RectsPtrAddr) != doa4::doa2u_thumbs::kSheet8OrigRectsAddr ||
        guest_.ReadBe32(doa4::doa2u_thumbs::kSheet8PlanesPtrAddr) != doa4::doa2u_thumbs::kSheet8OrigPlanesAddr ||
        cur_entries != doa4::doa2u_thumbs::kSheet8OrigEntryCount ||
        guest_.ReadBe32(doa4::doa2u_thumbs::kSheet8SlotSizeAddr) != doa4::doa2u_thumbs::kSheet8OrigSlotSize) {
      REXLOG_WARN("[doa4][DOA2U_STAGES] Stage Select Sheet 8 tables do not match retail layout; keeping fallbacks");
      return;
    }
    const std::string vfs_err = doa4::afs::InstallOverlays(
        title.GetFileSystem(), {{doa4::doa2u_thumbs::kSprArchive, built.overlay}},
        {{doa4::doa2u_thumbs::kSprArchive,
          {{doa4::doa2u_thumbs::kSprStgN, "spStgN.xpr (DOA2U stage thumbnails & titles)"},
           {doa4::doa2u_thumbs::kSprStgW, "spStgW.xpr (DOA2U stage thumbnails & titles)"}}}});
    if (!vfs_err.empty()) {
      REXLOG_WARN("[doa4][DOA2U_STAGES] Stage Select Sheet 8 overlay failed ({}); keeping fallbacks", vfs_err);
      return;
    }
    std::vector<std::pair<uint8_t, uint32_t>> sprites;
    std::vector<std::pair<uint8_t, uint32_t>> title_sprites;
    std::string ext_err = doa4::doa2u_thumbs::InstallSheet8Extension(
        guest_, [memory](uint32_t size) { return memory->SystemHeapAlloc(size); }, built.virtual_base_ids,
        built.new_xpr_size, &sprites, built.title_virtual_ids, &title_sprites);
    if (!ext_err.empty()) {
      REXLOG_WARN("[doa4][DOA2U_STAGES] Stage Select Sheet 8 extension failed ({}); restoring previous spr.afs", ext_err);
      if (title_spr_) {
        doa4::afs::InstallOverlays(title.GetFileSystem(), {{doa4::doa2u_thumbs::kSprArchive, title_spr_}}, {});
      }
      return;
    }
    title_spr_ = built.overlay;  // SetUpLabels composes on top of this one
    doa4::doa2u_stages::SetStageThumbSprites(sprites);
    doa4::doa2u_stages::SetStageTitleSprites(title_sprites);
    REXLOG_INFO("[doa4][DOA2U_STAGES] Stage Select Sheet 8: {} DOA2U card(s) + {} retail-font title(s) composed into spr.afs entries {} and {}",
                sprites.size(), title_sprites.size(), doa4::doa2u_thumbs::kSprStgN, doa4::doa2u_thumbs::kSprStgW);
  }

  // Extras copies (doa4_extras_copies.h; extras-copies plan D1, Task 9): with Helena's opera dress or Kokoro's kimonos
  // switched on, the three retail costumes are read from this PC's chrtwo.afs and given their reflection and shadow
  // copies, once, here: in every process kind (lobby, online match, record, replay; there is no hash mode), and in
  // vanilla mode too (the copies come from retail files).
  void BuildExtrasCopies(rex::kernel::TitleRuntime& title) {
    const bool opera_on = rex::cvar::Query<bool>("doa4_helena_opera");
    const bool kimonos_on = rex::cvar::Query<bool>("doa4_kokoro_kimonos");
    const bool christie_on = rex::cvar::Query<bool>("doa4_christie_costume");  // issue #24: cri05 in chrthree.afs
    std::filesystem::path dir;
    {
      const std::filesystem::path raw_root = title.GetTitlePaths().game_root.Get();
      std::error_code ec;
      const std::filesystem::path root = std::filesystem::absolute(raw_root, ec);
      dir = ec ? raw_root : root;
    }
    {
      const doa4::extras_copies::ReadEntry read_chrtwo = doa4::extras_copies::ReadEntryFrom(dir / "chrtwo.afs");
      const doa4::extras_copies::ReadEntry read_chrthree = doa4::extras_copies::ReadEntryFrom(dir / "chrthree.afs");
      extras_built_ = doa4::extras_copies::Build({opera_on, kimonos_on, christie_on}, read_chrtwo, read_chrthree);
    }
    for (const std::string& line : extras_built_.log) REXLOG_INFO("[doa4][EXTRAS] {}", line);
    extras_copies_at_start_.store(static_cast<int>(extras_built_.boxes_at_start), std::memory_order_release);
  }

  // Netplay phase 0 (src/net/np_session.h): inert unless DOA4_NP is set; phase 1 (Task 12): the online session of a
  // process started from a hand-off.
  void StartNetplaySession(rex::kernel::TitleRuntime& title) {
    doa4::np::Host host;
    host.extras_copies_sha1 = extras_built_.Empty() ? std::string() : extras_built_.sha1;
    REXLOG_INFO("[doa4][EXTRAS] extras copies: sha1={} built={}",
                host.extras_copies_sha1.empty() ? std::string("none") : host.extras_copies_sha1,
                extras_built_.Copies());
#ifdef DOA4_DOA2U_TEST_NP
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
    host.quit = [] { rex::app::RequestShutdown(0); };
    const std::filesystem::path raw_root = title.GetTitlePaths().game_root.Get();
    if (!raw_root.empty()) host.game_data_root = std::filesystem::absolute(raw_root);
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
    // The redirect proof (#0282): the SDK's active user_root (the root the content manager mounts), not user_data_.
    const std::filesystem::path runtime_ud = REX_PATHS().user_root.Get();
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
      PostToUI([this, with_handoff] {
        std::string e;
        const std::filesystem::path h = restart::HandoffPath(user_data_);
        if (!RelaunchGame(with_handoff ? &h : nullptr, !with_handoff, &e)) {
          REXLOG_ERROR("[doa4][NET] relaunch failed: {}", e);
          if (with_handoff) {  // fix round M5: no hand-off is left for a later start to pick up
            std::error_code ec;
            std::filesystem::remove(h, ec);
          }
        }
        rex::app::RequestShutdown(0);
      });
    };
    // the hold banner and the end banner (Task 14): posted to the UI thread, which creates / destroys the overlay
    host.overlay_changed = [this] {
      PostToUI([this] { UpdateNetOverlay(); });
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

  // IInputSystem::GetState(0): what XamInputGetState returns for user 0 (the session's local pad without a test script).
  // GetState applies both UI blocks and SetUserNeutralHold(0, ...), so a held slot 0 is sent as a neutral pad.
  bool ReadLocalPad(doa4::np::Pad* pad) {
    if (menu_open_.load(std::memory_order_acquire) ||
        jukebox_open_.load(std::memory_order_acquire) ||
        setup_open_.load(std::memory_order_acquire)) return false;
    rex::hid::IInputSystem* input = Input();
    if (!input) return false;
    auto reading = input->GetState(0);
    if (!reading) return false;
    const rex::hid::PadState& st = reading->state;
    if (!test_dir_.empty()) {
      const uint16_t buttons = st.buttons;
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
    pad->buttons = st.buttons;
    pad->lt = st.left_trigger;
    pad->rt = st.right_trigger;
    pad->lx = st.thumb_lx;
    pad->ly = st.thumb_ly;
    pad->rx = st.thumb_rx;
    pad->ry = st.thumb_ry;
    return true;
  }

  // Non-consuming pad snapshot for mid-frame input suggestions (does not touch TapLatch or test logs).
  bool PeekLocalPad(uint32_t user, doa4::rpo::rb_core::RawPadSnapshot* out) {
    if (!out) return false;
    if (menu_open_.load(std::memory_order_acquire) ||
        jukebox_open_.load(std::memory_order_acquire) ||
        setup_open_.load(std::memory_order_acquire)) return false;
    rex::hid::IInputSystem* input = Input();
    if (!input) return false;
    auto reading = input->PeekState(user);
    if (!reading) return false;
    const rex::hid::PadState& st = reading->state;
    out->buttons = st.buttons;
    out->lt = st.left_trigger;
    out->rt = st.right_trigger;
    out->lx = st.thumb_lx;
    out->ly = st.thumb_ly;
    out->rx = st.thumb_rx;
    out->ry = st.thumb_ry;
    return true;
  }

  void RelaunchOffline() {
    PostToUI([this] {
      std::string e;
      if (!RelaunchGame(nullptr, true, &e)) REXLOG_ERROR("[doa4][NET] relaunch failed: {}", e);
      rex::app::RequestShutdown(0);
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
    // title_word_line_ is set once, in OnTitleLaunch, before any lobby exists. The word sits in guest memory: compared here.
    p.files = [files_dir, word = title_word_line_] { return doa4::np::files::Text(doa4::np::files::Fingerprint(files_dir)) + word; };
    p.guest_settings = [] {
      return doa4::np::handoff::CaptureGuestSettings(
          [](const std::string& name) { return rex::cvar::Query<std::string>(name); });
    };
    p.worker_order = [] { return rex::cvar::Query<std::string>("netplay_worker_order"); };
    p.rollback_supported = RollbackAvailable();
    p.rollback_window = [avail = p.rollback_supported] {
      return avail ? ResolveHostRollbackWindow() : uint8_t(0);
    };
    const std::filesystem::path real = user_data_;
    p.save_files = [real](std::string* error) {
      std::vector<doa4::np::handoff::File> files = SaveFilesOf(real, error);
      if (error->empty()) {
        if (const std::string e = doa4::np::start_rules::ApplyToSaveFiles(&files); !e.empty()) {
          REXLOG_WARN("[doa4][NET] start rules: {}; the session writes them in memory instead", e);
        }
      }
      return files;
    };
    p.suits = suits_checksum_;  // set in SetUpSuits, before any lobby of a process that is not a session
    p.handoff_path = restart::HandoffPath(user_data_);
    p.restart_into_session = [this] {
      PostToUI([this] {
        std::string e;
        const std::filesystem::path h = doa4::np::restart::HandoffPath(user_data_);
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
          REXLOG_INFO("[doa4][NET] test: DOA4_NP_TEST_NO_RESTART=1: not restarting into the session (staying a lobby)");
          std::error_code ec;
          std::filesystem::remove(h, ec);
          if (lobby_) lobby_->RestartFailed("DOA4_NP_TEST_NO_RESTART");
          return;
        }
        if (!RelaunchGame(&h, false, &e)) {
          REXLOG_ERROR("[doa4][NET] relaunch into the session failed: {}", e);
          std::error_code ec;
          std::filesystem::remove(h, ec);  // fix round M5
        }
        rex::app::RequestShutdown(0);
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
  bool OfflineForUpdate() const {
    if (InOnlineSession()) return false;
    const doa4::np::online::Lobby* l = lobby_live_.load(std::memory_order_acquire);
    return !l || l->status().state == doa4::np::online::State::kOffline;
  }
  doa4::updater::Request UpdateRequest(bool confirm) {
    doa4::updater::Request r;
    r.log = [](const std::string& line) { REXLOG_INFO("{}", line); };
    r.may_swap = [this] {
      if (!OfflineForUpdate()) return false;
      EndUpscalingForUpdate();
      return OfflineForUpdate();  // that took a moment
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

  // ---- the DOA3 import's test seam (DOA4_TEST_DOA3_IMPORT=<source>, mirrors DOA4_TEST_DOA2U_IMPORT) ----
  void StartDoa3ImportTestSeam() {
    const char* source = doa4::np::TestSwitch("DOA4_TEST_DOA3_IMPORT");
    if (!source || !*source) return;
    if (!doa4::doa3_import::StartAllowed(Doa2uLobby())) {
      REXLOG_INFO("[doa4][DOA3-IMPORT] TEST SEAM: DOA4_TEST_DOA3_IMPORT={} refused: not a lobby process", source);
      return;
    }
    if (Doa2uImportBusy()) {
      REXLOG_INFO("[doa4][DOA3-IMPORT] TEST SEAM: DOA4_TEST_DOA3_IMPORT={} refused: {}", source,
                  doa4::doa2u_import::kBusyText);
      return;
    }
    doa4::doa3_import::Flow* flow = EnsureDoa3Flow();
    flow->SetSource(std::filesystem::path(source));
    const bool started = flow->Start(SuitsGameRoot(), UserData(), ExeFolder());
    REXLOG_INFO("[doa4][DOA3-IMPORT] TEST SEAM: DOA4_TEST_DOA3_IMPORT={}: {}", source,
                !started ? "refused: " + flow->refusal()
                : flow->stage() == doa4::doa3_import::Stage::kQueued ? std::string("queued until the swap at start")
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

  // ---- the start-up outdated imported costumes/stages notice (doa4_import_notice.h) ----
  // Local-only check reusing Extras's own version rules; runs on all platforms including RecompLauncher and dev builds.
  // Test seam (inert unless set; one log line when used):
  //   DOA4_TEST_IMPORT_NOTICE=none|all|doax2|doax2_acc|doa2u_costumes|doa2u_stages|doa3 (comma-separated)
  std::string ComputeImportNoticeText(bool from_startup) {
    namespace imn = doa4::import_notice;
    if (const char* ov = std::getenv("DOA4_TEST_IMPORT_NOTICE"); ov && *ov) {
      if (const auto parsed = imn::ParseTestOverride(ov)) {
        const std::string text = imn::DisplayText(*parsed);
        if (from_startup) {
          REXLOG_INFO("[doa4][IMPORT-NOTICE] TEST SEAM: DOA4_TEST_IMPORT_NOTICE={} -> \"{}\"", ov, text);
        }
        return text;
      }
      if (from_startup) {
        REXLOG_WARN("[doa4][IMPORT-NOTICE] TEST SEAM: invalid DOA4_TEST_IMPORT_NOTICE=\"{}\": ignored", ov);
      }
    }
    imn::Inputs in;
    in.check_doax2 = true;
    in.suits_converter = suits_status_.converter;
    const bool menu_suits_waiting = !from_startup && menu_suits_flow_ && menu_suits_flow_->restart_needed();
    in.suits_waiting = !suits_swap_problem_.empty() || menu_suits_waiting;
    const std::string acc_conv = imn::ReadAccessoriesConverter(user_data_);
    in.accessories_converter = acc_conv;
    in.expected_doax2_converter = doa4::suitconv::kConverterWord;

    in.check_doa2u_and_doa3 = doa4::doa2u_import::kWindows;
    if (in.check_doa2u_and_doa3) {
      const auto pin = doa4::doa2u_importer::GameReleasePin();
      const doa4::doa2u_import::Answered answered =
          (!from_startup && doa2u_flow_) ? doa2u_flow_->answered() : doa4::doa2u_import::Answered{};
      const doa4::doa2u_import::Section sec = doa4::doa2u_import::ReadSection(
          user_data_, ExeFolder(), pin,
          {.swap_problem = doa2u_swap_problem_, .stages_swap_problem = stages_swap_problem_,
           .stages_damaged = stages_damaged_, .custom_stages = stages_listed_.custom},
          answered);
      in.doa2u_costumes_outdated = !sec.reimport_note.empty() && !sec.costumes_wait;
      using Stages = doa4::doa2u_import::Section::Stages;
      in.doa2u_stages_outdated =
          (sec.stages == Stages::kOlder || sec.stages == Stages::kIncomplete) && !sec.stages_wait;

      const bool doa3_ready_this_run = !from_startup && doa3_flow_ &&
                                       doa3_flow_->stage() == doa4::doa3_import::Stage::kResult &&
                                       doa3_flow_->result() &&
                                       doa3_flow_->result()->outcome == doa4::doa3_import::Outcome::kReady;
      const bool doa3_waiting =
          doa3_ready_this_run || doa4::doa2u_import::FindInUse(doa4::doa3_import::kSwapGame, user_data_).waits;
      if (!doa3_waiting) {
        const std::string doa3_note = doa4::doa3_import::ReimportNote(
            user_data_, ExeFolder(), std::nullopt, doa4::doa3_import::PinConversionVersion(ExeFolder(), pin));
        in.doa3_costumes_outdated = !doa3_note.empty();
      }
    }
    return imn::DisplayText(imn::Evaluate(in));
  }

  void StartImportNotice() {
    const bool enabled = rex::cvar::Query<bool>("doa4_import_update_notice");
    const bool relaunch = update_relaunch_ || doa4::np::Active();
    const bool lobby = Doa2uLobby();
    const bool vanilla = doa4::vanilla::Running();
    if (!doa4::import_notice::EnabledAtStart(enabled, relaunch, lobby, vanilla)) {
      REXLOG_INFO("[doa4][IMPORT-NOTICE] start-up notice: off (doa4_import_update_notice {}, relaunch {}, lobby {}, vanilla {})",
                  enabled ? "on" : "off", relaunch ? "yes" : "no", lobby ? "yes" : "no", vanilla ? "yes" : "no");
      return;
    }
    std::string text = ComputeImportNoticeText(/*from_startup=*/true);
    REXLOG_INFO("[doa4][IMPORT-NOTICE] start-up notice: {}", text.empty() ? "all installed imports up to date" : text);
    PostToUI([this, text = std::move(text)]() mutable {
      if (net_closing_.load(std::memory_order_acquire)) return;
      import_notice_enabled_ = true;
      import_notice_text_ = std::move(text);
      // Match ComputeImportNoticeText(from_startup=true)'s pre-flow assumptions so PollUpdateNotice immediately
      // refreshes if any queued/test-seam import already finished before this PostToUI callback ran.
      import_notice_seen_suits_restart_ = false;
      import_notice_seen_doa2u_results_ = 0;
      import_notice_seen_doa3_ready_ = false;
      PollUpdateNotice();
    });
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
    if (!update_title_reached_ && w.LastVisibleSwap() != 0) {
      update_title_reached_ = true;
      if (doa4::updater::StartTitleReached()) {
        REXLOG_INFO("[doa4][UPDATE] title reached: the .old files of the version before this one are deleted");
      }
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
    if (import_notice_enabled_ && !update_title_ended_) {
      const bool suits_restart = menu_suits_flow_ && menu_suits_flow_->restart_needed();
      const int doa2u_results = doa2u_flow_ ? doa2u_flow_->results() : 0;
      const bool doa3_ready = doa3_flow_ &&
                              doa3_flow_->stage() == doa4::doa3_import::Stage::kResult &&
                              doa3_flow_->result() &&
                              doa3_flow_->result()->outcome == doa4::doa3_import::Outcome::kReady;
      if (suits_restart != import_notice_seen_suits_restart_ ||
          doa2u_results != import_notice_seen_doa2u_results_ ||
          doa3_ready != import_notice_seen_doa3_ready_) {
        import_notice_seen_suits_restart_ = suits_restart;
        import_notice_seen_doa2u_results_ = doa2u_results;
        import_notice_seen_doa3_ready_ = doa3_ready;
        const std::string refreshed = ComputeImportNoticeText(/*from_startup=*/false);
        if (refreshed != import_notice_text_) {
          import_notice_text_ = refreshed;
          REXLOG_INFO("[doa4][IMPORT-NOTICE] refreshed on title: {}",
                      import_notice_text_.empty() ? "none" : import_notice_text_);
        }
      }
    }
    const bool update_shown = !update_notice_tag_.empty() && !update_title_ended_ && w.DrawnNow(now);
    const bool import_shown = !import_notice_text_.empty() && !update_title_ended_ && w.DrawnNow(now);
    bool overlay_dirty = false;
    if (update_shown != update_notice_shown_) {
      update_notice_shown_ = update_shown;
      if (update_shown) {
        REXLOG_INFO("[doa4][UPDATE] notice: shown \"{}\" (swap {})", un::DisplayText(update_notice_tag_), now);
      } else {
        REXLOG_INFO("[doa4][UPDATE] notice: hidden (swap {})", now);
      }
      overlay_dirty = true;
    }
    if (import_shown != import_notice_shown_) {
      import_notice_shown_ = import_shown;
      if (import_shown) {
        REXLOG_INFO("[doa4][IMPORT-NOTICE] notice: shown \"{}\" (swap {})", import_notice_text_, now);
      } else {
        REXLOG_INFO("[doa4][IMPORT-NOTICE] notice: hidden (swap {})", now);
      }
      overlay_dirty = true;
    }
    if (overlay_dirty) UpdateNetOverlay();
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
          PostToUI([this] { EnsureLobby(); });
          return;
        }
        std::this_thread::sleep_for(100ms);
      }
    });
  }

  // Option A: rollback is available when already running the rollback exe or when sibling dead_or_alive_4_rb(.exe)
  // exists beside the running normal exe.
  static bool RollbackAvailable() {
#if defined(DOA4_ROLLBACK)
    return true;
#else
    return doa4::np::restart::HasSiblingRollbackExe();
#endif
  }

  // M3: resolve host's rollback window (0..8) once when building the v5 hand-off.
  // Env overrides (DOA4_RB_ONLINE=0 -> 0; DOA4_RB_ONLINE=1 -> DOA4_RB_WINDOW default 8) win over cvars so existing
  // loopback harnesses work unchanged; otherwise follow Online tab cvars (netplay_rollback / netplay_rollback_window).
  static uint8_t ResolveHostRollbackWindow() {
    if (const char* env = std::getenv("DOA4_RB_ONLINE"); env && *env) {
      if (std::strcmp(env, "0") == 0) return 0;
      if (std::strcmp(env, "1") == 0) {
        uint8_t w = doa4::np::handoff::kMaxRollbackWindow;
        if (const char* raw = std::getenv("DOA4_RB_WINDOW"); raw && *raw) {
          bool ok = true;
          uint64_t val = 0;
          for (const char* c = raw; *c; ++c) {
            if (*c < '0' || *c > '9') {
              ok = false;
              break;
            }
            val = val * 10 + uint64_t(*c - '0');
            if (val > doa4::np::handoff::kMaxRollbackWindow) break;
          }
          if (ok && val <= doa4::np::handoff::kMaxRollbackWindow) {
            w = uint8_t(val);
          } else {
            REXLOG_WARN("[rb] invalid DOA4_RB_WINDOW=\"{}\" (expected 0..{}); clamped to {}", raw,
                        unsigned(doa4::np::handoff::kMaxRollbackWindow), unsigned(w));
          }
        }
        return w;
      }
      REXLOG_WARN("[rb] invalid DOA4_RB_ONLINE=\"{}\" (expected 0 or 1); using Online tab settings", env);
    }
    if (!rex::cvar::Query<bool>("netplay_rollback")) return 0;
    const int32_t w = std::clamp(rex::cvar::Query<int32_t>("netplay_rollback_window"), 1,
                                 int32_t(doa4::np::handoff::kMaxRollbackWindow));
    return uint8_t(w);
  }

  // The Online tab (Task 14) or the first np_ctl.on: the lobby, created once.
  void EnsureLobby() {
    if (lobby_ || session_) return;
    lobby_ = std::make_unique<doa4::np::online::Lobby>();
    lobby_live_.store(lobby_.get(), std::memory_order_release);  // the updater's may_swap question reads it
    doa4::rpo::live::SetRoomStartedHook([this] {
      PostToUI([this] { CloseLobbyForRoom(); });
    });
    std::string error;
    if (!lobby_->Start(LobbyProviders(false), NetConfig(), &error)) {
      REXLOG_WARN("[doa4][NET] the lobby could not start: {}", error);
    } else {
      REXLOG_INFO("[doa4][NET] lobby started on port {}", lobby_->status().port);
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
    in.rollback_supported = RollbackAvailable();
    if (in.in_session) {
      const doa4::np::NetTiming t = doa4::np::LastTiming();
      in.frame = t.frame;
      in.delay = t.delay;
      in.ping_ms = t.ping_ms;
      in.frames_ahead = t.frames_ahead;
      in.rollback_window = session_ ? session_->rollback_window : 0;
    }
    in.release = DOA4_RELEASE_TAG;
    if (net_build_id_ == 0 && doa4::online_view::NeedsBuildId(tab_shown, lobby_ != nullptr, in.in_session)) {
      net_build_id_ = doa4::np::BuildIdValue();
      REXLOG_INFO("[doa4][NET] build id hashed for the Online tab/lobby (computation {})", ++net_build_hashes_);
    }
    in.build = net_build_id_;
    in.update_busy = doa4::updater::Busy();
    in.restart_pending = doa4::updater::RestartPending();
    in.suits_import_busy = menu_suits_flow_ && menu_suits_flow_->busy();
    in.suits_restart_pending = suits_restart_pending_;
    in.doa2u_import_busy = Doa2uImportBusy();
    in.doa3_import_busy = Doa3ImportBusy();
    in.launcher = launcher_;
    in.rpo_line = doa4::rpo::live::TabLine();
    in.retail_room = doa4::rpo::live::CurrentSid() != 0;
    if (tab_shown && in.retail_room) {
      for (doa4::rpo::live::RoomPing& p : doa4::rpo::live::RoomPings()) {
        in.room_pings.push_back({std::move(p.name), p.ms, p.delay_ms});
      }
    }
    return in;
  }

  doa4::NetOverlay::Content NetOverlayContent() {
    namespace ov = doa4::online_view;
    const bool in_session = InOnlineSession();
    ov::Ending ending = ov::Ending::kNone;
    std::string reason;
    if (in_session) {
      switch (doa4::np::LastResult().end) {
        case doa4::np::live::End::kLeft: ending = ov::Ending::kLeft; break;
        case doa4::np::live::End::kPeerLeft: {
          const doa4::np::live::FrameResult r = doa4::np::LastResult();
          ending = ov::PeerLeftEnding(r.peer_reason, r.end_frame, doa4::np::SessionRefused());
          break;
        }
        case doa4::np::live::End::kLost: ending = ov::Ending::kLost; break;
        case doa4::np::live::End::kDesync: ending = ov::Ending::kDesync; break;
        case doa4::np::live::End::kFrame0Timeout: ending = ov::Ending::kFrame0Timeout; break;
        case doa4::np::live::End::kInternal:
          ending = ov::Ending::kInternal;
          reason = doa4::np::AbortReason();
          break;
        case doa4::np::live::End::kWorkerOrder: ending = ov::Ending::kWorkerOrder; break;
        case doa4::np::live::End::kNone: break;
      }
    }
    doa4::NetOverlay::Content c;
    c.banner = ov::BannerText(in_session && doa4::np::BannerWaiting(), ending, reason);
    c.match_box = ov::MatchBoxDrawn(match_box_.text, !c.banner.empty(), net_overlay_ && net_overlay_->TimedUp());
    if (REXCVAR_GET(doa4_show_fps)) {
      c.fps = doa4::unlocked_fps::FpsText(fps_meter_.Text(), presented_rate_meter_.Rate(),
                                          rex::gpu::unlocked::ActiveRate() != 60);
    }
    if (update_notice_shown_) c.notice = doa4::update_notice::DisplayText(update_notice_tag_);
    if (import_notice_shown_) c.import_notice = import_notice_text_;
    const auto ready_hud = doa4::rpo::ready::PublishedHud(ReadyNowMs());
    c.ready_mode = static_cast<uint8_t>(ready_hud.mode);
    c.ready_peer = ready_hud.peer_name;
    c.ready_secs = ready_hud.secs_left;
    doa4::rpo::live::PollFriends();
    c.friend_toast = doa4::rpo::live::CurrentFriendToast();
    c.fight_conn_hud = doa4::rpo::fight_conn_hud::Published(ReadyNowMs());
    return c;
  }

  // The overlay exists only while the banner is up, the match box wants it, the FPS line is on, the update notice or a
  // timed text is up, or a friend toast notification is active. UI thread only.
  void UpdateNetOverlay() {
    if (net_closing_.load(std::memory_order_acquire) || !HasUIWindow()) return;
    rex::ui::IUISystem* ui = FindUI();
    const bool in_session = InOnlineSession();
    const std::string banner = in_session ? NetOverlayContent().banner : std::string();
    const bool friend_toast_up = !doa4::rpo::live::CurrentFriendToast().empty();
    friend_toast_active_ = friend_toast_up;
    const bool fight_conn_up = doa4::rpo::fight_conn_hud::Published(ReadyNowMs()).HasVisible();
    fight_conn_hud_active_ = fight_conn_up;
    const bool want = match_box_.overlay || REXCVAR_GET(doa4_show_fps) ||
                      update_notice_shown_ ||  // Task 15: the start-up update notice on the title
                      import_notice_shown_ ||  // start-up outdated imported costumes/stages notice on the title
                      (net_overlay_ && net_overlay_->TimedUp()) ||  // real online Task 12: a timed text is up
                      ready_hud_active_ ||
                      friend_toast_up ||
                      fight_conn_up ||
                      !banner.empty();
    if (banner != net_logged_banner_) {
      net_logged_banner_ = banner;
      if (!banner.empty()) REXLOG_INFO("[doa4][NET] overlay: banner \"{}\"", banner);
    }
    if (want && !net_overlay_) {
      net_overlay_.Attach(ui, std::make_unique<doa4::NetOverlay>(ui, [this] { return NetOverlayContent(); }));
      REXLOG_INFO("[doa4][NET] overlay: shown");
    } else if (!want && net_overlay_) {
      net_overlay_.Reset();
      REXLOG_INFO("[doa4][NET] overlay: hidden");
    }
  }

  // The match box (match-box plan Task 2). UI thread only.
  bool RefreshMatchBox() {
    namespace ov = doa4::online_view;
    namespace rm = doa4::rpo::match;
    ov::MatchBoxIn in;
    in.on = REXCVAR_GET(netplay_match_box);
    in.in_session = InOnlineSession();
    in.fight_state = doa4::np::LastFightState();
    if (in.in_session) {
      const doa4::np::NetTiming t = doa4::np::LastTiming();
      in.delay = t.delay;
      in.ping_ms = ov::SessionPing(t.ping_ms);
      in.rollback_window = t.rollback_window;
      in.rollback_depth = t.rb_recent_depth;
    } else if (const std::optional<rm::BoxMatch> box = rm::PublishedBox();
               box && doa4::rpo::live::CurrentSid() != 0) {
      in.room_match = true;
      in.delay = int(box->delay);
      const doa4::rpo::rollback::HudState rb_hud = doa4::rpo::rollback::HudSnapshot();
      if (rb_hud.active && rb_hud.window > 0) {
        in.rollback_window = rb_hud.window;
        in.rollback_depth = rb_hud.recent_depth;
      }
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

  // F9: the match box on or off (in memory only; the Online tab checkbox saves the setting).
  void ToggleNetStats() {
    if (startup_busy_) return;
    const bool now = !rex::cvar::Query<bool>("netplay_match_box");
    rex::cvar::SetFlagByName("netplay_match_box", now ? "true" : "false");
    REXLOG_INFO("[doa4][NET] F9: match box {}", now ? "on" : "off");
    RefreshMatchBox();
    UpdateNetOverlay();
  }

  // F7: the FPS line (in memory only; the Game tab checkbox saves the setting).
  void ToggleFps() {
    if (startup_busy_) return;
    const bool now = !rex::cvar::Query<bool>("doa4_show_fps");
    rex::cvar::SetFlagByName("doa4_show_fps", now ? "true" : "false");
    REXLOG_INFO("[doa4][UI] F7: FPS line {}", now ? "on" : "off");
    UpdateNetOverlay();
  }

  uint32_t GpuSwaps() {
    auto* xenos = REX_INTERFACE(rex::gpu::IXenosTitleControl);
    return xenos ? static_cast<uint32_t>(xenos->SwapCount()) : 0u;
  }

  // Ten times a second on the UI thread: everything that follows state other parts of the game change.
  void UiTick() {
    if (net_closing_.load(std::memory_order_acquire)) return;
    UpdateCursor();
    if (startup_busy_) return;
    SyncCostumeCounts();
    LatchSuitsRestart();
    if (!sw_renderer_checked_) EvaluateSoftwareRendererWarning();
    if (doa2u_flow_) doa2u_flow_->Tick();
    if (doa3_flow_) doa3_flow_->Tick();
    TickUpscaling();
    PollExtrasRequest();
    SaveLanguageChoice();
    SaveAgeChoice();
    SaveCreateMaxPingChoice();
    SaveAlphaNoticeSeen();
    SaveDoa2uNoticeSeen();
    PollUpdateNotice();
    PollOnlineNotice();
    PollRetailUpnp();
    doa4::rpo::live::PollFriends();
    {
      const bool p2p_now = InOnlineSession();
      if (p2p_now != last_p2p_session_active_) {
        last_p2p_session_active_ = p2p_now;
        doa4::rpo::live::SetP2pSessionActive(p2p_now);
      }
    }
    if (photo_notice_) photo_notice_->CheckExpiry();
    // match-box Task 2 (MB-T2d): before PaintOverlayDuringHold, so the hold watch sees the new content on this tick
    const auto ready_hud = doa4::rpo::ready::PublishedHud(ReadyNowMs());
    const bool ready_now = ready_hud.mode != doa4::rpo::ready::HudMode::kNone;
    const bool ready_changed = ready_now != ready_hud_active_;
    ready_hud_active_ = ready_now;
    const bool turn_ping_taken = doa4::rpo::ready::TakeChallengerTurnNotification();
    if (doa4::rpo::ready::ShouldNotifyChallengerTurn(turn_ping_taken, ready_hud.mode, HasUIWindow(),
                                                     rex::cvar::Query<bool>("doa4_ready_turn_ping"))) {
      doa4::rpo::ready::NotifyChallengerTurn(OwnerWindow(), rex::cvar::Query<int32_t>("doa4_ready_turn_ping_volume"));
      REXLOG_INFO("[doa4][RPO] ready: challenger turn notification pinged");
    }
    const bool friend_toast_now = !doa4::rpo::live::CurrentFriendToast().empty();
    const bool friend_toast_changed = friend_toast_now != friend_toast_active_;
    friend_toast_active_ = friend_toast_now;
    const bool fight_conn_now = doa4::rpo::fight_conn_hud::Published(ReadyNowMs()).HasVisible();
    const bool fight_conn_changed = fight_conn_now != fight_conn_hud_active_;
    fight_conn_hud_active_ = fight_conn_now;
    if (RefreshMatchBox() || ready_changed || friend_toast_changed || fight_conn_changed) UpdateNetOverlay();
    SyncOnlineChat();
    if (REXCVAR_GET(doa4_show_fps)) {
      const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
      fps_meter_.Sample(GpuSwaps(), now);
      const bool unlocked_on = rex::gpu::unlocked::ActiveRate() != 60;
      if (unlocked_on) {
        presented_rate_meter_.Sample(rex::gpu::unlocked::PresentedCount(), now);
      } else {
        presented_rate_meter_ = {};
      }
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
    if (!HasUIWindow()) return;
    rex::ui::IUISystem* ui = FindUI();
    std::string text;
    const uint32_t ms = doa4::rpo::live::kNoticeMs;
    const bool show = doa4::rpo::live::TakeNotice(&text) && !text.empty();
    if (show) {
      if (!net_overlay_) {
        net_overlay_.Attach(ui, std::make_unique<doa4::NetOverlay>(ui, [this] { return NetOverlayContent(); }));
        REXLOG_INFO("[doa4][NET] overlay: shown");
      }
      net_overlay_->ShowFor(text, ms);
      online_notice_up_ = true;
      REXLOG_INFO("[doa4][RPO] notice shown for {} ms: {}", ms, text);
    } else if (online_notice_up_ && !(net_overlay_ && net_overlay_->TimedUp())) {
      online_notice_up_ = false;
      UpdateNetOverlay();
    }
  }

  // DOA ONLINE router port mapping (UPnP / PCP / NAT-PMP on Slot::kRetail): opens the room carrier's UDP port (default
  // 7240) so symmetric-NAT / tethered peers can reach this host's direct port-learning path even behind port-restricted
  // home routers. Runs asynchronously on np_upnp's shared worker independently of Private Lobby's Slot::kLobby mapping.
  void StartRetailUpnp() {
    if (session_) return;
    const uint16_t port = doa4::rpo::live::CarrierPublicPort();
    if (port == 0) return;
    const doa4::np::net::Config nc = NetConfig();
    if (!nc.upnp) {
      REXLOG_INFO("[doa4][RPO] router: UPnP/PCP/NAT-PMP off (netplay_upnp=false)");
      return;
    }
    doa4::np::upnp::MapAsync(port, doa4::np::portmap::MethodsFor(true, nc.portmap), doa4::np::upnp::Slot::kRetail);
    rpo_upnp_started_ = true;
    rpo_upnp_port_ = port;
    REXLOG_INFO("[doa4][RPO] router: asking router to open UDP {} (UPnP / PCP / NAT-PMP)", port);
  }

  void PollRetailUpnp() {
    if (!rpo_upnp_started_) return;
    const uint64_t now = ReadyNowMs();
    if (rpo_upnp_next_poll_ms_ != 0 && now < rpo_upnp_next_poll_ms_) return;
    rpo_upnp_next_poll_ms_ = now + 1000;
    const doa4::np::upnp::Result r = doa4::np::upnp::Get(doa4::np::upnp::Slot::kRetail);
    if (r.lost != rpo_upnp_lost_seen_) {
      rpo_upnp_lost_seen_ = r.lost;
      REXLOG_INFO("[doa4][RPO] router: {}", r.message);
      doa4::rp::LogLine("rpo router: " + r.message);
    }
    if (r.state == doa4::np::upnp::State::kOk || r.state == doa4::np::upnp::State::kFailed) {
      const RetailUpnpSeen seen{r.state, r.method, r.external_port, r.behind_router};
      if (!rpo_upnp_logged_ || seen != rpo_upnp_seen_) {
        rpo_upnp_logged_ = true;
        rpo_upnp_seen_ = seen;
        REXLOG_INFO("[doa4][RPO] router: {}", r.message);
        doa4::rp::LogLine("rpo router: " + r.message);
      }
    }
  }

  void PaintOverlayDuringHold() {
    const bool needs = net_overlay_ && net_overlay_->NeedsPaint(NetOverlayContent());
    if (!overlay_hold_.Tick(needs, GpuSwaps())) return;
    if (overlay_hold_.StreakStarted()) REXLOG_INFO("[doa4][NET] overlay: no frame for a tick, a paint is requested");
    PostToUI([] {});  // wake UI loop so any pending overlay state draws
  }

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

  void SaveAgeChoice() {
    const std::optional<uint8_t> age = doa4::age_sync::TakePendingSave();
    if (!age) return;
    const std::string age_text = std::to_string(*age);
    if (!doa4::language::SavesChoices(session_.has_value(), guest_touched_)) {
      REXLOG_INFO("[doa4][AGE] age {} not saved (a session process never saves)", age_text);
      return;
    }
    const std::string error =
        doa4::SaveTomlKeys(ConfigPath(), {{"doa4_bust_age_on", "true"}, {"doa4_bust_age", age_text}});
    if (!error.empty()) {
      REXLOG_WARN("[doa4][AGE] age {} not saved: {}", age_text, error);
      return;
    }
    rex::cvar::SetFlagByName("doa4_bust_age_on", "true");
    rex::cvar::SetFlagByName("doa4_bust_age", age_text);
    REXLOG_INFO("[doa4][AGE] saved doa4_bust_age_on = true, doa4_bust_age = {} (game options)", age_text);
  }

  void SaveCreateMaxPingChoice() {
    const std::optional<uint16_t> max_ping = doa4::rpo::max_ping_hooks::TakePendingMaxPingSave();
    if (!max_ping) return;
    const std::string text = std::to_string(*max_ping);
    if (!doa4::language::SavesChoices(session_.has_value(), guest_touched_)) {
      REXLOG_INFO("[doa4][RPO] online_create_max_ping {} not saved (a session process never saves)", text);
      return;
    }
    const std::string error = doa4::SaveTomlKey(ConfigPath(), "online_create_max_ping", text);
    if (!error.empty()) {
      REXLOG_WARN("[doa4][RPO] online_create_max_ping {} not saved: {}", text, error);
      return;
    }
    rex::cvar::SetFlagByName("online_create_max_ping", text);
    REXLOG_INFO("[doa4][RPO] saved online_create_max_ping = {}", text);
  }

  void SaveAlphaNoticeSeen() {
    if (!doa4::rpo::max_ping_hooks::TakePendingAlphaNoticeSave()) return;
    if (!doa4::language::SavesChoices(session_.has_value(), guest_touched_)) {
      REXLOG_INFO("[doa4][RPO] online_alpha152_notice_seen true not saved (a session process never saves)");
      return;
    }
    const std::string error = doa4::SaveTomlKey(ConfigPath(), "online_alpha152_notice_seen", "true");
    if (!error.empty()) {
      REXLOG_WARN("[doa4][RPO] online_alpha152_notice_seen true not saved: {}", error);
      return;
    }
    rex::cvar::SetFlagByName("online_alpha152_notice_seen", "true");
    REXLOG_INFO("[doa4][RPO] saved online_alpha152_notice_seen = true");
  }

  void SaveDoa2uNoticeSeen() {
    if (!doa4::rpo::max_ping_hooks::TakePendingDoa2uNoticeSave()) return;
    if (!doa4::language::SavesChoices(session_.has_value(), guest_touched_)) {
      REXLOG_INFO("[doa4][RPO] online_doa2u_stages_notice_seen true not saved (a session process never saves)");
      return;
    }
    const std::string error = doa4::SaveTomlKey(ConfigPath(), "online_doa2u_stages_notice_seen", "true");
    if (!error.empty()) {
      REXLOG_WARN("[doa4][RPO] online_doa2u_stages_notice_seen true not saved: {}", error);
      return;
    }
    rex::cvar::SetFlagByName("online_doa2u_stages_notice_seen", "true");
    REXLOG_INFO("[doa4][RPO] saved online_doa2u_stages_notice_seen = true");
  }

  void PollExtrasRequest() {
    static const char* const path = doa4::np::TestSwitch("DOA4_EXTRAS_REQUEST");
    if (!path || !path[0]) return;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return;
    std::string action;
    {
      std::ifstream in(path);
      std::getline(in, action);
    }
    std::filesystem::remove(path, ec);
    const bool was_open = menu_.get() != nullptr;
    if (!was_open) ToggleMenu();
    if (menu_) menu_->TestAction(action);
    if (!was_open && menu_) CloseMenu();
  }

  void UpdateCursor() {
    rex::ui::IUISystem* ui = FindUI();
    if (!ui || !ui->HasWindow()) return;
    doa4::display::CursorInputs in;
    in.focused = ui->IsFocused();
    if (freecam_rmb_down_) return;
    in.menu_open = menu_open_.load(std::memory_order_acquire) ||
                   jukebox_open_.load(std::memory_order_acquire);
    in.setup_open = setup_open_.load(std::memory_order_acquire);
    in.sdk_overlay_open = ui->IsAnyOverlayVisible();
    in.mnk_mode = CachedMnkMode();
    in.xam_dialog_open = IsXamDialogOpen();
    const doa4::display::CursorAction action = doa4::display::DecideCursor(in);
    if (action == cursor_action_) return;
    cursor_action_ = action;
    if (action == doa4::display::CursorAction::kLeave) {
      REXLOG_INFO("[doa4][UI] cursor: left to the keyboard and mouse driver");
      return;
    }
    const bool hide = action == doa4::display::CursorAction::kHide;
    if (rex::hid::IInputSystem* input = Input()) {
      input->SetPointerMode(hide ? rex::PointerMode::kHidden : rex::PointerMode::kFree);
    }
    REXLOG_INFO("[doa4][UI] cursor: {}", hide ? "hidden" : "shown");
  }

  void SyncCostumeCounts() {
    if (!guest_ready_) return;
    static const bool offline_stand_in = doa4::np::TestSwitch("DOA4_EXTRAS_REQUEST") != nullptr;
    if (doa4::np::Active() && !offline_stand_in) return;
    if (SessionLocked()) return;
    const std::optional<uint32_t> loaded = doa4::unlocks::FindLoadedRecord(guest_);
    if (!loaded) return;
    if (int n = doa4::unlocks::ClampCostumeCounts(guest_, *loaded)) {
#if defined(DOA4_ROLLBACK)
      // T15g fix 1 F4 (review W-M1): a UI-thread guest write at a wall-clock moment, outside the cut's discipline (its
      // announce cannot hold on an unparked thread): the window is marked changed, after the write, so no load crosses
      // it. The clamp and the raise write only on a change (doa4_unlocks.cpp), so no compare here. A write racing an
      // in-flight Load is not prevented (offline play or DOA4_EXTRAS_REQUEST only; loads only by DOA4_RB_LOAD_SMOKE).
      doa4::rb::NoteWindowChanged();
#endif
      REXLOG_INFO("[doa4][EXTRAS] {} costume count(s) above the maximum lowered", n);
    }
    if (!doa4::unlocks::FindProfile(guest_)) return;
    for (const doa4::tweaks::Tweak& tweak : doa4::tweaks::AllTweaks()) {
      if (tweak.additions.empty() || !rex::cvar::Query<bool>(tweak.cvar)) continue;
      for (const doa4::tweaks::CostumeAddition& addition : tweak.additions) {
        if (doa4::unlocks::RaiseCostumes(guest_, *loaded, addition.character)) {
#if defined(DOA4_ROLLBACK)
          doa4::rb::NoteWindowChanged();  // T15g fix 1 F4: as the clamp's, after the write
#endif
          REXLOG_INFO("[doa4][EXTRAS] {}: costumes raised to the maximum for charId {:#x}", tweak.cvar,
                      addition.character);
        }
      }
    }
  }

  static std::unique_ptr<rex::ui::IDialog> MakeHotkeyOverlay(const char* bind_name) {
    return std::make_unique<ActionOverlayDialog>([bind_name] {
      if (active_app_) active_app_->InvokeHotkey(bind_name);
    });
  }
  // Configures fonts, DOA4 hotkeys, photo service, UI/pad timers, and typing/guide listener (called from OnInit).
  void SetUpUiAndHotkeys() {
    if (!HasUIWindow()) return;
    rex::ui::IUISystem* ui = FindUI();
    doa4::AddMenuFont(&ui->GetFonts());
    doa4::AddCostumeBadgeFont(&ui->GetFonts());
    doa4::jukebox_ui::AddSettingsLabelFont(&ui->GetFonts());
    doa4::AddChatFont(&ui->GetFonts());
    doa4::AddFrameDataFonts(&ui->GetFonts());

    // Move the SDK's default achievements overlay bind off F7 so F7 belongs to DOA4's FPS counter.
    // Any explicit user rebind (including F7 or cleared "") is preserved or restored by ReapplySavedHotkeys().
    if (rex::cvar::Query<std::string>("ui.bind.achievements") == "F7") {
      rex::cvar::SetFlagByName(
          "ui.bind.achievements",
          doa4::hotkeys::kHotkeys[doa4::hotkeys::kAchievements].default_key);
    }

    // Register all seven DOA4 port bind callbacks (also invoked by DOA4_TEST_HOTKEY).
    (void)PortBind("bind_doa4_diag", [this] { ToggleDiagOverlay(); });
    (void)PortBind("bind_doa4_netstats", [this] { ToggleNetStats(); });
    (void)PortBind("bind_doa4_fps", [this] { ToggleFps(); });
    (void)PortBind("bind_doa4_hitboxes", [this] { ToggleHitboxOverlay(); });
    (void)PortBind("bind_doa4_frame_data", [this] { CycleFrameDataMode(); });
    (void)PortBind("bind_doa4_freecam", [this] { ToggleFreeCam(); });
    doa4::freecam::runtime::ReloadSettingsFromCvars();
    doa4::freecam::runtime::SetPhotoCallback([this] { PostToUI([this] { TakePhoto(); }); });
    (void)PortBind("bind_doa4_audiomark", [] {
      const int32_t f = doa4::np::SessionFrame();
      if (f >= 0) {
        doa4::np::LogLine("adiag: MARK - the player pressed F8 at frame " + std::to_string(f));
        doa4::np::RequestTraceMark();
      } else {
        REXLOG_INFO("[doa4][NP] adiag: MARK - F8 pressed outside an online session");
      }
    });
    (void)PortBind("bind_doa4_menu", [this] {
      const rex::VirtualKey key = rex::ParseVirtualKey(
          rex::cvar::Query<std::string>(doa4::hotkeys::kHotkeys[doa4::hotkeys::kMenu].cvar));
      const bool escape_or_return = key == rex::VirtualKey::kEscape || key == rex::VirtualKey::kReturn;
      if (doa4::pad_box::MenuKeyStandsDown(IsXamDialogOpen(), menu_.get() != nullptr, escape_or_return)) {
        REXLOG_INFO("[doa4][UI] menu key stood down: a message box is open");
        return;
      }
      ToggleMenu();
    });
    (void)PortBind("bind_doa4_fullscreen", [this] {
      if (setup_ || portable_dialog_ || startup_busy_ || !HasUIWindow()) return;
      const std::string error = ApplyScreenMode(std::nullopt);
      if (!error.empty()) REXLOG_WARN("[doa4][UI] fullscreen hotkey: {}", error);
    });
    (void)PortBind("bind_doa4_photo", [this] { TakePhoto(); });

    static constexpr rex::ui::OverlayConfig kDoa4Overlays[] = {
        {"doa4_diag", {rex::VirtualKey::kF6}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_diag"); }},
        {"doa4_netstats", {rex::VirtualKey::kF9}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_netstats"); }},
        {"doa4_fps", {rex::VirtualKey::kF7}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_fps"); }},
        {"doa4_hitboxes", {rex::VirtualKey::kF10}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_hitboxes"); }},
        {"doa4_frame_data", {rex::VirtualKey::kF2}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_frame_data"); }},
        {"doa4_audiomark", {rex::VirtualKey::kF8}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_audiomark"); }},
        {"doa4_menu", {rex::VirtualKey::kEscape}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_menu"); }},
        {"doa4_fullscreen", {rex::VirtualKey::kF11}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_fullscreen"); }},
        {"doa4_photo", {rex::VirtualKey::kF12}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_photo"); }},
        {"doa4_freecam", {rex::VirtualKey::kF1}, [](rex::ui::IUISystem&) { return MakeHotkeyOverlay("bind_doa4_freecam"); }},
    };
    if (auto added = ui->AddOverlays(kDoa4Overlays); !added) {
      REXLOG_WARN("[doa4][UI] AddOverlays failed: {}", added.error().message);
    }

    const char* diag_env = std::getenv("DOA4_DIAG_OVERLAY");
    if (diag_env && diag_env[0] == '1') ToggleDiagOverlay();
    if (rex::cvar::Query<bool>("doa4_show_hitboxes") && guest_ready_) {
      SetHitboxOverlay(true);
    }
    doa4::frame_data::runtime::SetTintEnabled(rex::cvar::Query<bool>("doa4_frame_data_tint"));
    if (const auto fd_mode = doa4::frame_data::ParseDisplayMode(rex::cvar::Query<std::string>("doa4_frame_data"));
        fd_mode != doa4::frame_data::DisplayMode::kOff && guest_ready_) {
      SetFrameDataMode(fd_mode);
    }

    running_renderer_ = GetGraphics().GetDriverName();
    saved_renderer_ = rex::cvar::Query<std::string>("gpu_driver");
    if (saved_renderer_.empty() || saved_renderer_ == "any") {
      saved_renderer_ = running_renderer_;
    }
    running_scale_ = rex::cvar::Query<int32_t>("resolution_scale");
    saved_scale_ = running_scale_;
    running_native_scale_pct_ = rex::cvar::Query<int32_t>("doa4_native_scale_pct");
    saved_native_scale_pct_ = running_native_scale_pct_;
    saved_frame_rate_ = rex::cvar::Query<int32_t>("unlocked_frame_rate");
    running_frame_rate_ = saved_frame_rate_;
    running_force_1x_msaa_ = rex::cvar::Query<bool>("force_1x_msaa");
    saved_force_1x_msaa_ = running_force_1x_msaa_;
    running_speakers_ = rex::cvar::Query<std::string>("audio_speakers");
    saved_speakers_ = running_speakers_;
    REXLOG_INFO("[doa4][UI] gpu_driver {} resolution_scale {} doa4_native_scale_pct {} fullscreen {} "
                "swap_post_effect {} anisotropic_override {} force_1x_msaa {} doa4_native_xbox_gamma {}",
                running_renderer_, running_scale_, running_native_scale_pct_,
                rex::cvar::Query<bool>("fullscreen"),
                rex::cvar::Query<std::string>("swap_post_effect"),
                rex::cvar::Query<int32_t>("anisotropic_override"), running_force_1x_msaa_,
                rex::cvar::Query<bool>("doa4_native_xbox_gamma"));
    EvaluateSoftwareRendererWarning();

    const char* menu_env = std::getenv("DOA4_MENU_OPEN");  // for tests
    if (menu_env && menu_env[0] == '1') {
      ToggleMenu();
      menu_tick_ = std::thread([this] {
        using namespace std::chrono_literals;
        while (!menu_tick_stop_.load(std::memory_order_acquire)) {
          PostToUI([this] {
            if (menu_) menu_->PollNetState();
          });
          for (int i = 0; i < 10 && !menu_tick_stop_.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(25ms);
          }
        }
      });
    }
    UpdateNetOverlay();
    doa4::discord::Start();
    ui_tick_ = std::thread([this] {
      using namespace std::chrono_literals;
      while (!menu_tick_stop_.load(std::memory_order_acquire)) {
        PostToUI([this] { UiTick(); });
        for (int i = 0; i < 4 && !menu_tick_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(25ms);
        }
      }
    });
    StartGfxTest();
    SetUpPhotos();

    const std::string config_text = ReapplySavedHotkeys();
    if (doa4::hotkeys::StartTakesReturn(
            config_text, rex::cvar::Query<std::string>(doa4::hotkeys::kHotkeys[doa4::hotkeys::kMenu].cvar),
            rex::cvar::Query<std::string>("keybind_start"), SameKeyName) &&
        rex::cvar::SetFlagByName("keybind_start", "Return")) {
      REXLOG_INFO("[doa4][UI] keybind_start Escape -> Return (not saved; the menu's key is {})",
                  rex::cvar::Query<std::string>(doa4::hotkeys::kHotkeys[doa4::hotkeys::kMenu].cvar));
    }
    TestMenuSave();
    event_listener_guard_ = ui->AddEventListener(*this);
    SetUpTestSwitches();
    pad_tick_ = std::thread([this] {
      using namespace std::chrono_literals;
      while (!menu_tick_stop_.load(std::memory_order_acquire)) {
        PostToUI([this] { PadTick(); });
        for (int i = 0; i < 2 && !menu_tick_stop_.load(std::memory_order_acquire); ++i) {
          std::this_thread::sleep_for(8ms);
        }
      }
    });
  }

  std::function<void()> PortBind(std::string_view name, std::function<void()> callback) {
    port_binds_[std::string(name)] = callback;
    return callback;
  }

  static rex::hid::IInputSystem* Input() {
    return REX_INTERFACE(rex::hid::IInputSystem);
  }

  static rex::netplay::IHidTitleControl* HidControl() {
    return REX_INTERFACE(rex::netplay::IHidTitleControl);
  }

  // HK9 (UI thread, every 16 ms): the Guide button of every pad slot, Free Camera pad input, and the test switches.
  void PadTick() {
    if (menu_tick_stop_.load(std::memory_order_acquire) || startup_busy_) return;
    doa4::freecam::runtime::SetSessionLocked(SessionLocked());
    rex::netplay::IHidTitleControl* hid = HidControl();
    if (hid) {
      rex::ui::IUISystem* ui = FindUI();
      const bool focus = ui && ui->IsFocused();
      doa4::freecam::runtime::SetWindowFocused(focus);
      const bool guide_enabled = !rex::cvar::Query<bool>("doa4_disable_guide_button");
      std::array<bool, 4> slot_input_down{};
      bool exit_hold_changed = false;
      for (int slot = 0; slot < 4; ++slot) {
        const rex::netplay::RawPadReading raw = hid->GetRawPadState(uint32_t(slot));
        if (close_hold_.Holds(slot)) {
          namespace pm = doa4::pad_menu;
          const pm::PadRead status = raw.status == rex::netplay::RawPadStatus::kOk     ? pm::PadRead::kOk
                                     : raw.status == rex::netplay::RawPadStatus::kBusy ? pm::PadRead::kBusy
                                                                                       : pm::PadRead::kGone;
          close_hold_.Step(slot, status, raw.state.buttons);
          if (!close_hold_.Holds(slot)) {
            PublishCloseHold();
            REXLOG_INFO("[doa4][UI] pad slot {} live again after the menu closed", slot);
          }
        }
        if (raw.status == rex::netplay::RawPadStatus::kBusy) {
          doa4::freecam::runtime::ClearPadSample(slot, /*disconnected=*/false);
          slot_input_down[slot] = freecam_last_pad_down_[slot];
          if (freecam_exit_hold_[slot] > 0) {
            if (--freecam_exit_hold_[slot] == 0) exit_hold_changed = true;
          }
          continue;
        }
        if (raw.status != rex::netplay::RawPadStatus::kOk) {
          guide_watch_[slot] = doa4::pad_menu::GuideWatch{};
          doa4::freecam::runtime::ClearPadSample(slot, /*disconnected=*/true);
          freecam_last_pad_down_[slot] = false;
          if (freecam_exit_hold_[slot] > 0) {
            freecam_exit_hold_[slot] = 0;
            exit_hold_changed = true;
          }
          continue;
        }
        const bool down_now = raw.state.buttons != 0 || raw.state.left_trigger > 30 || raw.state.right_trigger > 30;
        slot_input_down[slot] = down_now;
        freecam_last_pad_down_[slot] = down_now;
        if (freecam_exit_hold_[slot] > 0) {
          if (!down_now || --freecam_exit_hold_[slot] == 0) {
            freecam_exit_hold_[slot] = 0;
            exit_hold_changed = true;
          }
        }
        const bool guide = (raw.state.buttons & doa4::pad_menu::kGuide) != 0;
        if (guide_watch_[slot].Step(guide, focus, guide_enabled)) GuideToggle(slot);
        const rex::hid::PadCalibration cal = hid->GetPadCalibration(static_cast<uint32_t>(slot));
        const rex::hid::StickAxes fc_left =
            rex::hid::ApplyStickCalibration(cal.left, raw.state.thumb_lx, raw.state.thumb_ly);
        const rex::hid::StickAxes fc_right =
            rex::hid::ApplyStickCalibration(cal.right, raw.state.thumb_rx, raw.state.thumb_ry);
        doa4::freecam::runtime::FeedPadSample(slot, raw.state.buttons, raw.state.left_trigger,
                                              raw.state.right_trigger, fc_left.x, fc_left.y,
                                              fc_right.x, fc_right.y, focus);
      }
      const bool freecam_now = doa4::freecam::runtime::Active();
      const doa4::freecam::FreeCamHoldTransition tr =
          freecam_hold_sync_.OnPadTick(freecam_now, exit_hold_changed);
      if (tr.exited_flying) {
        for (int slot = 0; slot < 4; ++slot) {
          if (slot_input_down[slot]) {
            freecam_exit_hold_[slot] = doa4::pad_menu::kCloseHoldTicks;
          }
        }
      }
      if (tr.release_mouse_lock) SetFreeCamMouseLock(false);
      if (tr.hold_keys_down) hid->HoldKeysDownNow();
      if (tr.publish_hold) PublishCloseHold();
    }
    SyncFreeCamOverlay();
    TestSwitchTick(hid);
#if defined(__APPLE__)
    MacOfflineTestTick(hid);
#endif
  }

#if defined(__APPLE__)
  // Local regression-test seam. It is explicitly opt-in, expires held buttons
  // even if the driver dies, and never injects into an online/replay session.
  // The test driver's atomic command file contains: sequence mask hold_ms action [mask_p2].
  // Dual-pad mode is a separate explicit opt-in and isolates guest input from physical devices.
  // Action 1 captures a frame; 2/3 switch windowed/fullscreen in memory only; 4 reads stage status.
  template <typename Hid>
  void MacOfflineTestTick(Hid* hid) {
    constexpr bool has_dual_pad = requires(Hid& control) {
      control.SetMacOfflineDualPad(false, uint16_t{0}, uint16_t{0});
    };
    static const char* path = std::getenv("DOA4_MAC_TEST_CONTROL");
    if (!path || !*path || !hid) return;
    using Clock = std::chrono::steady_clock;
    static auto next_poll = Clock::time_point{};
    static auto release_at = Clock::time_point{};
    static uint64_t last_seq = 0;
    static bool held = false;
    static bool dual_enabled = false;
    static const bool dual_requested = [] {
      if constexpr (!has_dual_pad) return false;
      const char* dual = std::getenv("DOA4_MAC_TEST_DUAL_PAD");
      const char* rp = std::getenv("DOA4_RP");
      return dual && std::string_view(dual) == "1" && rp && std::string_view(rp) == "off";
    }();
    const auto now = Clock::now();
    const bool offline = doa4::rp::Get().mode == doa4::rp::Mode::kOff &&
                         !std::getenv("DOA4_NP") && !InOnlineSession() &&
                         !doa4::np::Active();
    if (dual_requested && offline != dual_enabled) {
      dual_enabled = offline;
      if constexpr (has_dual_pad) hid->SetMacOfflineDualPad(dual_enabled, 0, 0);
      held = false;
    }
    if (held && (!offline || now >= release_at)) {
      if constexpr (has_dual_pad) {
        if (dual_enabled) hid->SetMacOfflineDualPad(true, 0, 0);
        else hid->SetTestButtons(0);
      } else {
        hid->SetTestButtons(0);
      }
      held = false;
    }
    if (!offline || now < next_poll) return;
    next_poll = now + std::chrono::milliseconds(40);
    std::ifstream command(path);
    uint64_t seq = 0;
    unsigned mask = 0, hold_ms = 0, photo = 0, mask_p2 = 0;
    if (!(command >> seq >> mask >> hold_ms >> photo) ||
        seq <= last_seq || mask > 0xffff || hold_ms > 10000 || photo > 4 ||
        (dual_enabled && (!(command >> mask_p2) || mask_p2 > 0xffff))) return;
    last_seq = seq;
    if constexpr (has_dual_pad) {
      if (dual_enabled) {
        hid->SetMacOfflineDualPad(true, static_cast<uint16_t>(mask), static_cast<uint16_t>(mask_p2));
      } else {
        hid->SetTestButtons(static_cast<uint16_t>(mask));
      }
    } else {
      hid->SetTestButtons(static_cast<uint16_t>(mask));
    }
    held = mask != 0 || mask_p2 != 0;
    release_at = now + std::chrono::milliseconds(hold_ms);
    if (photo == 4 && guest_.read) {
      // Read the stage-selection fields used by the existing stage-tier hooks.
      // Never change guest RAM: this is confirmation for the controller script.
      const uint32_t stage = guest_.ReadBe32(0x8310B710u);
      const uint32_t cursor = guest_.ReadBe32(0x8310B718u);
      const uint32_t exit_reason = guest_.ReadBe32(0x8310B63Cu);
      const uint8_t stage_slot = guest_.Read(0x82FCC967u);
      const uint8_t active = stage_slot < 2u ? guest_.Read(0x83035CC4u + stage_slot) : 0xffu;
      REXLOG_INFO("[doa4][MAC-TEST] stage status seq={} selected={} cursor={} exit={} active={}",
                  seq, stage, cursor, exit_reason, active);
      namespace fd = doa4::frame_data;
      const uint8_t scene = guest_.Read(fd::kSceneStateAddr);
      // Read-only offline test telemetry works for the original single-pad
      // CPU fixture as well as dual-pad; no normal gameplay path reads this.
      if (scene == 3u) {
        namespace sel = doa4::doa2u_select;
        const uint32_t columns = guest_.ReadBe32(0x831030A4u);
        const uint32_t rows = guest_.ReadBe32(0x831030A0u);
        // From sub_825249A0: each select struct's pad-byte pointer is one of
        // four fixed entries at 0x82E76354+8*i. Never dereference another value.
        for (uint32_t i = 0; i < sel::kPlayers; ++i) {
          const uint32_t s = sel::kStructBase + sel::kStructStride * i;
          const uint32_t ptr = guest_.ReadBe32(s + sel::kPadPointerOffset);
          const bool mapped = ptr >= 0x82E76354u && ptr <= 0x82E7636Cu &&
                              (ptr - 0x82E76354u) % 8u == 0u;
          const uint8_t pad = mapped ? guest_.Read(ptr) : 0xffu;
          // sub_82525848 increments +32 after a costume commitment; +36
          // is the number of selections this human must complete.
          REXLOG_INFO("[doa4][MAC-TEST] select status seq={} columns={} rows={} slot={} human={} pad={} state={} cell={} char={} committed={} limit={}",
                      seq, columns, rows, i, guest_.Read(0x830B8C84u + i), pad,
                      guest_.ReadBe32(s), guest_.Read(s + 28u), guest_.Read(s + sel::kCharacterOffset),
                      guest_.ReadBe32(s + 32u), guest_.ReadBe32(s + 36u));
        }
      }
      // The select roster uses two teams of 15 slots (doa4_suits_hooks.cpp).
      // Read only the first two entries per team, including after the final
      // costume commit has transitioned to stage select.
      {
        REXLOG_INFO("[doa4][MAC-TEST] select roster seq={} counts=({}, {}) chars=({}, {}, {}, {}) costumes=({}, {}, {}, {})",
                    seq, guest_.Read(0x83103064u), guest_.Read(0x83103065u),
                    guest_.Read(0x83103074u), guest_.Read(0x83103075u),
                    guest_.Read(0x83103074u + 15u), guest_.Read(0x83103075u + 15u),
                    guest_.Read(0x831030BCu), guest_.Read(0x831030BDu),
                    guest_.Read(0x831030BCu + 15u), guest_.Read(0x831030BDu + 15u));
      }
      if (scene == fd::kSceneFight) {
        const auto fighter_pos = [&](uint32_t fighter, uint32_t offset) {
          return std::bit_cast<float>(guest_.ReadBe32(fd::kFighterRecordBase +
                                                     fighter * fd::kFighterRecordStride + offset));
        };
        const float y0 = fighter_pos(0, fd::kFighterPosYOffset);
        const float y1 = fighter_pos(1, fd::kFighterPosYOffset);
        // Preserve the original phase/heights log prefix for existing parsers.
        REXLOG_INFO("[doa4][MAC-TEST] fight position seq={} phase={} heights=({}, {}) x=({}, {}) z=({}, {})",
                    seq, guest_.Read(fd::kFightStateAddr), y0, y1,
                    fighter_pos(0, fd::kFighterPosXOffset), fighter_pos(1, fd::kFighterPosXOffset),
                    fighter_pos(0, fd::kFighterPosZOffset), fighter_pos(1, fd::kFighterPosZOffset));
        namespace ac = doa4::alpha_colours;
        namespace sr = doa4::np::start_rules;
        const uint8_t c0 = guest_.Read(ac::kPlayers + ac::kPlayerCharacter);
        const uint8_t c1 = guest_.Read(ac::kPlayers + ac::kPlayerSize + ac::kPlayerCharacter);
        const uint8_t tag = guest_.Read(sr::kTagFlag);
        // The menu/rules mode distinguishes actual Watch Single/Tag
        // (0x0F/0x10; see doa4_move_guard.h) from Versus. Watch can keep
        // pad0's selection/camera ownership flag set, despite all fighters
        // actually being AI-controlled. Read only, under test action4.
        REXLOG_INFO("[doa4][MAC-TEST] fight mode seq={} menu={} active={}",
                    seq, guest_.Read(0x82FCC93Bu), guest_.Read(0x83035CC0u));
        REXLOG_INFO("[doa4][MAC-TEST] fight fighters seq={} chars=({}, {}) human=({}, {}) time={} tag={}",
                    seq, c0, c1, guest_.Read(0x830B8C84u), guest_.Read(0x830B8C85u),
                    guest_.Read(sr::kTimeSeconds), tag);
        if (tag) {
          // Active fighter records change on legitimate tag-outs. The even
          // and odd inactive partner records let a CPU Tag benchmark verify
          // both teams without incorrectly requiring the same active fighter.
          REXLOG_INFO("[doa4][MAC-TEST] fight tag roster seq={} active=({}, {}) mates=({}, {}) human=({}, {}, {}, {}) time={} tag={}",
                      seq, c0, c1,
                      guest_.Read(ac::kTagEven + ac::kTagCharacter),
                      guest_.Read(ac::kTagOdd + ac::kTagCharacter),
                      guest_.Read(0x830B8C84u), guest_.Read(0x830B8C85u),
                      guest_.Read(0x830B8C86u), guest_.Read(0x830B8C87u),
                      guest_.Read(sr::kTimeSeconds), tag);
        }
      }
    }
    if (photo == 2 || photo == 3) {
      const bool ok = rex::cvar::SetFlagByName("fullscreen", photo == 3 ? "true" : "false");
      REXLOG_INFO("[doa4][MAC-TEST] fullscreen {} runtime switch {}", photo == 3, ok);
    }
    REXLOG_INFO("[doa4][MAC-TEST] command {} mask {} hold {}ms action {}",
                seq, mask, hold_ms, photo);
    if (dual_enabled) {
      REXLOG_INFO("[doa4][MAC-TEST] command {} p2 mask {}", seq, mask_p2);
    }
  }
#endif

  void GuideToggle(int slot) {
    if (chat_typing_.load(std::memory_order_acquire)) return;
    ToggleMenu(slot);
  }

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
    if (const char* t = std::getenv("DOA4_TEST_HOTKEY"); t && *t) {
      const std::optional<std::vector<doa4::hotkeys::HotkeyPress>> presses = doa4::hotkeys::ParseTestHotkey(t);
      if (!presses) {
        REXLOG_INFO("[doa4][TEST] DOA4_TEST_HOTKEY ignored: {}", t);
      } else {
        for (const doa4::hotkeys::HotkeyPress& p : *presses) {
          if (port_binds_.count(p.name)) {
            test_hotkeys_.push_back(TestHotkeyPress{p, false});
          } else {
            REXLOG_INFO("[doa4][TEST] DOA4_TEST_HOTKEY ignored: {}@{}", p.name, p.frame);
          }
        }
      }
    }
  }

  void TestSwitchTick(rex::netplay::IHidTitleControl* hid) {
    if (!test_guide_ && test_hotkeys_.empty()) return;
    if (test_inject_on_.load(std::memory_order_acquire) && !doa4::np::Active()) ClearTestInject("the session ended");
    if (test_dir_.empty() || !InOnlineSession()) return;
    const int32_t frame = doa4::np::LastTiming().frame;
    if (test_guide_) {
      const doa4::pad_menu::TestGuideStep step = test_guide_->Step(frame);
      if (step.inject == doa4::pad_menu::Inject::kOn && hid && doa4::np::Active()) {
        hid->SetTestButtons(kTestGuideBits);
        test_inject_on_.store(true, std::memory_order_release);
        TestLine("[doa4][TEST] guide inject on at frame " + std::to_string(frame));
      } else if (step.inject == doa4::pad_menu::Inject::kOff && ClearTestInject("")) {
        TestLine("[doa4][TEST] guide inject off at frame " + std::to_string(frame));
      }
      if (step.toggle) {
        GuideToggle(0);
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

  bool ClearTestInject(const char* why) {
    if (!test_guide_) return false;
    const bool was_on = test_inject_on_.exchange(false, std::memory_order_acq_rel);
    if (rex::netplay::IHidTitleControl* hid = HidControl()) hid->SetTestButtons(0);
    if (was_on && why && *why) {
      TestLine(std::string("[doa4][TEST] guide inject off at frame ") + std::to_string(doa4::np::SessionFrame()) +
               " (" + why + ")");
    }
    return was_on;
  }

  static void TestLine(const std::string& line) {
    REXLOG_INFO("{}", line);
    if (doa4::np::Active()) doa4::np::LogLine(line);
  }

  static bool SameKeyName(std::string_view a, std::string_view b) {
    return doa4::hotkeys::SameKey(a, b, [](std::string_view name) -> std::optional<int> {
      const rex::VirtualKey vk = rex::ParseVirtualKey(name);
      if (vk == rex::VirtualKey::kNone) return std::nullopt;
      return static_cast<int>(vk);
    });
  }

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
            v.text, [](std::string_view n) { return rex::ParseVirtualKey(n) != rex::VirtualKey::kNone; }, &why,
            others, SameKeyName);
      }
      if (!rex::cvar::SetFlagByName(v.name, value)) {
        REXLOG_WARN("[doa4][UI] hotkey {}: could not set {}", v.name, value);
      } else if (!why.empty()) {
        REXLOG_INFO("[doa4][UI] hotkeys: {}", why);
      } else {
        REXLOG_INFO("[doa4][UI] hotkey {} = {} (saved)", v.name, value);
      }
    }
    // Note: on ReXGlue v0.13, GetRawPadState() always reports kPadGuide for PadTick()/GuideWatch regardless of
    // hid.guide_button, whereas hid.guide_button only gates whether 0x0400 leaks into guest/netplay GetState() reads.
    // Keep the SDK default (false) unless dead_or_alive_4.toml explicitly enables it.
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
      PostToUI([this, result] { ShowPhotoNotice(result); });
    };
    photo_ = std::make_unique<doa4::photo::Service>(std::move(hooks));
    StartPhotoTest();
  }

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
    if (startup_busy_) return;
    if (photo_) photo_->RequestHotkeyPhoto();
  }

  // The game's frame after the render scale and FXAA, before the window
  // downscale and any overlay. Callable from any thread.
  bool CaptureFrame(doa4::photo::Image* image) {
    auto* xenos = REX_INTERFACE(rex::gpu::IXenosTitleControl);
    rex::gpu::CapturedFrame raw;
    if (!xenos || !xenos->CaptureGuestOutput(raw)) return false;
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
    if (photo_closing_.load(std::memory_order_acquire) || !HasUIWindow()) return;
    rex::ui::IUISystem* ui = FindUI();
    photo_notice_.Reset();
    const uint64_t serial = result.serial;
    photo_notice_.Attach(ui, std::make_unique<doa4::PhotoNotice>(
        ui, result.text, result.error, [this, serial] {
          PostToUI([this, serial] {
            if (photo_notice_serial_ == serial) photo_notice_.Reset();
          });
        }));
    photo_notice_serial_ = serial;
  }

  void StartPhotoTest() {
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
            PostToUI([this] { TakePhoto(); });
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
        PostToUI([this] { TakePhoto(); });
      }
    });
  }

  // Live anti-aliasing switch, for the menu and DOA4_GFX_TEST.
  void SetPostEffect(int index) {
    if (index < 0 || index >= int(doa4::graphics::kAntiAliasing.size())) return;
    const char* value = doa4::graphics::kAntiAliasing[index].value;
    auto* xenos = REX_INTERFACE(rex::gpu::IXenosTitleControl);
    auto* native_drv = doa4::native_render::ActiveNativeDriver();
    if (!xenos && !native_drv) {
      REXLOG_WARN("[doa4][GFX] post effect -> {}: no graphics system; applies at the next start",
                  value);
      return;
    }
    if (xenos) {
      xenos->SetSwapPostEffect(value);
    }
    if (native_drv) {
      native_drv->SetPostEffect(doa4::native_render::ParseSwapPostEffect(value));
    }
    REXLOG_INFO("[doa4][GFX] post effect -> {}", value);
  }

  // Live Xbox 360 display gamma (DC_LUT) toggle for the native renderer menu checkbox.
  void SetXboxGamma(bool on) {
    if (auto* native_drv = doa4::native_render::ActiveNativeDriver()) {
      native_drv->SetXboxGammaEnabled(on);
    }
    REXLOG_INFO("[doa4][GFX] xbox gamma (DC_LUT) -> {}", on ? "on" : "off");
  }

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
        PostToUI([this, index] { SetPostEffect(index); });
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
    rex::ui::IUISystem* ui = FindUI();
    if (!ui || !ui->HasWindow()) return "Could not change the screen mode: no window.";
    const bool cur_fs = ui->GetSettings().fullscreen.Get();
    const bool cur_excl = ui->GetSettings().fullscreen_exclusive.Get();
    const doa4::display::ScreenStep step = doa4::display::StepScreenMode(
        pick, cur_fs, cur_excl, cur_fs && cur_excl,
        rex::cvar::Query<std::string>("doa4_fullscreen_last"), doa4::kExclusiveFullscreenSupported);
    if (!step.change) return {};
    const bool fs = step.target != ScreenMode::kWindowed;
    const bool exclusive = step.target == ScreenMode::kExclusive;
    REXLOG_INFO("[doa4][UI] screen mode -> {} ({})",
                exclusive ? "exclusive" : fs ? "borderless" : "windowed", pick ? "menu" : "hotkey");
    // In v0.13 UISystem::WatchWindowSettings watches ui.fullscreen and ui.fullscreen_exclusive and applies them live.
    std::string error = SetPresentationSetting("fullscreen", fs ? "true" : "false", false);
    std::string next = SetPresentationSetting("fullscreen_exclusive", exclusive ? "true" : "false", false);
    if (error.empty()) error = std::move(next);
    if (!step.remember.empty()) {
      next = SetPresentationSetting("doa4_fullscreen_last", step.remember, true);
      if (error.empty()) error = std::move(next);
    }
    return error;
  }

  void ToggleMenu(std::optional<int> pad_slot = std::nullopt) {
    if (setup_ || portable_dialog_ || startup_busy_) return;  // a pre-launch screen is up: nothing else to show yet
    if (menu_) {
      CloseMenu(pad_slot ? CloseRoute::kGuide : CloseRoute::kKeyOrMouse, pad_slot);
      return;
    }
    if (!HasUIWindow()) return;
    rex::ui::IUISystem* ui = FindUI();
    close_hold_.Clear();
    PublishCloseHold();
    doa4::MenuHost host;
    host.opened_by_pad = pad_slot;
    host.dialog_owner = OwnerWindow();
    host.config_path = ConfigPath();
    host.running_renderer = running_renderer_;
    host.saved_renderer = &saved_renderer_;
    host.software_renderer_warning = sw_renderer_warn_.menu_note;
    host.running_scale = running_scale_;
    host.saved_scale = &saved_scale_;
    host.running_native_scale_pct = running_native_scale_pct_;
    host.saved_native_scale_pct = &saved_native_scale_pct_;
    host.running_frame_rate = running_frame_rate_;
    host.saved_frame_rate = &saved_frame_rate_;
    host.native_renderer = doa4::native_render::IsNativeDriverName(running_renderer_);
    host.running_force_1x_msaa = running_force_1x_msaa_;
    host.saved_force_1x_msaa = &saved_force_1x_msaa_;
    host.running_speakers = running_speakers_;
    host.saved_speakers = &saved_speakers_;
    host.hid = [] { return HidControl(); };
    host.request_close = [] { rex::app::RequestShutdown(0); };
    host.note_saved = [this](std::string_view key, std::string_view value_literal) {
      NoteSessionLocalSave(key, value_literal);
    };
    host.defer = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    host.close_menu = [this] { CloseMenu(CloseRoute::kMenuControl); };
    host.set_post_effect = [this](int index) { SetPostEffect(index); };
    host.set_xbox_gamma = [this](bool on) { SetXboxGamma(on); };
    host.set_native_frame_rate = [this](int fps) {
      running_frame_rate_ = fps;
      rex::cvar::SetFlagByName("unlocked_frame_rate", std::to_string(fps));
      if (auto* drv = doa4::native_render::ActiveNativeDriver()) {
        drv->SetUnlockedFrameRate(fps);
      }
      if (fps == 60) {
        presented_rate_meter_ = {};
      }
    };
    host.set_screen_mode = [this](std::optional<doa4::display::ScreenMode> pick) { return ApplyScreenMode(pick); };
    host.set_presentation = [this](std::string_view name, std::string_view value, bool quote) {
      return SetPresentationSetting(name, value, quote);
    };
    host.photo_result = [this] { return photo_ ? photo_->last_result() : doa4::photo::Result{}; };
    host.photo_default_dir = doa4::photo::DefaultPhotoDir();
    if (host.photo_default_dir.empty()) host.photo_default_dir = UserData() / "photos";
    host.guest = guest_ready_ ? &guest_ : nullptr;
    host.running_alpha152 = [this]() -> std::optional<bool> {
      const int running = running_alpha152_.load(std::memory_order_acquire);
      return running < 0 ? std::nullopt : std::optional<bool>(running != 0);
    };
    host.extras_copies_at_start = [this]() -> int {
      return extras_copies_at_start_.load(std::memory_order_acquire);
    };
    host.rpo_in_room = [] { return doa4::rpo::live::CurrentSid() != 0; };
    host.on_extra_costume_toggled = [this] {
      RebuildLocalCostumeFilterCatalog();
      PublishRpoLocalCatalog();
    };
    host.on_random_select_accessories_toggled = [this] { PublishRpoLocalCatalog(); };
    host.on_streamer_mode_toggled = [this](bool on) {
      if (jukebox_runtime_) jukebox_runtime_->SetStreamerMode(on);
    };
    host.patcher = &patcher_;
    host.protect = protect_;
    host.suits_summary = suits_status_.Summary();
    host.suits_notes = suits_status_.skipped;
    host.suits_import = EnsureMenuSuitsFlow();
    host.suits_import_info = [this] {
      doa4::MenuHost::SuitsImportInfo info;
      info.game_root = SuitsGameRoot();
      info.user_data = user_data_;
      info.loaded = !suits_status_.suits.empty();
      info.note = !suits_swap_problem_.empty() ? suits_swap_problem_
                                               : doa4::suits_import::ReimportNote(suits_status_.converter);
      return info;
    };
    host.doa2u_import = EnsureDoa2uFlow();
    host.doa2u_lobby = Doa2uLobby();
    host.doa2u_import_info = [this] { return Doa2uMenuInfo(); };
    host.stage_textures = StageTextures(true);
    host.before_relaunch = [this] { EndUpscalingForRelaunch(); };
    host.relaunch_called_off = [this] { RelaunchCalledOff(); };
    host.doa3_import = EnsureDoa3Flow();
    host.doa3_lobby = Doa2uLobby();
    host.doa3_import_info = [this] { return Doa3MenuInfo(); };
    host.suits_music.runner = &doax2_music_runner_;
    host.suits_music.want_costumes = &doax2_want_costumes_;
    host.suits_music.want_music = &doax2_want_music_;
    host.suits_music.start = [this](bool do_costumes, bool do_music, const std::filesystem::path& source) {
      StartSuitsFromUi(SuitsGameRoot(), 2, do_costumes, do_music, source, /*is_menu=*/true);
    };
    host.doa2u_music.runner = &doa2u_music_runner_;
    host.doa2u_music.want_costumes = &doa2u_want_costumes_;
    host.doa2u_music.want_stages = &doa2u_want_stages_;
    host.doa2u_music.want_music = &doa2u_want_music_;
    host.doa2u_music.start_with_stages = [this](bool do_costumes, bool do_stages, bool do_music,
                                                const std::filesystem::path& source) {
      StartDoa2uFromMenu(do_costumes, do_stages, do_music, source);
    };
    host.doa3_music.runner = &doa3_music_runner_;
    host.doa3_music.want_costumes = &doa3_want_costumes_;
    host.doa3_music.want_music = &doa3_want_music_;
    host.doa3_music.start = [this](bool do_costumes, bool do_music, const std::filesystem::path& source) {
      StartDoa3FromMenu(do_costumes, do_music, source);
    };
    host.storage_compact.runner = &storage_compact_runner_;
    host.storage_compact.inspect = [this] { return CachedStorageSummary(); };
    host.storage_compact.start = [this] { StartStorageOptimization(); };
    host.save_dir = SaveFolder();
    host.backup_root = BackupFolder();
    host.extras = &extras_;
    host.set_hitboxes = [this](bool on) { SetHitboxOverlay(on); };
    host.set_frame_data = [this](doa4::frame_data::DisplayMode m) { SetFrameDataMode(m); };
    host.set_frame_data_tint = [](bool on) { doa4::frame_data::runtime::SetTintEnabled(on); };
    host.exclusive_modes = &exclusive_modes_;
    host.refuse = [this](std::string_view action, std::string* status) {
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
    host.online.check_updates = [this] { doa4::updater::Start(UpdateRequest(doa4::updater::OfferPending())); };
    host.friends.state = [this]() -> doa4::friends_view::In {
      doa4::rpo::live::PollFriends();
      doa4::friends_view::In in;
      in.rpo_online = doa4::rpo::live::Online();
      in.current_sid = doa4::rpo::live::CurrentSid();
      in.in_rpo_room = (in.current_sid != 0);
      in.current_room_has_open_slot = doa4::rpo::live::CurrentRoomHasOpenSlot();
      in.in_p2p_session = InOnlineSession();
      in.in_rpo_match =
          doa4::rpo::live::InOnlineMatch() || (in.in_rpo_room && doa4::rpo::match::PublishedBox().has_value());
      in.snap = doa4::rpo::live::FriendsSnapshot();
      for (const doa4::rpo::live::RoomMemberQuickAdd& m : doa4::rpo::live::CurrentRoomNonFriends()) {
        in.current_room_non_friends.push_back(
            doa4::friends_view::RoomMemberInfo{m.number, m.xuid, m.name, m.relation});
      }
      return in;
    };
    host.friends.search = [](const std::string& prefix) { doa4::rpo::live::FriendsSearch(prefix); };
    host.friends.request_by_name = [](const std::string& name) {
      doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionReqByName, 0, name);
    };
    host.friends.request_by_number = [](uint32_t num) {
      doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionReqByNum, num, "");
    };
    host.friends.accept = [](uint32_t num) {
      doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionAccept, num, "");
    };
    host.friends.decline = [](uint32_t num) {
      doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionDecline, num, "");
    };
    host.friends.cancel = [](uint32_t num) {
      doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionCancel, num, "");
    };
    host.friends.remove = [](uint32_t num) {
      doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionRemove, num, "");
    };
    host.friends.accept_all = [] { doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionAcceptAll, 0, ""); };
    host.friends.decline_all = [] { doa4::rpo::live::FriendsAction(doa4::rpo::wire::kFriendActionDeclineAll, 0, ""); };
    host.friends.invite = [](uint32_t num, const std::string& name) { doa4::rpo::live::FriendsInvite(num, name); };
    host.friends.invite_all = [] { doa4::rpo::live::FriendsInvite(0, ""); };
    host.friends.join_room = [this](uint64_t sid, uint64_t inviter_xuid) {
      doa4::rpo::live::FriendsBeginJoin(sid, inviter_xuid, InOnlineSession(), [this] {
        if (!net_closing_.load(std::memory_order_acquire)) {
          PostToUI([this] { CloseMenu(CloseRoute::kMenuControl); });
        }
      });
    };
    host.friends.dismiss_invite = [](uint64_t sid) { doa4::rpo::live::FriendsDismissInvite(sid); };
    host.friends.set_privacy = [](bool appear_offline, bool invite_only) {
      doa4::rpo::live::FriendsSetPrivacy(appear_offline, invite_only);
    };
    host.friends.notice_prefs_changed = [](bool notices_on, bool online_notices_on) {
      doa4::rpo::live::SetFriendNoticePrefs(notices_on, online_notices_on);
    };
    host.list_achievements = []() -> std::optional<std::vector<doa4::achievements::Item>> {
      rex::kernel::TitleRuntime* rt = REX_RUNTIME();
      if (!rt || !rt->IsLoaded()) return std::nullopt;
      const rex::xam::IAchievementManager& mgr = rt->GetAchievementManager();
      std::vector<doa4::achievements::Item> out;
      const auto catalog = mgr.ListAchievements();
      out.reserve(catalog.size());
      for (const rex::Achievement& a : catalog) {
        const bool unlocked = mgr.IsUnlocked(a.id);
        out.push_back(doa4::achievements::Item{
            a.id,
            a.image_id,
            a.gamerscore,
            unlocked,
            a.label,
            unlocked ? a.description : a.unachieved_description,
        });
      }
      return out;
    };
    host.load_achievement_icon = [](uint32_t image_id) -> std::vector<uint8_t> {
      if (image_id == 0) return {};
      rex::kernel::TitleRuntime* rt = REX_RUNTIME();
      if (!rt || !rt->IsLoaded()) return {};
      for (const rex::Achievement& a : rt->GetAchievementManager().ListAchievements()) {
        if (a.image_id != image_id || a.icon_path.empty()) continue;
        std::ifstream f(a.icon_path, std::ios::binary);
        if (!f) break;
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
      }
      const std::unique_ptr<rex::filesystem::IXDBFTitleData> db = rt->GetTitleXDBF();
      if (!db || !db->IsValid()) return {};
      const rex::filesystem::XDBFBlock block =
          db->GetEntry(rex::filesystem::XDBFSection::kImage, static_cast<rex::u64>(image_id));
      if (!block || block.size == 0) return {};
      return std::vector<uint8_t>(block.buffer, block.buffer + block.size);
    };
    host.exe_dir = ExeFolder();
    host.game_files = game_files_;
    host.game_files_from_command_line = game_files_from_command_line_;
    host.user_data = UserData();
    host.user_data_from_command_line = (user_data_source_ == doa4::gamefiles::UserDataSource::kCommandLine);
    host.change_game_files = [this] { ChangeGameFiles(); };
    {
      doa4::portable::MergePlanInputs pin;
      pin.exe_dir = host.exe_dir;
      pin.exe_writable = doa4::portable::IsDirWritable(pin.exe_dir);
      pin.user_data = host.user_data;
      pin.user_data_from_cli = (user_data_source_ == doa4::gamefiles::UserDataSource::kCommandLine);
      pin.game_files = host.game_files;
      pin.game_files_from_cli = host.game_files_from_command_line;
      pin.prompt_done = false;
      pin.merge_pending = true;
      pin.suppressed = (doa4::launcher::Detected(std::getenv("RECOMPLAUNCHER")) ||
                        std::getenv("DOA4_NP") != nullptr ||
                        std::getenv("DOA4_SETUP_TEST") != nullptr);
      pin.measure_sizes = false;
      host.can_move_portable = doa4::portable::PlanMerge(pin).should_prompt_at_startup;
    }
    host.move_portable = [this]() -> std::string {
      const std::string save_err =
          doa4::SaveTomlKey(ConfigPath(), "doa4_portable_merge_pending", "true");
      if (!save_err.empty()) {
        REXLOG_WARN("[doa4][PORTABLE] could not save doa4_portable_merge_pending: {}", save_err);
        return "Could not save settings: " + save_err;
      }
      rex::cvar::SetFlagByName("doa4_portable_merge_pending", "true");
      std::string err;
      if (!RelaunchGame(nullptr, false, &err)) {
        REXLOG_ERROR("[doa4][PORTABLE] relaunch for portable merge failed: {}", err);
        (void)doa4::SaveTomlKey(ConfigPath(), "doa4_portable_merge_pending", "false");
        rex::cvar::SetFlagByName("doa4_portable_merge_pending", "false");
        return "Restart failed (" + err + ").";
      }
      REXLOG_INFO("[doa4][PORTABLE] restarting into portable folder merge screen");
      rex::app::RequestShutdown(0);
      return {};
    };
    menu_.Attach(ui, std::make_unique<doa4::MenuDialog>(ui, std::move(host)));
    menu_open_.store(true, std::memory_order_release);
    doa4::freecam::runtime::SetMenuSuspended(true);
    SetFreeCamMouseLock(false);
    if (pad_slot) {
      REXLOG_INFO("[doa4][UI] menu opened (Guide, pad slot {})", *pad_slot);
    } else {
      REXLOG_INFO("[doa4][UI] menu opened");
    }
  }

  enum class CloseRoute { kKeyOrMouse, kGuide, kMenuControl };

  void CloseMenu(CloseRoute route = CloseRoute::kKeyOrMouse, std::optional<int> guide_slot = std::nullopt) {
    if (!menu_) return;
    std::optional<int> slot;
    uint16_t buttons = 0;
    if (route == CloseRoute::kGuide && guide_slot) {
      slot = guide_slot;
      if (rex::netplay::IHidTitleControl* hid = HidControl()) {
        const rex::netplay::RawPadReading raw = hid->GetRawPadState(uint32_t(*slot));
        if (raw.status == rex::netplay::RawPadStatus::kOk) {
          buttons = raw.state.buttons;
        }
      }
    } else if (route == CloseRoute::kMenuControl) {
      if (const std::optional<doa4::MenuDialog::PadPress> p = menu_->PadPressNow()) {
        slot = p->slot;
        buttons = p->buttons;
      }
    }
    close_hold_.Start(slot ? doa4::pad_menu::CloseBy::kPad : doa4::pad_menu::CloseBy::kKeyboardOrMouse, slot, buttons);
    PublishCloseHold();
    if (!slot) {
      if (rex::netplay::IHidTitleControl* hid = HidControl()) hid->HoldKeysDownNow();
    }
    menu_open_.store(false, std::memory_order_release);
    doa4::freecam::runtime::SetMenuSuspended(jukebox_open_.load(std::memory_order_acquire));
    menu_.Reset();
    if (slot && close_hold_.Holds(*slot)) {
      REXLOG_INFO("[doa4][UI] menu closed (pad slot {} held neutral until its buttons 0x{:04X} are up)", *slot, buttons);
    } else {
      REXLOG_INFO("[doa4][UI] menu closed");
    }
  }

  void OpenJukebox() {
    if (jukebox_dialog_ || menu_ || setup_ || portable_dialog_ || !HasUIWindow() || !jukebox_runtime_) {
      return;
    }
    rex::ui::IUISystem* ui = FindUI();
    close_hold_.Clear();
    PublishCloseHold();
    doa4::jukebox_ui::JukeboxHost host;
    host.runtime = jukebox_runtime_.get();
    host.hid = [] { return HidControl(); };
    host.defer = [this](std::function<void()> fn) { PostToUI(std::move(fn)); };
    host.is_paused = [this] { return menu_open_.load(std::memory_order_acquire); };
    host.close = [this](bool arm_release_guard, std::optional<doa4::jukebox_ui::PadPress> press) {
      CloseJukebox(arm_release_guard, press);
    };
    jukebox_dialog_.Attach(ui, std::make_unique<doa4::jukebox_ui::JukeboxDialog>(ui, std::move(host)));
    jukebox_open_.store(true, std::memory_order_release);
    doa4::freecam::runtime::SetMenuSuspended(true);
    SetFreeCamMouseLock(false);
    REXLOG_INFO("[doa4][JUKEBOX] UI opened");
  }

  void CloseJukebox(bool arm_release_guard, std::optional<doa4::jukebox_ui::PadPress> pad_press) {
    if (!jukebox_dialog_) return;
    std::optional<int> slot;
    uint16_t buttons = 0;
    if (arm_release_guard) {
      if (!pad_press) pad_press = jukebox_dialog_->PadPressNow();
      if (pad_press && pad_press->slot >= 0 && pad_press->slot < 4) {
        slot = pad_press->slot;
        buttons = pad_press->buttons;
      }
    }
    close_hold_.Start(slot ? doa4::pad_menu::CloseBy::kPad : doa4::pad_menu::CloseBy::kKeyboardOrMouse,
                      slot, buttons);
    PublishCloseHold();
    if (!slot) {
      if (rex::netplay::IHidTitleControl* hid = HidControl()) hid->HoldKeysDownNow();
    }
    jukebox_open_.store(false, std::memory_order_release);
    doa4::freecam::runtime::SetMenuSuspended(menu_open_.load(std::memory_order_acquire));
    jukebox_dialog_.Reset();
    if (slot && close_hold_.Holds(*slot)) {
      REXLOG_INFO("[doa4][JUKEBOX] UI closed (pad slot {} held neutral until buttons 0x{:04X} are up)",
                  *slot, buttons);
    } else {
      REXLOG_INFO("[doa4][JUKEBOX] UI closed");
    }
  }

  void PublishCloseHold() {
    if (rex::netplay::IHidTitleControl* hid = HidControl()) {
      const bool fc = doa4::freecam::runtime::Active();
      for (int s = 0; s < 4; ++s) {
        hid->SetUserNeutralHold(uint32_t(s), close_hold_.Holds(s) || freecam_exit_hold_[s] > 0 || fc);
      }
    }
  }

  void SetFreeCamMouseLock(bool locked) {
    if (locked == freecam_rmb_down_) return;
    freecam_rmb_down_ = locked;
    if (!locked) {
      freecam_has_mouse_pos_ = false;
      cursor_action_ = static_cast<doa4::display::CursorAction>(-1);
      if (rex::hid::IInputSystem* input = Input()) {
        input->SetPointerMode(rex::PointerMode::kFree);
      }
      UpdateCursor();
      return;
    }
    if (rex::hid::IInputSystem* input = Input()) {
      input->SetPointerMode(rex::PointerMode::kLocked);
    }
  }

  void ToggleFreeCam() {
    if (setup_ || portable_dialog_ || startup_busy_ || !guest_ready_ ||
        menu_open_.load(std::memory_order_acquire) ||
        jukebox_open_.load(std::memory_order_acquire) ||
        chat_typing_.load(std::memory_order_acquire)) {
      return;
    }
    doa4::freecam::runtime::SetSessionLocked(SessionLocked());
    (void)doa4::freecam::runtime::ToggleFromHotkey();
    const doa4::freecam::FreeCamHoldTransition tr =
        freecam_hold_sync_.OnHotkeyToggle(doa4::freecam::runtime::Active());
    if (tr.release_mouse_lock) SetFreeCamMouseLock(false);
    if (tr.hold_keys_down) {
      if (rex::netplay::IHidTitleControl* hid = HidControl()) hid->HoldKeysDownNow();
    }
    if (tr.publish_hold) PublishCloseHold();
    SyncFreeCamOverlay();
  }

  void SyncFreeCamOverlay() {
    const auto snap = doa4::freecam::runtime::GetHudSnapshot();
    const bool want =
        doa4::freecam::ShouldShowFreeCamHudOverlay(snap.active, snap.hud_visible,
                                                   menu_open_.load(std::memory_order_acquire),
                                                   chat_typing_.load(std::memory_order_acquire)) &&
        !jukebox_open_.load(std::memory_order_acquire) && HasUIWindow();
    if (!want) {
      if (freecam_overlay_) freecam_overlay_.Reset();
      return;
    }
    if (!freecam_overlay_) {
      if (rex::ui::IUISystem* ui = FindUI()) {
        freecam_overlay_.Attach(ui, std::make_unique<doa4::FreeCamOverlayDialog>(ui));
      }
    }
  }

  bool AreArrowKeysUsedByController() const {
    if (!CachedMnkMode()) return false;
    static constexpr const char* kControllerKeybindCvars[] = {
        "keybind_a",           "keybind_b",           "keybind_x",           "keybind_y",
        "keybind_left_shoulder", "keybind_right_shoulder", "keybind_left_trigger", "keybind_right_trigger",
        "keybind_back",        "keybind_start",       "keybind_guide",
        "keybind_lstick_press", "keybind_rstick_press",
        "keybind_dpad_up",     "keybind_dpad_down",   "keybind_dpad_left",   "keybind_dpad_right",
        "keybind_lstick_up",   "keybind_lstick_down", "keybind_lstick_left", "keybind_lstick_right",
        "keybind_rstick_up",   "keybind_rstick_down", "keybind_rstick_left", "keybind_rstick_right",
    };
    for (const char* cvar : kControllerKeybindCvars) {
      if (doa4::online_chat::KeybindUsesArrow(rex::cvar::Query<std::string>(cvar))) {
        return true;
      }
    }
    return false;
  }

  doa4::ChatOverlayState StepOnlineChatState() {
    namespace oc = doa4::online_chat;
    const doa4::rpo::chat::LiveSnapshot snap = doa4::rpo::chat::Snapshot();
    const bool typing = chat_typing_.load(std::memory_order_acquire);

    const int64_t now_ms = int64_t(ReadyNowMs());
    const bool always_hide = rex::cvar::Query<bool>("doa4_chat_always_hide");
    const bool always_show = !always_hide && rex::cvar::Query<bool>("doa4_chat_always_show");

    bool had_fight_input = false;
    bool back_pressed = false;
    if (snap.in_room && !typing && !always_hide) {
      if (rex::hid::IInputSystem* input = Input()) {
        if (const auto reading = input->GetState(0)) {
          const auto& gp = reading->state;
          const bool back_down = (gp.buttons & rex::hid::kPadBack) != 0;
          back_pressed = back_down && !chat_prev_back_down_;
          chat_prev_back_down_ = back_down;
          if (snap.is_fighter && chat_fighter_peek_active_) {
            had_fight_input = oc::HasFightPadInput(gp.buttons, gp.left_trigger, gp.right_trigger, gp.thumb_lx,
                                                   gp.thumb_ly, gp.thumb_rx, gp.thumb_ry);
          }
        }
      }
    } else {
      chat_prev_back_down_ = false;
    }

    const bool scroll_activity = chat_scroll_activity_;
    chat_scroll_activity_ = false;

    // If an opponent toast is currently visible when Back is pressed, Back dismisses the toast
    // instead of toggling the full chat log open on the same press.
    const bool dismiss_toast = back_pressed && chat_toast_visible_;

    oc::VisibilityInputs vin;
    vin.now_ms = now_ms;
    vin.in_room = snap.in_room;
    vin.in_lobby_scene = snap.in_lobby_scene;
    vin.is_fighter = snap.is_fighter;
    vin.in_active_fight = snap.in_active_fight;
    vin.always_show = always_show;
    vin.always_hide = always_hide;
    vin.typing = typing;
    vin.latest_message_seq = snap.message_seq;
    vin.has_messages = !snap.messages.empty();
    vin.had_fight_input = had_fight_input;
    vin.had_scroll_activity = scroll_activity;
    vin.toggle_back = back_pressed && !dismiss_toast;

    const oc::VisibilityOutput vout = chat_vis_.Step(vin);
    chat_fighter_peek_active_ = vout.fighter_peek_active;

    // Fighter message toast: on character/stage select shows both spectators and opponents;
    // during an active fight shows only opponent messages (no full chat box / spectator clutter).
    oc::FightToastInputs tin;
    tin.now_ms = now_ms;
    tin.active = snap.in_room && !snap.in_lobby_scene && (snap.is_fighter || snap.in_active_fight) && !always_show &&
                 !always_hide && !typing && !vout.visible;
    tin.allow_all_senders = snap.is_fighter && !snap.in_active_fight;
    tin.dismiss_now = back_pressed;
    tin.message_seq = snap.message_seq;
    tin.messages = &snap.messages;
    tin.opponent_xuids = &snap.opponent_xuids;
    tin.opponent_names = &snap.opponent_names;
    const oc::FightToastOutput tout = chat_fight_toast_.Step(tin);
    chat_toast_visible_ = tout.visible;

    doa4::ChatOverlayState st;
    st.eligible = vout.eligible;
    st.typing = typing;
    st.pinned_open = vout.pinned_open;
    st.top_left = vout.top_left;
    st.allow_arrow_scroll =
        typing || (!tout.visible && !AreArrowKeysUsedByController() && !doa4::freecam::runtime::Active());
    st.position = oc::ParseChatPosition(rex::cvar::Query<std::string>("doa4_chat_position"));
    const std::string close_key = oc::ResolveCloseChatKey(rex::cvar::Query<std::string>("doa4_chat_close_key"));
    st.close_key_name = close_key;
    st.close_key_label = close_key.empty() ? "" : doa4::hotkeys::KeyText(close_key);
    st.message_seq = snap.message_seq;
    if (vout.visible) {
      st.visible = true;
      st.toast_only = false;
      st.alpha = vout.alpha;
      st.messages = snap.messages;
    } else if (tout.visible) {
      st.visible = true;
      st.toast_only = true;
      st.alpha = tout.alpha;
      st.messages = tout.messages;
    } else {
      st.visible = false;
      st.toast_only = false;
      st.alpha = 0.0f;
    }
    st.sender_colors.reserve(st.messages.size());
    for (const oc::ChatMessage& m : st.messages) {
      st.sender_colors.push_back(chat_sender_colors_.ColorFor(m.sender));
    }
    return st;
  }

  void EnsureChatOverlayAttached() {
    if (chat_overlay_ || !HasUIWindow()) return;
    if (rex::ui::IUISystem* ui = FindUI()) {
      chat_overlay_.Attach(
          ui, std::make_unique<doa4::ChatOverlayDialog>(
                  ui, [this] { return StepOnlineChatState(); },
                  [](std::string msg) { (void)doa4::rpo::chat::QueueOutgoingMessage(msg); },
                  [this] {
                    // Deferred so we never mutate ImGuiHost::dialogs_ inside OnDraw.
                    if (chat_typing_.exchange(false, std::memory_order_acq_rel)) {
                      doa4::freecam::runtime::SetChatSuspended(false);
                      chat_opening_char_.Disarm();
                      if (rex::netplay::IHidTitleControl* hid = HidControl()) hid->HoldKeysDownNow();
                      PostToUI([this] {
                        if (!chat_typing_.load(std::memory_order_acquire)) {
                          if (chat_overlay_) chat_overlay_->EndTyping();
                          chat_input_guard_.Reset();
                          SyncFreeCamOverlay();
                        }
                      });
                    }
                  },
                  [this](uint32_t ch) { return chat_opening_char_.ConsumeChar(ch, int64_t(ReadyNowMs())); },
                  [this] { chat_scroll_activity_ = true; }));
    }
  }

  void OpenOnlineChatTyping(std::string_view open_key) {
    if (!HasUIWindow() || chat_typing_.load(std::memory_order_acquire)) return;
    SetFreeCamMouseLock(false);
    doa4::freecam::runtime::SetChatSuspended(true);
    chat_opening_char_.Arm(open_key, int64_t(ReadyNowMs()));
    chat_typing_.store(true, std::memory_order_release);
    SyncFreeCamOverlay();
    EnsureChatOverlayAttached();
    if (chat_overlay_) chat_overlay_->BeginTyping();
    if (!chat_input_guard_) {
      if (rex::ui::IUISystem* ui = FindUI()) {
        chat_input_guard_.Attach(ui, std::make_unique<doa4::ChatInputGuardDialog>(ui));
      }
    }
  }

  void CloseOnlineChatTyping() {
    chat_opening_char_.Disarm();
    const bool was_typing = chat_typing_.exchange(false, std::memory_order_acq_rel);
    doa4::freecam::runtime::SetChatSuspended(false);
    if (chat_overlay_) chat_overlay_->EndTyping();
    if (was_typing) {
      if (rex::netplay::IHidTitleControl* hid = HidControl()) hid->HoldKeysDownNow();
    }
    chat_input_guard_.Reset();
    SyncFreeCamOverlay();
  }

  void SyncOnlineChat() {
    if (!guest_ready_ || !HasUIWindow()) {
      CloseOnlineChatTyping();
      chat_overlay_.Reset();
      return;
    }
    const doa4::rpo::chat::LiveSnapshot snap = doa4::rpo::chat::Snapshot();
    const bool menu_or_setup =
        menu_open_.load(std::memory_order_acquire) ||
        jukebox_open_.load(std::memory_order_acquire) ||
        setup_open_.load(std::memory_order_acquire);
    const bool always_hide = rex::cvar::Query<bool>("doa4_chat_always_hide");
    if (!snap.in_room) {
      chat_sender_colors_.Reset();
    }
    if (chat_typing_.load(std::memory_order_acquire) && (!snap.in_room || menu_or_setup || always_hide)) {
      CloseOnlineChatTyping();
    }
    const doa4::ChatOverlayState st = StepOnlineChatState();
    const bool want = (st.visible || chat_typing_.load(std::memory_order_acquire)) && !menu_or_setup;
    if (!want) {
      if (chat_overlay_) chat_overlay_.Reset();
      return;
    }
    EnsureChatOverlayAttached();
  }

  void ToggleDiagOverlay() {
    if (startup_busy_) return;
    if (diag_overlay_) {
      diag_overlay_.Reset();
      doa4_set_fiber_beat_enabled(false);
      REXLOG_INFO("[doa4][UI] DiagOverlayDialog closed");
    } else if (HasUIWindow()) {
      rex::ui::IUISystem* ui = FindUI();
      doa4_set_fiber_beat_enabled(true);
      diag_overlay_.Attach(ui, std::make_unique<doa4::DiagOverlayDialog>(ui));
      REXLOG_INFO("[doa4][UI] DiagOverlayDialog attached");
    }
  }

  void SetCostumeFilterOverlay(bool enabled) {
    if (!enabled) {
      costume_filter_overlay_.Reset();
      return;
    }
    if (!guest_ready_ || !HasUIWindow()) return;
    if (!costume_filter_overlay_) {
      rex::ui::IUISystem* ui = FindUI();
      costume_filter_overlay_.Attach(ui, std::make_unique<doa4::CostumeFilterOverlayDialog>(ui));
    }
  }

  void SetJukeboxSettingsLabelOverlay(bool enabled) {
    if (!enabled) {
      jukebox_settings_label_overlay_.Reset();
      return;
    }
    if (!guest_ready_ || !HasUIWindow()) return;
    if (!jukebox_settings_label_overlay_) {
      rex::ui::IUISystem* ui = FindUI();
      jukebox_settings_label_overlay_.Attach(
          ui, std::make_unique<doa4::jukebox_ui::SettingsLabelOverlayDialog>(ui));
    }
  }

  void SetAccOverlay(bool enabled) {
    if (!enabled) {
      acc_overlay_.Reset();
      return;
    }
    if (!guest_ready_ || !HasUIWindow()) return;
    if (!acc_overlay_) {
      rex::ui::IUISystem* ui = FindUI();
      acc_overlay_.Attach(ui, std::make_unique<doa4::acc_overlay::AccOverlayDialog>(ui));
    }
  }

  void SetHitboxOverlay(bool enabled) {
    if (!enabled) {
      if (hitbox_overlay_) {
        hitbox_overlay_.Reset();
        REXLOG_INFO("[doa4][UI] HitboxOverlayDialog closed");
      }
      return;
    }
    if (!guest_ready_ || !HasUIWindow()) return;
    if (!hitbox_overlay_) {
      rex::ui::IUISystem* ui = FindUI();
      hitbox_overlay_.Attach(ui, std::make_unique<doa4::HitboxOverlayDialog>(ui, &guest_));
      REXLOG_INFO("[doa4][UI] HitboxOverlayDialog attached");
    }
  }

  // F10: live hitboxes/hurtboxes overlay (in memory only; the Game tab checkbox saves the setting).
  void ToggleHitboxOverlay() {
    if (setup_ || portable_dialog_ || startup_busy_ || !guest_ready_) return;
    const bool now = !rex::cvar::Query<bool>("doa4_show_hitboxes");
    rex::cvar::SetFlagByName("doa4_show_hitboxes", now ? "true" : "false");
    SetHitboxOverlay(now);
    REXLOG_INFO("[doa4][UI] F10: hitbox overlay {}", now ? "on" : "off");
  }

  void SetFrameDataMode(doa4::frame_data::DisplayMode mode) {
    if (mode == doa4::frame_data::DisplayMode::kOff) {
      doa4::frame_data::runtime::SetMode(doa4::frame_data::DisplayMode::kOff);
      if (frame_data_overlay_) {
        frame_data_overlay_.Reset();
        REXLOG_INFO("[doa4][UI] FrameDataOverlayDialog closed");
      }
      return;
    }
    if (!guest_ready_ || !HasUIWindow()) return;
    doa4::frame_data::runtime::SetMode(mode);
    if (!frame_data_overlay_) {
      rex::ui::IUISystem* ui = FindUI();
      frame_data_overlay_.Attach(ui, std::make_unique<doa4::FrameDataOverlayDialog>(ui));
      REXLOG_INFO("[doa4][UI] FrameDataOverlayDialog attached (mode={})",
                  doa4::frame_data::DisplayModeName(mode));
    }
  }

  // F2: cycle live Tekken 8-style frame data overlay Off -> Simple -> Detailed -> Off (in memory only;
  // the Game tab dropdown saves the setting).
  void CycleFrameDataMode() {
    if (setup_ || portable_dialog_ || startup_busy_ || !guest_ready_) return;
    const auto cur = doa4::frame_data::ParseDisplayMode(rex::cvar::Query<std::string>("doa4_frame_data"));
    const auto next = doa4::frame_data::NextDisplayMode(cur);
    rex::cvar::SetFlagByName("doa4_frame_data", doa4::frame_data::DisplayModeName(next));
    SetFrameDataMode(next);
    REXLOG_INFO("[doa4][UI] F2: frame data overlay {}", doa4::frame_data::DisplayModeName(next));
  }

  void NoteSessionLocalSave(std::string_view key, std::string_view value_literal) {
    if (!doa4::np::handoff::IsSessionLocalKey(key)) return;
    std::lock_guard<std::mutex> lock(session_saves_mutex_);
    session_saves_.emplace_back(std::string(key), std::string(value_literal));
  }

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
    const std::string line =
        "[doa4][NET] test: menu save " + s->name + " = " + s->toml_value + (error.empty() ? "" : ": " + error);
    if (doa4::np::Active()) {
      TestLine(line);
    } else {
      doa4::np::EarlyLog(line);
    }
  }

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
    std::vector<std::pair<std::string, std::string>> kept;
    {
      std::lock_guard<std::mutex> lock(session_saves_mutex_);
      kept = session_saves_;
    }
    std::string write_error;
    if (kept.empty()) {
      if (has == toml_had_ && now == toml_snapshot_) return;
      if (toml_had_) {
        write_error = doa4::durable::WriteFile(ConfigPath(), toml_snapshot_);
      } else {
        std::filesystem::remove(ConfigPath(), ec);
      }
    } else {
      const std::string expected = doa4::ConfigAfterSession(toml_had_ ? toml_snapshot_ : std::string(), kept);
      if (has && now == expected) return;
      write_error = doa4::durable::WriteFile(ConfigPath(), expected);
    }
    doa4::np::LogLine("WARN session: the config file " + doa4::Utf8Generic(ConfigPath()) +
                      " changed during the session (host-imposed settings must never be saved): " +
                      (write_error.empty() ? std::string("restored") : "NOT restored, " + write_error));
  }

  bool RelaunchGame(const std::filesystem::path* handoff, bool after_session, std::string* error) {
    ClearTestInject("relaunch");
    EndUpscalingForRelaunch();
    if (session_ || guest_touched_) CheckConfigUnchanged();
    if (doa4::np::restart::Relaunch(handoff, after_session, error)) return true;
    RelaunchCalledOff();
    return false;
  }

 private:
  inline static DeadOrAlive4App* active_app_ = nullptr;
  bool needs_setup_ = false;
  bool startup_busy_ = false;
  bool startup_shutdown_abort_ = false;
  bool had_handoff_ = false;
  bool after_session_ = false;
  bool stopped_once_ = false;
  doa4::gamefiles::UserDataSource user_data_source_ = doa4::gamefiles::UserDataSource::kDefault;
  std::optional<doa4::np::handoff::Handoff> pending_handoff_;

  // Netplay (Task 12)
  std::filesystem::path test_dir_;
  std::optional<doa4::np::handoff::Handoff> session_;
  std::filesystem::path session_user_data_;
  std::unique_ptr<doa4::np::online::Lobby> lobby_;
  std::atomic<const doa4::np::online::Lobby*> lobby_live_{nullptr};
  std::thread lobby_watch_;
  std::atomic<bool> lobby_watch_stop_{false};
  std::string toml_snapshot_;
  bool toml_had_ = false;
  std::mutex session_saves_mutex_;
  std::vector<std::pair<std::string, std::string>> session_saves_;
  bool guest_touched_ = false;
  bool launch_refused_ = false;
  bool update_relaunch_ = false;
  bool launcher_ = false;
  std::string update_relaunch_env_;
  std::string update_remembered_;
  std::string update_notice_tag_;
  bool update_title_ended_ = false;
  bool update_title_reached_ = false;
  bool update_title_drawn_ = false;
  bool update_title_pending_ = false;
  int update_title_lines_ = 0;
  bool update_notice_shown_ = false;
  bool import_notice_enabled_ = false;
  std::string import_notice_text_;
  bool import_notice_shown_ = false;
  bool import_notice_seen_suits_restart_ = false;
  int import_notice_seen_doa2u_results_ = 0;
  bool import_notice_seen_doa3_ready_ = false;
  bool online_notice_up_ = false;
  bool rpo_upnp_started_ = false;
  bool rpo_upnp_logged_ = false;
  uint16_t rpo_upnp_port_ = 0;
  uint32_t rpo_upnp_lost_seen_ = 0;
  uint64_t rpo_upnp_next_poll_ms_ = 0;
  struct RetailUpnpSeen {
    doa4::np::upnp::State state = doa4::np::upnp::State::kIdle;
    doa4::np::upnp::Method method = doa4::np::upnp::Method::kNone;
    uint16_t external_port = 0;
    bool behind_router = false;
    bool operator==(const RetailUpnpSeen&) const = default;
  };
  RetailUpnpSeen rpo_upnp_seen_;

  ManagedDialog<doa4::SetupDialog> setup_;
  ManagedDialog<doa4::PortableDialog> portable_dialog_;
  bool used_legacy_fallback_ = false;
  doa4::ConfigRepair config_repair_;
  static constexpr const char* kUpdateNoteEnv = "DOA4_UPDATE_NOTE";
  doa4::updater::StartCleanUp update_start_;
  std::vector<std::string> portable_cleanup_notes_;
  std::unique_ptr<doa4::suits_import::Flow> suits_flow_;
  std::thread suits_worker_;
  std::unique_ptr<doa4::suits_import::Flow> menu_suits_flow_;
  std::thread menu_suits_worker_;
  bool suits_restart_pending_ = false;
  std::unique_ptr<doa4::doa2u_import::Flow> doa2u_flow_;
  std::thread doa2u_worker_;
  std::optional<int> doa2u_section_for_;  // the Flow::results() that doa2u_info_.section was read for
  doa4::MenuHost::Doa2uImportInfo doa2u_info_;
  std::vector<std::string> doa2u_cleanup_notes_;
  // The background upscaling, UI thread only.
  doa4::doa2u_upscale::StopperSlot upscale_stopper_;
  std::unique_ptr<doa4::doa2u_upscale::UpscaleJob> upscale_job_;
  std::thread upscale_worker_;
  doa4::doa2u_upscale::LockWatch upscale_lock_;
  bool update_ended_upscaling_ = false;
  // What StageTexturesView last read, and when and for what.
  struct TexturesRead {
    doa4::doa2u_upscale::NewestSet set;
    doa4::doa2u_importer::Need upscaler = doa4::doa2u_importer::Need::kUse;
    uint64_t upscaler_bytes = 0;
  };
  TexturesRead textures_read_;
  std::optional<std::array<int, 4>> textures_read_for_;
  std::chrono::steady_clock::time_point textures_read_at_{};
  doa4::doa2u_upscale::SaveError textures_save_error_;
  std::unique_ptr<doa4::doa3_import::Flow> doa3_flow_;
  std::thread doa3_worker_;
  bool doa3_notes_ready_ = false;
  doa4::MenuHost::Doa3ImportInfo doa3_info_;
  std::unique_ptr<doa4::jukebox::Runtime> jukebox_runtime_;
  std::thread jukebox_art_worker_;
  std::atomic<bool> jukebox_art_stop_{false};
  ManagedDialog<doa4::jukebox_ui::JukeboxDialog> jukebox_dialog_;
  ManagedDialog<doa4::jukebox_ui::SettingsLabelOverlayDialog> jukebox_settings_label_overlay_;
  std::atomic<bool> jukebox_open_{false};
  doa4::jukebox_import::Runner doax2_music_runner_;
  doa4::jukebox_import::Runner doa2u_music_runner_;
  doa4::jukebox_import::Runner doa3_music_runner_;
  doa4::storage_compact::Runner storage_compact_runner_;
  doa4::storage_compact::StorageSummary storage_cache_;
  uint64_t storage_cache_ms_ = 0;
  bool storage_cache_valid_ = false;
  bool doax2_want_costumes_ = true;
  bool doax2_want_music_ = true;
  bool doa2u_want_costumes_ = true;
  bool doa2u_want_stages_ = true;
  bool doa2u_want_music_ = true;
  bool doa3_want_costumes_ = true;
  bool doa3_want_music_ = true;
  std::function<void()> setup_resume_;
  std::thread setup_test_tick_;
  std::atomic<bool> setup_test_tick_stop_{false};
  std::atomic<bool> setup_open_{false};
  std::filesystem::path game_files_;
  std::filesystem::path user_data_;
  bool game_files_from_command_line_ = false;
  ManagedDialog<doa4::DiagOverlayDialog> diag_overlay_;
  ManagedDialog<doa4::HitboxOverlayDialog> hitbox_overlay_;
  ManagedDialog<doa4::FrameDataOverlayDialog> frame_data_overlay_;
  ManagedDialog<doa4::CostumeFilterOverlayDialog> costume_filter_overlay_;
  ManagedDialog<doa4::acc_overlay::AccOverlayDialog> acc_overlay_;
  ManagedDialog<doa4::FreeCamOverlayDialog> freecam_overlay_;
  ManagedDialog<doa4::ChatOverlayDialog> chat_overlay_;
  ManagedDialog<doa4::ChatInputGuardDialog> chat_input_guard_;
  std::atomic<bool> chat_typing_{false};
  bool chat_fighter_peek_active_ = false;
  bool chat_scroll_activity_ = false;
  bool chat_prev_back_down_ = false;
  bool chat_toast_visible_ = false;
  doa4::online_chat::ChatVisibilityState chat_vis_;
  doa4::online_chat::FightToastState chat_fight_toast_;
  doa4::online_chat::OpeningCharSuppressor chat_opening_char_;
  doa4::online_chat::SenderColorPalette chat_sender_colors_;
  doa4::freecam::FreeCamHoldSync freecam_hold_sync_;
  bool freecam_rmb_down_ = false;
  bool freecam_has_mouse_pos_ = false;
  float freecam_last_mx_ = 0.0f;
  float freecam_last_my_ = 0.0f;
  std::array<bool, 4> freecam_last_pad_down_{};
  std::array<int, 4> freecam_exit_hold_{};
  ManagedDialog<doa4::NetOverlay> net_overlay_;
  doa4::overlay_paint::HoldWatch overlay_hold_;
  std::atomic<bool> net_closing_{false};
  std::string net_logged_banner_;
  doa4::online_view::MatchBox match_box_;
  doa4::online_view::MatchBoxLog match_box_log_;
  bool ready_hud_active_ = false;
  bool friend_toast_active_ = false;
  bool fight_conn_hud_active_ = false;
  bool last_p2p_session_active_ = false;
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
  uint64_t net_build_id_ = 0;
  ManagedDialog<doa4::MenuDialog> menu_;
  std::atomic<bool> menu_open_{false};
  rex::ScopeGuard event_listener_guard_;
  std::thread pad_tick_;
  std::array<doa4::pad_menu::GuideWatch, 4> guide_watch_{};
  doa4::pad_menu::CloseHold close_hold_;
  std::map<std::string, std::function<void()>, std::less<>> port_binds_;
  static constexpr uint16_t kTestGuideBits = 0x0C00;
  std::optional<doa4::pad_menu::TestGuideSchedule> test_guide_;
  struct TestHotkeyPress {
    doa4::hotkeys::HotkeyPress press;
    bool done = false;
  };
  std::vector<TestHotkeyPress> test_hotkeys_;
  std::atomic<bool> test_inject_on_{false};
  int test_inject_reads_logged_ = 0;
  int test_guide_bits_logged_ = 0;
  void EvaluateSoftwareRendererWarning() {
    if (sw_renderer_checked_) return;
#if defined(__linux__)
    constexpr bool kIsLinux = true;
#else
    constexpr bool kIsLinux = false;
#endif
    const bool native_active = doa4::native_render::IsNativeDriverName(running_renderer_);
    if (native_active) {
      auto* drv = doa4::native_render::ActiveNativeDriver();
      if (!drv || !drv->HasSurface()) return;
      sw_renderer_checked_ = true;
      const std::string adapter = drv->ActiveAdapterName();
      const std::string driver = drv->ActiveDriverName();
      const std::string backend = drv->ActiveBackendName();
      if (doa4::software_renderer::IsSoftwareRenderer(adapter, driver)) {
        const std::string detected_hw = doa4::gpu_info::AdapterText(doa4::gpu_info::Read());
        sw_renderer_warn_ =
            doa4::software_renderer::BuildWarning(adapter, driver, backend, detected_hw, kIsLinux, false);
      }
    } else if (running_renderer_ == "vulkan") {
      sw_renderer_checked_ = true;
      const auto devices = doa4::software_renderer::ProbeLoadedVulkanDevices();
      int32_t forced_idx = -1;
      const std::string dev_setting = rex::cvar::GetFlagByName("gpu.vulkan.device");
      if (!dev_setting.empty()) {
        char* end = nullptr;
        const long parsed = std::strtol(dev_setting.c_str(), &end, 10);
        if (end && end != dev_setting.c_str() && *end == '\0') {
          forced_idx = static_cast<int32_t>(parsed);
        }
      }
      if (const auto sw_dev = doa4::software_renderer::PickSoftwareVulkanDevice(devices, forced_idx)) {
        const std::string detected_hw = doa4::gpu_info::AdapterText(doa4::gpu_info::Read());
        sw_renderer_warn_ =
            doa4::software_renderer::BuildWarning(sw_dev->name, "", "vulkan", detected_hw, kIsLinux, true);
      }
    } else {
      sw_renderer_checked_ = true;
    }
    if (!sw_renderer_warn_.active) return;
    REXLOG_WARN("[doa4][GPU] {}", sw_renderer_warn_.log_line);
    if (HasUIWindow() && !sw_renderer_dismissed_ && !sw_renderer_banner_) {
      sw_renderer_banner_.Attach(
          FindUI(),
          std::make_unique<SoftwareRendererBanner>(
              FindUI(), sw_renderer_warn_.banner_title, sw_renderer_warn_.banner_body, [this] {
                PostToUI([this] {
                  sw_renderer_dismissed_ = true;
                  sw_renderer_banner_.Reset();
                });
              }));
    }
  }

  std::string running_renderer_ = "doa4_native";
  std::string saved_renderer_ = "doa4_native";
  bool sw_renderer_checked_ = false;
  bool sw_renderer_dismissed_ = false;
  doa4::software_renderer::Warning sw_renderer_warn_;
  ManagedDialog<SoftwareRendererBanner> sw_renderer_banner_;
  int running_scale_ = 1;
  int saved_scale_ = 1;  // what the menu last saved for the next start
  int32_t running_native_scale_pct_ = 0;
  int32_t saved_native_scale_pct_ = 0;
  int running_frame_rate_ = 60;
  int saved_frame_rate_ = 60;
  doa4::native_render::Doa4NativeGraphicsProvider native_graphics_provider_;
  bool running_force_1x_msaa_ = false;
  bool saved_force_1x_msaa_ = false;
  std::string running_speakers_ = "auto";  // audio_speakers at start (read once by the driver)
  std::string saved_speakers_ = "auto";     // what the menu last saved for the next start
  // Extras tab (doa4_unlocks.h, doa4_tweaks.h): set up at OnPostLoadXexImage.
  doa4::GuestBytes guest_;
  std::string title_word_line_ = doa4::title_word::FilesLine(nullptr);
  bool guest_ready_ = false;
  std::atomic<int> running_alpha152_{-1};
  doa4::extras_copies::Built extras_built_;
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
  std::vector<bool> rpo_applied_takes_accessories_;
  bool rpo_extras_installed_ = false;
  doa4::tweaks::TweakPatcher patcher_;
  doa4::suits::ImportStatus suits_status_;
  doa4::colour_costumes::ProcessKind kind_ = doa4::colour_costumes::ProcessKind::kMatch;
  std::string np_mode_;
#ifdef DOA4_DOA2U_TEST_NP
  static constexpr bool kDoa2uTestNp = true;
#else
  static constexpr bool kDoa2uTestNp = false;
#endif
#ifdef DOA4_STAGES_TEST_NP
  static constexpr bool kStagesTestNp = true;
#else
  static constexpr bool kStagesTestNp = false;
#endif
  // Whether this process may list the DOA2U stages (doa4_doa2u_stage_gate.h); needs kind_, np_mode_ and session_.
  void SetUpStageProcess() {
    const char* test_np = kStagesTestNp ? std::getenv("DOA4_STAGES_TEST_NP") : nullptr;
    const bool test = doa4::doa2u_stages::StagesTestProcess(kStagesTestNp, test_np ? test_np : "", session_.has_value(), np_mode_,
                                                            std::getenv("DOA4_RP") != nullptr);
    if (test) REXLOG_WARN("[doa4][DOA2U_STAGES] Test switch DOA4_STAGES_TEST_NP=1: this recording may use the stages");
    doa4::doa2u_stages::SetStageProcess(doa4::doa2u_stages::StageProcess(
        kind_ == doa4::colour_costumes::ProcessKind::kLobby, session_.has_value(), test), test);
  }
  // A finished import of the DOA2U stages is put in place as stages/doa2u, in the lobby process outside a session.
  void CompleteStageSwap() {
    if (!session_.has_value() && kind_ == doa4::colour_costumes::ProcessKind::kLobby) {
      stages_swap_problem_ = doa4::doa2u_import::CompleteSwapAtStartFor(
          doa4::doa2u_import::kStageSwap, UserData(),
          [](const std::string& line) { REXLOG_INFO("[doa4][DOA2U_STAGES] {}", line); }, {});
      if (!stages_swap_problem_.empty()) {
        REXLOG_WARN("[doa4][DOA2U_STAGES] the finished import: {}", stages_swap_problem_);
      }
    }
  }
  // For Install, which asks only in a process that may list stages.
  doa4::doa2u_stages::StageSet InstalledStages() {
    const std::string setting = rex::cvar::Query<std::string>("doa4_doa2u_stage_textures");
    bool known = true;
    const auto textures = doa4::doa2u_stages::StageTexturesOf(setting, &known);
    if (!known) {
      REXLOG_WARN("[doa4][DOA2U_STAGES] doa4_doa2u_stage_textures is '{}', not upscaled or original: upscaled is used", setting);
    }
    const auto start = std::chrono::steady_clock::now();
    doa4::doa2u_stages::StageSet set = doa4::doa2u_stages::LoadStageSet(UserData(), textures);
    stages_damaged_ = !set.problems.empty();
    if (!set.stages.empty()) stages_textures_ = textures;
    if (!set.stages.empty()) {
      REXLOG_INFO("[doa4][DOA2U_STAGES] Installed set, version {}: {} stage(s), {} with upscaled textures, checked in {} ms",
                  set.stages_version, set.stages.size(),
                  std::count_if(set.stages.begin(), set.stages.end(), [](const auto& stage) { return stage.upscaled; }),
                  std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    }
    return set;
  }
  bool first_run_shown_ = false;
  std::string suits_swap_problem_;
  std::string doa2u_swap_problem_;
  std::atomic<bool> doa2u_swap_done_{false};
  std::string doa3_swap_problem_;
  std::atomic<bool> doa3_swap_done_{false};
  // For the Extras tab, which reads these only after stages_swap_done_ (set after Install).
  std::string stages_swap_problem_;
  bool stages_damaged_ = false;  // a file of the installed set could not be used
  std::optional<doa4::doa2u_stages::StageTextures> stages_textures_;  // the setting that the installed set was read with
  doa4::doa2u_stages::ListedStages stages_listed_;
  std::atomic<bool> stages_swap_done_{false};
  std::string suits_checksum_;
  // spr.afs as the title word and the button prompts serve it (SetUpLabels goes on top)
  std::shared_ptr<const doa4::afs::Overlay> title_spr_;
  doa4::tweaks::ProtectFn protect_;
  doa4::ExtrasState extras_;
  doa4::display::ExclusiveModesCache exclusive_modes_;
  std::atomic<bool> extras_stop_{false};
  std::thread extras_thread_;
  std::atomic<bool> gfx_stop_{false};
  std::thread gfx_test_thread_;
  std::unique_ptr<doa4::photo::Service> photo_;
  ManagedDialog<doa4::PhotoNotice> photo_notice_;
  uint64_t photo_notice_serial_ = 0;
  std::atomic<bool> photo_closing_{false};
  std::atomic<bool> photo_stop_{false};
  std::thread photo_test_thread_;
  std::unique_ptr<doa4::photo::SnapshotWatcher> photo_watcher_;
  std::mutex snap_mu_;
  std::condition_variable snap_cv_;
  std::atomic<bool> snap_stop_{false};
  std::thread snap_thread_;

  struct ColourSetup {
    doa4::colour_costumes::InstallOutcome outcome = doa4::colour_costumes::InstallOutcome::kNotUsable;
    bool usable = false;
    std::vector<std::string> load_notes;
    std::string error, retry_error;
    bool test_unusable = false;
    bool test_unequal = false;
    bool extras_installed = false;
    std::string extras_error;
    std::string extra_block_error;
  };
  void SetUpSuits(rex::kernel::TitleRuntime& title) {
    if (const char* force = std::getenv("DOA4_LIBRARY_TEST_FORCE");
        force && force[0] == '1' && kind_ == doa4::colour_costumes::ProcessKind::kMatch) {
      REXLOG_WARN("[doa4][LIBRARY] test switch DOA4_LIBRARY_TEST_FORCE ignored: a match process has no costume library");
    }
    ColourSetup colour;
    InstallSuitsAndColours(title, &colour);
    if (rex::app::IsShutdownRequested()) return;
    if (colour.test_unequal) return;
    const bool match_process = kind_ == doa4::colour_costumes::ProcessKind::kMatch;
    if (match_process && !colour.extra_block_error.empty()) {
      doa4::np::RefuseRun("the extra swimsuits' files could not be set up: " + colour.extra_block_error);
    } else if (doa4::colour_costumes::MustRefuse(kind_, colour.outcome)) {
      doa4::np::RefuseRun(doa4::colour_costumes::RefusalMessage(colour.outcome, colour.usable, colour.load_notes,
                                                                colour.error, colour.retry_error, colour.test_unusable));
    } else if (doa4::extras_copies::MustRefuseExtras(match_process, !extras_built_.Empty(),
                                                     colour.extras_installed)) {
      doa4::np::RefuseRun(doa4::extras_copies::ExtrasRefusalMessage(colour.extras_error));
    } else if (doa4::extras_copies::MustRefuseNotBuilt(match_process, extras_built_.selected, extras_built_.built)) {
      doa4::np::RefuseRun(doa4::extras_copies::ExtrasNotBuiltMessage(extras_built_.selected, extras_built_.built));
    }
  }

  // What it found and made, for Load; nothing in a process that makes none.
  std::optional<doa4::colour_costumes::MakeReport> MakeColourFiles(const std::filesystem::path& colour_dir,
                                                                   const std::filesystem::path& game_root,
                                                                   bool folder_overridden) {
    namespace cc = doa4::colour_costumes;
    if (!cc::ShouldMake(kind_, launch_refused_, folder_overridden)) {
      REXLOG_INFO("[doa4][COLOURS] making: off ({})",
                  kind_ != cc::ProcessKind::kLobby ? "a match process"
                  : launch_refused_               ? "the session start was refused"
                                                  : "folder override set");
      return std::nullopt;
    }
    cc::MakeOptions opt;
    opt.generate = cc::MakeSlotFile;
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
    std::mutex make_mu;
    std::string make_detail = "Checking colour costume files...";
    opt.on_start = [&make_mu, &make_detail](size_t to_make) {
      REXLOG_INFO("[doa4][COLOURS] making: {} files to make", to_make);
      std::lock_guard<std::mutex> lock(make_mu);
      make_detail = "Generating " + std::to_string(to_make) + " colour costume files...";
    };
    cc::MakeReport report;
    RunStartupTaskWithPump(
        "Preparing colour costumes", "Checking colour costume files...",
        [&] { report = cc::MakeMissing(cc::Slots(), cc::MakeDefs(), colour_dir, game_root, guest_, opt); },
        nullptr,
        [&]() -> std::pair<float, std::string> {
          std::lock_guard<std::mutex> lock(make_mu);
          return {-1.0f, make_detail};
        });
    REXLOG_INFO("[doa4][COLOURS] making: {} already made, {} made in {:.2f} s, {} not made", report.good, report.made,
                report.seconds, report.not_made);
    for (const std::string& note : report.notes) {
      if (cc::IsPassingNote(note)) {
        REXLOG_INFO("[doa4][COLOURS] {} (another copy of the game may be writing it; the next lobby start writes it)", note);
      } else {
        REXLOG_WARN("[doa4][COLOURS] {}", note);
      }
    }
    return report;
  }

  void InstallSuitsAndColours(rex::kernel::TitleRuntime& title, ColourSetup* colour) {
    auto* memory = &static_cast<rex::kernel::GuestAddressSpace&>(title.GetGuestHeap());
    if (!memory || !guest_ready_) {
      REXLOG_WARN("[doa4][SUITS] no guest memory or file system; swimsuits not loaded");
      doa2u_swap_done_ = true;
      doa3_swap_done_ = true;
      return;
    }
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
    const std::filesystem::path game_root = std::filesystem::absolute(title.GetTitlePaths().game_root.Get());
    using doa4::np::rules::SuitSession;
    const bool session = session_.has_value();
    // The colour costumes (doa4_colour_costumes.h), first, in every process: a lobby process makes the files this PC
    // lacks (MakeColourFiles), then every process loads every slot (one without a good file gets its stand-in).
    // Their entries go into the swimsuits' overlays and their rows into the same Apply, before the suits. The line names
    // the resolved folder, so a run can check the folder it really read (plan F17).
    const std::string colour_override = rex::cvar::Query<std::string>("doa4_colour_costumes_dir");
    const std::filesystem::path colour_dir = doa4::colour_costumes::ColourFolder(UserData(), colour_override);
    // Complete any staged colour_costumes D4SPACK2 swap BEFORE MakeColourFiles / Load opens handles on it.
    if (colour_override.empty() && !session && kind_ == doa4::colour_costumes::ProcessKind::kLobby) {
      doa4::storage_compact::CompleteCostumePackSwapsAtStart(
          UserData(), [](const std::string& line) { REXLOG_INFO("[doa4][STORAGE] {}", line); }, "colour_costumes");
    }
    const auto made = MakeColourFiles(colour_dir, game_root, !colour_override.empty());
    if (rex::app::IsShutdownRequested()) return;
    // Brand-new colour_costumes files generated on default path: pack immediately to D4SPACK2 (~21.5 MB vs 184 MB)
    // so Spartan/Alpha colours load in ~30-45 ms on Character Select without 200-350 ms runtime repaint stalls.
    const doa4::colour_costumes::MakeReport* load_made = made ? &*made : nullptr;
    if (colour_override.empty() && made && made->made > 0 && made->not_made == 0) {
      std::string pack_err;
      uint64_t before = 0, after = 0;
      if (AutoPackCostumeFolderAtStart(colour_dir, "colour costumes", &pack_err, &before, &after)) {
        if (before > 0) {
          REXLOG_INFO("[doa4][STORAGE] auto-packed new colour costumes to D4SPACK2 ({} -> {} bytes)", before, after);
        }
        load_made = nullptr;  // packed file timestamps differ from loose files; re-verify cleanly from suits.zpack
      } else if (rex::app::IsShutdownRequested()) {
        REXLOG_INFO("[doa4][STORAGE] auto-pack colour costumes canceled by window close");
        return;
      } else if (!pack_err.empty()) {
        REXLOG_WARN("[doa4][STORAGE] auto-pack colour costumes skipped: {}", pack_err);
      }
    }
    doa4::colour_costumes::Status colours;
    RunStartupTaskWithPump("Loading costumes", "Loading colour costumes...", [&] {
      colours = doa4::colour_costumes::Load(colour_dir, game_root, guest_, load_made);
      // A slot still without its file (the folder cannot be written, or this process makes no files) is made in memory.
      doa4::colour_costumes::MakeInMemory(doa4::colour_costumes::MakeDefs(), game_root, guest_,
                                          doa4::colour_costumes::MakeSlotFile,
                                          (std::min)(4u, (std::max)(1u, std::thread::hardware_concurrency())),
                                          &colours);
    });
    if (rex::app::IsShutdownRequested()) return;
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
      const bool had_new_suits = std::filesystem::exists(UserData() / "doax2_suits.new", waiting_ec);
      if (had_new_suits) {
        REXLOG_INFO("[doa4][SUITS] a finished import is waiting: putting it in place (this can take a few seconds)");
      }
      const std::string why = doa4::suitconv::CompletePendingSwap(
          UserData(), [](std::string_view line) { REXLOG_INFO("[doa4][SUITS] {}", line); });
      if (!why.empty()) {
        REXLOG_WARN("[doa4][SUITS] the finished import could not be put in place: {}", why);
        suits_swap_problem_ = why;
      } else {
        const std::filesystem::path pack_marker = UserData() / "costumes_work" / "doax2_pack_pending";
        const bool pack_marked = std::filesystem::exists(pack_marker, waiting_ec);
        if (had_new_suits || pack_marked) {
          std::string pack_err;
          uint64_t before = 0, after = 0;
          if (AutoPackCostumeFolderAtStart(UserData() / "doax2_suits", "DOAX2 swimsuits", &pack_err, &before, &after)) {
            if (before > 0) {
              REXLOG_INFO("[doa4][STORAGE] auto-packed new DOAX2 swimsuits to D4SPACK2 ({} -> {} bytes)", before,
                          after);
            }
            std::filesystem::remove(pack_marker, waiting_ec);
          } else if (rex::app::IsShutdownRequested()) {
            REXLOG_INFO("[doa4][STORAGE] auto-pack DOAX2 swimsuits canceled by window close");
            return;
          } else if (!pack_err.empty()) {
            REXLOG_WARN("[doa4][STORAGE] auto-pack DOAX2 swimsuits skipped: {}", pack_err);
          }
        }
      }
    }
    // The DOA2U one-pick import (one-pick spec 4.5): a finished import (N + its marker M) is put in place as
    // costumes/doa2u here, in the lobby process outside a session, before InstallLobbyCostumes opens that folder.
    if (!session && kind_ == doa4::colour_costumes::ProcessKind::kLobby) {
      std::error_code sw_ec;
      const std::filesystem::path work = UserData() / "costumes_work";
      const bool had_doa2u_swap = std::filesystem::exists(work / "doa2u.ready", sw_ec) ||
                                  std::filesystem::exists(work / "doa2u.finished.ready", sw_ec);
      const bool had_doa3_swap = std::filesystem::exists(work / "doa3.ready", sw_ec) ||
                                 std::filesystem::exists(work / "doa3.finished.ready", sw_ec);
      const std::string why = doa4::doa2u_import::CompleteSwapAtStart(
          UserData(), [](const std::string& line) { REXLOG_INFO("[doa4][DOA2U] {}", line); });
      if (!why.empty()) {
        REXLOG_WARN("[doa4][DOA2U] the finished import: {}", why);
        doa2u_swap_problem_ = why;  // the Extras tab shows it
      } else if (had_doa2u_swap) {
        std::string pack_err;
        uint64_t before = 0, after = 0;
        if (AutoPackCostumeFolderAtStart(UserData() / "costumes" / "doa2u", "DOA2U costumes", &pack_err, &before,
                                         &after)) {
          if (before > 0) {
            REXLOG_INFO("[doa4][STORAGE] auto-packed new DOA2U costumes to D4SPACK2 ({} -> {} bytes)", before, after);
          }
        } else if (rex::app::IsShutdownRequested()) {
          REXLOG_INFO("[doa4][STORAGE] auto-pack DOA2U costumes canceled by window close");
          return;
        } else if (!pack_err.empty()) {
          REXLOG_WARN("[doa4][STORAGE] auto-pack DOA2U costumes skipped: {}", pack_err);
        }
      }
      const std::string doa3_why = doa4::doa3_import::CompleteSwapAtStart(
          UserData(), [](const std::string& line) { REXLOG_INFO("[doa4][DOA3] {}", line); });
      if (!doa3_why.empty()) {
        REXLOG_WARN("[doa4][DOA3] the finished import: {}", doa3_why);
        doa3_swap_problem_ = doa3_why;
      } else if (had_doa3_swap) {
        std::string pack_err;
        uint64_t before = 0, after = 0;
        if (AutoPackCostumeFolderAtStart(UserData() / "costumes" / "doa3", "DOA3 costumes", &pack_err, &before,
                                         &after)) {
          if (before > 0) {
            REXLOG_INFO("[doa4][STORAGE] auto-packed new DOA3 costumes to D4SPACK2 ({} -> {} bytes)", before, after);
          }
        } else if (rex::app::IsShutdownRequested()) {
          REXLOG_INFO("[doa4][STORAGE] auto-pack DOA3 costumes canceled by window close");
          return;
        } else if (!pack_err.empty()) {
          REXLOG_WARN("[doa4][STORAGE] auto-pack DOA3 costumes skipped: {}", pack_err);
        }
      }
      // After a clean DOA2U/DOA3 swap with no remaining pending imports, auto-prune the reuse cache (~878 MB).
      if ((had_doa2u_swap || had_doa3_swap) && why.empty() && doa3_why.empty() &&
          !std::filesystem::exists(work / "doa2u.ready", sw_ec) &&
          !std::filesystem::exists(work / "doa3.ready", sw_ec)) {
        const uint64_t freed = doa4::storage_compact::PruneImporterReuseCache(UserData());
        if (freed > 0) {
          REXLOG_INFO("[doa4][STORAGE] auto-pruned importer reuse cache after swap ({} bytes freed)", freed);
        }
      }
      // Complete any costume packs staged by the in-game Esc -> Extras optimizer while handles were open.
      doa4::storage_compact::CompleteCostumePackSwapsAtStart(
          UserData(), [](const std::string& line) { REXLOG_INFO("[doa4][STORAGE] {}", line); });
    }
    doa2u_swap_done_ = true;  // whatever the outcome (plan-check S3: a DOA2U Start waits for this)
    doa3_swap_done_ = true;   // whatever the outcome (a DOA3 Start waits for this)
    const SuitSession suit_state = session ? session_->suit_state : SuitSession::kNone;
    if (session) {
      REXLOG_INFO("[doa4][SUITS] session: the hand-off says swimsuits {}", doa4::np::rules::SuitSessionName(suit_state));
    }
    if (doa4::costumes::ShouldWriteSuitSplits(session, doa4::vanilla::Running(),
                                              suit_state != SuitSession::kNone)) {
      doa4::costumes::WriteSuitSplits(guest_);
    }
    if (!session || suit_state != SuitSession::kNone) {
      RunStartupTaskWithPump("Loading costumes", "Loading DOAX2 swimsuits...", [&] {
        suits_status_ = doa4::suits::LoadImport(UserData() / "doax2_suits", game_root, guest_,
                                                /*suit_split_override=*/true);
      });
      if (rex::app::IsShutdownRequested()) return;
    }
    // Phase 1 has no online accessory sync; only initialize runtime accessories in interactive lobby launches
    // so DOA4_RP=online record/replay runs never diverge from un-synced accessory folders/overlay sizing.
    if (kind_ == doa4::colour_costumes::ProcessKind::kLobby && !session && !doa4::vanilla::Running()) {
      doa4::acc::SetAccessoriesEnabled(rex::cvar::Query<bool>("doa4_doax2_accessories"));
      std::string acc_note;
      bool acc_ok = false;
      RunStartupTaskWithPump("Loading costumes", "Loading DOAX2 accessories...", [&] {
        acc_ok = doa4::acc::InitializeRuntime(UserData(), &acc_note);
      });
      if (rex::app::IsShutdownRequested()) return;
      if (acc_ok) {
        if (doa4::acc::RuntimeLoaded()) {
          REXLOG_INFO("[doa4][ACC] {}: {}; guest .tpr slot buffer ceiling bumped {:#x} -> {:#x} (+{:#x})",
                      doa4::acc::AccessoriesEnabled() ? "active" : "loaded (disabled via Extras toggle)",
                      acc_note, doa4::costumes::kWholeTpr, doa4::acc::kDynamicSlotMaxTpr,
                      doa4::acc::kDynamicSlotMaxTpr - doa4::costumes::kWholeTpr);
        } else {
          REXLOG_INFO("[doa4][ACC] {}", acc_note);
        }
      } else {
        REXLOG_WARN("[doa4][ACC] disabled: {}", acc_note);
      }
    }
    if (session) suits_status_.suits = doa4::suits::SessionFiles(suits_status_);
    // The costume library (costume limit plan Task 10): a LOBBY process takes it from here; a match process (an online
    // session, a record run, a replay) runs the code below, the 0.3.8 path, unchanged (ruling C1), except a
    // DOA4_DOA2U_TEST_NP or DOA4_RP=online record/replay process (no session and DOA4_NP record or replay take this
    // route too, kind_ staying kMatch; colour_costumes::LobbyCostumeRoute).
    if (doa4::colour_costumes::LobbyCostumeRoute(kind_, session, np_mode_, kDoa2uTestNp,
                                                 doa4::rp::Get().mode == doa4::rp::Mode::kOnline)) {
      // also installs the DOA2U packages (never in a match process, except a DOA4_DOA2U_TEST_NP (test builds only) or
      // DOA4_RP=online record/replay process)
      InstallLobbyCostumes(title, colour, colours, game_root, guard);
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
    if (!extras_built_.Empty()) {
      std::map<std::string, std::vector<doa4::afs::Replacement>> x_entries =
          doa4::colour_costumes::Replacements(colours, guest_);  // empty unless colours.usable
      size_t x_colour_count = 0;
      for (const auto& [archive, list] : x_entries) x_colour_count += list.size();
      // the colours' key is avt.afs only (doa4_colour_costumes.h)
      if (!extras_built_.chrtwo.empty()) x_entries["chrtwo.afs"] = extras_built_.chrtwo;
      if (!extras_built_.chrthree.empty()) x_entries["chrthree.afs"] = extras_built_.chrthree;  // issue #24
      // First-read labels: the suits', the colours' when their entries are in, and one per built copy's two entries.
      auto x_labels = doa4::suits::EntryLabels(suits_status_, guest_);
      if (colours.usable) {
        for (const auto& [archive, entries] : doa4::colour_costumes::EntryLabels(colours, guest_)) {
          x_labels[archive].insert(entries.begin(), entries.end());
        }
      }
      for (const doa4::extras_copies::Costume& c : doa4::extras_copies::Costumes()) {
        const char* archive = c.chrthree ? "chrthree.afs" : "chrtwo.afs";
        for (const doa4::afs::Replacement& r : c.chrthree ? extras_built_.chrthree : extras_built_.chrtwo) {
          if (r.entry == c.tpr_entry || r.entry == c.cat_entry) x_labels[archive][r.entry] = c.label;
        }
      }
      std::string x_error;
      auto x_overlays = doa4::suits::BuildOverlays(suits_status_, game_root, guest_, &x_error, x_entries, extra_block);
      if (!x_overlays.empty()) x_error = doa4::afs::InstallOverlays(title.GetFileSystem(), x_overlays, x_labels);
      if (!x_overlays.empty() && x_error.empty()) {
        extras_installed = true;
        colour->extras_installed = true;
        const doa4::colour_costumes::InstallOutcome outcome =
            doa4::colour_costumes::Decide(colours.usable, true, true, false);
        colour->outcome = outcome;  // kInstalled or kNotUsable: what the refusal on SetUpSuits' exit reads
        installed = std::move(x_overlays);
        REXLOG_INFO("[doa4][EXTRAS] installed: {} copies ({} chrtwo.afs, {} chrthree.afs entries overlaid)",
                    extras_built_.Copies(), extras_built_.chrtwo.size(), extras_built_.chrthree.size());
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
      if (build_ok) error = doa4::afs::InstallOverlays(title.GetFileSystem(), overlays, labels_with(colours.usable));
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
            retry_error = doa4::afs::InstallOverlays(title.GetFileSystem(), without_colours, labels_with(false));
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
    std::vector<doa4::costumes::Extra> colour_extras;
    if (colour_rows) colour_extras = doa4::colour_costumes::TableExtras(colours);
    const std::vector<doa4::costumes::Extra> suit_extras = doa4::costumes::GroupSuitsAsExtras(table_suits);
    doa4::doa2u_select::ClearOutfits();
    doa4::random_costume_slot::ClearLocalPolicies();
    if (!suit_extras.empty() || !colour_extras.empty()) {
      std::vector<doa4::costumes::Extra> all_extras;
      all_extras.reserve(colour_extras.size() + suit_extras.size());
      all_extras.insert(all_extras.end(), colour_extras.begin(), colour_extras.end());
      all_extras.insert(all_extras.end(), suit_extras.begin(), suit_extras.end());
      const auto alloc = [memory](uint32_t size) { return memory->SystemHeapAlloc(size); };
      // The tables as they stand: the Extras boxes (SetUpExtras) went first. Per character her colour rows, then her
      // design-grouped swimsuits.
      const doa4::costumes::ApplyResult applied =
          doa4::costumes::Apply(guest_, alloc, all_extras, {}, doa4::costumes::kMaxCostumesLimit);
      std::vector<doa4::suits::LoadedSuit> kept;
      for (const doa4::suits::LoadedSuit& l : suits_status_.suits) {
        const std::string group_key = doa4::library::Doax2GroupKey(l.suit.character, l.suit.design);
        bool in = false;
        for (const auto& a : applied.applied) {
          if (a.character == l.suit.character && a.label == l.suit.design && a.key == group_key) {
            in = true;
            break;
          }
        }
        if (in) {
          kept.push_back(l);
        } else if (doa4::suits::picks::IsRetired(l.suit.character, l.suit.design, l.suit.colour)) {
          continue;  // an old import's copy of another girl's suit: no longer offered, nothing to report
        } else {
          const auto refused = applied.refused.find(group_key);
          suits_status_.skipped.push_back(l.suit.Key() + ": " +
                                          (refused != applied.refused.end() ? refused->second
                                                                            : "its character's tables were not changed"));
        }
      }
      suits_status_.suits = std::move(kept);
      for (const std::string& e : applied.errors) REXLOG_ERROR("[doa4][SUITS] {}", e);
      std::set<std::string> colour_labels;
      for (const doa4::costumes::Extra& e : colour_extras) {
        colour_labels.insert(e.label);
        const auto refused = applied.refused.find(doa4::costumes::KeyOf(e));
        if (refused != applied.refused.end()) REXLOG_ERROR("[doa4][COLOURS] {} refused: {}", e.label, refused->second);
      }
      std::set<std::string> suit_keys;
      for (const doa4::costumes::Extra& e : suit_extras) suit_keys.insert(doa4::costumes::KeyOf(e));
      std::map<int, std::vector<std::pair<int, doa4::doa2u_select::Dims>>> dims_by_char;
      std::map<int, std::vector<std::pair<int, doa4::random_costume_slot::PartsPolicy>>> policies_by_char;
      for (const auto& a : applied.applied) {
        if (!suit_keys.count(a.key) && colour_labels.count(a.label)) {
          REXLOG_INFO("[doa4][COLOURS] {}: charId {:#x} costume #{} = model {}{}", a.label, a.character, a.costume, a.model,
                      a.replaced ? " (takes over that costume's list entry)" : "");
        } else {
          REXLOG_INFO("[doa4][SUITS] {}: charId {:#x} costume #{} = model {} ({} colour{})", a.label, a.character,
                      a.costume, a.model, a.variants, a.variants == 1 ? "" : "s");
          if (suit_keys.count(a.key) && a.variants > 1) {
            dims_by_char[int(a.character)].push_back({int(a.model), doa4::doa2u_select::Dims{1, int(a.variants), 0, true}});
            policies_by_char[int(a.character)].push_back(
                {int(a.model), doa4::random_costume_slot::PartsPolicy{doa4::random_costume_slot::PartsKind::kColor,
                                                                     uint8_t(a.variants), 1, 0}});
          }
        }
      }
      for (auto& [character, dims] : dims_by_char) doa4::doa2u_select::SetOutfits(character, std::move(dims));
      for (auto& [character, policies] : policies_by_char) {
        doa4::random_costume_slot::SetLocalPolicies(character, std::move(policies));
      }
      // Alpha's colour rows per model (doa4_alpha_colours.h): only her applied colour extras get one (ruling T7-R3), and
      // only when the colour entries are installed and their rows are on; her draws then write each fighter's own row
      // and put it back, in a session and a replay as offline (the row is chosen by the model the fighter loaded).
      if (colour_rows) {
        const doa4::alpha_colours::RowMap rows = doa4::alpha_colours::RowsByModel(applied.applied);
        doa4::alpha_colours::Install(rows);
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
    if (any_applied) SetUpLabels(title, memory, game_root, /*select_window=*/true, /*random_slot=*/false);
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
  //  1. library::Load (the legacy folder doax2_suits and the sub-folders of costumes/), library::Order with the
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

  // DOA ONLINE custom costumes (Task 5): builds this PC's binary v2 costume catalog + LocalIndex from startup retail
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
    flags.random_select_accessories = rex::cvar::Query<bool>("doa4_random_select_accessories");
    cat::Catalog local_cat = doa4::rpo::gate::BuildLocalCatalog(*retail_max, flags, rpo_applied_items_);
    std::vector<uint8_t> encoded = cat::Encode(local_cat);
    if (!local_cat.entries.empty() && encoded.empty()) {
      REXLOG_WARN("[doa4][RPO] local catalog encode failed ({} entries exceeded wire limit); publishing empty catalog",
                  local_cat.entries.size());
      local_cat.entries.clear();
      encoded = cat::Encode(local_cat);
      if (encoded.empty()) {
        local_cat.random_select_accessories = false;
      }
    }
    cat::LocalIndex idx = cat::BuildLocalIndex(local_cat, facts);
    const size_t entry_count = local_cat.entries.size();
    const size_t encoded_bytes = encoded.size();
    doa4::rpo::live::SetLocalCatalogIndex(std::move(idx), std::move(encoded));
    REXLOG_INFO("[doa4][RPO] local catalog published: {} entries, {} bytes (opera_copies={}, kimonos_copies={}, rnd_acc={})",
                entry_count, encoded_bytes, facts.helena_opera_copies, facts.kokoro_kimonos_copies,
                flags.random_select_accessories);
  }

  // Rebuilds the offline Costume Set Filter catalog whenever an Extras costume box toggles so shifted costume indices
  // on Helena / Kokoro / Christie keep their exact category and TakesAccessories flags.
  void RebuildLocalCostumeFilterCatalog() {
    if (rpo_applied_items_.empty()) return;
    doa4::rpo::gate::RetailMax rm;
    rm.count = doa4::rpo::catalog::kCharCount;
    std::array<uint8_t, doa4::rpo::catalog::kCharCount> rm_bytes{};
    for (uint8_t c = 0; c < doa4::rpo::catalog::kCharCount; ++c) {
      rm.by_character[c] = doa4::random_costume_slot::RetailMaxOf(c);
      rm_bytes[c] = rm.by_character[c];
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
    const doa4::rpo::catalog::Catalog local_cat =
        doa4::rpo::gate::BuildLocalCatalog(rm, flags, rpo_applied_items_);
    doa4::costume_filter::Catalog rebuilt = doa4::costume_filter::BuildCatalogFromRpo(&local_cat, rm_bytes);
    for (const doa4::rpo::catalog::CatalogEntry& e : local_cat.entries) {
      if (e.kind == doa4::rpo::catalog::EntryKind::kRetailAddition || e.character >= doa4::costume_filter::kCharCount) {
        continue;
      }
      for (size_t i = 0; i < rpo_applied_items_.size() && i < rpo_applied_takes_accessories_.size(); ++i) {
        if (rpo_applied_items_[i].character == e.character && rpo_applied_items_[i].model == e.first_model) {
          auto& acc_vec = rebuilt.accessories[size_t(e.character)];
          if (e.costume_index < acc_vec.size()) acc_vec[e.costume_index] = rpo_applied_takes_accessories_[i];
          break;
        }
      }
    }
    doa4::costume_filter::SetCatalog(std::move(rebuilt));
  }

  doa4::acc::BaseFileResolver MakeAccBaseFileResolver(
      const std::filesystem::path& game_root,
      std::map<std::string, std::shared_ptr<const doa4::afs::Overlay>> installed) {
    struct AccArchiveCache {
      std::mutex mu;
      std::map<std::string, std::pair<std::shared_ptr<const doa4::afs::Source>, doa4::afs::Toc>> disk;
    };
    auto acc_cache = std::make_shared<AccArchiveCache>();
    return [this, game_root, installed = std::move(installed), acc_cache](
               uint16_t tpr_file, uint16_t cat_file,
               std::vector<uint8_t>* out_tpr, std::vector<uint8_t>* out_cat) -> bool {
      auto read_one = [&](uint16_t file_id, std::vector<uint8_t>* out) -> bool {
        const std::optional<doa4::costumes::FileLoc> loc = doa4::costumes::FileLocation(guest_, file_id);
        if (!loc) return false;
        if (const auto it = installed.find(loc->archive); it != installed.end() && it->second) {
          const auto& ov = *it->second;
          if (loc->entry >= ov.entry_count()) return false;
          const uint64_t sz = ov.entry_size(loc->entry);
          if (sz == 0 || sz > doa4::acc::kDynamicSlotMaxTpr) return false;
          out->resize(static_cast<size_t>(sz));
          return ov.Read(ov.entry_offset(loc->entry), out->data(), out->size());
        }
        std::shared_ptr<const doa4::afs::Source> src;
        uint32_t off = 0, sz = 0;
        {
          std::lock_guard<std::mutex> lk(acc_cache->mu);
          auto it = acc_cache->disk.find(loc->archive);
          if (it == acc_cache->disk.end()) {
            auto fs_src = doa4::afs::FileSource::Open(game_root / loc->archive);
            std::string err;
            auto toc = fs_src ? doa4::afs::ReadToc(*fs_src, &err) : std::nullopt;
            if (!fs_src || !toc) return false;
            it = acc_cache->disk.emplace(loc->archive, std::make_pair(std::move(fs_src), std::move(*toc))).first;
          }
          if (loc->entry >= it->second.second.count) return false;
          src = it->second.first;
          off = it->second.second.offsets[loc->entry];
          sz = it->second.second.sizes[loc->entry];
        }
        if (sz == 0 || sz > doa4::acc::kDynamicSlotMaxTpr) return false;
        out->resize(sz);
        return src->Read(off, out->data(), out->size());
      };
      return read_one(tpr_file, out_tpr) && read_one(cat_file, out_cat);
    };
  }

  void InstallLobbyCostumes(rex::kernel::TitleRuntime& title, ColourSetup* colour,
                            const doa4::colour_costumes::Status& colours,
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
    auto* memory = &static_cast<rex::kernel::GuestAddressSpace&>(title.GetGuestHeap());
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
    std::vector<std::string> hidden_duplicates;  // "<source>/<label>" left out by the Extras tab's box
    lib::Layout layout;
    std::vector<lib::Entry> builtin;  // the colour slots given to Order (ruling C91)
    std::vector<lib::Checked> held;   // the sources AppendedEntries pairs by identity: the slots', then the library's
    if (vanilla) {
      REXLOG_INFO("[doa4][VANILLA] costume library: off (no rows, chrone.afs is not grown, no colour slot)");
    } else {
      lib::PrecheckedMap prechecked_legacy;
      if (suits_status_.path == UserData() / "doax2_suits") {
        for (const doa4::suits::LoadedSuit& ls : suits_status_.suits) {
          if (ls.tpr) {
            prechecked_legacy[ls.suit.tpr.name] = {ls.suit.tpr.size, ls.suit.tpr.sha1, ls.tpr};
          }
          if (ls.cat) {
            prechecked_legacy[ls.suit.cat.name] = {ls.suit.cat.size, ls.suit.cat.sha1, ls.cat};
          }
        }
      }
      RunStartupTaskWithPump("Loading costumes", "Loading costume library...", [&] {
        loaded = lib::Load(UserData(), heads, prechecked_legacy.empty() ? nullptr : &prechecked_legacy);
      });
      if (rex::app::IsShutdownRequested()) return;
      for (const std::string& s : loaded.skipped) REXLOG_WARN("[doa4][LIBRARY] skipped {}", s);
      if (doa4::duplicate_costumes::Running()) {
        hidden_duplicates = doa4::duplicate_costumes::FilterOutfits(loaded.outfits);
        std::string names;
        for (const std::string& s : hidden_duplicates) names += (names.empty() ? "" : ", ") + s;
        REXLOG_INFO("[doa4][DUPES] hidden {} duplicate imported outfits (DOA4 > DOAX2 > DOA2U > DOA3): {}",
                    hidden_duplicates.size(), names.empty() ? std::string("none") : names);
      }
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
    std::map<uint32_t, doa4::doa2u_props::AttachedPart> prop_parts;
    std::vector<doa4::doa2u::PropSidecar> prop_sidecars;
    doa4::archive_grow::Grown moved;
    bool grew = false;
    const bool acc_dyn = doa4::acc::RuntimeLoaded() && !vanilla;
    const bool need_grow = listed || acc_dyn;
    uint32_t acc_first_file = 0;  // for the log line below
    if (need_grow) {
      std::string why;
      const std::shared_ptr<doa4::afs::FileSource> chrone = doa4::afs::FileSource::Open(game_root / "chrone.afs");
      const std::optional<doa4::afs::Toc> toc = chrone ? doa4::afs::ReadToc(*chrone, &why) : std::nullopt;
      std::vector<uint8_t> table_rows;
      const uint32_t static_count = uint32_t(layout.NumberCount());
      if (!toc) {
        fail("the archive cannot be grown", "chrone.afs: " + (chrone ? why : std::string("cannot be opened in the game folder")));
      } else {
        chrone_count = toc->count;
        table_rows = layout.SecondTable(kChroneArchive, chrone_count);
        if (static_count > 0 && table_rows.empty()) {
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
        // Story Mode nunchuck virtual part-1 sidecars for DOA2U/DOA3 Ryu & Jann Lee outfits: appended AFTER
        // Layout::NumberCount() so existing file numbers 1640..1640+N-1 never shift.
        if (!vanilla) {
          std::set<uint32_t> need_prop_chars;
          for (const lib::Entry& e : layout.list) {
            if (!e.outfit) continue;
            if (!lib::IsDoa2uSource(e.costume.source) && !lib::IsDoa3Source(e.costume.source)) continue;
            if (doa4::doa2u_props::NunchuckDonorForCharacter(e.costume.character)) {
              need_prop_chars.insert(e.costume.character);
            }
          }
          for (uint32_t chr : need_prop_chars) {
            const auto donor = doa4::doa2u_props::NunchuckDonorForCharacter(chr);
            if (!donor) continue;
            const uint64_t next_file = 1640ull + appended.size();
            const uint64_t next_entry = uint64_t(chrone_count) + appended.size();
            if (next_file + 2 > 0xFFFFull || next_entry + 2 > doa4::afs::kCountLimit) {
              REXLOG_WARN("[doa4][DOA2U] skipping {} prop sidecar: archive entry limit reached", donor->label);
              continue;
            }
            std::string prop_why;
            const auto dtpr = doa4::doa2u_props::ReadAfsEntryByName(*chrone, *toc, donor->tpr_name, &prop_why);
            const auto dcat = dtpr ? doa4::doa2u_props::ReadAfsEntryByName(*chrone, *toc, donor->cat_name, &prop_why)
                                   : std::nullopt;
            const auto sidecar = (dtpr && dcat)
                                     ? doa4::doa2u_props::ExtractNunchuckSidecar(*dtpr, *dcat, &prop_why)
                                     : std::nullopt;
            if (!sidecar) {
              REXLOG_WARN("[doa4][DOA2U] skipping {} prop sidecar: {}", donor->label, prop_why);
              continue;
            }
            const doa4::costumes::Split existing_split = doa4::costumes::ReadSplits(guest_)[chr];
            const doa4::costumes::Split eff_split =
                (existing_split.tpr != 0 || existing_split.cat != 0) ? existing_split : doa4::costumes::kPropPartSplit;
            const uint64_t max_part_tpr =
                eff_split.tpr < doa4::costumes::kWholeTpr ? doa4::costumes::kWholeTpr - eff_split.tpr : 0;
            const uint64_t max_part_cat =
                eff_split.cat < doa4::costumes::kWholeCat ? doa4::costumes::kWholeCat - eff_split.cat : 0;
            if (sidecar->tpr.size() > max_part_tpr || sidecar->cat.size() > max_part_cat) {
              REXLOG_WARN("[doa4][DOA2U] skipping {} prop sidecar: tpr={} cat={} over split room", donor->label,
                          sidecar->tpr.size(), sidecar->cat.size());
              continue;
            }
            const uint16_t part_tpr = uint16_t(next_file);
            const uint16_t part_cat = uint16_t(next_file + 1);
            const uint32_t entry_tpr = uint32_t(next_entry);
            const uint32_t entry_cat = uint32_t(next_entry + 1);
            const uint64_t tpr_sz = sidecar->tpr.size();
            const uint64_t cat_sz = sidecar->cat.size();
            const std::string tpr_label = std::string(donor->label) + ".tpr";
            const std::string cat_label = std::string(donor->label) + ".cat";
            appended.push_back({std::make_shared<doa4::afs::MemorySource>(sidecar->tpr)});
            appended.push_back({std::make_shared<doa4::afs::MemorySource>(sidecar->cat)});
            holding += 2;
            appended_labels[entry_tpr] = tpr_label;
            appended_labels[entry_cat] = cat_label;
            const auto r0 = doa4::file_rows::RowBytes(kChroneArchive, uint16_t(entry_tpr));
            const auto r1 = doa4::file_rows::RowBytes(kChroneArchive, uint16_t(entry_cat));
            table_rows.insert(table_rows.end(), r0.begin(), r0.end());
            table_rows.insert(table_rows.end(), r1.begin(), r1.end());
            prop_parts[chr] = {part_tpr, part_cat, tpr_sz, cat_sz, tpr_label, cat_label};
            prop_sidecars.push_back({uint32_t(tpr_sz), sidecar->tpr_sha256});
            REXLOG_INFO("[doa4][DOA2U] nunchuck prop sidecar ready: {} files={}/{} objects={} tex={} vb={} ib={} tpr={} cat={}",
                        donor->label, part_tpr, part_cat, sidecar->object_count, sidecar->tex_count, sidecar->vb_count,
                        sidecar->ib_count, tpr_sz, cat_sz);
          }
        }
        if (acc_dyn) {
          // Behind everything appended so far: the library's files AND the prop sidecars above.
          const uint32_t static_count = uint32_t(appended.size());
          const uint32_t total_added = static_count + uint32_t(doa4::acc::kDynamicSlotCount * 2u);
          if (uint64_t(chrone_count) + total_added > doa4::afs::kCountLimit ||
              doa4::file_rows::kRetailCount + total_added > 65536u) {
            fail("the archive cannot be grown", "chrone.afs: not enough entries for dynamic accessory slots");
          } else {
            const uint16_t dyn_first_file = static_cast<uint16_t>(doa4::file_rows::kRetailCount + static_count);
            const uint32_t dyn_first_entry = chrone_count + static_count;
            doa4::acc::ConfigureDynamicBase(dyn_first_file, dyn_first_entry, kChroneArchive);
            acc_first_file = dyn_first_file;
            const auto dyn_sources = doa4::acc::DynamicSources();
            for (size_t i = 0; i < dyn_sources.size(); ++i) {
              const bool is_tpr = (i % 2u == 0u);
              const uint64_t reserved = is_tpr ? doa4::acc::kDynamicSlotMaxTpr : doa4::acc::kDynamicSlotMaxCat;
              appended.push_back(doa4::afs::Appended{dyn_sources[i], reserved});
              ++holding;
              const uint32_t entry_id = dyn_first_entry + uint32_t(i);
              appended_labels[entry_id] =
                  std::string(i < doa4::acc::kPreviewSlotCount * 2u ? "acc_preview_" : "acc_match_") +
                  std::to_string((i / 2u) % 4u) + (is_tpr ? ".tpr" : ".cat");
              const std::vector<uint8_t> dyn_row =
                  doa4::file_rows::RowBytes(kChroneArchive, static_cast<uint16_t>(entry_id));
              table_rows.insert(table_rows.end(), dyn_row.begin(), dyn_row.end());
            }
          }
        }
        if (fail_step.empty()) {
          grown = doa4::afs::Overlay::Build(chrone, chrone_replaced, std::move(appended), &why);
          if (!grown) fail("the archive cannot be grown", "chrone.afs: " + why);
        }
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
          check("chrthree.afs", extras_built_.chrthree);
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
    const bool library_ready = need_grow && fail_step.empty();
    // Step 3. Each attempt builds its overlays (none from the swimsuit import) and installs them together;
    // InstallOverlays checks every target before it replaces any, so a failed attempt left nothing behind.
    const doa4::suits::ImportStatus no_suits;
    std::map<std::string, std::shared_ptr<const doa4::afs::Overlay>> installed;
    size_t avt_replaced = 0;  // avt.afs entries the installed attempt replaced (design 5.4: none)
    const auto attempt = [&](bool with_copies, bool with_library, std::string* error) {
      std::map<std::string, std::vector<doa4::afs::Replacement>> entries;
      std::map<std::string, std::map<uint32_t, std::string>> labels;
      if (with_copies) {
        // a lobby's only start-up replacements (ruling C94)
        if (!extras_built_.chrtwo.empty()) entries["chrtwo.afs"] = extras_built_.chrtwo;
        if (!extras_built_.chrthree.empty()) entries["chrthree.afs"] = extras_built_.chrthree;  // issue #24
        for (const doa4::extras_copies::Costume& c : doa4::extras_copies::Costumes()) {
          const char* archive = c.chrthree ? "chrthree.afs" : "chrtwo.afs";
          for (const doa4::afs::Replacement& r : c.chrthree ? extras_built_.chrthree : extras_built_.chrtwo) {
            if (r.entry == c.tpr_entry || r.entry == c.cat_entry) labels[archive][r.entry] = c.label;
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
      *error = doa4::afs::InstallOverlays(title.GetFileSystem(), overlays, labels);
      if (!error->empty()) return false;
      installed = std::move(overlays);
      const auto avt = entries.find("avt.afs");
      avt_replaced = avt == entries.end() ? 0 : avt->second.size();
      return true;
    };
    bool library_installed = false;
    bool extras_installed = false;
    if (!extras_built_.Empty()) {
      // Attempt X: the extras copies and the library (its colour slots in it).
      std::string x_error;
      if (attempt(true, library_ready, &x_error)) {
        extras_installed = true;
        colour->extras_installed = true;
        library_installed = library_ready;
        REXLOG_INFO("[doa4][EXTRAS] installed: {} copies ({} chrtwo.afs, {} chrthree.afs entries overlaid)",
                    extras_built_.Copies(), extras_built_.chrtwo.size(), extras_built_.chrthree.size());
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
      if (acc_dyn && installed.count("chrone.afs")) {
        doa4::acc::SetChroneOverlay(installed.at("chrone.afs"));
        doa4::acc::SetBaseFileResolver(MakeAccBaseFileResolver(game_root, installed));
        REXLOG_INFO("[doa4][ACC] reserved 8 dynamic (tpr, cat) slots in chrone.afs starting at file {}",
                    acc_first_file);
      }
    }
    if (!fail_step.empty()) {
      if (acc_dyn) {
        REXLOG_WARN("[doa4][ACC] dynamic overlay setup failed ({}: {}); accessory runtime disabled", fail_step, fail_why);
        doa4::acc::ClearRuntime();
      }
      if (listed) {
        REXLOG_WARN("[doa4][LIBRARY] not installed: {}: {}; this start runs without the costume library{}", fail_step,
                    fail_why, grew ? " (the moved ptinfo blocks stay, unused)" : "");
        suits_status_.Fail("the costume library is not installed this start (" + fail_step + ": " + fail_why + ")");
      }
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
      std::vector<doa4::costumes::SplitRecord> split_records = layout.SplitRecords(extras);
      if (!prop_parts.empty()) {
        const size_t attached = doa4::doa2u_props::AttachNunchuckParts(layout.list, extras, split_records, prop_parts);
        if (attached > 0) {
          REXLOG_INFO("[doa4][DOA2U] attached nunchuck prop sidecar to {} DOA2U/DOA3 outfit(s)", attached);
        }
      }
      split_refused = doa4::costumes::WriteSplitsAndCheck(guest_, split_records);
    }
    if (library_installed && rows.offline_suit_rows && !prop_sidecars.empty()) {
      doa4::doa2u::SetPropSidecars(prop_sidecars);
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
    doa4::doa2u::SetXboxLogoGlowPausedQuery(&doa4::freecam::runtime::ShouldFreezeTimers);
    const doa4::doa2u::InstallResult doa2u_result = doa4::doa2u::InstallAtStartUp(UserData() / "logs", packages.files);
    for (const auto& [name, reason] : doa2u_result.refused) REXLOG_WARN("[doa4][DOA2U] refused {}: {}", name, reason);
    REXLOG_INFO("[doa4][DOA2U] {}", lib::PackageCountLine(doa2u_result));
    for (const auto& [key, why] : lib::PackageRefusals(packages, doa2u_result)) split_refused.emplace(key, why);
    const auto slot_row = [&](size_t k) { return k < layout.list.size() && is_slot(layout.list[k].costume); };
    std::array<uint32_t, kCharCount> max_before{}, slots_per{}, library_listed{}, slots_in{}, library_in{};
    for (uint32_t c = 0; c < kCharCount; ++c) max_before[c] = guest_.Read(doa4::costumes::kMaxTable + c);
    for (size_t k = 0; k < extras.size(); ++k) ++(slot_row(k) ? slots_per : library_listed)[extras[k].character];
    std::array<uint8_t, kCharCount> force_models;
    force_models.fill(255);
    doa4::doa2u_select::ClearOutfits();  // DOA2U Task 7: filled below from this call's Apply only
    doa4::random_costume_slot::ClearLocalPolicies();
    doa4::costume_filter::ClearCatalog();
    rpo_applied_items_.clear();
    rpo_applied_takes_accessories_.clear();
    if (!extras.empty()) {
      const doa4::costumes::ApplyResult applied = doa4::costumes::ApplyExcept(
          guest_, alloc, extras, split_refused, doa4::costumes::kMaxCostumesLimit, /*bounded_records=*/true,
          layout.YieldingKeys());
      for (const std::string& e : applied.errors) REXLOG_ERROR("[doa4][LIBRARY] {}", e);
      // Every refused row by name: a colour slot with 0.3.8's own line, a library costume with its source and label.
      for (size_t k = 0; k < extras.size(); ++k) {
        const auto refused = applied.refused.find(doa4::costumes::KeyOf(extras[k]));  // by source/label or doax2_suits/c<char>/<design>
        if (refused == applied.refused.end()) continue;
        if (slot_row(k)) {
          REXLOG_ERROR("[doa4][COLOURS] {} refused: {}", extras[k].label, refused->second);
        } else {
          const lib::Costume& c = layout.list[k].costume;
          if (layout.list[k].outfit && layout.list[k].outfit->colour_rows) {
            REXLOG_ERROR("[doa4][LIBRARY] {} refused: {}", doa4::costumes::KeyOf(extras[k]), refused->second);
          } else {
            REXLOG_ERROR("[doa4][LIBRARY] {}/{} refused: {}", c.source, c.label, refused->second);
          }
        }
      }
      // Each Applied back to its row (cc::AppliedRows), so its line and counts follow its list entry.
      const std::vector<size_t> applied_rows = cc::AppliedRows(extras, applied.applied);
      // The select screen's outfit sizes (DOA2U Task 7, ruling Q7.1): the accepted format 2 outfits of U > 1 or R > 1,
      // keyed by their first model (doa4_doa2u_select.h). Compiled first by Task 7's build; no host test runs this line.
      for (const auto& [character, dims] : doa4::doa2u_select::DimsFromApply(applied.applied, applied_rows, layout.list))
        doa4::doa2u_select::SetOutfits(character, dims);
      if (!vanilla) {
        doa4::costume_filter::SetCatalog(doa4::costume_filter::BuildCatalogFromApply(
            max_before, applied.applied, applied_rows, layout.list));
        if (doa4::acc::RuntimeLoaded()) {
          doa4::acc_overlay::SetOverlayVisibilityCallback([this](bool) {
            PostToUI([this] { SetAccOverlay(doa4::acc_overlay::AnyPanelVisible()); });
          });
          doa4::rpo::gate::SetRoomEnterCallback([] {
            doa4::acc_select::ClearAllPlayers(doa4::acc_select::LivePlayers());
            doa4::acc_overlay::ClearAllPanels();
            doa4::acc::ClearAllSelections();
          });
        }
      }
      {
        std::map<int, std::vector<std::pair<int, doa4::random_costume_slot::PartsPolicy>>> policies_by_char;
        for (size_t j = 0; j < applied.applied.size() && j < applied_rows.size(); ++j) {
          const size_t k = applied_rows[j];
          if (k >= layout.list.size() || !layout.list[k].outfit) continue;
          const doa4::random_costume_slot::PartsPolicy policy =
              doa4::random_costume_slot::PolicyFromOutfit(*layout.list[k].outfit);
          policies_by_char[int(applied.applied[j].character)].push_back({int(applied.applied[j].model), policy});
        }
        for (auto& [character, policies] : policies_by_char) {
          doa4::random_costume_slot::SetLocalPolicies(character, std::move(policies));
        }
      }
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
      // The swimsuit status for the Extras tab: the import's suits that went in (grouped by (character, design)).
      std::vector<doa4::suits::LoadedSuit> kept;
      for (const doa4::suits::LoadedSuit& l : suits_status_.suits) {
        const std::string group_key = lib::Doax2GroupKey(l.suit.character, l.suit.design);
        bool in = false;
        for (const auto& a : applied.applied) {
          if (a.character == l.suit.character && a.label == l.suit.design && a.key == group_key) {
            in = true;
            break;
          }
        }
        if (in) {
          kept.push_back(l);
        } else if (std::find(hidden_duplicates.begin(), hidden_duplicates.end(), "doax2_suits/" + l.suit.design) !=
                       hidden_duplicates.end() ||
                   doa4::suits::picks::IsRetired(l.suit.character, l.suit.design, l.suit.colour)) {
          continue;  // the player's own choice, or a copy of another girl's suit (both logged above): nothing to report
        } else {
          const auto refused = applied.refused.find(group_key);
          suits_status_.skipped.push_back(
              l.suit.Key() + ": " +
              (refused != applied.refused.end() ? refused->second
                                                : std::string("not in the tables as a library costume")));
        }
      }
      suits_status_.suits = std::move(kept);
      if (rows.colour_rows) {  // Alpha's colour rows per model, as InstallSuitsAndColours, and what moves on the costumes
        const doa4::alpha_colours::RowMap alpha = doa4::alpha_colours::RowsByModel(applied.applied, &colours);
        doa4::alpha_colours::Install(alpha);
        std::string named;
        for (uint32_t model = 0; model < alpha.by_model.size(); ++model) {
          if (alpha.by_model[model]) named += (named.empty() ? "" : ", ") + alpha.names[model] + " = model " + std::to_string(model);
        }
        REXLOG_INFO("[doa4][COLOURS] Alpha-152's colour rows installed: {}", named.empty() ? std::string("none") : named);
        doa4::costume_moves::Install(applied.applied, colours);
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
      applied_records = applied.applied;  // Task 21
      rpo_applied_items_.clear();
      rpo_applied_takes_accessories_.clear();
      rpo_applied_items_.reserve(applied.applied.size());
      rpo_applied_takes_accessories_.reserve(applied.applied.size());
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
        item.category = doa4::costume_filter::ToRpoEntryCategory(doa4::costume_filter::CategoryForEntry(e));
        if (e.outfit) {
          item.underwear = uint8_t(e.outfit->underwear);
          item.rows = uint8_t(e.outfit->parts.size());
          item.default_row = doa4::random_costume_slot::PolicyFromOutfit(*e.outfit).default_row;
          item.identity = e.outfit->identity;
        } else {
          item.underwear = 1;
          item.rows = 1;
          item.default_row = 0;
          item.identity = e.costume.identity;
        }
        rpo_applied_items_.push_back(item);
        rpo_applied_takes_accessories_.push_back(doa4::costume_filter::TakesAccessoriesForEntry(e));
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
    // Always register the Costume Set Filter overlay callback in lobby processes (even vanilla / 0-import) so remote
    // peers' set filter badges render cleanly during DOA ONLINE shared select.
    doa4::costume_filter::SetOverlayVisibilityCallback([this](bool want) {
      PostToUI([this, want] { SetCostumeFilterOverlay(want); });
    });
    PublishRpoLocalCatalog();
    if (doa4::rp::Get().mode == doa4::rp::Mode::kOnline) {
      doa4::suits::InstallRpoRemoteDimsProvider(guest_);
      doa4::suits::InstallRpoCostumeFilterProvider(guest_);
    }
    // The final guard state: Apply's counts (else the image's), and every model whose body files are empty slots in the
    // archives as the game reads them (the installed overlays, the second table's rows).
    const std::string guard_note = doa4::suits::MarkEmptySlots(&guard, guest_, game_root, installed);
    if (!guard_note.empty()) REXLOG_WARN("[doa4][SUITS] load-request guard: {}", guard_note);
    doa4::suits::InstallGuards(guard);
    REXLOG_INFO("[doa4][SUITS] load-request guard: {} costume records point at empty slots",
                doa4::suits::InstalledEmptySlots());
    // Every lobby / DOA ONLINE process gets record 204 (blank button plate), digit cells & the 13-row select window
    // (ruling C100) even with zero custom costumes installed, so vanilla players render the RANDOM row cleanly.
    SetUpLabels(title, memory, game_root, /*select_window=*/true, /*random_slot=*/!doa4::np::Online());
    LogSafeFileAsServed(title);  // after the last overlay install of a lobby start (SetUpLabels' spr.afs)
    REXLOG_INFO("[doa4][SUITS] {}{}", suits_status_.Summary(),
                suits_status_.fingerprint.empty() ? std::string() : " (manifest " + suits_status_.fingerprint + ")");
    for (const std::string& s : suits_status_.skipped) REXLOG_WARN("[doa4][SUITS] skipped {}", s);
  }

  // Ruling C83's observing line: file 952 (file_rows::kSafeFile) read through the installed VFS on d:,
  // its TOC entry and its bytes, as the game would read them. Evidence only: nothing depends on it.
  void LogSafeFileAsServed(rex::kernel::TitleRuntime& title) {
    const char* verdict = "no";
    uint64_t bytes = 0;
    const std::optional<doa4::costumes::FileLoc> loc = doa4::costumes::FileLocation(guest_, doa4::file_rows::kSafeFile);
    if (loc) {
      rex::filesystem::OpenOptions opts;
      opts.disposition = rex::filesystem::Disposition::kOpen;
      opts.access = rex::filesystem::Access::kReadAccess;
      if (auto opened = title.GetFileSystem().Open(std::string("d:\\") + loc->archive, opts);
          opened && opened->file) {
        auto* file = opened->file.get();
        const auto read = [file](uint64_t at, std::span<uint8_t> out) {
          auto res = file->Read(out, at);
          return res && *res == out.size();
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
      }
    }
    REXLOG_INFO("[doa4][LIBRARY] file {} as served: 16 x 0x77 {} ({} bytes)", doa4::file_rows::kSafeFile, verdict, bytes);
  }

  void SetUpLabels(rex::kernel::TitleRuntime& title, rex::kernel::GuestAddressSpace* memory,
                   const std::filesystem::path& game_root, bool select_window, bool random_slot) {
    doa4::labels::LabelArt art = doa4::labels::BuildLabelArt(game_root, select_window, title_spr_);
    if (art.overlay) {
      const std::string parts = doa4::labels::OverlayParts(art);
      const std::string installed = doa4::afs::InstallOverlays(
          title.GetFileSystem(), {{doa4::labels::kSprArchive, art.overlay}},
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
    if (select_window) {
      if (art.digits_error.empty() && art.ink) {
        REXLOG_INFO("[doa4][SUITS] costume labels: digit cells composed into spr.afs entries 8 (spChrN.xpr) and 9 "
                    "(spChrW.xpr): the blank COS. button and the digits 0-9 (ink columns {})",
                    doa4::labels::DescribeInk(*art.ink));
      } else {
        REXLOG_WARN("[doa4][SUITS] costume labels: digit cells not composed ({}); records 204-253 show the blank cell",
                    art.digits_error);
      }
    }
    // Task 13 (ruling C112): draw the costume list as a 13-row window from here on, whatever happens to the
    // table below; the digit ink only when the digit cells composed and were installed (NotInstalled drops it).
    const doa4::labels::DigitInk* ink = select_window && art.digits_error.empty() && art.ink ? &*art.ink : nullptr;
    if (select_window) doa4::suits::InstallSelectWindow(ink, random_slot);
    const doa4::labels::Extended extended = doa4::labels::ExtendTableFor(
        guest_, [memory](uint32_t size) { return memory->SystemHeapAlloc(size); }, select_window, art);
    if (extended.table == 0) {
      REXLOG_WARN("[doa4][SUITS] costume labels: {}; costumes past COS. 10 keep the game's own sprites",
                  extended.note);
      if (select_window) {
        REXLOG_INFO("[doa4][SUITS] costume list: {}",
                    doa4::select_window::ModeText(doa4::suits::WindowMode(guest_.ReadBe32(doa4::labels::kSheetPointer))));
      }
      return;
    }
    doa4::suits::InstallLabelTable(extended.table, extended.records);
    if (select_window) {  // read back from the installed state and the pointer word, as the drawer reads them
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
                doa4::labels::DescribeInstalled(guest_, extended.original, select_window, ink),
                doa4::suits::InstalledLabelTable() == guest_.ReadBe32(doa4::labels::kSheetPointer)
                    ? "are steered to 197-203"
                    : "are NOT steered (the hooks have no table)");
  }

  // Real online Task 21 (R252): kCharCount bytes from costume_lists::kMax, as the image holds them (OnPostLoadXexImage
  // calls this under DOA4_RP=online only, before SetUpExtras), handed to the gate. Without guest memory nothing is
  // captured, and rpo_live's AtPostSetup then makes an offline start (R256). With the maxima the image's own select cells
  // (23 of 40 bytes), the stand-in record and the profile index table (unlock parity plan Task 2): without them there is
  // no maximum either, so a room never runs with half of the fixed set.
  void CaptureRetailCostumeMax(rex::kernel::TitleRuntime& title) {
    const rex::memory::GuestMembase membase = title.GetMembase();
    std::optional<doa4::rpo::gate::RetailMax> max;
    std::optional<doa4::rpo::gate::RetailSelect> select;
    std::optional<doa4::rpo::gate::RetailTagStages> tag_stages;
    if (membase.TranslateVirtual<uint8_t*>(0) != nullptr) {
      namespace gate = doa4::rpo::gate;
      const uint8_t* kmax = membase.TranslateVirtual<uint8_t*>(doa4::costume_lists::kMax);
      if (kmax) max = gate::CaptureRetailMax(std::span<const uint8_t>(kmax, doa4::costumes::kCharCount));
      for (size_t c = 0; c < doa4::rpo::catalog::kCharCount; ++c) {
        rpo_retail_models_[c].fill(255u);
        constexpr uint32_t kXexMin = 0x82000000u, kXexMax = 0x84000000u;
        const uint32_t* list_ptr_addr =
            membase.TranslateVirtual<uint32_t*>(doa4::costumes::kListTable + 4u * uint32_t(c));
        const uint32_t list_ptr = list_ptr_addr ? rex::memory::load_and_swap<uint32_t>(list_ptr_addr) : 0;
        const uint8_t* list_bytes = (list_ptr >= kXexMin && list_ptr < kXexMax)
                                        ? membase.TranslateVirtual<uint8_t*>(list_ptr)
                                        : nullptr;
        rpo_retail_first_model_[c] = list_bytes ? list_bytes[0] : 0;
        const uint32_t* var_ptr_addr =
            membase.TranslateVirtual<uint32_t*>(doa4::costumes::kVarTable + 4u * uint32_t(c));
        const uint32_t var_ptr = var_ptr_addr ? rex::memory::load_and_swap<uint32_t>(var_ptr_addr) : 0;
        const uint8_t* var_bytes = (var_ptr >= kXexMin && var_ptr < kXexMax)
                                       ? membase.TranslateVirtual<uint8_t*>(var_ptr)
                                       : nullptr;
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
      const uint8_t* cells = membase.TranslateVirtual<uint8_t*>(kSelectCells);
      const uint8_t* stand_in = membase.TranslateVirtual<uint8_t*>(doa4::tweaks::kSelectStandIn);
      const uint8_t* chars = membase.TranslateVirtual<uint8_t*>(doa4::unlocks::kProfileIndexToChar);
      if (cells && stand_in && chars) {
        select = gate::CaptureRetailSelect(std::span<const uint8_t>(cells, kImageCells * gate::kCellBytes),
                                           std::span<const uint8_t>(stand_in, gate::kCellBytes),
                                           std::span<const uint8_t>(chars, gate::kProfileChars));
      }
      constexpr uint32_t kTagDefaultCursor = 0x82C32AF7u;
      constexpr uint32_t kTagAllowed = 0x82C32AF9u;
      constexpr uint32_t kTagStride = 16u;
      const uint8_t* tag_cursor = membase.TranslateVirtual<uint8_t*>(kTagDefaultCursor);
      const uint8_t* tag_first = membase.TranslateVirtual<uint8_t*>(kTagAllowed);
      if (tag_cursor && tag_first) {
        std::array<uint8_t, gate::kTagStageCount> allowed{};
        for (size_t k = 0; k < gate::kTagStageCount; ++k) {
          allowed[k] = tag_first[k * kTagStride];
        }
        tag_stages = gate::CaptureRetailTagStages(*tag_cursor, allowed);
      }
    }
    if (!select) max.reset();
    doa4::rpo::gate::SetRetailSelect(select);
    doa4::rpo::gate::SetRetailTagStages(tag_stages);
    doa4::rpo::gate::SetRetailMax(max);
    if (max) {
      REXLOG_INFO("[doa4][RPO] retail max captured: {} characters", max->count);
    } else {
      REXLOG_WARN("[doa4][RPO] retail max could not be read (no guest memory): DOA ONLINE will start offline");
    }
  }

  // A wide ratio (doa4_ultrawide.h): the camera constant (READONLY_DATA) is written before any guest code runs, and the
  // presenter stretches the 16:9 picture over the whole display (present_letterbox off, in memory only: never saved). The
  // copies in doa4_ultrawide_copies.cpp follow the latched ratio by themselves.
  void SetUpUltrawide() {
    namespace uw = doa4::ultrawide;
    if (!uw::Active()) return;
    const uint32_t value = uw::Values().camera_aspect;
    if (protect_(uw::kCameraAspect, 4, true)) {
      guest_.write_be32(uw::kCameraAspect, value);
      if (!protect_(uw::kCameraAspect, 4, false)) {
        REXLOG_WARN("[doa4][ULTRAWIDE] {:#010x} could not be made read-only again", uw::kCameraAspect);
      }
    } else {
      // The 3D view would stay 16:9: run all of it at 16:9 (letterboxed, the 2D copies off) rather than stretch it.
      REXLOG_ERROR("[doa4][ULTRAWIDE] {:#010x} could not be made writable: running at 16:9", uw::kCameraAspect);
      uw::FallBackTo16x9();
      return;
    }
    // Set at kLock so SDK F4 "Save to config" never persists present_letterbox = false into dead_or_alive_4.toml.
    if (!rex::GetSettingsRegistry().SetText(rex::SettingLayer::kLock, "gpu.xenos.present_letterbox", "false")) {
      REXLOG_WARN("[doa4][ULTRAWIDE] could not switch present_letterbox off: the picture may be pillarboxed");
    }
    if (auto* native_drv = doa4::native_render::ActiveNativeDriver()) {
      const doa4::native_render::NativeAspect native_aspect =
          (uw::Running() == uw::Aspect::k32x9)
              ? doa4::native_render::NativeAspect::k32x9
              : doa4::native_render::NativeAspect::k21x9;
      native_drv->SetRenderAspect(native_aspect);
    }
    REXLOG_INFO("[doa4][ULTRAWIDE] running at {} (camera {:#010x}, 2D scale {:#010x})", uw::AspectText(uw::Running()), value,
                uw::Values().scale);
  }

  void SetUpExtras(rex::kernel::TitleRuntime& title) {
    doa4::vanilla::Latch(doa4::vanilla::LatchValue(kind_, rex::cvar::Query<bool>("doa4_vanilla_only")));
    doa4::duplicate_costumes::Latch(
        doa4::duplicate_costumes::LatchValue(kind_, rex::cvar::Query<bool>("doa4_hide_duplicate_costumes")));
    {  // The aspect ratio (doa4_ultrawide.h): latched once, here, before any guest code; a match process runs 16:9.
      namespace uw = doa4::ultrawide;
      const bool lobby = kind_ == doa4::colour_costumes::ProcessKind::kLobby;
      uw::Latch(uw::LatchValue(lobby, uw::AspectFromText(rex::cvar::Query<std::string>("doa4_aspect_ratio"))), lobby);
    }
    auto* memory = &static_cast<rex::kernel::GuestAddressSpace&>(title.GetGuestHeap());
    const rex::memory::GuestMembase membase = title.GetMembase();
    if (!memory || membase.TranslateVirtual<uint8_t*>(0) == nullptr) {
      REXLOG_WARN("[doa4][EXTRAS] no guest memory; Extras tab disabled");
      return;
    }
    guest_.read = [membase](uint32_t address) {
      return *membase.TranslateVirtual<uint8_t*>(address);
    };
    guest_.write = [membase](uint32_t address, uint8_t value) {
      DOA4_RB_ANNOUNCE(membase.TranslateVirtual<uint8_t*>(address), 1);
      *membase.TranslateVirtual<uint8_t*>(address) = value;
    };
    guest_.write_be32 = [membase](uint32_t address, uint32_t value) {
#if defined(_WIN32)
      DOA4_RB_ANNOUNCE(membase.TranslateVirtual<uint32_t*>(address), 4);
      *membase.TranslateVirtual<uint32_t*>(address) = _byteswap_ulong(value);
#else
      DOA4_RB_ANNOUNCE(membase.TranslateVirtual<uint32_t*>(address), 4);
      *membase.TranslateVirtual<uint32_t*>(address) = std::byteswap(value);
#endif
    };
    protect_ = [memory](uint32_t address, uint32_t size, bool writable) {
      rex::kernel::BaseHeap* heap = memory->LookupHeap(address);
      const uint32_t access =
          writable ? (rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite)
                   : rex::kernel::kMemoryProtectRead;
      return heap && heap->Protect(address, size, access);
    };
    patcher_.CaptureOriginals(guest_, [memory](uint32_t size) { return memory->SystemHeapAlloc(size); });
    {  // The move-record lookup guard's empty record (doa4_move_guard.h, issue #9).
      const uint32_t block = memory->SystemHeapAlloc(doa4::move_guard::kEmptyBlockSize);
      if (block) doa4::move_guard::FillEmptyRecord(block, [this](uint32_t a, uint8_t v) { guest_.Write(a, v); });
      doa4::move_guard::Install(block);
    }
    {  // Offline Easy Mode: lobby processes only (never match/replay sessions).
      if (kind_ == doa4::colour_costumes::ProcessKind::kLobby) {
        const uint32_t buf = memory->SystemHeapAlloc(doa4::easy_mode::kGuestBufferSize);
        if (!buf) {
          REXLOG_ERROR("[doa4][EASY] SystemHeapAlloc({}) failed; offline Easy mode skipped",
                       doa4::easy_mode::kGuestBufferSize);
        } else {
          const std::string err = doa4::easy_mode::Install(guest_, buf);
          if (err.empty()) {
            REXLOG_INFO("[doa4][EASY] offline Easy mode installed (AI table at {:#010x})", buf);
          } else {
            memory->SystemHeapFree(buf);
            REXLOG_ERROR("[doa4][EASY] offline Easy mode install failed: {}", err);
          }
        }
      }
    }
    {  // Base-kit restoration of Jann Lee's CPU-only taunt (move 0x131) as Taunt 3 on 88 F+P+K / 8a.
      const uint32_t buf = memory->SystemHeapAlloc(doa4::jannlee_taunt::kGuestBufferSize);
      if (!buf) {
        REXLOG_ERROR("[doa4][JANNLEE] SystemHeapAlloc({}) failed; Taunt 3 restoration skipped",
                     doa4::jannlee_taunt::kGuestBufferSize);
      } else {
        const std::string err =
            doa4::jannlee_taunt::GlobalPatcher().InstallCommandList(guest_, buf, protect_);
        if (err.empty()) {
          REXLOG_INFO("[doa4][JANNLEE] Taunt 3 (move 0x131 on 88 F+P+K / 8a) installed at {:#010x}",
                      buf);
        } else {
          REXLOG_ERROR("[doa4][JANNLEE] Taunt 3 command list patch failed: {}", err);
        }
      }
    }
    {  // Alpha-152's teleport light block (doa4_teleport_light.h, plan D2 / ruling TC19).
      namespace tl = doa4::teleport_light;
      rex::kernel::BaseHeap* heap = memory->LookupHeapByType(true, 4096);
      uint32_t address = 0;
      const bool ok = heap && heap->AllocRange(0xE0000000u, 0xFFCFFFFFu, tl::kBlockBytes, 4096,
                                               rex::kernel::kMemoryAllocationReserve |
                                                   rex::kernel::kMemoryAllocationCommit,
                                               rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite,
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
    SetUpUltrawide();
    if (rex::cvar::Query<bool>("doa4_show_hitboxes")) {
      PostToUI([this] { SetHitboxOverlay(true); });
    }
    doa4::frame_data::runtime::SetTintEnabled(rex::cvar::Query<bool>("doa4_frame_data_tint"));
    if (const auto fd_mode = doa4::frame_data::ParseDisplayMode(rex::cvar::Query<std::string>("doa4_frame_data"));
        fd_mode != doa4::frame_data::DisplayMode::kOff) {
      PostToUI([this, fd_mode] { SetFrameDataMode(fd_mode); });
    }
    // Capture the 3 original Alpha-152 camera/offset DATA slices before any tweak patches run so
    // dynamic per-room Alpha-152 can toggle cleanly between Alpha-152 and original retail bytes
    // regardless of the offline doa4_alpha152 setting.
    constexpr uint32_t kAlphaChar = 0x10u;
    constexpr uint32_t kAlphaOffsetAddr = 0x82C338F0u + 8u * kAlphaChar;
    constexpr uint32_t kAlphaHoverCamAddr = 0x82C339B8u + 4u * kAlphaChar;
    constexpr uint32_t kAlphaConfirmCamAddr = 0x82C33A50u + 4u * kAlphaChar;
    std::array<uint8_t, 8> orig_alpha_offset{};
    std::array<uint8_t, 4> orig_alpha_hover_cam{};
    std::array<uint8_t, 4> orig_alpha_confirm_cam{};
    std::memcpy(orig_alpha_offset.data(), membase.TranslateVirtual<uint8_t*>(kAlphaOffsetAddr), orig_alpha_offset.size());
    std::memcpy(orig_alpha_hover_cam.data(), membase.TranslateVirtual<uint8_t*>(kAlphaHoverCamAddr), orig_alpha_hover_cam.size());
    std::memcpy(orig_alpha_confirm_cam.data(), membase.TranslateVirtual<uint8_t*>(kAlphaConfirmCamAddr), orig_alpha_confirm_cam.size());

    const auto& tweaks = doa4::tweaks::AllTweaks();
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
    patcher_.EndLoad();
    const bool running_alpha152 = patcher_.IsOn(guest_, doa4::tweaks::kAlpha152);
    doa4::alpha_select::Enable(running_alpha152);
    running_alpha152_.store(running_alpha152 ? 1 : 0, std::memory_order_release);
    doa4::suits::InstallSelectSwitchWriter(
        [read = guest_.read, write = guest_.write, protect = protect_](uint8_t value) {
          static std::mutex mutex;
          static bool off = false, warned_open = false;
          constexpr uint32_t kSwitch = doa4::suits::kSelectSwitch;
          std::lock_guard<std::mutex> lock(mutex);
          if (off) return false;
          if (read(kSwitch) == value) return true;
          if (!protect(kSwitch, 1, true)) {
            off = true;
            REXLOG_WARN("[doa4][RPO] select switch {:#010x} could not be made writable; it stays {} thread={}", kSwitch,
                        read(kSwitch), rex::platform::GetCallerSystemThreadID());
            return false;
          }
          write(kSwitch, value);
          if (!protect(kSwitch, 1, false) && !warned_open) {
            warned_open = true;
            REXLOG_WARN("[doa4][RPO] select switch {:#010x} = {}, but it could not be made read-only again thread={}",
                        kSwitch, value, rex::platform::GetCallerSystemThreadID());
          }
          return true;
        },
        running_alpha152);
    doa4::rpo::gate::SetRoomAlphaCallback(
        [membase, running_alpha152, orig_alpha_offset, orig_alpha_hover_cam, orig_alpha_confirm_cam](bool in_room,
                                                                                                     bool alpha152) {
          constexpr std::array<uint8_t, 8> kAlphaOffsetBytes = {0xFF, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
          constexpr std::array<uint8_t, 4> kAlphaHoverCamBytes = {0x00, 0x00, 0x00, 0xF8};
          constexpr std::array<uint8_t, 4> kAlphaConfirmCamBytes = {0x00, 0x00, 0x01, 0x0F};
          const bool want = in_room ? alpha152 : running_alpha152;
          doa4::alpha_select::Enable(want);
          const auto write_slice = [&membase](uint32_t addr, const uint8_t* bytes, size_t size) {
            uint8_t* dst = membase.TranslateVirtual<uint8_t*>(addr);
            if (!dst) return;
            DOA4_RB_ANNOUNCE(dst, size);
            std::memcpy(dst, bytes, size);
          };
          write_slice(kAlphaOffsetAddr, want ? kAlphaOffsetBytes.data() : orig_alpha_offset.data(),
                      orig_alpha_offset.size());
          write_slice(kAlphaHoverCamAddr, want ? kAlphaHoverCamBytes.data() : orig_alpha_hover_cam.data(),
                      orig_alpha_hover_cam.size());
          write_slice(kAlphaConfirmCamAddr, want ? kAlphaConfirmCamBytes.data() : orig_alpha_confirm_cam.data(),
                      orig_alpha_confirm_cam.size());
          doa4::suits::WriteSelectSwitch(want ? 1u : 0u);
        });
    doa4::rpo::live::SetCrossplayModeCallback([](bool active) {
      doa4::fpu_mode::SetExact(active);
      REXLOG_INFO("[doa4][RPO] crossplay FPU mode -> {} (backend={})", doa4::fpu_mode::CurrentModeName(),
                  doa4::fpu_mode::ExactBackendName());
    });
    StartExtrasTestWatcher();
  }

  // <user_data_root>/<XUID>/544307D1/00000001/ups.dat (ReXGlue's fixed offline profile XUID).
  std::filesystem::path SaveFolder() const {
    return doa4::SaveDir(UserData(), 0xB13EBABEBABEBABEULL);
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
#if defined(DOA4_ROLLBACK)
            // T15g fix 2 G2: the extras test thread's guest write (ApplyUnlock), marked after it as the menu's unlock;
            // a false return wrote nothing.
            doa4::rb::NoteWindowChanged();
#endif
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

  // DOA4 opens cache:\chrone.afs, cmn.afs, mot.afs, etc. and treats failure
  // as fatal (KeBugCheck(14)). v0.13's standard mounts already link d: to
  // \Device\Harddisk0\Partition1 (the game data folder), so link cache: there too.
  void MountCacheDevice(rex::kernel::TitleRuntime& title) {
    if (auto linked = title.GetFileSystem().Link("cache:", "\\Device\\Harddisk0\\Partition1"); !linked) {
      REXLOG_WARN("[doa4][CACHE] link cache: failed: {}", linked.error().message);
    } else {
      REXLOG_INFO("[doa4][CACHE] symlinked cache: -> \\Device\\Harddisk0\\Partition1 (game data)");
    }
  }

  static std::string ReadGuestString(const rex::memory::GuestMembase& membase, uint32_t addr, size_t max_len = 128) {
    if (addr == 0) return "<null>";
    const uint8_t* ptr = membase.TranslateVirtual<uint8_t*>(addr);
    if (!ptr) return "<no-base>";
    std::string out;
    out.reserve(max_len);
    for (size_t i = 0; i < max_len; ++i) {
      uint8_t c = ptr[i];
      if (c == 0) break;
      if (c < 0x20 || c > 0x7e) {
        out.push_back('?');
      } else {
        out.push_back(static_cast<char>(c));
      }
    }
    return out;
  }

  void DumpGuestStrings(rex::kernel::TitleRuntime& title) {
    const rex::memory::GuestMembase membase = title.GetMembase();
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
                  ReadGuestString(membase, e.addr, 200));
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
        auto* rt = doa4::sdk::Runtime();
        if (!rt || !rt->IsLoaded()) { nap(); continue; }
        std::vector<rex::kernel::ThreadPin> threads;
        try { threads = rt->GetThreadRegistry().All(); }
        catch (...) { nap(); continue; }

        uint32_t main_lr = 0;
        size_t guest_total = 0, guest_running = 0;
        for (auto& t : threads) {
          if (!t || !t->IsGuestThread()) continue;
          ++guest_total;
          if (t->IsRunning()) ++guest_running;
          if (t->IsMainThread()) {
            auto* ts = t->GetThreadState();
            auto* pctx = ts ? ts->GetContext() : nullptr;
            if (pctx) main_lr = (uint32_t)pctx->lr;
          }
        }

        // Full dump only on first round or when running count drops sharply.
        bool collapse = round > 0 && prev_running >= 2 && guest_running * 2 < prev_running;
        if (round == 0 || collapse) {
          REXLOG_INFO("[doa4][SNAP] full dump (round {}{}) guest={} running={}",
                      round, collapse ? ", running collapsed" : "", guest_total, guest_running);
          for (auto& t : threads) {
            if (!t || !t->IsGuestThread()) continue;
            auto* ts = t->GetThreadState();
            auto* pctx = ts ? ts->GetContext() : nullptr;
            uint32_t lr = pctx ? (uint32_t)pctx->lr : 0u;
            uint32_t r1 = pctx ? (uint32_t)pctx->r1.u64 : 0u;
            REXLOG_INFO("[doa4][SNAP]  tid={:2} {}{} lr={} r1={:#x}",
                        t->GetThreadID(), t->IsMainThread() ? "M" : " ",
                        t->IsRunning() ? "R" : "-", symbolize(lr), r1);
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

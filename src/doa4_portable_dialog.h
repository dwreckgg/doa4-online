// Pre-launch portable-folder merge dialog (ImGui, shown before LaunchTitle()):
// offers to move existing saves/settings/costumes and/or Xbox 360 game files
// into the portable folder next to the executable. Full-quality Photos stay in
// the OS Pictures/DOA4 folder.

#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "doa4_portable.h"
#include "doa4_sdk.h"

namespace doa4 {

struct PortableResult {
  bool user_moved = false;
  bool game_moved = false;
  bool kept_current = false;
  bool quit_requested = false;
  std::vector<std::string> cleanup_warnings;
};

struct PortableHost {
  std::filesystem::path exe_dir;
  portable::MergePlan plan;
  std::function<void(std::function<void()>)> defer;
  std::function<void(std::function<void()>)> post;
  // Saves where the moved saves (else: the game files) are now; "" or why it could not. Called on the moving thread, for
  // each item before its old folder is removed (portable::MoveOptions::commit).
  std::function<std::string(bool user_data)> save_moved;
  std::function<void(bool user_moved, bool game_moved)> on_committed;
  std::function<void(const PortableResult&)> finish;
  std::function<void(const std::string&)> log;
};

class PortableDialog : public doa4::ui::ImGuiDialog {
 public:
  PortableDialog(rex::ui::IUISystem* ui, PortableHost host);
  ~PortableDialog() override;

  bool WantsExclusiveInput() const override { return true; }

 protected:
  void OnDraw(ImGuiIO& io) override;

 private:
  enum class Stage { kChoose, kMoving, kNotice };

  struct NoticeLine {
    bool is_error = false;
    std::string text;
  };

  std::function<void(std::function<void()>)> GuardedDefer();
  void FinishOnce(PortableResult result);
  void StartMove();
  void OnMoveFinished(PortableResult result, std::string partial_error);
  void DrawChoose();
  void DrawMoving();
  void DrawNotice();

  PortableHost host_;
  // Guards posts and deferred callbacks: ~PortableDialog resets alive_ on the
  // UI thread while the worker may be posting, so the worker only ever copies
  // alive_weak_, which is written once here and never again.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  const std::weak_ptr<bool> alive_weak_ = alive_;

  Stage stage_ = Stage::kChoose;
  std::vector<bool> selected_;
  std::string error_;
  bool finish_sent_ = false;

  PortableResult pending_result_;
  std::vector<NoticeLine> notice_lines_;

  std::atomic<bool> cancel_{false};
  std::atomic<bool> committed_user_{false};
  std::atomic<bool> committed_game_{false};
  bool committed_persisted_user_ = false;
  bool committed_persisted_game_ = false;
  mutable std::mutex progress_mutex_;
  std::string current_label_;
  portable::MoveProgress progress_;
  std::thread worker_;
};

}  // namespace doa4

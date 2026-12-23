// Pre-launch portable-folder merge dialog. See doa4_portable_dialog.h.

#include "doa4_portable_dialog.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

#include "doa4_gamefiles.h"
#include "doa4_setup_flow.h"
#include "doa4_utf8.h"

namespace doa4 {

namespace {

constexpr ImVec4 kRedColor(1.0f, 0.45f, 0.4f, 1.0f);
constexpr ImVec4 kAmberColor(1.0f, 0.8f, 0.4f, 1.0f);

void Wrapped(const ImVec4* color, const std::string& text) {
  ImGui::PushTextWrapPos(0.0f);
  if (color) {
    ImGui::TextColored(*color, "%s", text.c_str());
  } else {
    ImGui::TextUnformatted(text.c_str());
  }
  ImGui::PopTextWrapPos();
}

std::string FileCountText(size_t files) {
  return std::to_string(files) + (files == 1 ? " file" : " files");
}

}  // namespace

PortableDialog::PortableDialog(rex::ui::IUISystem* ui, PortableHost host)
    : doa4::ui::ImGuiDialog(ui),
      host_(std::move(host)),
      selected_(host_.plan.items.size(), true) {
  if (host_.log) {
    host_.log("portable: dialog opened (" + std::to_string(host_.plan.items.size()) +
              " item(s), target " + Utf8(host_.exe_dir) + ")");
  }
}

PortableDialog::~PortableDialog() {
  const bool moving = stage_ == Stage::kMoving && !finish_sent_;
  cancel_.store(true, std::memory_order_release);
  if (alive_) {
    *alive_ = false;
    alive_.reset();
  }
  if (worker_.joinable()) {
    worker_.join();
  }
  if (host_.on_committed) {
    const bool u = committed_user_.load(std::memory_order_acquire);
    const bool g = committed_game_.load(std::memory_order_acquire);
    if ((u && !committed_persisted_user_) || (g && !committed_persisted_game_)) {
      host_.on_committed(u, g);
      committed_persisted_user_ = u;
      committed_persisted_game_ = g;
    }
  }
  if (moving && host_.log) {
    host_.log("portable: closed while moving: cancelled");
  }
}

std::function<void(std::function<void()>)> PortableDialog::GuardedDefer() {
  return [this, alive = alive_weak_](std::function<void()> fn) {
    if (!host_.defer) return;
    host_.defer([alive, fn = std::move(fn)] {
      if (auto a = alive.lock(); a && *a) fn();
    });
  };
}

void PortableDialog::FinishOnce(PortableResult result) {
  if (finish_sent_) return;
  finish_sent_ = true;
  if (!host_.finish) return;
  auto finish = host_.finish;
  if (host_.defer) {
    GuardedDefer()([finish = std::move(finish), result = std::move(result)] {
      finish(result);
    });
  } else {
    finish(result);
  }
}

void PortableDialog::StartMove() {
  if (finish_sent_) return;

  std::vector<portable::MergeItem> items;
  items.reserve(host_.plan.items.size());
  for (size_t i = 0; i < host_.plan.items.size(); ++i) {
    if (i < selected_.size() && selected_[i]) {
      items.push_back(host_.plan.items[i]);
    }
  }
  if (items.empty()) return;

  // Always move user data before game files so if a subsequent game move fails
  // or is cancelled, user_moved is tracked and handled explicitly via kNotice.
  std::stable_sort(items.begin(), items.end(),
                   [](const portable::MergeItem& a, const portable::MergeItem& b) {
                     auto rank = [](const portable::MergeItem& item) {
                       if (item.is_user_data) return 0;
                       if (item.is_game_files) return 1;
                       return 2;
                     };
                     return rank(a) < rank(b);
                   });

  if (worker_.joinable()) {
    worker_.join();
  }

  error_.clear();
  cancel_.store(false, std::memory_order_release);
  committed_user_.store(false, std::memory_order_release);
  committed_game_.store(false, std::memory_order_release);
  committed_persisted_user_ = false;
  committed_persisted_game_ = false;
  {
    std::lock_guard<std::mutex> lock(progress_mutex_);
    current_label_ = items.front().label;
    progress_ = portable::MoveProgress{};
  }
  stage_ = Stage::kMoving;

  const std::weak_ptr<bool> alive = alive_weak_;
  worker_ = std::thread([this, alive, items = std::move(items)]() mutable {
    PortableResult result;
    std::string partial_error;

    auto progress_cb = [this](const portable::MoveProgress& p) {
      std::lock_guard<std::mutex> lock(progress_mutex_);
      progress_ = p;
    };

    for (const auto& item : items) {
      {
        std::lock_guard<std::mutex> lock(progress_mutex_);
        current_label_ = item.label;
        progress_ = portable::MoveProgress{};
      }

      if (host_.log) {
        host_.log("portable: moving " + item.label + " (" + Utf8(item.source) + " -> " +
                  Utf8(item.target) + ")");
      }

      portable::MoveOptions opts;
      if (item.is_game_files) {
        opts.verify_xex_sha1 = gamefiles::kSupportedXexSha1;
      }

      opts.commit = [this, user_data = item.is_user_data] {
        return host_.save_moved ? host_.save_moved(user_data) : std::string();
      };

      const portable::MoveResult r =
          portable::MoveItem(host_.exe_dir, item, opts, cancel_, progress_cb);

      if (r.outcome == portable::MoveOutcome::kDone) {
        if (item.is_user_data) {
          result.user_moved = true;
          committed_user_.store(true, std::memory_order_release);
        }
        if (item.is_game_files) {
          result.game_moved = true;
          committed_game_.store(true, std::memory_order_release);
        }
        if (!r.cleanup_warning.empty()) {
          result.cleanup_warnings.push_back(r.cleanup_warning);
          if (host_.log) {
            host_.log("portable: moved " + item.label + " (warning: " + r.cleanup_warning + ")");
          }
        } else if (host_.log) {
          host_.log("portable: moved " + item.label);
        }
      } else if (r.outcome == portable::MoveOutcome::kCancelled) {
        if (host_.log) {
          host_.log("portable: cancelled while moving " + item.label);
        }
        if (!result.user_moved && !result.game_moved) {
          partial_error = "Move cancelled. Your existing folders were left unchanged.";
        } else {
          partial_error =
              "Moving " + item.label + " was cancelled. Its existing folder was left unchanged.";
        }
        break;
      } else {
        const std::string detail = r.error.empty() ? "Move failed." : r.error;
        if (host_.log) {
          host_.log("portable: failed moving " + item.label + ": " + detail);
        }
        partial_error = "Could not move " + item.label + ": " + detail;
        break;
      }
    }

    if (host_.post) {
      host_.post([this, alive, result = std::move(result),
                  partial_error = std::move(partial_error)]() mutable {
        if (auto a = alive.lock(); a && *a) {
          OnMoveFinished(std::move(result), std::move(partial_error));
        }
      });
    }
  });
}

void PortableDialog::OnMoveFinished(PortableResult result, std::string partial_error) {
  const bool any_moved = result.user_moved || result.game_moved;
  if (!any_moved) {
    error_ = partial_error.empty() ? "Move did not complete." : std::move(partial_error);
    stage_ = Stage::kChoose;
    return;
  }

  if (host_.on_committed) {
    host_.on_committed(result.user_moved, result.game_moved);
    committed_persisted_user_ = result.user_moved;
    committed_persisted_game_ = result.game_moved;
  }

  if (!result.cleanup_warnings.empty() || !partial_error.empty()) {
    pending_result_ = std::move(result);
    notice_lines_.clear();
    if (!partial_error.empty()) {
      notice_lines_.push_back(NoticeLine{true, std::move(partial_error)});
    }
    for (const auto& warning : pending_result_.cleanup_warnings) {
      notice_lines_.push_back(NoticeLine{false, warning});
    }
    stage_ = Stage::kNotice;
    return;
  }

  FinishOnce(std::move(result));
}

void PortableDialog::DrawChoose() {
  Wrapped(nullptr,
          "DOA4 Online now keeps saves, settings, costumes, and game files together in one "
          "portable folder:");
  Wrapped(nullptr, Utf8(host_.exe_dir));
  Wrapped(nullptr,
          "Full-quality Photos stay in your system Pictures folder (Pictures/DOA4).");
  ImGui::Separator();

  uint64_t cross_volume_bytes = 0;
  bool overflow = false;
  bool any_cross_volume = false;
  size_t checked_count = 0;

  for (size_t i = 0; i < host_.plan.items.size(); ++i) {
    const auto& item = host_.plan.items[i];
    ImGui::PushID(static_cast<int>(i));

    bool checked = i < selected_.size() ? selected_[i] : false;
    ImGui::BeginDisabled(finish_sent_);
    if (ImGui::Checkbox(item.label.c_str(), &checked)) {
      if (i < selected_.size()) selected_[i] = checked;
    }
    ImGui::EndDisabled();

    ImGui::Indent();
    Wrapped(nullptr, "From: " + Utf8(item.source));
    Wrapped(nullptr, "Into: " + Utf8(item.target));
    const std::string detail =
        setup::FormatGB(item.bytes) + " (" + FileCountText(item.files) + ") - " +
        (item.same_volume ? "same drive (instant move)"
                          : "different drive (copies, verifies, then removes old folder)");
    Wrapped(nullptr, detail);
    ImGui::Unindent();
    ImGui::Spacing();

    ImGui::PopID();

    if (checked) {
      ++checked_count;
      if (!item.same_volume) {
        any_cross_volume = true;
        if (item.bytes > (std::numeric_limits<uint64_t>::max)() - cross_volume_bytes) {
          overflow = true;
          cross_volume_bytes = (std::numeric_limits<uint64_t>::max)();
        } else {
          cross_volume_bytes += item.bytes;
        }
      }
    }
  }

  uint64_t extra_needed = 0;
  if (overflow) {
    extra_needed = (std::numeric_limits<uint64_t>::max)();
  } else if (cross_volume_bytes > 0) {
    if (cross_volume_bytes > (std::numeric_limits<uint64_t>::max)() - portable::kSpaceSlack) {
      overflow = true;
      extra_needed = (std::numeric_limits<uint64_t>::max)();
    } else {
      extra_needed = cross_volume_bytes + portable::kSpaceSlack;
    }
  }

  const bool enough_space =
      !overflow &&
      (extra_needed == 0 ||
       (host_.plan.free_bytes.has_value() && *host_.plan.free_bytes >= extra_needed));

  if (extra_needed > 0) {
    std::string space = "Extra space needed during move: " + setup::FormatGB(extra_needed);
    if (host_.plan.free_bytes) {
      space += " (" + setup::FormatGB(*host_.plan.free_bytes) + " free)";
    }
    Wrapped(nullptr, space);
    if (!enough_space) {
      if (!host_.plan.free_bytes) {
        Wrapped(&kRedColor,
                "Could not check free disk space on the portable folder's drive.");
      } else {
        Wrapped(&kRedColor,
                "Not enough free space on the portable folder's drive. Free up space or "
                "uncheck an item to continue.");
      }
    }
  } else if (checked_count > 0) {
    Wrapped(nullptr, any_cross_volume ? "No extra disk space needed."
                                      : "No extra disk space needed (same drive).");
  }

  if (!error_.empty()) {
    ImGui::Spacing();
    Wrapped(&kRedColor, error_);
  }

  ImGui::Separator();

  ImGui::BeginDisabled(checked_count == 0 || !enough_space || finish_sent_);
  if (ImGui::Button("Move into this folder")) {
    StartMove();
  }
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::BeginDisabled(finish_sent_);
  if (ImGui::Button("Keep current folders")) {
    if (host_.log) host_.log("portable: keep current folders");
    PortableResult result;
    result.kept_current = true;
    FinishOnce(std::move(result));
  }
  ImGui::SameLine();
  if (ImGui::Button("Quit")) {
    if (host_.log) host_.log("portable: quit requested");
    PortableResult result;
    result.quit_requested = true;
    FinishOnce(std::move(result));
  }
  ImGui::EndDisabled();
}

void PortableDialog::DrawMoving() {
  if (finish_sent_) {
    Wrapped(nullptr, "Finishing...");
    return;
  }

  std::string label;
  portable::MoveProgress p;
  {
    std::lock_guard<std::mutex> lock(progress_mutex_);
    label = current_label_;
    p = progress_;
  }

  Wrapped(nullptr, label.empty() ? "Moving..." : ("Moving " + label + "..."));

  const float raw_fraction =
      p.bytes_total > 0 ? float(double(p.bytes_done) / double(p.bytes_total)) : 0.0f;
  const float fraction = std::clamp(raw_fraction, 0.0f, 1.0f);
  const std::string overlay =
      p.bytes_total > 0
          ? (setup::FormatGB(p.bytes_done) + " / " + setup::FormatGB(p.bytes_total))
          : std::string("Moving...");
  ImGui::ProgressBar(fraction, ImVec2(-1.0f, 0.0f), overlay.c_str());

  if (!p.current_file.empty()) {
    Wrapped(nullptr, p.current_file);
  }

  ImGui::Spacing();
  const bool cancelling = cancel_.load(std::memory_order_acquire);
  ImGui::BeginDisabled(cancelling || finish_sent_);
  if (ImGui::Button(cancelling ? "Cancelling..." : "Cancel")) {
    cancel_.store(true, std::memory_order_release);
    if (host_.log) host_.log("portable: cancel requested");
  }
  ImGui::EndDisabled();
}

void PortableDialog::DrawNotice() {
  if (pending_result_.user_moved && pending_result_.game_moved) {
    Wrapped(nullptr,
            "Saves, costumes & settings and Xbox 360 game files were moved into this portable "
            "folder.");
  } else if (pending_result_.user_moved) {
    Wrapped(nullptr,
            "Saves, costumes & settings were moved into this portable folder.");
  } else if (pending_result_.game_moved) {
    Wrapped(nullptr, "Xbox 360 game files were moved into this portable folder.");
  }

  ImGui::Separator();
  for (const auto& line : notice_lines_) {
    Wrapped(line.is_error ? &kRedColor : &kAmberColor, line.text);
  }

  if (pending_result_.user_moved) {
    ImGui::Spacing();
    Wrapped(nullptr, "DOA4 Online must restart now to use the moved saves folder.");
  }

  ImGui::Spacing();
  ImGui::BeginDisabled(finish_sent_);
  const char* button_label = pending_result_.user_moved ? "Restart now" : "Continue";
  if (ImGui::Button(button_label)) {
    if (host_.log) {
      host_.log(pending_result_.user_moved ? "portable: notice acknowledged (restart)"
                                           : "portable: notice acknowledged (continue)");
    }
    FinishOnce(pending_result_);
  }
  ImGui::EndDisabled();
}

void PortableDialog::OnDraw(ImGuiIO& io) {
  const float width = std::min(io.DisplaySize.x - 32.0f, 760.0f);
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                          ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_AlwaysAutoResize;

  if (ImGui::Begin("Dead or Alive 4 - portable folder##doa4_portable", nullptr, flags)) {
    switch (stage_) {
      case Stage::kChoose:
        DrawChoose();
        break;
      case Stage::kMoving:
        DrawMoving();
        break;
      case Stage::kNotice:
        DrawNotice();
        break;
    }
  }
  ImGui::End();
}

}  // namespace doa4

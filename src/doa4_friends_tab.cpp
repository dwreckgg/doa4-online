// The Friends tab. See doa4_friends_tab.h.

#include "doa4_friends_tab.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_display.h"
#include "doa4_sdk.h"

namespace doa4 {

namespace {

constexpr ImVec4 kNoteColor(1.0f, 0.85f, 0.4f, 1.0f);
constexpr ImVec4 kErrorColor(1.0f, 0.45f, 0.4f, 1.0f);
constexpr ImVec4 kDoneColor(0.45f, 0.9f, 0.5f, 1.0f);

constexpr const char* kNotAvailable = "Friends is not available in this build.";
constexpr const char* kConnectingText = "Connecting to Friends service...";
constexpr const char* kNoFriendsYet = "No friends yet: search for a gamertag in Add.";
constexpr const char* kNoFriendsOnline = "No friends online.";
constexpr const char* kNoFriendsOffline = "No friends offline.";
constexpr const char* kNoIncomingRequests = "No incoming friend requests.";
constexpr const char* kNoOutgoingRequests = "No outgoing friend requests.";
constexpr const char* kAppearOfflineLabel = "Appear offline";
constexpr const char* kAppearOfflineDesc = "Friends see you offline and get no notice when you come online.";
constexpr const char* kLobbyOpenLabel = "Open (any friend can join open slots)";
constexpr const char* kLobbyClosedLabel = "Closed (invite only)";
constexpr const char* kLobbyPolicyNote =
    "Private lobby slots always require an invite. Anyone in a lobby can invite their friends.";
constexpr const char* kNoticesLabel = "Show friend notifications";
constexpr const char* kOnlineNoticesLabel = "Notify when a friend comes online";
constexpr float kSearchFieldWidth = 220.0f;

void PushRemoveConfirmColours() {
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.08f, 0.08f, 1.00f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.15f, 0.15f, 1.00f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.55f, 0.05f, 0.05f, 1.00f));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 1.00f, 1.00f, 1.00f));
}

void DisabledReasonTooltip(const std::string& reason) {
  if (!reason.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", reason.c_str());
  }
}

std::string TrimWhitespace(std::string_view sv) {
  size_t b = 0;
  while (b < sv.size() && (sv[b] == ' ' || sv[b] == '\t' || sv[b] == '\r' || sv[b] == '\n')) ++b;
  size_t e = sv.size();
  while (e > b && (sv[e - 1] == ' ' || sv[e - 1] == '\t' || sv[e - 1] == '\r' || sv[e - 1] == '\n')) --e;
  return std::string(sv.substr(b, e - b));
}

void DrawRemoveButton(const FriendsHost& host, uint32_t number, bool confirming,
                      std::optional<uint32_t>* confirm_remove) {
  ImGui::BeginDisabled(!host.remove);
  if (confirming) {
    PushRemoveConfirmColours();
    if (ImGui::Button("Sure? Remove###remove") && host.remove) {
      host.remove(number);
      confirm_remove->reset();
    }
    ImGui::PopStyleColor(4);
  } else {
    if (ImGui::Button("Remove###remove")) {
      *confirm_remove = number;
    }
  }
  ImGui::EndDisabled();
}

void DrawRelationActionButton(const FriendsHost& host, uint32_t number, const std::string& name, uint8_t relation) {
  namespace wire = rpo::wire;
  if (relation == wire::kFriendRelationNone) {
    const bool enabled = static_cast<bool>(host.request_by_number) || static_cast<bool>(host.request_by_name);
    ImGui::BeginDisabled(!enabled);
    if (ImGui::Button("Add Friend")) {
      if (host.request_by_number) {
        host.request_by_number(number);
      } else if (host.request_by_name) {
        host.request_by_name(name);
      }
    }
    ImGui::EndDisabled();
  } else if (relation == wire::kFriendRelationIncoming) {
    ImGui::BeginDisabled(!host.accept);
    if (ImGui::Button("Accept") && host.accept) {
      host.accept(number);
    }
    ImGui::EndDisabled();
  } else if (relation == wire::kFriendRelationOutgoing) {
    ImGui::BeginDisabled(true);
    ImGui::Button("Request sent");
    ImGui::EndDisabled();
  } else if (relation == wire::kFriendRelationFriend) {
    ImGui::BeginDisabled(true);
    ImGui::Button("Friend");
    ImGui::EndDisabled();
  }
}

}  // namespace

void FriendsTab::ResetTransient() { confirm_remove_.reset(); }

void FriendsTab::Draw(const FriendsHost& host, const friends_view::In& in, const friends_view::View& view,
                      const std::function<bool(std::string_view, std::string_view, bool)>& save_then_set) {
  if (!host.state || !view.available) {
    confirm_remove_.reset();
    const char* msg = !view.unavailable_text.empty() ? view.unavailable_text.c_str() : kNotAvailable;
    ImGui::TextWrapped("%s", msg);
    return;
  }

  if (!view.synced) {
    ImGui::TextDisabled("%s", kConnectingText);
  }

  if (!view.notice_text.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, view.notice_is_error ? kErrorColor : kDoneColor);
    ImGui::TextWrapped("%s", view.notice_text.c_str());
    ImGui::PopStyleColor();
  }

  if (!view.invites.empty()) {
    ImGui::SeparatorText("Invitations");
    ImGui::PushID("invites");
    for (size_t i = 0; i < view.invites.size(); ++i) {
      const friends_view::InviteRow& inv = view.invites[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::PushStyleColor(ImGuiCol_Text, kNoteColor);
      ImGui::TextWrapped("%s", inv.summary_text.c_str());
      ImGui::PopStyleColor();
      const bool join_disabled = !inv.join_enabled || !host.join_room;
      ImGui::BeginDisabled(join_disabled);
      if (ImGui::Button("Join") && host.join_room) {
        host.join_room(inv.sid, inv.inviter_xuid);
      }
      ImGui::EndDisabled();
      if (!inv.join_enabled) DisabledReasonTooltip(inv.join_disabled_reason);
      ImGui::SameLine();
      ImGui::BeginDisabled(!host.dismiss_invite);
      if (ImGui::Button("Dismiss") && host.dismiss_invite) {
        host.dismiss_invite(inv.sid);
      }
      ImGui::EndDisabled();
      if (!inv.join_enabled && !inv.join_disabled_reason.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", inv.join_disabled_reason.c_str());
      }
      ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::Spacing();
  }

  if (ImGui::BeginTabBar("##friends_subtabs")) {
    const size_t online_count = view.online.size();
    const size_t total_count = view.online.size() + view.offline.size();
    char friends_label[64];
    std::snprintf(friends_label, sizeof friends_label, "Friends (%zu/%zu)###f_friends", online_count, total_count);

    if (ImGui::BeginTabItem(friends_label)) {
      if (view.show_invite_all) {
        ImGui::BeginDisabled(!view.invite_all_enabled || !host.invite_all);
        if (ImGui::Button("Invite all online") && host.invite_all) {
          host.invite_all();
        }
        ImGui::EndDisabled();
        if (!view.invite_all_note.empty()) {
          ImGui::SameLine();
          ImGui::TextDisabled("%s", view.invite_all_note.c_str());
        }
      }

      if (!view.room_add_rows.empty()) {
        if (ImGui::CollapsingHeader("In your current lobby###f_room_members", ImGuiTreeNodeFlags_DefaultOpen)) {
          if (ImGui::BeginTable("##friends_room_members", 2,
                                ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed);
            for (const friends_view::RoomMemberInfo& m : view.room_add_rows) {
              ImGui::TableNextRow();
              ImGui::PushID(static_cast<int>(m.number));
              ImGui::TableSetColumnIndex(0);
              ImGui::AlignTextToFramePadding();
              ImGui::TextUnformatted(m.name.c_str());
              ImGui::TableSetColumnIndex(1);
              DrawRelationActionButton(host, m.number, m.name, m.relation);
              ImGui::PopID();
            }
            ImGui::EndTable();
          }
        }
      }

      if (view.online.empty() && view.offline.empty()) {
        ImGui::TextDisabled("%s", kNoFriendsYet);
      } else {
        char online_hdr[48];
        std::snprintf(online_hdr, sizeof online_hdr, "Online (%zu)###f_online", view.online.size());
        if (ImGui::CollapsingHeader(online_hdr, ImGuiTreeNodeFlags_DefaultOpen)) {
          if (view.online.empty()) {
            ImGui::TextDisabled("%s", kNoFriendsOnline);
          } else if (ImGui::BeginTable("##friends_online", 3,
                                       ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.2f);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableHeadersRow();
            for (const friends_view::FriendRow& row : view.online) {
              ImGui::TableNextRow();
              ImGui::PushID(static_cast<int>(row.number));
              ImGui::TableSetColumnIndex(0);
              ImGui::AlignTextToFramePadding();
              ImGui::TextUnformatted(row.name.c_str());
              ImGui::TableSetColumnIndex(1);
              ImGui::AlignTextToFramePadding();
              ImGui::TextWrapped("%s", row.status_text.c_str());
              ImGui::TableSetColumnIndex(2);
              bool need_same_line = false;
              if (row.show_join) {
                ImGui::BeginDisabled(!row.join_enabled || !host.join_room);
                if (ImGui::Button("Join") && host.join_room) {
                  host.join_room(row.room_sid, row.xuid);
                }
                ImGui::EndDisabled();
                if (!row.join_enabled) DisabledReasonTooltip(row.join_disabled_reason);
                need_same_line = true;
              }
              if (row.show_invite) {
                if (need_same_line) ImGui::SameLine();
                ImGui::BeginDisabled(!row.invite_enabled || !host.invite);
                if (ImGui::Button("Invite") && host.invite) {
                  host.invite(row.number, row.name);
                }
                ImGui::EndDisabled();
                if (!row.invite_enabled) DisabledReasonTooltip(row.invite_disabled_reason);
                need_same_line = true;
              }
              if (need_same_line) ImGui::SameLine();
              DrawRemoveButton(host, row.number, row.confirming_remove, &confirm_remove_);
              ImGui::PopID();
            }
            ImGui::EndTable();
          }
        }

        char offline_hdr[48];
        std::snprintf(offline_hdr, sizeof offline_hdr, "Offline (%zu)###f_offline", view.offline.size());
        const ImGuiTreeNodeFlags offline_flags =
            view.online.empty() ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
        if (ImGui::CollapsingHeader(offline_hdr, offline_flags)) {
          if (view.offline.empty()) {
            ImGui::TextDisabled("%s", kNoFriendsOffline);
          } else if (ImGui::BeginTable("##friends_offline", 3,
                                       ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.2f);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableHeadersRow();
            for (const friends_view::FriendRow& row : view.offline) {
              ImGui::TableNextRow();
              ImGui::PushID(static_cast<int>(row.number));
              ImGui::TableSetColumnIndex(0);
              ImGui::AlignTextToFramePadding();
              ImGui::TextUnformatted(row.name.c_str());
              ImGui::TableSetColumnIndex(1);
              ImGui::AlignTextToFramePadding();
              ImGui::TextDisabled("Offline");
              ImGui::TableSetColumnIndex(2);
              DrawRemoveButton(host, row.number, row.confirming_remove, &confirm_remove_);
              ImGui::PopID();
            }
            ImGui::EndTable();
          }
        }
      }
      ImGui::EndTabItem();
    } else {
      confirm_remove_.reset();
    }

    char requests_label[64];
    if (view.incoming.empty()) {
      std::snprintf(requests_label, sizeof requests_label, "Requests###f_requests");
    } else {
      std::snprintf(requests_label, sizeof requests_label, "Requests (%zu)###f_requests", view.incoming.size());
    }
    if (ImGui::BeginTabItem(requests_label)) {
      if (!view.incoming.empty()) {
        ImGui::BeginDisabled(!host.accept_all);
        if (ImGui::Button("Accept all") && host.accept_all) {
          host.accept_all();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!host.decline_all);
        if (ImGui::Button("Decline all") && host.decline_all) {
          host.decline_all();
        }
        ImGui::EndDisabled();

        if (ImGui::BeginTable("##friends_incoming", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
          ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
          ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed);
          for (const rpo::wire::FriendReqEntry& req : view.incoming) {
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(req.number));
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(req.name.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::BeginDisabled(!host.accept);
            if (ImGui::Button("Accept") && host.accept) {
              host.accept(req.number);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!host.decline);
            if (ImGui::Button("Decline") && host.decline) {
              host.decline(req.number);
            }
            ImGui::EndDisabled();
            ImGui::PopID();
          }
          ImGui::EndTable();
        }
      } else {
        ImGui::TextDisabled("%s", kNoIncomingRequests);
      }

      ImGui::SeparatorText("Requests you sent");
      if (!view.outgoing.empty()) {
        if (ImGui::BeginTable("##friends_outgoing", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
          ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
          ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed);
          for (const rpo::wire::FriendReqEntry& req : view.outgoing) {
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(req.number));
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(req.name.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::BeginDisabled(!host.cancel);
            if (ImGui::Button("Cancel") && host.cancel) {
              host.cancel(req.number);
            }
            ImGui::EndDisabled();
            ImGui::PopID();
          }
          ImGui::EndTable();
        }
      } else {
        ImGui::TextDisabled("%s", kNoOutgoingRequests);
      }
      ImGui::EndTabItem();
    }

    if (ImGui::BeginTabItem("Add###f_add")) {
      ImGui::SetNextItemWidth(display::MenuPx(kSearchFieldWidth, ImGui::GetFontSize()));
      const bool submitted =
          ImGui::InputText("##friend_search", search_, sizeof search_, ImGuiInputTextFlags_EnterReturnsTrue);
      const std::string query = TrimWhitespace(search_);
      const bool can_search = !query.empty() && !view.search_busy && static_cast<bool>(host.search);
      ImGui::SameLine();
      ImGui::BeginDisabled(!can_search);
      const bool clicked = ImGui::Button("Search");
      ImGui::EndDisabled();
      if ((submitted || clicked) && can_search) {
        host.search(query);
      }

      if (view.search_busy) {
        ImGui::TextDisabled("Searching...");
      } else if (!view.search_results.empty()) {
        if (ImGui::BeginTable("##friends_search_results", 2,
                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
          ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
          ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed);
          for (const rpo::wire::FriendSearchHit& hit : view.search_results) {
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(hit.number));
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(hit.name.c_str());
            ImGui::TableSetColumnIndex(1);
            DrawRelationActionButton(host, hit.number, hit.name, hit.relation);
            ImGui::PopID();
          }
          ImGui::EndTable();
        }
      } else if (!in.snap.last_search_query.empty()) {
        ImGui::TextDisabled("No player found starting with \"%s\".", in.snap.last_search_query.c_str());
      }
      ImGui::EndTabItem();
    }

    if (ImGui::BeginTabItem("Options###f_options")) {
      bool appear_offline = view.appear_offline;
      ImGui::BeginDisabled(!host.set_privacy);
      if (ImGui::Checkbox(kAppearOfflineLabel, &appear_offline) && host.set_privacy) {
        host.set_privacy(appear_offline, view.invite_only_rooms);
      }
      ImGui::EndDisabled();
      ImGui::TextDisabled("%s", kAppearOfflineDesc);

      ImGui::SeparatorText("Who can join my lobbies");
      ImGui::BeginDisabled(!host.set_privacy);
      if (ImGui::RadioButton(kLobbyOpenLabel, !view.invite_only_rooms) && view.invite_only_rooms && host.set_privacy) {
        host.set_privacy(view.appear_offline, false);
      }
      if (ImGui::RadioButton(kLobbyClosedLabel, view.invite_only_rooms) && !view.invite_only_rooms &&
          host.set_privacy) {
        host.set_privacy(view.appear_offline, true);
      }
      ImGui::EndDisabled();
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      ImGui::TextWrapped("%s", kLobbyPolicyNote);
      ImGui::PopStyleColor();

      ImGui::SeparatorText("Notifications");
      bool notices_on = rex::cvar::Query<bool>("doa4_friends_notices");
      bool online_notices_on = rex::cvar::Query<bool>("doa4_friends_online_notices");
      if (ImGui::Checkbox(kNoticesLabel, &notices_on)) {
        if (save_then_set && save_then_set("doa4_friends_notices", notices_on ? "true" : "false", false)) {
          if (host.notice_prefs_changed) {
            host.notice_prefs_changed(notices_on, online_notices_on);
          }
        } else {
          notices_on = !notices_on;
        }
      }
      ImGui::BeginDisabled(!notices_on);
      if (ImGui::Checkbox(kOnlineNoticesLabel, &online_notices_on)) {
        if (save_then_set &&
            save_then_set("doa4_friends_online_notices", online_notices_on ? "true" : "false", false)) {
          if (host.notice_prefs_changed) {
            host.notice_prefs_changed(notices_on, online_notices_on);
          }
        }
      }
      ImGui::EndDisabled();
      ImGui::EndTabItem();
    }

    ImGui::EndTabBar();
  }
}

float FriendsTab::WidestRow(const friends_view::View& view) {
  const ImGuiStyle& st = ImGui::GetStyle();
  const float frame = ImGui::GetFrameHeight();
  const auto text = [](const std::string& t) { return ImGui::CalcTextSize(t.c_str(), nullptr, true).x; };
  const auto toggle = [&](const std::string& t) { return display::ToggleWidth(frame, st.ItemInnerSpacing.x, text(t)); };
  const auto button = [&](const std::string& t) { return text(t) + st.FramePadding.x * 2; };
  const auto row = [&](const std::vector<float>& items) { return display::RowWidth(items, st.ItemSpacing.x); };

  std::vector<float> w = {
      text(kConnectingText),
      text(kNoFriendsYet),
      row({button("Friends (100/100)"), button("Requests (50)"), button("Add"), button("Options")}),
      row({button("Invite all online"), text("No online friends to invite.")}),
      row({text("PlayerName12345"), text("DOA Online Lobby (8/8, No public slots free)"), button("Join"),
           button("Invite"), button("Sure? Remove")}) +
          st.CellPadding.x * 6,
      row({button("Accept all"), button("Decline all")}),
      row({display::MenuPx(kSearchFieldWidth, ImGui::GetFontSize()), button("Search")}),
      text("No player found starting with \"PlayerName12345\"."),
      toggle(kAppearOfflineLabel),
      text(kAppearOfflineDesc),
      toggle(kLobbyOpenLabel),
      toggle(kLobbyClosedLabel),
      toggle(kNoticesLabel),
      toggle(kOnlineNoticesLabel),
  };
  if (!view.invite_all_note.empty()) {
    w.push_back(row({button("Invite all online"), text(view.invite_all_note)}));
  }
  return *std::max_element(w.begin(), w.end());
}

}  // namespace doa4

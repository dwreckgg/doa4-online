// Pure Friends tab view model implementation (src/doa4_friends_view.h).
#include "doa4_friends_view.h"

#include <algorithm>
#include <string_view>

namespace doa4::friends_view {
namespace {

constexpr uint64_t kPlayerXuidBase = 0x0009000000000000ull;
constexpr const char* kUnavailableText = "Friends requires DOA ONLINE. Sign in and restart if offline.";
constexpr const char* kBaseTabLabel = "Friends###friends_tab";

struct SlotCounts {
  int filled = 0;
  int cap = 0;
  int open_pub = 0;
  int open_priv = 0;
};

SlotCounts ComputeSlots(uint8_t pub_slots, uint8_t priv_slots, uint8_t filled_pub, uint8_t filled_priv,
                        uint8_t effective_cap) {
  SlotCounts s;
  s.filled = int(filled_pub) + int(filled_priv);
  s.cap = effective_cap != 0 ? int(effective_cap) : (int(pub_slots) + int(priv_slots));
  const int remaining = std::max(0, s.cap - s.filled);
  s.open_pub = std::min(std::max(0, int(pub_slots) - int(filled_pub)), remaining);
  s.open_priv = std::min(std::max(0, int(priv_slots) - int(filled_priv)), remaining);
  return s;
}

// No public slot is open, a private one is: the public ones are taken, or the lobby was made without any.
const char* PrivateOnlyText(const rpo::wire::FriendEntry& f) {
  return f.pub_slots > 0 ? "No public slots free" : "Private slots only";
}

int CaseInsensitiveCmp(std::string_view a, std::string_view b) {
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) {
    const auto ca = static_cast<unsigned char>(a[i]);
    const auto cb = static_cast<unsigned char>(b[i]);
    const unsigned char la = (ca >= 'A' && ca <= 'Z') ? static_cast<unsigned char>(ca + ('a' - 'A')) : ca;
    const unsigned char lb = (cb >= 'A' && cb <= 'Z') ? static_cast<unsigned char>(cb + ('a' - 'A')) : cb;
    if (la != lb) return la < lb ? -1 : 1;
  }
  if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
  return 0;
}

bool NameNumberLess(std::string_view a_name, uint32_t a_num, std::string_view b_name, uint32_t b_num) {
  const int cmp = CaseInsensitiveCmp(a_name, b_name);
  if (cmp != 0) return cmp < 0;
  if (a_num != b_num) return a_num < b_num;
  return a_name < b_name;
}

}  // namespace

uint64_t SidToU64(const rpo::wire::Sid& sid) {
  // Big-endian, matching rpo::live::SidBytes / SidValue in src/retail/rpo_live.cpp.
  uint64_t v = 0;
  for (uint8_t b : sid) v = (v << 8) | uint64_t(b);
  return v;
}

std::string FormatActivity(const rpo::wire::FriendEntry& f) {
  namespace wire = rpo::wire;
  using rpo::friends::Activity;

  if ((f.flags & wire::kFriendFlagOnline) == 0) return "Offline";

  if ((f.flags & wire::kFriendFlagInRoom) != 0) {
    const SlotCounts sc = ComputeSlots(f.pub_slots, f.priv_slots, f.filled_pub, f.filled_priv, f.effective_cap);
    std::string out = (f.flags & wire::kFriendFlagInMatch) != 0 ? "In Online Match" : "DOA Online Lobby";
    out += " (" + std::to_string(sc.filled) + "/" + std::to_string(sc.cap) + ", ";
    if (sc.open_pub > 0) {
      out += std::to_string(sc.open_pub) + " open)";
    } else if (sc.open_priv > 0) {
      out += std::string(PrivateOnlyText(f)) + ")";
    } else {
      out += "Full)";
    }
    if ((f.flags & wire::kFriendFlagSameBuild) == 0) {
      out += " (different version)";
    }
    return out;
  }

  switch (static_cast<Activity>(f.activity)) {
    case Activity::kMenus:
      return "In Menus";
    case Activity::kStory:
      return "Story Mode";
    case Activity::kTimeAttack:
      return "Time Attack";
    case Activity::kSurvival:
      return "Survival";
    case Activity::kVersus:
      return "Versus";
    case Activity::kTeamBattle:
      return "Team Battle";
    case Activity::kSparring:
      return "Sparring";
    case Activity::kWatch:
      return "Watch Mode";
    case Activity::kOnlineMenus:
      return "DOA Online Menus";
    case Activity::kOnlineLobby:
      return "DOA Online Lobby";
    case Activity::kOnlineMatch:
      return "In Online Match";
    case Activity::kPrivate1v1:
      return "Private 1v1 Match";
  }
  return "Online";
}

View Describe(const In& in) {
  namespace wire = rpo::wire;

  View v;
  if (!in.rpo_online) {
    v.available = false;
    v.unavailable_text = kUnavailableText;
    v.badge_count = 0;
    v.tab_label = kBaseTabLabel;
    return v;
  }

  v.available = true;
  v.synced = in.snap.synced;
  v.search_busy = in.snap.search_busy;
  v.join_busy = in.snap.join_busy;
  v.appear_offline = in.snap.appear_offline;
  v.invite_only_rooms = in.snap.invite_only_rooms;
  v.notice_text = in.snap.notice_text;
  v.notice_is_error = in.snap.notice_is_error;

  v.badge_count = int(in.snap.invites.size() + in.snap.incoming.size());
  v.tab_label =
      v.badge_count > 0 ? ("Friends (" + std::to_string(v.badge_count) + ")###friends_tab") : kBaseTabLabel;

  // Pending invites banner.
  v.invites.reserve(in.snap.invites.size());
  for (const wire::FriendInviteEntry& inv : in.snap.invites) {
    InviteRow row;
    row.sid = SidToU64(inv.sid);
    row.inviter_number = inv.inviter_number;
    row.inviter_xuid = kPlayerXuidBase + uint64_t(inv.inviter_number);
    row.inviter_name = inv.inviter_name;

    const SlotCounts sc =
        ComputeSlots(inv.pub_slots, inv.priv_slots, inv.filled_pub, inv.filled_priv, inv.effective_cap);
    std::string summary =
        inv.inviter_name + " invited you to their lobby (" + std::to_string(sc.filled) + "/" + std::to_string(sc.cap) +
        ", ";
    if (sc.filled >= sc.cap) {
      summary += "Full)";
    } else if (sc.open_priv > 0) {
      summary += std::to_string(sc.open_priv) + (sc.open_priv == 1 ? " private slot)" : " private slots)");
    } else if (sc.open_pub > 0) {
      summary += std::to_string(sc.open_pub) + " open)";
    } else {
      summary += "Full)";
    }
    row.summary_text = std::move(summary);

    if (in.snap.join_busy) {
      row.join_enabled = false;
      row.join_disabled_reason = "Joining...";
    } else if (in.in_p2p_session) {
      row.join_enabled = false;
      row.join_disabled_reason = "In 1v1 session";
    } else if (in.in_rpo_match) {
      row.join_enabled = false;
      row.join_disabled_reason = "In online match";
    } else if (in.in_rpo_room && in.current_sid != 0 && row.sid == in.current_sid) {
      row.join_enabled = false;
      row.join_disabled_reason = "Already in lobby";
    } else if (sc.filled >= sc.cap) {
      row.join_enabled = false;
      row.join_disabled_reason = "Full";
    } else {
      row.join_enabled = true;
    }

    v.invites.push_back(std::move(row));
  }

  // Online & offline friends.
  for (const wire::FriendEntry& f : in.snap.friends) {
    const bool is_online = (f.flags & wire::kFriendFlagOnline) != 0;
    const bool confirming = in.confirm_remove_number.has_value() && *in.confirm_remove_number == f.number;

    FriendRow row;
    row.number = f.number;
    row.xuid = f.xuid;
    row.name = f.name;
    row.confirming_remove = confirming;

    if (!is_online) {
      row.status_text = "Offline";
      v.offline.push_back(std::move(row));
      continue;
    }

    row.status_text = FormatActivity(f);
    const bool in_room = (f.flags & wire::kFriendFlagInRoom) != 0;
    row.room_sid = SidToU64(f.sid);
    const bool in_same_room = in.in_rpo_room && in.current_sid != 0 && in_room && row.room_sid == in.current_sid;

    row.show_join = in_room && !in_same_room;
    if (row.show_join) {
      const SlotCounts sc = ComputeSlots(f.pub_slots, f.priv_slots, f.filled_pub, f.filled_priv, f.effective_cap);
      const bool same_build = (f.flags & wire::kFriendFlagSameBuild) != 0;
      const bool has_invite = (f.flags & wire::kFriendFlagHasInvite) != 0;
      const bool invite_only = (f.flags & wire::kFriendFlagInviteOnly) != 0;

      if (in.snap.join_busy) {
        row.join_enabled = false;
        row.join_disabled_reason = "Joining...";
      } else if (in.in_p2p_session) {
        row.join_enabled = false;
        row.join_disabled_reason = "In 1v1 session";
      } else if (in.in_rpo_match) {
        row.join_enabled = false;
        row.join_disabled_reason = "In online match";
      } else if (!same_build) {
        row.join_enabled = false;
        row.join_disabled_reason = "Different version";
      } else if (sc.filled >= sc.cap) {
        row.join_enabled = false;
        row.join_disabled_reason = "Full";
      } else if (has_invite) {
        row.join_enabled = true;
      } else if (invite_only) {
        row.join_enabled = false;
        row.join_disabled_reason = "Invite-only";
      } else if (sc.open_pub == 0) {
        row.join_enabled = false;
        row.join_disabled_reason = PrivateOnlyText(f);
      } else {
        row.join_enabled = true;
      }
    }

    row.show_invite = in.in_rpo_room && !in_same_room;
    if (row.show_invite) {
      row.invite_enabled = in.current_room_has_open_slot;
      if (!row.invite_enabled) {
        row.invite_disabled_reason = "Lobby full";
      }
    }

    v.online.push_back(std::move(row));
  }

  std::sort(v.online.begin(), v.online.end(),
            [](const FriendRow& a, const FriendRow& b) { return NameNumberLess(a.name, a.number, b.name, b.number); });
  std::sort(v.offline.begin(), v.offline.end(),
            [](const FriendRow& a, const FriendRow& b) { return NameNumberLess(a.name, a.number, b.name, b.number); });

  // Invite All Online.
  v.show_invite_all = in.in_rpo_room;
  if (v.show_invite_all) {
    size_t invitable_count = 0;
    for (const FriendRow& row : v.online) {
      if (row.show_invite) ++invitable_count;
    }
    v.invite_all_enabled = in.current_room_has_open_slot && invitable_count > 0;
    if (!v.invite_all_enabled) {
      v.invite_all_note = !in.current_room_has_open_slot ? "Your lobby is full." : "No online friends to invite.";
    }
  }

  // Current-room non-friends, incoming/outgoing requests (case-insensitive alphabetical), search results (server order).
  v.room_add_rows = in.current_room_non_friends;
  std::sort(v.room_add_rows.begin(), v.room_add_rows.end(), [](const RoomMemberInfo& a, const RoomMemberInfo& b) {
    return NameNumberLess(a.name, a.number, b.name, b.number);
  });

  v.incoming = in.snap.incoming;
  std::sort(v.incoming.begin(), v.incoming.end(), [](const wire::FriendReqEntry& a, const wire::FriendReqEntry& b) {
    return NameNumberLess(a.name, a.number, b.name, b.number);
  });

  v.outgoing = in.snap.outgoing;
  std::sort(v.outgoing.begin(), v.outgoing.end(), [](const wire::FriendReqEntry& a, const wire::FriendReqEntry& b) {
    return NameNumberLess(a.name, a.number, b.name, b.number);
  });

  v.search_results = in.snap.search_results;
  return v;
}

}  // namespace doa4::friends_view

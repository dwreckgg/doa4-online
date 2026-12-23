// Pure host-testable client friends state store, DOA4 Rich Presence activity mapper,
// FIFO toast queue, and 84-byte big-endian XINVITE_INFO builder (rpo_friends.h).
#include "rpo_friends.h"

#include <algorithm>

#include "rp_session.h"
#include "rpo_addr.h"

namespace doa4::rpo::friends {
namespace {

void PutBe32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

void PutBe64(uint8_t* p, uint64_t v) {
  PutBe32(p, uint32_t(v >> 32));
  PutBe32(p + 4, uint32_t(v));
}

void UpsertReq(std::vector<wire::FriendReqEntry>& list, uint32_t number, const std::string& name) {
  if (number == 0) return;
  for (auto& r : list) {
    if (r.number == number) {
      if (!name.empty()) r.name = name;
      return;
    }
  }
  if (list.size() < wire::kMaxFriendReqs) {
    list.push_back(wire::FriendReqEntry{number, name});
  }
}

void RemoveReq(std::vector<wire::FriendReqEntry>& list, uint32_t number) {
  if (number == 0) return;
  list.erase(std::remove_if(list.begin(), list.end(),
                            [number](const wire::FriendReqEntry& r) { return r.number == number; }),
             list.end());
}

void UpsertInvite(std::vector<StoredInvite>& invites, const wire::FriendInviteEntry& entry, uint64_t now_ms) {
  if (entry.expires_s == 0) return;
  const uint64_t expires_at_ms = now_ms + uint64_t(entry.expires_s) * 1000ull;
  for (auto& existing : invites) {
    if (existing.entry.sid == entry.sid && existing.entry.inviter_number == entry.inviter_number) {
      existing.entry = entry;
      existing.expires_at_ms = expires_at_ms;
      return;
    }
  }
  while (invites.size() >= wire::kMaxFriendInvites) {
    invites.erase(invites.begin());
  }
  invites.push_back(StoredInvite{entry, expires_at_ms});
}

}  // namespace

// ---- 1. Activity Enum & Mapper ----
Activity ActivityFromContext(uint32_t presence_ctx, uint32_t mode_ctx,
                             bool in_rpo_room, bool in_rpo_match, bool in_p2p_session) {
  if (in_p2p_session) return Activity::kPrivate1v1;
  if (in_rpo_room) {
    if (in_rpo_match || presence_ctx == 8u || presence_ctx == 9u || presence_ctx == 10u) {
      return Activity::kOnlineMatch;
    }
    return Activity::kOnlineLobby;
  }
  switch (presence_ctx) {
    case 7u:
      return Activity::kOnlineLobby;
    case 8u:
    case 9u:
    case 10u:
      return Activity::kOnlineMatch;
    case 3u:
      return Activity::kTimeAttack;
    case 4u:
    case 5u:
      return Activity::kSurvival;
    case 2u:
      return mode_ctx == 1u ? Activity::kStory : Activity::kTimeAttack;
    case 1u:
    case 11u:
      return mode_ctx == 7u ? Activity::kSparring : Activity::kVersus;
    case 0u:
      switch (mode_ctx) {
        case 1u:
          return Activity::kStory;
        case 2u:
          return Activity::kTimeAttack;
        case 3u:
          return Activity::kVersus;
        case 5u:
          return Activity::kTeamBattle;
        case 6u:
          return Activity::kSurvival;
        case 7u:
          return Activity::kSparring;
        case 8u:
        case 9u:
          return Activity::kWatch;
        case 10u:
          return Activity::kOnlineMenus;
        default:
          return Activity::kMenus;
      }
    default:
      return Activity::kMenus;
  }
}

// ---- 2. 84-Byte Big-Endian XINVITE_INFO Serializer ----
std::array<uint8_t, kXInviteInfoSize> BuildXInviteInfo(
    uint64_t invitee_xuid, uint64_t inviter_xuid, uint64_t sid, uint32_t host_number) {
  std::array<uint8_t, kXInviteInfoSize> out{};
  PutBe64(out.data() + 0, invitee_xuid);
  PutBe64(out.data() + 8, inviter_xuid);
  PutBe32(out.data() + 16, kDoa4TitleId);
  const std::array<uint8_t, rp::session::kInfoSize> info =
      rp::session::InfoBytes(sid, int(host_number), rp::session::HostForm::kPlayer);
  std::copy(info.begin(), info.end(), out.begin() + 20);
  PutBe32(out.data() + 80, 1u);
  return out;
}

// ---- 3. Bounded FIFO Toast Queue ----
void ToastQueue::Advance(uint64_t now_ms) {
  if (entries_.empty()) return;
  if (!entries_.front().started) {
    entries_.front().started = true;
    entries_.front().shown_until_ms = now_ms + uint64_t(kToastDurationMs);
    return;
  }
  if (now_ms >= entries_.front().shown_until_ms) {
    entries_.pop_front();
    if (!entries_.empty()) {
      entries_.front().started = true;
      entries_.front().shown_until_ms = now_ms + uint64_t(kToastDurationMs);
    }
  }
}

void ToastQueue::Push(std::string text, uint64_t now_ms) {
  if (text.empty()) return;
  Advance(now_ms);
  while (entries_.size() >= kMaxQueuedToasts) {
    if (entries_.front().started && entries_.size() > 1) {
      entries_.erase(entries_.begin() + 1);
    } else {
      entries_.pop_front();
    }
  }
  const bool start_now = entries_.empty();
  Entry e;
  e.text = std::move(text);
  e.started = start_now;
  e.shown_until_ms = start_now ? (now_ms + uint64_t(kToastDurationMs)) : 0;
  entries_.push_back(std::move(e));
}

std::string ToastQueue::Current(uint64_t now_ms) {
  Advance(now_ms);
  return entries_.empty() ? std::string{} : entries_.front().text;
}

void ToastQueue::Clear() { entries_.clear(); }

size_t ToastQueue::Size(uint64_t now_ms) {
  Advance(now_ms);
  return entries_.size();
}

// ---- 4. Thread-Safe Friends Store ----
void Store::PruneInvitesLocked(uint64_t now_ms) {
  invites_.erase(std::remove_if(invites_.begin(), invites_.end(),
                                [now_ms](const StoredInvite& inv) { return inv.expires_at_ms <= now_ms; }),
                 invites_.end());
}

void Store::PruneNoticeLocked(uint64_t now_ms) {
  if (!notice_text_.empty() && notice_until_ms_ != 0 && now_ms >= notice_until_ms_) {
    notice_text_.clear();
    notice_is_error_ = false;
    notice_until_ms_ = 0;
  }
}

void Store::SetNoticeLocked(std::string text, bool is_error, uint64_t now_ms, uint32_t for_ms) {
  notice_text_ = std::move(text);
  notice_is_error_ = is_error;
  notice_until_ms_ = notice_text_.empty() ? 0 : (now_ms + uint64_t(for_ms));
}

void Store::UpsertFriendPlaceholderLocked(uint32_t number, const std::string& name) {
  if (number == 0) return;
  for (auto& f : friends_) {
    if (f.number == number) {
      if (!name.empty()) f.name = name;
      return;
    }
  }
  if (friends_.size() < wire::kMaxFriends) {
    wire::FriendEntry e;
    e.number = number;
    e.xuid = rpo::XuidOf(number);
    e.name = name;
    friends_.push_back(std::move(e));
    awaiting_first_presence_.insert(number);
  }
}

void Store::RemoveFriendLocked(uint32_t number) {
  if (number == 0) return;
  awaiting_first_presence_.erase(number);
  friends_.erase(std::remove_if(friends_.begin(), friends_.end(),
                                [number](const wire::FriendEntry& f) { return f.number == number; }),
                 friends_.end());
}

void Store::UpdateSearchRelationLocked(uint32_t number, uint8_t relation) {
  if (number == 0) return;
  for (auto& hit : search_results_) {
    if (hit.number == number) hit.relation = relation;
  }
}

void Store::Reset() {
  std::lock_guard<std::mutex> lock(mu_);
  synced_ = false;
  appear_offline_ = false;
  invite_only_rooms_ = false;
  friends_.clear();
  incoming_.clear();
  outgoing_.clear();
  invites_.clear();
  search_results_.clear();
  last_search_query_.clear();
  search_busy_ = false;
  join_busy_ = false;
  notice_text_.clear();
  notice_is_error_ = false;
  notice_until_ms_ = 0;
  awaiting_first_presence_.clear();
  toasts_.Clear();
}

void Store::ApplyState(const wire::FriendsState& state, uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  synced_ = true;
  appear_offline_ = (state.privacy_flags & wire::kPrivacyAppearOffline) != 0;
  invite_only_rooms_ = (state.privacy_flags & wire::kPrivacyInviteOnlyRooms) != 0;
  friends_ = state.friends;
  incoming_ = state.incoming;
  outgoing_ = state.outgoing;
  awaiting_first_presence_.clear();
  invites_.clear();
  for (const auto& inv : state.invites) {
    UpsertInvite(invites_, inv, now_ms);
  }
}

void Store::ApplyPresencePush(const wire::FriendPresencePush& push, uint64_t now_ms,
                              bool notices_on, bool online_notices_on) {
  std::lock_guard<std::mutex> lock(mu_);
  if (push.entry.number == 0) return;
  wire::FriendEntry entry = push.entry;
  if (entry.xuid == 0 && rpo::ValidNumber(entry.number)) {
    entry.xuid = rpo::XuidOf(entry.number);
  }
  const bool was_placeholder = awaiting_first_presence_.erase(entry.number) > 0;
  for (auto& existing : friends_) {
    if (existing.number == entry.number) {
      const bool was_online = (existing.flags & wire::kFriendFlagOnline) != 0;
      const bool now_online = (entry.flags & wire::kFriendFlagOnline) != 0;
      existing = std::move(entry);
      if (!was_placeholder && !was_online && now_online && notices_on && online_notices_on &&
          !existing.name.empty()) {
        toasts_.Push(existing.name + " is online", now_ms);
      }
      return;
    }
  }
  if (friends_.size() < wire::kMaxFriends) {
    friends_.push_back(std::move(entry));
  }
}

void Store::ApplyEventPush(const wire::FriendEventPush& ev, uint64_t now_ms, bool notices_on) {
  std::lock_guard<std::mutex> lock(mu_);
  switch (ev.event) {
    case wire::kFriendEventReqReceived:
      UpsertReq(incoming_, ev.number, ev.name);
      UpdateSearchRelationLocked(ev.number, wire::kFriendRelationIncoming);
      if (notices_on && !ev.name.empty()) {
        toasts_.Push(ev.name + " sent you a friend request \xE2\x80\x94 Esc > Friends", now_ms);
      }
      break;
    case wire::kFriendEventReqAccepted:
      RemoveReq(outgoing_, ev.number);
      RemoveReq(incoming_, ev.number);
      UpsertFriendPlaceholderLocked(ev.number, ev.name);
      UpdateSearchRelationLocked(ev.number, wire::kFriendRelationFriend);
      if (notices_on && !ev.name.empty()) {
        toasts_.Push(ev.name + " is now your friend", now_ms);
      }
      break;
    case wire::kFriendEventReqDeclined:
      RemoveReq(outgoing_, ev.number);
      UpdateSearchRelationLocked(ev.number, wire::kFriendRelationNone);
      break;
    case wire::kFriendEventReqCancelled:
      RemoveReq(incoming_, ev.number);
      UpdateSearchRelationLocked(ev.number, wire::kFriendRelationNone);
      break;
    case wire::kFriendEventFriendRemoved:
      RemoveFriendLocked(ev.number);
      UpdateSearchRelationLocked(ev.number, wire::kFriendRelationNone);
      break;
    default:
      break;
  }
}

void Store::ApplyInvitePush(const wire::FriendInvitePush& inv, uint64_t now_ms, bool notices_on) {
  if (inv.invite.expires_s == 0) return;
  std::lock_guard<std::mutex> lock(mu_);
  PruneInvitesLocked(now_ms);
  UpsertInvite(invites_, inv.invite, now_ms);
  if (notices_on && !inv.invite.inviter_name.empty()) {
    toasts_.Push(inv.invite.inviter_name + " invited you to a lobby \xE2\x80\x94 Esc > Friends", now_ms);
  }
}

void Store::SetSearchBusy(std::string query) {
  std::lock_guard<std::mutex> lock(mu_);
  last_search_query_ = std::move(query);
  search_busy_ = true;
}

void Store::ApplySearchResult(const wire::FriendSearchResult& res) {
  std::lock_guard<std::mutex> lock(mu_);
  search_busy_ = false;
  search_results_ = res.hits;
}

void Store::SetJoinBusy(bool busy) {
  std::lock_guard<std::mutex> lock(mu_);
  join_busy_ = busy;
}

void Store::SetNotice(std::string text, bool is_error, uint64_t now_ms, uint32_t for_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  SetNoticeLocked(std::move(text), is_error, now_ms, for_ms);
}

void Store::ApplyActionResult(uint8_t op, const wire::FriendActionResult& res, uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  const std::string& name = res.target_name;

  if (res.status == wire::kFriendActionStatusAutoAccepted) {
    RemoveReq(incoming_, res.target_number);
    RemoveReq(outgoing_, res.target_number);
    UpsertFriendPlaceholderLocked(res.target_number, name);
    UpdateSearchRelationLocked(res.target_number, wire::kFriendRelationFriend);
    SetNoticeLocked(!name.empty() ? (name + " is now your friend") : "Friend request accepted", false, now_ms);
    return;
  }

  if (res.status == wire::kFriendActionStatusOk) {
    switch (op) {
      case wire::kFriendActionReqByName:
      case wire::kFriendActionReqByNum:
        UpsertReq(outgoing_, res.target_number, name);
        UpdateSearchRelationLocked(res.target_number, wire::kFriendRelationOutgoing);
        SetNoticeLocked(!name.empty() ? ("Friend request sent to " + name) : "Friend request sent", false, now_ms);
        return;
      case wire::kFriendActionAccept:
        RemoveReq(incoming_, res.target_number);
        RemoveReq(outgoing_, res.target_number);
        UpsertFriendPlaceholderLocked(res.target_number, name);
        UpdateSearchRelationLocked(res.target_number, wire::kFriendRelationFriend);
        SetNoticeLocked(!name.empty() ? (name + " is now your friend") : "Friend request accepted", false, now_ms);
        return;
      case wire::kFriendActionDecline:
        RemoveReq(incoming_, res.target_number);
        UpdateSearchRelationLocked(res.target_number, wire::kFriendRelationNone);
        SetNoticeLocked(!name.empty() ? ("Declined request from " + name) : "Friend request declined", false, now_ms);
        return;
      case wire::kFriendActionCancel:
        RemoveReq(outgoing_, res.target_number);
        UpdateSearchRelationLocked(res.target_number, wire::kFriendRelationNone);
        SetNoticeLocked(!name.empty() ? ("Cancelled request to " + name) : "Friend request cancelled", false, now_ms);
        return;
      case wire::kFriendActionRemove:
        RemoveFriendLocked(res.target_number);
        UpdateSearchRelationLocked(res.target_number, wire::kFriendRelationNone);
        SetNoticeLocked(!name.empty() ? ("Removed: " + name) : "Friend removed", false, now_ms);
        return;
      case wire::kFriendActionAcceptAll: {
        std::vector<wire::FriendReqEntry> remaining;
        for (const auto& req : incoming_) {
          const bool already_friend = std::any_of(
              friends_.begin(), friends_.end(),
              [num = req.number](const wire::FriendEntry& f) { return f.number == num; });
          if (already_friend || friends_.size() < wire::kMaxFriends) {
            UpsertFriendPlaceholderLocked(req.number, req.name);
            UpdateSearchRelationLocked(req.number, wire::kFriendRelationFriend);
          } else {
            remaining.push_back(req);
          }
        }
        incoming_ = std::move(remaining);
        SetNoticeLocked("Accepted incoming friend requests", false, now_ms);
        return;
      }
      case wire::kFriendActionDeclineAll:
        for (const auto& req : incoming_) {
          UpdateSearchRelationLocked(req.number, wire::kFriendRelationNone);
        }
        incoming_.clear();
        SetNoticeLocked("Declined all incoming friend requests", false, now_ms);
        return;
      default:
        SetNoticeLocked("Done", false, now_ms);
        return;
    }
  }

  // Error statuses
  switch (res.status) {
    case wire::kFriendActionStatusNotFound:
      SetNoticeLocked("Player not found", true, now_ms);
      break;
    case wire::kFriendActionStatusSelf:
      SetNoticeLocked("You cannot add yourself", true, now_ms);
      break;
    case wire::kFriendActionStatusAlreadyFriend:
      SetNoticeLocked(!name.empty() ? (name + " is already your friend") : "Already friends", true, now_ms);
      break;
    case wire::kFriendActionStatusAlreadyRequested:
      SetNoticeLocked(!name.empty() ? ("Friend request already sent to " + name) : "Friend request already sent",
                      true, now_ms);
      break;
    case wire::kFriendActionStatusListFull:
      SetNoticeLocked("Friend list is full", true, now_ms);
      break;
    case wire::kFriendActionStatusTargetFull:
      SetNoticeLocked("That player's friend list is full", true, now_ms);
      break;
    case wire::kFriendActionStatusTooManyPending:
      SetNoticeLocked("Too many pending friend requests", true, now_ms);
      break;
    case wire::kFriendActionStatusGone:
      if (op == wire::kFriendActionAccept || op == wire::kFriendActionDecline) {
        RemoveReq(incoming_, res.target_number);
      } else if (op == wire::kFriendActionCancel) {
        RemoveReq(outgoing_, res.target_number);
      } else if (op == wire::kFriendActionRemove) {
        RemoveFriendLocked(res.target_number);
        SetNoticeLocked("That player is no longer on your friends list.", true, now_ms);
        break;
      }
      SetNoticeLocked("That request is no longer active", true, now_ms);
      break;
    case wire::kFriendActionStatusInvalid:
      SetNoticeLocked("Invalid friend request", true, now_ms);
      break;
    default:
      SetNoticeLocked("Friend action failed", true, now_ms);
      break;
  }
}

void Store::ApplyInviteResult(const wire::FriendInviteResult& res, std::string_view target_name, uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  switch (res.status) {
    case wire::kFriendInviteStatusOk:
      if (!target_name.empty()) {
        SetNoticeLocked("Invited " + std::string(target_name) + " to your lobby", false, now_ms);
      } else if (res.sent_count == 0) {
        SetNoticeLocked("No online friends available to invite", false, now_ms);
      } else if (res.sent_count == 1) {
        SetNoticeLocked("Invited 1 online friend to your lobby", false, now_ms);
      } else {
        SetNoticeLocked("Invited " + std::to_string(res.sent_count) + " online friends to your lobby", false, now_ms);
      }
      break;
    case wire::kFriendInviteStatusNotInRoom:
      SetNoticeLocked("You are not in a DOA ONLINE lobby", true, now_ms);
      break;
    case wire::kFriendInviteStatusRoomFull:
      SetNoticeLocked("Your lobby is full", true, now_ms);
      break;
    case wire::kFriendInviteStatusNotFriend:
      SetNoticeLocked("Player is not on your friends list", true, now_ms);
      break;
    case wire::kFriendInviteStatusOffline:
      SetNoticeLocked(!target_name.empty() ? (std::string(target_name) + " is offline") : "Friend is offline",
                      true, now_ms);
      break;
    case wire::kFriendInviteStatusAlreadyInRoom:
      SetNoticeLocked(!target_name.empty() ? (std::string(target_name) + " is already in your lobby")
                                           : "Friend is already in your lobby",
                      true, now_ms);
      break;
    case wire::kFriendInviteStatusCooldown:
      SetNoticeLocked("Please wait before inviting again", true, now_ms);
      break;
    default:
      SetNoticeLocked("Could not send lobby invite", true, now_ms);
      break;
  }
}

void Store::DismissInvite(const wire::Sid& sid) {
  std::lock_guard<std::mutex> lock(mu_);
  invites_.erase(std::remove_if(invites_.begin(), invites_.end(),
                                [&sid](const StoredInvite& inv) { return inv.entry.sid == sid; }),
                 invites_.end());
}

void Store::ClearInvitesForSid(const wire::Sid& sid) { DismissInvite(sid); }

void Store::SetPrivacyLocal(bool appear_offline, bool invite_only_rooms) {
  std::lock_guard<std::mutex> lock(mu_);
  appear_offline_ = appear_offline;
  invite_only_rooms_ = invite_only_rooms;
}

bool Store::IsFriendXuid(uint64_t xuid) const {
  if (xuid == 0) return false;
  std::lock_guard<std::mutex> lock(mu_);
  return std::any_of(friends_.begin(), friends_.end(),
                     [xuid](const wire::FriendEntry& f) { return f.xuid == xuid; });
}

void Store::PushToast(std::string text, uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  toasts_.Push(std::move(text), now_ms);
}

std::string Store::CurrentToast(uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  return toasts_.Current(now_ms);
}

Snapshot Store::ReadSnapshot(uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  PruneInvitesLocked(now_ms);
  PruneNoticeLocked(now_ms);

  Snapshot snap;
  snap.synced = synced_;
  snap.appear_offline = appear_offline_;
  snap.invite_only_rooms = invite_only_rooms_;
  snap.friends = friends_;
  snap.incoming = incoming_;
  snap.outgoing = outgoing_;
  snap.invites.reserve(invites_.size());
  for (const auto& si : invites_) {
    wire::FriendInviteEntry e = si.entry;
    const uint64_t rem_ms = si.expires_at_ms > now_ms ? (si.expires_at_ms - now_ms) : 0;
    const uint64_t rem_s = (rem_ms + 999ull) / 1000ull;
    e.expires_s = uint16_t(std::min<uint64_t>(rem_s, 0xFFFFull));
    snap.invites.push_back(std::move(e));
  }
  snap.search_results = search_results_;
  snap.last_search_query = last_search_query_;
  snap.search_busy = search_busy_;
  snap.join_busy = join_busy_;
  snap.notice_text = notice_text_;
  snap.notice_is_error = notice_is_error_;
  return snap;
}

}  // namespace doa4::rpo::friends

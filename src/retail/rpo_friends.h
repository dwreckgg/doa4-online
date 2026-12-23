// Pure host-testable client friends state store, DOA4 Rich Presence activity mapper,
// FIFO toast queue, and 84-byte big-endian XINVITE_INFO builder.
// Zero SDK, ImGui, OS, or socket dependencies.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "rpo_wire.h"

namespace doa4::rpo::friends {

// ---- 1. Activity Enum & Mapper (Task 0 recon: ctx[0x8001] + ctx[0x0002]) ----
enum class Activity : uint8_t {
  kMenus = 0,
  kStory = 1,
  kTimeAttack = 2,
  kSurvival = 3,
  kVersus = 4,
  kTeamBattle = 5,
  kSparring = 6,
  kWatch = 7,
  kOnlineMenus = 8,
  kOnlineLobby = 9,
  kOnlineMatch = 10,
  kPrivate1v1 = 11,
};

Activity ActivityFromContext(uint32_t presence_ctx, uint32_t mode_ctx,
                             bool in_rpo_room, bool in_rpo_match, bool in_p2p_session);

// ---- 2. 84-Byte Big-Endian XINVITE_INFO Serializer ----
inline constexpr uint32_t kDoa4TitleId = 0x544307D1u;
inline constexpr size_t kXInviteInfoSize = 84;

std::array<uint8_t, kXInviteInfoSize> BuildXInviteInfo(
    uint64_t invitee_xuid, uint64_t inviter_xuid, uint64_t sid, uint32_t host_number);

// ---- 3. Bounded FIFO Toast Queue ----
inline constexpr size_t kMaxQueuedToasts = 4;
inline constexpr uint32_t kToastDurationMs = 5000;

class ToastQueue {
 public:
  void Push(std::string text, uint64_t now_ms);
  std::string Current(uint64_t now_ms);  // advances past expired front items; returns active text or ""
  void Clear();
  size_t Size(uint64_t now_ms);

 private:
  struct Entry {
    std::string text;
    uint64_t shown_until_ms = 0;
    bool started = false;
  };

  void Advance(uint64_t now_ms);

  std::deque<Entry> entries_;
};

// ---- 4. Thread-Safe Friends Store & UI Snapshot ----
struct StoredInvite {
  wire::FriendInviteEntry entry;
  uint64_t expires_at_ms = 0;
};

struct Snapshot {
  bool synced = false;
  bool appear_offline = false;
  bool invite_only_rooms = false;
  std::vector<wire::FriendEntry> friends;
  std::vector<wire::FriendReqEntry> incoming;
  std::vector<wire::FriendReqEntry> outgoing;
  std::vector<wire::FriendInviteEntry> invites;  // pruned by now_ms, expires_s recomputed
  std::vector<wire::FriendSearchHit> search_results;
  std::string last_search_query;
  bool search_busy = false;
  bool join_busy = false;
  std::string notice_text;
  bool notice_is_error = false;
};

class Store {
 public:
  void Reset();
  void ApplyState(const wire::FriendsState& state, uint64_t now_ms);
  void ApplyPresencePush(const wire::FriendPresencePush& push, uint64_t now_ms,
                         bool notices_on, bool online_notices_on);
  void ApplyEventPush(const wire::FriendEventPush& ev, uint64_t now_ms, bool notices_on);
  void ApplyInvitePush(const wire::FriendInvitePush& inv, uint64_t now_ms, bool notices_on);

  void SetSearchBusy(std::string query);
  void ApplySearchResult(const wire::FriendSearchResult& res);
  void SetJoinBusy(bool busy);
  void SetNotice(std::string text, bool is_error, uint64_t now_ms, uint32_t for_ms = 6000);

  void ApplyActionResult(uint8_t op, const wire::FriendActionResult& res, uint64_t now_ms);
  void ApplyInviteResult(const wire::FriendInviteResult& res, std::string_view target_name, uint64_t now_ms);

  void DismissInvite(const wire::Sid& sid);
  void ClearInvitesForSid(const wire::Sid& sid);
  void SetPrivacyLocal(bool appear_offline, bool invite_only_rooms);

  bool IsFriendXuid(uint64_t xuid) const;
  std::string CurrentToast(uint64_t now_ms);
  void PushToast(std::string text, uint64_t now_ms);
  Snapshot ReadSnapshot(uint64_t now_ms);

 private:
  void PruneInvitesLocked(uint64_t now_ms);
  void PruneNoticeLocked(uint64_t now_ms);
  void SetNoticeLocked(std::string text, bool is_error, uint64_t now_ms, uint32_t for_ms = 6000);
  void UpsertFriendPlaceholderLocked(uint32_t number, const std::string& name);
  void RemoveFriendLocked(uint32_t number);
  void UpdateSearchRelationLocked(uint32_t number, uint8_t relation);

  mutable std::mutex mu_;
  bool synced_ = false;
  bool appear_offline_ = false;
  bool invite_only_rooms_ = false;
  std::vector<wire::FriendEntry> friends_;
  std::vector<wire::FriendReqEntry> incoming_;
  std::vector<wire::FriendReqEntry> outgoing_;
  std::vector<StoredInvite> invites_;
  std::vector<wire::FriendSearchHit> search_results_;
  std::string last_search_query_;
  bool search_busy_ = false;
  bool join_busy_ = false;
  std::string notice_text_;
  bool notice_is_error_ = false;
  uint64_t notice_until_ms_ = 0;
  std::unordered_set<uint32_t> awaiting_first_presence_;
  ToastQueue toasts_;
};

}  // namespace doa4::rpo::friends

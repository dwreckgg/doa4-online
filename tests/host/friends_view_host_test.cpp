// Host test for src/doa4_friends_view (Task 8): pure Friends tab view model.
// Built and run by tests/host/run_friends_view_test.bat. No ImGui, no SDK, no files, no sockets.

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "../../src/doa4_friends_view.h"

using namespace doa4::friends_view;
namespace wire = doa4::rpo::wire;
using doa4::rpo::friends::Activity;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                    \
  do {                                                                 \
    ++g_checks;                                                        \
    if (!(cond)) {                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
      std::fflush(stdout);                                             \
      ++g_failures;                                                    \
    }                                                                  \
  } while (0)

#define CHECK_EQ(a, b)                                                                                    \
  do {                                                                                                    \
    ++g_checks;                                                                                           \
    const std::string va_ = (a), vb_ = (b);                                                               \
    if (va_ != vb_) {                                                                                     \
      std::printf("FAIL %s:%d: %s\n   got:  [%s]\n   want: [%s]\n", __FILE__, __LINE__, #a, va_.c_str(),  \
                  vb_.c_str());                                                                           \
      std::fflush(stdout);                                                                                \
      ++g_failures;                                                                                       \
    }                                                                                                     \
  } while (0)

static wire::Sid MakeSid(uint64_t v) {
  wire::Sid s{};
  for (int i = 0; i < 8; ++i) s[size_t(i)] = uint8_t(v >> (56 - 8 * i));
  return s;
}

static wire::FriendEntry MakeOnlineFriend(uint32_t number, std::string name, uint8_t flags = wire::kFriendFlagOnline,
                                          uint8_t activity = 0) {
  wire::FriendEntry f;
  f.number = number;
  f.xuid = 0x0009000000000000ull + number;
  f.name = std::move(name);
  f.flags = flags;
  f.activity = activity;
  return f;
}

static wire::FriendEntry MakeRoomFriend(uint32_t number, std::string name, uint64_t sid, uint8_t pub_slots,
                                        uint8_t priv_slots, uint8_t filled_pub, uint8_t filled_priv,
                                        uint8_t effective_cap, uint8_t extra_flags = wire::kFriendFlagSameBuild) {
  wire::FriendEntry f = MakeOnlineFriend(number, std::move(name),
                                         uint8_t(wire::kFriendFlagOnline | wire::kFriendFlagInRoom | extra_flags),
                                         uint8_t(Activity::kOnlineLobby));
  f.sid = MakeSid(sid);
  f.pub_slots = pub_slots;
  f.priv_slots = priv_slots;
  f.filled_pub = filled_pub;
  f.filled_priv = filled_priv;
  f.effective_cap = effective_cap;
  return f;
}

static void OfflineReturnsUnavailableMessage() {
  In in;
  in.rpo_online = false;
  in.in_rpo_room = true;
  in.current_sid = 0x8000000000001234ull;
  in.current_room_has_open_slot = true;
  in.snap.synced = true;
  in.snap.friends.push_back(MakeOnlineFriend(10, "Kasumi"));
  in.snap.incoming.push_back(wire::FriendReqEntry{11, "Ayane"});
  wire::FriendInviteEntry inv;
  inv.sid = MakeSid(0x8000000000009999ull);
  inv.inviter_number = 12;
  inv.inviter_name = "Ryu";
  inv.pub_slots = 4;
  inv.filled_pub = 1;
  inv.effective_cap = 4;
  in.snap.invites.push_back(inv);
  in.snap.notice_text = "Should not show";

  const View v = Describe(in);
  CHECK(!v.available);
  CHECK_EQ(v.unavailable_text, "Friends requires DOA ONLINE. Sign in and restart if offline.");
  CHECK(v.badge_count == 0);
  CHECK_EQ(v.tab_label, "Friends###friends_tab");
  CHECK(!v.synced);
  CHECK(v.invites.empty());
  CHECK(v.online.empty());
  CHECK(v.offline.empty());
  CHECK(v.incoming.empty());
  CHECK(v.outgoing.empty());
  CHECK(!v.show_invite_all);
  CHECK(!v.invite_all_enabled);
}

static void BadgeCountSumsInvitesAndIncomingRequests() {
  In in;
  in.rpo_online = true;
  in.snap.synced = true;
  in.snap.search_busy = true;
  in.snap.join_busy = true;
  in.snap.appear_offline = true;
  in.snap.invite_only_rooms = true;
  in.snap.notice_text = "Friend request sent";
  in.snap.notice_is_error = false;
  in.snap.outgoing.push_back(wire::FriendReqEntry{50, "Bass"});
  in.snap.friends.push_back(MakeOnlineFriend(51, "Tina"));

  const View empty_badge = Describe(in);
  CHECK(empty_badge.available);
  CHECK(empty_badge.synced);
  CHECK(empty_badge.search_busy);
  CHECK(empty_badge.join_busy);
  CHECK(empty_badge.appear_offline);
  CHECK(empty_badge.invite_only_rooms);
  CHECK_EQ(empty_badge.notice_text, "Friend request sent");
  CHECK(!empty_badge.notice_is_error);
  CHECK(empty_badge.badge_count == 0);
  CHECK_EQ(empty_badge.tab_label, "Friends###friends_tab");

  in.snap.incoming.push_back(wire::FriendReqEntry{1, "Kasumi"});
  in.snap.incoming.push_back(wire::FriendReqEntry{2, "Ayane"});
  in.snap.incoming.push_back(wire::FriendReqEntry{3, "Hayate"});
  wire::FriendInviteEntry inv1;
  inv1.sid = MakeSid(0x8000000000000001ull);
  inv1.inviter_number = 4;
  inv1.inviter_name = "Ryu";
  inv1.pub_slots = 4;
  inv1.filled_pub = 2;
  inv1.effective_cap = 4;
  wire::FriendInviteEntry inv2 = inv1;
  inv2.sid = MakeSid(0x8000000000000002ull);
  inv2.inviter_number = 5;
  inv2.inviter_name = "Hitomi";
  in.snap.invites.push_back(inv1);
  in.snap.invites.push_back(inv2);

  const View with_badge = Describe(in);
  CHECK(with_badge.badge_count == 5);
  CHECK_EQ(with_badge.tab_label, "Friends (5)###friends_tab");
}

static void StatusFormattingAndJoinEnablement() {
  // SidToU64 big-endian conversion must match rpo_live::SidValue.
  const wire::Sid raw_sid = {0x80, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD};
  CHECK(SidToU64(raw_sid) == 0x800123456789ABCDull);

  // Activity strings when online and not in a room.
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", 0, 0)), "Offline");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 0)), "In Menus");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 1)), "Story Mode");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 2)), "Time Attack");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 3)), "Survival");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 4)), "Versus");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 5)), "Team Battle");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 6)), "Sparring");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 7)), "Watch Mode");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 8)), "DOA Online Menus");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 9)), "DOA Online Lobby");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 10)), "In Online Match");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 11)), "Private 1v1 Match");
  CHECK_EQ(FormatActivity(MakeOnlineFriend(1, "A", wire::kFriendFlagOnline, 99)), "Online");

  // Room status formatting: open, private slots only, full, match, fallback cap, clamping, different version.
  const auto f_open = MakeRoomFriend(1, "A_Open", 0x8001ull, 4, 0, 2, 0, 4);
  CHECK_EQ(FormatActivity(f_open), "DOA Online Lobby (2/4, 2 open)");

  const auto f_match_open =
      MakeRoomFriend(2, "B_Match", 0x8002ull, 4, 2, 1, 1, 6, uint8_t(wire::kFriendFlagSameBuild | wire::kFriendFlagInMatch));
  CHECK_EQ(FormatActivity(f_match_open), "In Online Match (2/6, 3 open)");

  const auto f_cap_fallback = MakeRoomFriend(3, "C_Fallback", 0x8003ull, 3, 1, 1, 0, 0);
  CHECK_EQ(FormatActivity(f_cap_fallback), "DOA Online Lobby (1/4, 2 open)");

  // effective_cap clamps open_pub / open_priv when effective_cap < pub_slots + priv_slots.
  const auto f_clamped = MakeRoomFriend(4, "D_Clamp", 0x8004ull, 4, 4, 2, 1, 4);
  CHECK_EQ(FormatActivity(f_clamped), "DOA Online Lobby (3/4, 1 open)");

  const auto f_priv_only = MakeRoomFriend(5, "E_PrivOnly", 0x8005ull, 2, 2, 2, 1, 4);
  CHECK_EQ(FormatActivity(f_priv_only), "DOA Online Lobby (3/4, No public slots free)");

  const auto f_priv_invited = MakeRoomFriend(6, "F_PrivInv", 0x8006ull, 2, 2, 2, 1, 4,
                                             uint8_t(wire::kFriendFlagSameBuild | wire::kFriendFlagHasInvite));
  CHECK_EQ(FormatActivity(f_priv_invited), "DOA Online Lobby (3/4, No public slots free)");

  // A lobby made without public slots: there is nothing to wait for.
  const auto f_no_public = MakeRoomFriend(5, "E_NoPublic", 0x8005ull, 0, 4, 0, 3, 4);
  CHECK_EQ(FormatActivity(f_no_public), "DOA Online Lobby (3/4, Private slots only)");

  const auto f_invite_only = MakeRoomFriend(7, "G_InvOnly", 0x8007ull, 4, 0, 1, 0, 4,
                                            uint8_t(wire::kFriendFlagSameBuild | wire::kFriendFlagInviteOnly));
  CHECK_EQ(FormatActivity(f_invite_only), "DOA Online Lobby (1/4, 3 open)");

  const auto f_invite_only_invited =
      MakeRoomFriend(8, "H_InvOnlyHasInv", 0x8008ull, 4, 0, 1, 0, 4,
                     uint8_t(wire::kFriendFlagSameBuild | wire::kFriendFlagInviteOnly | wire::kFriendFlagHasInvite));

  const auto f_full = MakeRoomFriend(9, "I_Full", 0x8009ull, 2, 2, 2, 2, 4,
                                     uint8_t(wire::kFriendFlagSameBuild | wire::kFriendFlagHasInvite));
  CHECK_EQ(FormatActivity(f_full), "DOA Online Lobby (4/4, Full)");

  const auto f_diff_ver = MakeRoomFriend(10, "J_DiffVer", 0x800Aull, 4, 0, 1, 0, 4, wire::kFriendFlagHasInvite);
  CHECK_EQ(FormatActivity(f_diff_ver), "DOA Online Lobby (1/4, 3 open) (different version)");

  const auto f_same_room = MakeRoomFriend(11, "K_SameRoom", 0x80FFull, 4, 0, 2, 0, 4);
  const auto f_not_in_room = MakeOnlineFriend(12, "L_Menus", wire::kFriendFlagOnline, uint8_t(Activity::kMenus));

  In in;
  in.rpo_online = true;
  in.in_rpo_room = true;
  in.current_sid = 0x80FFull;
  in.current_room_has_open_slot = true;
  in.snap.friends = {f_open,       f_priv_only, f_priv_invited, f_invite_only, f_invite_only_invited,
                     f_full,       f_diff_ver,  f_same_room,    f_not_in_room};

  const View v = Describe(in);
  CHECK(v.online.size() == 9);
  auto in_no_public = in;
  in_no_public.snap.friends = {f_no_public};
  const auto v_no_public = Describe(in_no_public);
  CHECK(v_no_public.online.size() == 1 && v_no_public.online[0].show_join && !v_no_public.online[0].join_enabled);
  CHECK_EQ(v_no_public.online[0].join_disabled_reason, "Private slots only");

  // Ordered alphabetically by A_..L_
  // 0: A_Open
  CHECK(v.online[0].show_join && v.online[0].join_enabled && v.online[0].join_disabled_reason.empty());
  CHECK(v.online[0].room_sid == 0x8001ull);
  // 1: E_PrivOnly (no invite, its public slots are taken) -> disabled "No public slots free"
  CHECK(v.online[1].show_join && !v.online[1].join_enabled);
  CHECK_EQ(v.online[1].join_disabled_reason, "No public slots free");
  // 2: F_PrivInv (private slots only + has_invite) -> enabled!
  CHECK(v.online[2].show_join && v.online[2].join_enabled && v.online[2].join_disabled_reason.empty());
  // 3: G_InvOnly (invite-only without invite) -> disabled "Invite-only"
  CHECK(v.online[3].show_join && !v.online[3].join_enabled);
  CHECK_EQ(v.online[3].join_disabled_reason, "Invite-only");
  // 4: H_InvOnlyHasInv (invite-only + has_invite) -> enabled!
  CHECK(v.online[4].show_join && v.online[4].join_enabled && v.online[4].join_disabled_reason.empty());
  // 5: I_Full (even with has_invite) -> disabled "Full"
  CHECK(v.online[5].show_join && !v.online[5].join_enabled);
  CHECK_EQ(v.online[5].join_disabled_reason, "Full");
  // 6: J_DiffVer (even with has_invite) -> disabled "Different version"
  CHECK(v.online[6].show_join && !v.online[6].join_enabled);
  CHECK_EQ(v.online[6].join_disabled_reason, "Different version");
  // 7: K_SameRoom -> hides both Join and Invite
  CHECK(!v.online[7].show_join && !v.online[7].show_invite);
  // 8: L_Menus (not in room) -> hides Join, shows Invite
  CHECK(!v.online[8].show_join && v.online[8].show_invite && v.online[8].invite_enabled);

  // Global blockers: in_rpo_match, in_p2p_session, join_busy (priority order).
  In in_match = in;
  in_match.in_rpo_match = true;
  const View vm = Describe(in_match);
  CHECK(vm.online[0].show_join && !vm.online[0].join_enabled);
  CHECK_EQ(vm.online[0].join_disabled_reason, "In online match");
  // in_rpo_match takes priority over Different version & Full.
  CHECK_EQ(vm.online[6].join_disabled_reason, "In online match");

  In in_p2p = in_match;
  in_p2p.in_p2p_session = true;
  const View vp = Describe(in_p2p);
  CHECK(vp.online[0].show_join && !vp.online[0].join_enabled);
  CHECK_EQ(vp.online[0].join_disabled_reason, "In 1v1 session");

  In in_busy = in_p2p;
  in_busy.snap.join_busy = true;
  const View vb = Describe(in_busy);
  CHECK(vb.online[0].show_join && !vb.online[0].join_enabled);
  CHECK_EQ(vb.online[0].join_disabled_reason, "Joining...");
}

static void InviteAllAndPerFriendInvite() {
  // 1. Not in room -> Invite All & per-friend Invite hidden.
  {
    In in;
    in.rpo_online = true;
    in.in_rpo_room = false;
    in.current_room_has_open_slot = true;
    in.snap.friends.push_back(MakeOnlineFriend(1, "Kasumi"));
    const View v = Describe(in);
    CHECK(!v.show_invite_all);
    CHECK(!v.invite_all_enabled);
    CHECK(v.invite_all_note.empty());
    CHECK(v.online.size() == 1);
    CHECK(!v.online[0].show_invite);
  }

  // 2. In room with open slot & invitable online friend -> enabled.
  {
    In in;
    in.rpo_online = true;
    in.in_rpo_room = true;
    in.current_sid = 0x80AAull;
    in.current_room_has_open_slot = true;
    in.snap.friends.push_back(MakeOnlineFriend(1, "Kasumi"));
    in.snap.friends.push_back(MakeRoomFriend(2, "Ayane", 0x80AAull, 4, 0, 2, 0, 4));
    in.snap.friends.push_back(MakeOnlineFriend(3, "Zack", 0));  // offline
    const View v = Describe(in);
    CHECK(v.show_invite_all);
    CHECK(v.invite_all_enabled);
    CHECK(v.invite_all_note.empty());
    CHECK(v.online.size() == 2);
    // Ayane is in same room -> no invite button; Kasumi -> invite button enabled.
    CHECK_EQ(v.online[0].name, "Ayane");
    CHECK(!v.online[0].show_invite);
    CHECK_EQ(v.online[1].name, "Kasumi");
    CHECK(v.online[1].show_invite && v.online[1].invite_enabled && v.online[1].invite_disabled_reason.empty());
    CHECK(v.offline.size() == 1 && !v.offline[0].show_invite);
  }

  // 3. In room with open slot, no invitable online friends (only same-room or offline).
  {
    In in;
    in.rpo_online = true;
    in.in_rpo_room = true;
    in.current_sid = 0x80AAull;
    in.current_room_has_open_slot = true;
    in.snap.friends.push_back(MakeRoomFriend(2, "Ayane", 0x80AAull, 4, 0, 2, 0, 4));
    in.snap.friends.push_back(MakeOnlineFriend(3, "Zack", 0));  // offline
    const View v = Describe(in);
    CHECK(v.show_invite_all);
    CHECK(!v.invite_all_enabled);
    CHECK_EQ(v.invite_all_note, "No online friends to invite.");
  }

  // 4. In room when full -> Invite All and per-friend Invite disabled with reasons.
  {
    In in;
    in.rpo_online = true;
    in.in_rpo_room = true;
    in.current_sid = 0x80AAull;
    in.current_room_has_open_slot = false;
    in.snap.friends.push_back(MakeOnlineFriend(1, "Kasumi"));
    const View v = Describe(in);
    CHECK(v.show_invite_all);
    CHECK(!v.invite_all_enabled);
    CHECK_EQ(v.invite_all_note, "Your lobby is full.");
    CHECK(v.online.size() == 1);
    CHECK(v.online[0].show_invite && !v.online[0].invite_enabled);
    CHECK_EQ(v.online[0].invite_disabled_reason, "Lobby full");
  }
}

static void PendingInviteSummaryAndEnablement() {
  auto make_inv = [](uint64_t sid, uint32_t num, std::string name, uint8_t pub_slots, uint8_t priv_slots,
                     uint8_t filled_pub, uint8_t filled_priv, uint8_t cap) {
    wire::FriendInviteEntry e;
    e.sid = MakeSid(sid);
    e.inviter_number = num;
    e.inviter_name = std::move(name);
    e.pub_slots = pub_slots;
    e.priv_slots = priv_slots;
    e.filled_pub = filled_pub;
    e.filled_priv = filled_priv;
    e.effective_cap = cap;
    e.expires_s = 120;
    return e;
  };

  In in;
  in.rpo_online = true;
  in.in_rpo_room = true;
  in.current_sid = 0x8000000000000033ull;
  in.snap.invites = {
      make_inv(0x8000000000000011ull, 7, "Kasumi", 2, 2, 2, 1, 4),   // 1 private slot
      make_inv(0x8000000000000022ull, 8, "Ayane", 1, 3, 1, 1, 4),    // 2 private slots
      make_inv(0x8000000000000033ull, 9, "Hayabusa", 4, 0, 2, 0, 4), // already in lobby (2 open)
      make_inv(0x8000000000000044ull, 10, "Hitomi", 2, 2, 2, 2, 4),  // full
  };

  const View v = Describe(in);
  CHECK(v.invites.size() == 4);

  CHECK(v.invites[0].sid == 0x8000000000000011ull);
  CHECK(v.invites[0].inviter_number == 7);
  CHECK(v.invites[0].inviter_xuid == 0x0009000000000007ull);
  CHECK_EQ(v.invites[0].inviter_name, "Kasumi");
  CHECK_EQ(v.invites[0].summary_text, "Kasumi invited you to their lobby (3/4, 1 private slot)");
  CHECK(v.invites[0].join_enabled && v.invites[0].join_disabled_reason.empty());

  CHECK_EQ(v.invites[1].summary_text, "Ayane invited you to their lobby (2/4, 2 private slots)");
  CHECK(v.invites[1].join_enabled && v.invites[1].join_disabled_reason.empty());

  CHECK_EQ(v.invites[2].summary_text, "Hayabusa invited you to their lobby (2/4, 2 open)");
  CHECK(!v.invites[2].join_enabled);
  CHECK_EQ(v.invites[2].join_disabled_reason, "Already in lobby");

  CHECK_EQ(v.invites[3].summary_text, "Hitomi invited you to their lobby (4/4, Full)");
  CHECK(!v.invites[3].join_enabled);
  CHECK_EQ(v.invites[3].join_disabled_reason, "Full");

  // Blockers on invites: in_rpo_match, in_p2p_session, join_busy.
  In in_match = in;
  in_match.in_rpo_match = true;
  const View vm = Describe(in_match);
  CHECK(!vm.invites[0].join_enabled);
  CHECK_EQ(vm.invites[0].join_disabled_reason, "In online match");

  In in_p2p = in_match;
  in_p2p.in_p2p_session = true;
  const View vp = Describe(in_p2p);
  CHECK(!vp.invites[0].join_enabled);
  CHECK_EQ(vp.invites[0].join_disabled_reason, "In 1v1 session");

  In in_busy = in_p2p;
  in_busy.snap.join_busy = true;
  const View vb = Describe(in_busy);
  CHECK(!vb.invites[0].join_enabled);
  CHECK_EQ(vb.invites[0].join_disabled_reason, "Joining...");
}

static void SortingAndRemoveConfirm() {
  In in;
  in.rpo_online = true;
  in.in_rpo_room = true;
  in.confirm_remove_number = 20u;

  in.snap.friends = {
      MakeOnlineFriend(30, "zack"),
      MakeOnlineFriend(20, "alpha"),
      MakeOnlineFriend(10, "Alpha"),
      MakeOnlineFriend(25, "Beta"),
      MakeOnlineFriend(40, "tina", 0),
      MakeOnlineFriend(15, "Bass", 0),
      MakeOnlineFriend(12, "bass", 0),
  };
  in.current_room_non_friends = {
      RoomMemberInfo{5, 0x0009000000000005ull, "leifang", wire::kFriendRelationNone},
      RoomMemberInfo{2, 0x0009000000000002ull, "Christie", wire::kFriendRelationIncoming},
      RoomMemberInfo{1, 0x0009000000000001ull, "christie", wire::kFriendRelationOutgoing},
  };
  in.snap.incoming = {
      wire::FriendReqEntry{9, "zack"},
      wire::FriendReqEntry{4, "Ayane"},
      wire::FriendReqEntry{2, "ayane"},
  };
  in.snap.outgoing = {
      wire::FriendReqEntry{8, "Ryu"},
      wire::FriendReqEntry{3, "brad"},
  };
  // Search results must preserve exact server ranking order (not re-sorted).
  in.snap.search_results = {
      wire::FriendSearchHit{99, "ZackTop", wire::kFriendRelationNone},
      wire::FriendSearchHit{11, "AlphaSecond", wire::kFriendRelationFriend},
      wire::FriendSearchHit{55, "MidThird", wire::kFriendRelationOutgoing},
  };

  const View v = Describe(in);

  // Online sorted case-insensitively, tiebreak by number.
  CHECK(v.online.size() == 4);
  CHECK(v.online[0].number == 10 && v.online[0].name == "Alpha" && !v.online[0].confirming_remove);
  CHECK(v.online[1].number == 20 && v.online[1].name == "alpha" && v.online[1].confirming_remove);
  CHECK(v.online[2].number == 25 && v.online[2].name == "Beta" && !v.online[2].confirming_remove);
  CHECK(v.online[3].number == 30 && v.online[3].name == "zack" && !v.online[3].confirming_remove);

  // Offline sorted case-insensitively, tiebreak by number.
  CHECK(v.offline.size() == 3);
  CHECK(v.offline[0].number == 12 && v.offline[0].name == "bass" && v.offline[0].status_text == "Offline" &&
        !v.offline[0].confirming_remove);
  CHECK(v.offline[1].number == 15 && v.offline[1].name == "Bass" && !v.offline[1].confirming_remove);
  CHECK(v.offline[2].number == 40 && v.offline[2].name == "tina" && !v.offline[2].confirming_remove);

  // Confirm remove on an offline friend highlights only that offline row.
  in.confirm_remove_number = 15u;
  const View v2 = Describe(in);
  CHECK(!v2.online[1].confirming_remove);
  CHECK(!v2.offline[0].confirming_remove);
  CHECK(v2.offline[1].confirming_remove);
  CHECK(!v2.offline[2].confirming_remove);

  // Room non-friends sorted case-insensitively, tiebreak by number.
  CHECK(v.room_add_rows.size() == 3);
  CHECK(v.room_add_rows[0].number == 1 && v.room_add_rows[0].name == "christie");
  CHECK(v.room_add_rows[1].number == 2 && v.room_add_rows[1].name == "Christie");
  CHECK(v.room_add_rows[2].number == 5 && v.room_add_rows[2].name == "leifang");

  // Incoming & outgoing sorted case-insensitively, tiebreak by number.
  CHECK(v.incoming.size() == 3);
  CHECK(v.incoming[0].number == 2 && v.incoming[0].name == "ayane");
  CHECK(v.incoming[1].number == 4 && v.incoming[1].name == "Ayane");
  CHECK(v.incoming[2].number == 9 && v.incoming[2].name == "zack");

  CHECK(v.outgoing.size() == 2);
  CHECK(v.outgoing[0].number == 3 && v.outgoing[0].name == "brad");
  CHECK(v.outgoing[1].number == 8 && v.outgoing[1].name == "Ryu");

  // Search results preserve server ranking order.
  CHECK(v.search_results.size() == 3);
  CHECK(v.search_results[0].number == 99 && v.search_results[0].name == "ZackTop");
  CHECK(v.search_results[1].number == 11 && v.search_results[1].name == "AlphaSecond");
  CHECK(v.search_results[2].number == 55 && v.search_results[2].name == "MidThird");
}

int main() {
  OfflineReturnsUnavailableMessage();
  BadgeCountSumsInvitesAndIncomingRequests();
  StatusFormattingAndJoinEnablement();
  InviteAllAndPerFriendInvite();
  PendingInviteSummaryAndEnablement();
  SortingAndRemoveConfirm();

  if (g_failures != 0) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}

// Real online, milestone 1: the game's wire codec, the C++ twin of the Go server's server/internal/wire (WIRE.md,
// notes/plans/2026-11-24-doa4-real-online-m1/WIRE.md). Both sides are held equal by server/testdata/wire_vectors.json
// (tests/host/rpo_wire_host_test.cpp reads it through the generated tests/host/rpo_wire_vectors.inc).
//
// - One struct per WIRE.md row, named as there in CamelCase, members in snake_case with WIRE.md's names. The room
//   side's PING and PONG are UdpPing and UdpPong (the request side has its own Ping and Pong), as in the Go code.
// - `std::vector<uint8_t> Encode(const T&)` writes a message body (TCP) or a whole datagram with its 6-byte header
//   (UDP). A value past a bound (a string, blob or count over its limit, ROOM_CREATE's has_token rule, a RELAY payload
//   over 1210 bytes) gives an EMPTY vector: the caller treats it as "not sent" and counts it. Nothing is ever cut short,
//   thrown or aborted. Ping and Replaced have an empty body and never fail.
//   Encode(Refuse) applies only the length bound (120): the "ASCII 0x20-0x7E only" rule is the server's sender rule,
//   and a receiver (the game) accepts any byte and replaces it before showing it (Task 10).
// - `std::optional<T> DecodeT(std::span<const uint8_t>)` gives nullopt on any bound, short read, trailing byte, wrong
//   magic / version / kind (UDP), HELLO's magic, ROOM_CREATE's has_token rule (above 1, or 0 with a non-zero token),
//   or non-zero HELLO0 / HELLO1 padding. Nothing is partly decoded. Counts WIRE.md bounds by their u8 width only
//   (ROOM_LIST count, every n_views, STATS_READ n, n_boards) accept 0-255; every u8 enum field accepts any value
//   (ledger R6). Text is kept byte for byte (REFUSE text and names are not cleaned here).
// - Frame / Unframe: the request side's `u32 len | u8 type | u32 seq | body | mac[16]`. An EMPTY key means the zero mac
//   of the handshake (as the Go side's key == nil); the codec never special-cases a type (REFUSE carries the zero mac
//   even after the key exists, so its reader unframes it with an empty key: ledger R11).
// - EncodeRecord / DecodeRecord: an rp::meet::Record as `u16 n`, then per pair `u8` key length, key, `u16` value
//   length, value, in the map's (sorted) order; at most 8192 bytes in all and 64 pairs; DecodeRecord refuses a repeated
//   key. EncodeRecord gives an empty vector past a bound (an empty Record encodes to 2 bytes, never to an empty one).
//
// Every function is pure (no state, no network, no disk): safe on any thread.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "rp_meet.h"

namespace doa4::rpo::wire {

inline constexpr uint16_t kProto = 3;
inline constexpr uint32_t kMagicTcp = 0x4F523444;  // "D4RO" on the wire
inline constexpr uint32_t kMagicUdp = 0x4D523444;  // "D4RM" on the wire
inline constexpr uint8_t kUdpVersion = 1;
inline constexpr uint32_t kMaxFrame = 65535;                  // largest frame `len`
inline constexpr size_t kFrameOverhead = 1 + 4 + 16;          // what `len` counts besides the body
inline constexpr size_t kMaxFrameBody = kMaxFrame - kFrameOverhead;
inline constexpr uint8_t kDirClient = 0x43;  // 'C'
inline constexpr uint8_t kDirServer = 0x53;  // 'S'

// Bounds (WIRE.md W1, W2).
inline constexpr size_t kMaxBuildId = 32;
inline constexpr size_t kMaxRefuseText = 120;
inline constexpr size_t kMaxName = 15;
inline constexpr size_t kMaxRecord = 8192;
inline constexpr size_t kMaxQos = 4096;
inline constexpr size_t kMaxCatalog = 32768;
inline constexpr size_t kMaxProps = 64;
inline constexpr size_t kMaxBoardRows = 10;
inline constexpr size_t kMaxMembers = 16;
inline constexpr size_t kMaxSearchRooms = 25;
inline constexpr size_t kMaxPromos = 8, kMaxPromoIdLen = 32, kMaxPromoTextLen = 512;
inline constexpr uint16_t kMinZackCashPct = 100, kMaxZackCashPct = 1000;
inline constexpr uint8_t kMaxLobbyId = 10;
inline constexpr size_t kMaxEconomyBlob = 16384;
inline constexpr size_t kMaxTeamPlayers = 2;
inline constexpr size_t kMaxFriends = 100;
inline constexpr size_t kMaxFriendReqs = 50;
inline constexpr size_t kMaxFriendInvites = 32;
inline constexpr size_t kMaxFriendSearch = 20;
inline constexpr size_t kMaxU8Count = 255;
inline constexpr size_t kMaxGamePayload = 1210;
inline constexpr size_t kUdpHeader = 6;
inline constexpr size_t kHelloSize = 64;   // HELLO0 and HELLO1 are exactly this long
inline constexpr size_t kRelayHeader = 31;
inline constexpr size_t kProbePayload = 8;
inline constexpr size_t kMaxRecordPairs = 64;  // EncodeRecord / DecodeRecord

// TCP frame types.
inline constexpr uint8_t kTypeHello = 1, kTypeChallenge = 2, kTypeRefuse = 3, kTypeSignin = 4, kTypeWelcome = 5,
                         kTypeAck = 9, kTypeRoomCreate = 10, kTypeRoomCreated = 11, kTypeRoomSearch = 12,
                         kTypeRoomList = 13, kTypeRoomJoin = 14, kTypeRoomJoined = 15, kTypeRoomLeave = 16,
                         kTypeRoomDelete = 17, kTypeRoomStart = 18, kTypeRoomEnd = 19, kTypeRoomHeartbeat = 20,
                         kTypeCatalogSet = 21, kTypeRoomClaim = 22, kTypeStatsWrite = 30, kTypeStatsRead = 31, kTypeStats = 32,
                         kTypeBoardRead = 33, kTypeBoard = 34, kTypeRttReport = 40, kTypePing = 41, kTypePong = 42,
                         kTypeMembers = 50, kTypeRoomGone = 51, kTypeReplaced = 52, kTypeMemberCatalog = 53,
                         kTypePromoList = 60, kTypePromos = 61, kTypePromoClaim = 62, kTypePromoPresentClaim = 63,
                         kTypeMatchStart = 70, kTypeMatchResult = 71, kTypeMatchSettled = 72,
                         kTypeRoomBonusClaim = 73, kTypeEconomyGet = 74, kTypeEconomyState = 75,
                         kTypeEconomyMigrate = 76, kTypeEconomyBuy = 77, kTypeEconomyMilestone = 78,
                         kTypeEconomyEquip = 79,
                         kTypeFriendsSync = 80, kTypeFriendsState = 81, kTypeFriendSearch = 82,
                         kTypeFriendSearchResult = 83, kTypeFriendAction = 84, kTypeFriendActionResult = 85,
                         kTypePresenceSet = 86, kTypeFriendInvite = 87, kTypeFriendInviteResult = 88,
                         kTypeRoomLookup = 89, kTypeRoomLookupResult = 90, kTypeFriendPresencePush = 91,
                         kTypeFriendEventPush = 92, kTypeFriendInvitePush = 93,
                         kTypeConnTypeSet = 94, kTypeRoomProbeReq = 96, kTypeRoomProbeGrant = 97,
                         kTypeRoomJoinPing = 98, kTypeRoomRejoin = 99, kTypeMatchStartEx = 100;
// Member.Flags bits, connection types, and room reply statuses (proto 3 additive).
inline constexpr uint8_t kMemberFlagHost = 1u << 0, kMemberFlagConnMask = 0x06u,
                         kMemberFlagConnShift = 1u;
inline constexpr uint8_t kConnUnknown = 0, kConnWired = 1, kConnWifi = 2;
inline constexpr uint8_t kStatusFull = 4, kStatusPingTooHigh = 11, kStatusProbeRequired = 12;
// Promo flags and claim stages.
inline constexpr uint8_t kPromoFlagPopupPending = 1u << 0, kPromoFlagLobbyPending = 1u << 1,
                         kPromoFlagLobbyFallbackPick = 1u << 2, kPromoFlagPresentPending = 1u << 3;
inline constexpr uint8_t kPromoStagePopup = 1, kPromoStageLobby = 2;
// Match outcomes (MATCH_RESULT), settled statuses (MATCH_SETTLED), and economy flags (ECONOMY_STATE).
inline constexpr uint8_t kMatchOutcomeTeamAWin = 1, kMatchOutcomeTeamBWin = 2, kMatchOutcomeDraw = 3,
                         kMatchOutcomeForfeitByOther = 4, kMatchOutcomeForfeitBySelf = 5;
inline constexpr uint8_t kMatchStatusSettled = 0, kMatchStatusConflict = 1, kMatchStatusTimeout = 2,
                         kMatchStatusForfeit = 3;
inline constexpr uint8_t kEconomyFlagMigrated = 1u << 0, kEconomyFlagMigrationEligible = 1u << 1,
                         kEconomyFlagForceClearNewBadges = 1u << 2;
inline constexpr uint8_t kMatchStartFlagUnrankedAlpha = 1u << 0, kMatchStartFlagsMask = 0x01u;
// Friends, presence, invites, and room-lookup flags and enums (types 80..93).
inline constexpr uint8_t kFriendFlagOnline = 1u << 0, kFriendFlagInRoom = 1u << 1, kFriendFlagInMatch = 1u << 2,
                         kFriendFlagSameBuild = 1u << 3, kFriendFlagInviteOnly = 1u << 4,
                         kFriendFlagHasInvite = 1u << 5;
inline constexpr uint8_t kFriendRelationNone = 0, kFriendRelationFriend = 1, kFriendRelationOutgoing = 2,
                         kFriendRelationIncoming = 3;
inline constexpr uint8_t kFriendActionReqByName = 1, kFriendActionReqByNum = 2, kFriendActionAccept = 3,
                         kFriendActionDecline = 4, kFriendActionCancel = 5, kFriendActionRemove = 6,
                         kFriendActionAcceptAll = 7, kFriendActionDeclineAll = 8;
inline constexpr uint8_t kFriendActionStatusOk = 0, kFriendActionStatusAutoAccepted = 1,
                         kFriendActionStatusNotFound = 2, kFriendActionStatusSelf = 3,
                         kFriendActionStatusAlreadyFriend = 4, kFriendActionStatusAlreadyRequested = 5,
                         kFriendActionStatusListFull = 6, kFriendActionStatusTargetFull = 7,
                         kFriendActionStatusTooManyPending = 8, kFriendActionStatusGone = 9,
                         kFriendActionStatusInvalid = 10;
inline constexpr uint8_t kPrivacyAppearOffline = 1u << 0, kPrivacyInviteOnlyRooms = 1u << 1,
                         kPrivacyPersistOptions = 1u << 2;
inline constexpr uint8_t kFriendInviteStatusOk = 0, kFriendInviteStatusNotInRoom = 1, kFriendInviteStatusRoomFull = 2,
                         kFriendInviteStatusNotFriend = 3, kFriendInviteStatusOffline = 4,
                         kFriendInviteStatusAlreadyInRoom = 5, kFriendInviteStatusCooldown = 6;
inline constexpr uint8_t kRoomLookupStatusOk = 0, kRoomLookupStatusNoRoom = 1, kRoomLookupStatusFull = 2,
                         kRoomLookupStatusInviteOnly = 3, kRoomLookupStatusWrongBuild = 4;
inline constexpr uint8_t kLookupFlagHasRoom = 1u << 0, kLookupFlagHasInvite = 1u << 1,
                         kLookupFlagInviteOnly = 1u << 2;
inline constexpr uint8_t kFriendEventReqReceived = 1, kFriendEventReqAccepted = 2, kFriendEventReqDeclined = 3,
                         kFriendEventReqCancelled = 4, kFriendEventFriendRemoved = 5;
// UDP datagram kinds.
inline constexpr uint8_t kKindHello0 = 1, kKindCookie = 2, kKindHello1 = 3, kKindHelloOk = 4, kKindPing = 5,
                         kKindPong = 6, kKindRelay = 7, kKindDirect = 8, kKindPreProbe = 9, kKindPrePong = 10;

using Sid = std::array<uint8_t, 8>;
using Token = std::array<uint8_t, 16>;
using Bytes = std::vector<uint8_t>;

// ---- shared pieces ----
struct Prop {  // PROP
  uint16_t prop_id = 0;
  uint8_t op = 0;    // 0 set, 1 sum (0 in every reply)
  uint8_t type = 0;  // 1 int32, 2 int64, 3 double
  std::array<uint8_t, 8> raw{};
};
struct View {  // VIEW; 0 props = "no row"
  uint32_t view_id = 0;
  std::vector<Prop> props;  // 0 to 64
};
struct BoardRow {
  uint32_t rank = 0;
  uint64_t xuid = 0;
  std::string name;         // str15
  std::vector<Prop> props;  // 0 to 64
};
struct BoardPage {  // BOARDPAGE
  uint32_t view_id = 0;
  uint16_t rating_prop = 0;
  uint32_t total = 0;
  std::vector<BoardRow> rows;  // 0 to 10
};
struct Member {  // MEMBER
  uint32_t number = 0;
  uint64_t xuid = 0;
  std::string name;  // str15
  uint8_t flags = 0;  // bit 0 = host, bits 1..2 = conn type (0..2)
  std::array<uint8_t, 4> ip{};
  uint16_t port = 0;
};
struct RoomEntry {  // one room of a ROOM_LIST
  Sid sid{};
  uint32_t host_number = 0;
  uint8_t filled = 0;
  uint8_t total = 0;
  uint16_t host_rtt_ms = 0;
  uint8_t verdict = 0;
  Bytes record;  // blob16(8192)
  Bytes qos;     // blob16(4096)
  bool operator==(const RoomEntry&) const = default;
};

// ---- W1 handshake ----
struct Hello {  // 1; the magic is written and checked by the codec
  uint16_t proto = 0;
  std::string build_id;  // str32
  std::array<uint8_t, 32> client_eph{};
  std::array<uint8_t, 16> client_nonce{};
};
struct Challenge {  // 2
  std::array<uint8_t, 32> server_eph{};
  std::array<uint8_t, 16> server_nonce{};
  std::array<uint8_t, 64> sig{};
};
struct Refuse {  // 3
  uint8_t code = 0;
  std::string text;  // str120, any byte decodes
};
struct Signin {  // 4
  std::array<uint8_t, 32> pubkey{};
  std::string name;  // str15
  uint8_t has_fp = 0;
  std::array<uint8_t, 32> fp{};
  std::array<uint8_t, 64> sig{};
};
struct Welcome {  // 5
  uint32_t number = 0;
  uint64_t xuid = 0;
  Token udp_ticket{};
  uint16_t udp_port = 0;
  uint8_t heartbeat_s = 0;
  std::vector<View> views;        // 0 to 255
  std::vector<BoardPage> boards;  // 0 to 255
};

// ---- W1 requests and replies ----
struct Ack {  // 9
  uint32_t req = 0;
  uint8_t status = 0;
};
struct RoomCreate {  // 10
  Sid sid{};
  uint8_t public_slots = 0;
  uint8_t private_slots = 0;
  uint8_t has_token = 0;  // 0 or 1
  Token token{};          // zero when has_token is 0
  Bytes record;           // blob16(8192)
  Bytes qos;              // blob16(4096)
};
struct RoomCreated {  // 11
  uint32_t req = 0;
  uint8_t status = 0;
  Token token{};
};
struct RoomSearch {  // 12
  uint8_t max = 0;  // 1 to 25
};
struct RoomList {  // 13
  uint32_t req = 0;
  std::vector<RoomEntry> rooms;  // 0 to 255 (the game cuts to 25 after decoding, Task 14)
};
struct RoomJoin {  // 14
  Sid sid{};
};
struct RoomJoined {  // 15
  uint32_t req = 0;
  uint8_t status = 0;
  Token token{};
};
struct RoomLeave {  // 16
  Sid sid{};
};
struct RoomDelete {  // 17
  Sid sid{};
};
struct RoomStart {  // 18
  Sid sid{};
};
struct RoomEnd {  // 19
  Sid sid{};
};
struct RoomHeartbeat {  // 20
  Sid sid{};
  uint8_t filled = 0;
  Bytes qos;  // blob16(4096), length 0 = unchanged
};
struct CatalogSet {  // 21
  Bytes catalog;  // blob16(32768)
  bool operator==(const CatalogSet&) const = default;
};
struct RoomClaim {  // 22
  Sid sid{};
  uint8_t public_slots = 0;
  uint8_t private_slots = 0;
  Bytes record;  // blob16(8192)
  Bytes qos;     // blob16(4096)
  bool operator==(const RoomClaim&) const = default;
};
struct StatsWrite {  // 30
  std::array<uint8_t, 16> write_id{};
  uint64_t xuid = 0;
  std::vector<View> views;  // 0 to 255
};
struct StatsRead {  // 31
  uint64_t xuid = 0;
  std::vector<uint32_t> view_ids;  // 0 to 255
};
struct Stats {  // 32
  uint32_t req = 0;
  std::vector<View> views;  // 0 to 255
};
struct BoardRead {  // 33
  uint32_t view_id = 0;
  uint16_t rating_prop = 0;
  uint8_t mode = 0;  // 0 from rank, 1 around xuid (any value decodes)
  uint32_t start_rank = 0;
  uint64_t xuid = 0;
  uint8_t rows = 0;  // 1 to 10
};
struct Board {  // 34
  uint32_t req = 0;
  BoardPage page;
};
struct RttReport {  // 40
  uint16_t server_rtt_ms = 0;
};
struct Ping {};  // 41, empty
struct Pong {    // 42
  uint32_t req = 0;
};
struct Members {  // 50
  Sid sid{};
  Token token{};
  uint8_t verdict = 0;
  std::vector<Member> members;  // 1 to 16
  // WIRE.md: 1 = same custom costume set, any other value = sets differ. No M1 game code reads it (plan D24).
  bool SameSet() const { return verdict == 1; }
};
struct RoomGone {  // 51
  Sid sid{};
  uint8_t reason = 0;  // 1 expired, 2 deleted by host (any value decodes)
};
struct Replaced {};  // 52, empty
struct MemberCatalog {  // 53
  Sid sid{};
  uint32_t number = 0;
  Bytes catalog;  // blob16(32768)
  bool operator==(const MemberCatalog&) const = default;
};
struct PromoList {  // 60, empty
  bool operator==(const PromoList&) const = default;
};
struct PromoItem {
  std::string id;
  uint8_t flags = 0;
  uint32_t zack_cash = 0;
  uint8_t lobby_id = 0;
  std::string popup_text;
  std::string nikki_grant_text;
  std::string nikki_pick_text;
  bool operator==(const PromoItem&) const = default;
};
struct Promos {  // 61
  uint16_t zack_cash_pct = kMinZackCashPct;
  std::vector<PromoItem> items;
  bool operator==(const Promos&) const = default;
};
struct PromoClaim {  // 62
  std::string id;
  uint8_t stage = 0;
  uint8_t lobby_id = 0;
  bool operator==(const PromoClaim&) const = default;
};
struct PromoPresentClaim {  // 63
  std::string id;
  Bytes owned_z;  // blob16(16384); empty allowed for silent claim
  bool operator==(const PromoPresentClaim&) const = default;
};

// ---- match attestation & economy (proto 3) ----
struct MatchStart {  // 70
  Sid sid{};
  uint32_t match_seq = 0;
  uint8_t track = 0;
  uint8_t mode = 0;
  uint8_t rounds = 0;
  std::vector<uint64_t> team_a;  // 1 to 2
  std::vector<uint64_t> team_b;  // 1 to 2
  bool operator==(const MatchStart&) const = default;
};
struct MatchResult {  // 71
  Sid sid{};
  uint32_t match_seq = 0;
  uint8_t outcome = 0;
  bool operator==(const MatchResult&) const = default;
};
struct MatchSettled {  // 72; match_seq == 0 for ROOM_BONUS_CLAIM
  Sid sid{};
  uint32_t match_seq = 0;
  uint8_t track = 0;
  uint8_t status = 0;
  int64_t new_gp = 0;
  int64_t gp_delta = 0;
  uint64_t new_cash = 0;
  uint64_t cash_delta = 0;
  bool operator==(const MatchSettled&) const = default;
};
struct RoomBonusClaim {  // 73
  Sid sid{};
  uint8_t track = 0;
  uint8_t mode = 0;
  uint8_t rounds = 0;
  bool operator==(const RoomBonusClaim&) const = default;
};
struct EconomyGet {  // 74, empty
  bool operator==(const EconomyGet&) const = default;
};
struct EconomyState {  // 75
  uint32_t req = 0;
  uint8_t flags = 0;
  uint32_t reset_epoch = 0;
  int64_t gp_0e = 0;
  int64_t gp_0f = 0;
  uint64_t zack_cash = 0;
  uint64_t playtime_sec = 0;
  uint64_t milestone_sec = 0;
  Bytes owned_z;  // blob16(16384)
  Bytes equip_z;  // blob16(16384)
  bool operator==(const EconomyState&) const = default;
};
struct EconomyMigrate {  // 76
  uint64_t zack_cash = 0;
  uint64_t playtime_sec = 0;
  uint64_t milestone_sec = 0;
  Bytes owned_z;  // blob16(16384)
  Bytes equip_z;  // blob16(16384)
  bool operator==(const EconomyMigrate&) const = default;
};
struct EconomyBuy {  // 77
  uint64_t cost = 0;
  uint8_t is_free_starter = 0;
  Bytes owned_z;  // blob16(16384)
  bool operator==(const EconomyBuy&) const = default;
};
struct EconomyMilestone {  // 78
  Bytes owned_z;  // blob16(16384)
  bool operator==(const EconomyMilestone&) const = default;
};
struct EconomyEquip {  // 79
  Bytes equip_z;  // blob16(16384)
  bool operator==(const EconomyEquip&) const = default;
};

// ---- friends, presence, invites & room lookup (types 80..93) ----
struct FriendEntry {
  uint32_t number = 0;
  uint64_t xuid = 0;
  std::string name;  // str15
  uint8_t flags = 0;
  uint8_t activity = 0;
  Sid sid{};
  uint8_t pub_slots = 0;
  uint8_t priv_slots = 0;
  uint8_t filled_pub = 0;
  uint8_t filled_priv = 0;
  uint8_t effective_cap = 0;
  bool operator==(const FriendEntry&) const = default;
};
struct FriendReqEntry {
  uint32_t number = 0;
  std::string name;  // str15
  bool operator==(const FriendReqEntry&) const = default;
};
struct FriendInviteEntry {
  Sid sid{};
  uint32_t inviter_number = 0;
  std::string inviter_name;  // str15
  uint8_t pub_slots = 0;
  uint8_t priv_slots = 0;
  uint8_t filled_pub = 0;
  uint8_t filled_priv = 0;
  uint8_t effective_cap = 0;
  uint16_t expires_s = 0;
  bool operator==(const FriendInviteEntry&) const = default;
};
struct FriendSearchHit {
  uint32_t number = 0;
  std::string name;  // str15
  uint8_t relation = 0;
  bool operator==(const FriendSearchHit&) const = default;
};
struct FriendsSync {  // 80, empty
  bool operator==(const FriendsSync&) const = default;
};
struct FriendsState {  // 81
  uint32_t req = 0;
  uint8_t privacy_flags = 0;
  std::vector<FriendEntry> friends;        // 0 to 100
  std::vector<FriendReqEntry> incoming;    // 0 to 50
  std::vector<FriendReqEntry> outgoing;    // 0 to 50
  std::vector<FriendInviteEntry> invites;  // 0 to 32
  bool operator==(const FriendsState&) const = default;
};
struct FriendSearch {  // 82
  std::string prefix;  // str15
  bool operator==(const FriendSearch&) const = default;
};
struct FriendSearchResult {  // 83
  uint32_t req = 0;
  std::vector<FriendSearchHit> hits;  // 0 to 20
  bool operator==(const FriendSearchResult&) const = default;
};
struct FriendAction {  // 84
  uint8_t op = 0;
  uint32_t target_number = 0;
  std::string target_name;  // str15
  bool operator==(const FriendAction&) const = default;
};
struct FriendActionResult {  // 85
  uint32_t req = 0;
  uint8_t status = 0;
  uint32_t target_number = 0;
  std::string target_name;  // str15
  bool operator==(const FriendActionResult&) const = default;
};
struct PresenceSet {  // 86
  uint8_t activity = 0;
  uint8_t privacy_flags = 0;
  bool operator==(const PresenceSet&) const = default;
};
struct FriendInvite {  // 87
  Sid sid{};
  uint32_t target_number = 0;
  bool operator==(const FriendInvite&) const = default;
};
struct FriendInviteResult {  // 88
  uint32_t req = 0;
  uint8_t status = 0;
  uint8_t sent_count = 0;
  bool operator==(const FriendInviteResult&) const = default;
};
struct RoomLookup {  // 89
  Sid sid{};
  bool operator==(const RoomLookup&) const = default;
};
struct RoomLookupResult {  // 90
  uint32_t req = 0;
  uint8_t status = 0;
  uint8_t flags = 0;
  uint8_t pub_slots = 0;
  uint8_t priv_slots = 0;
  uint8_t filled_pub = 0;
  uint8_t filled_priv = 0;
  uint8_t effective_cap = 0;
  std::optional<RoomEntry> room;  // present iff (flags & kLookupFlagHasRoom) != 0
  bool operator==(const RoomLookupResult&) const = default;
};
struct FriendPresencePush {  // 91
  FriendEntry entry;
  bool operator==(const FriendPresencePush&) const = default;
};
struct FriendEventPush {  // 92
  uint8_t event = 0;
  uint32_t number = 0;
  std::string name;  // str15
  bool operator==(const FriendEventPush&) const = default;
};
struct FriendInvitePush {  // 93
  FriendInviteEntry invite;
  bool operator==(const FriendInvitePush&) const = default;
};

// ---- connection type, pre-join ping probe & room rejoin (types 94, 96..99) ----
struct ConnTypeSet {  // 94
  uint8_t conn_type = 0;  // 0..2
  bool operator==(const ConnTypeSet&) const = default;
};
struct RoomProbeReq {  // 96
  Sid sid{};
  bool operator==(const RoomProbeReq&) const = default;
};
struct RoomProbeGrant {  // 97
  uint32_t req = 0;
  uint8_t status = 0;
  uint16_t max_ping_ms = 0;
  uint32_t host_number = 0;
  std::array<uint8_t, 4> host_ip{};
  uint16_t host_port = 0;
  Token probe_token{};
  bool operator==(const RoomProbeGrant&) const = default;
};
struct RoomJoinPing {  // 98
  Sid sid{};
  Token probe_token{};
  uint16_t measured_rtt_ms = 0;
  uint8_t path = 0;  // 0=none, 1=relay, 2=direct
  bool operator==(const RoomJoinPing&) const = default;
};
struct RoomRejoin {  // 99
  Sid sid{};
  Token token{};
  bool operator==(const RoomRejoin&) const = default;
};
struct MatchStartEx {  // 100
  Sid sid{};
  uint32_t match_seq = 0;
  uint8_t track = 0;
  uint8_t mode = 0;
  uint8_t rounds = 0;
  std::vector<uint64_t> team_a;  // 1 to 2
  std::vector<uint64_t> team_b;  // 1 to 2
  uint8_t flags = 0;
  bool operator==(const MatchStartEx&) const = default;
};

// ---- W2 room side (each encodes and decodes with its 6-byte header) ----
struct Hello0 {  // 1, exactly 64 bytes, zero padding
  uint32_t number = 0;
};
struct Cookie {  // 2
  std::array<uint8_t, 16> cookie{};
};
struct Hello1 {  // 3, exactly 64 bytes, zero padding
  uint32_t number = 0;
  std::array<uint8_t, 16> cookie{};
  uint32_t counter = 0;
  std::array<uint8_t, 16> mac{};
};
struct HelloOk {  // 4
  uint32_t counter = 0;
  std::array<uint8_t, 4> ip{};
  uint16_t port = 0;
};
struct UdpPing {  // 5
  uint32_t number = 0;
  uint32_t t_ms = 0;
  std::array<uint8_t, 16> mac{};
};
struct UdpPong {  // 6
  uint32_t t_ms = 0;
};
struct Relay {  // 7; payload = the rest of the datagram, at most 1210 bytes
  Token token{};
  uint32_t from = 0;
  uint32_t to = 0;
  uint8_t chan = 0;
  Bytes payload;
  // WIRE.md W2's channel rule: chan 0 carries 1 to 1210 bytes, chan 1 and 2 exactly 8; no other channel exists.
  bool PayloadFits() const;
};
struct Direct {  // 8; the same body as RELAY
  Token token{};
  uint32_t from = 0;
  uint32_t to = 0;
  uint8_t chan = 0;
  Bytes payload;
  bool PayloadFits() const;
};
struct PreProbe {  // 9, exact 44-byte datagram
  Token probe_token{};
  uint32_t from = 0;
  uint32_t to = 0;
  uint32_t id = 0;
  uint32_t t_ms = 0;
  std::array<uint8_t, 4> peer_ip{};
  uint16_t peer_port = 0;
  bool operator==(const PreProbe&) const = default;
};
struct PrePong {  // 10, exact 38-byte datagram
  Token probe_token{};
  uint32_t from = 0;
  uint32_t to = 0;
  uint32_t id = 0;
  uint32_t t_ms = 0;
  bool operator==(const PrePong&) const = default;
};

// ---- encoders (empty vector = a value past a bound: not sent) ----
Bytes Encode(const Hello&);
Bytes Encode(const Challenge&);
Bytes Encode(const Refuse&);
Bytes Encode(const Signin&);
Bytes Encode(const Welcome&);
Bytes Encode(const Ack&);
Bytes Encode(const RoomCreate&);
Bytes Encode(const RoomCreated&);
Bytes Encode(const RoomSearch&);
Bytes Encode(const RoomList&);
Bytes Encode(const RoomJoin&);
Bytes Encode(const RoomJoined&);
Bytes Encode(const RoomLeave&);
Bytes Encode(const RoomDelete&);
Bytes Encode(const RoomStart&);
Bytes Encode(const RoomEnd&);
Bytes Encode(const RoomHeartbeat&);
Bytes Encode(const CatalogSet&);
Bytes Encode(const RoomClaim&);
Bytes Encode(const StatsWrite&);
Bytes Encode(const StatsRead&);
Bytes Encode(const Stats&);
Bytes Encode(const BoardRead&);
Bytes Encode(const Board&);
Bytes Encode(const RttReport&);
Bytes Encode(const Ping&);
Bytes Encode(const Pong&);
Bytes Encode(const Members&);
Bytes Encode(const RoomGone&);
Bytes Encode(const Replaced&);
Bytes Encode(const MemberCatalog&);
Bytes Encode(const PromoList&);
Bytes Encode(const Promos&);
Bytes Encode(const PromoClaim&);
Bytes Encode(const PromoPresentClaim&);
Bytes Encode(const MatchStart&);
Bytes Encode(const MatchResult&);
Bytes Encode(const MatchSettled&);
Bytes Encode(const RoomBonusClaim&);
Bytes Encode(const EconomyGet&);
Bytes Encode(const EconomyState&);
Bytes Encode(const EconomyMigrate&);
Bytes Encode(const EconomyBuy&);
Bytes Encode(const EconomyMilestone&);
Bytes Encode(const EconomyEquip&);
Bytes Encode(const FriendsSync&);
Bytes Encode(const FriendsState&);
Bytes Encode(const FriendSearch&);
Bytes Encode(const FriendSearchResult&);
Bytes Encode(const FriendAction&);
Bytes Encode(const FriendActionResult&);
Bytes Encode(const PresenceSet&);
Bytes Encode(const FriendInvite&);
Bytes Encode(const FriendInviteResult&);
Bytes Encode(const RoomLookup&);
Bytes Encode(const RoomLookupResult&);
Bytes Encode(const FriendPresencePush&);
Bytes Encode(const FriendEventPush&);
Bytes Encode(const FriendInvitePush&);
Bytes Encode(const ConnTypeSet&);
Bytes Encode(const RoomProbeReq&);
Bytes Encode(const RoomProbeGrant&);
Bytes Encode(const RoomJoinPing&);
Bytes Encode(const RoomRejoin&);
Bytes Encode(const MatchStartEx&);
Bytes Encode(const Hello0&);
Bytes Encode(const Cookie&);
Bytes Encode(const Hello1&);
Bytes Encode(const HelloOk&);
Bytes Encode(const UdpPing&);
Bytes Encode(const UdpPong&);
Bytes Encode(const Relay&);
Bytes Encode(const Direct&);
Bytes Encode(const PreProbe&);
Bytes Encode(const PrePong&);

// ---- decoders (nullopt = malformed: dropped or the connection closed) ----
std::optional<Hello> DecodeHello(std::span<const uint8_t>);
std::optional<Challenge> DecodeChallenge(std::span<const uint8_t>);
std::optional<Refuse> DecodeRefuse(std::span<const uint8_t>);
std::optional<Signin> DecodeSignin(std::span<const uint8_t>);
std::optional<Welcome> DecodeWelcome(std::span<const uint8_t>);
std::optional<Ack> DecodeAck(std::span<const uint8_t>);
std::optional<RoomCreate> DecodeRoomCreate(std::span<const uint8_t>);
std::optional<RoomCreated> DecodeRoomCreated(std::span<const uint8_t>);
std::optional<RoomSearch> DecodeRoomSearch(std::span<const uint8_t>);
std::optional<RoomList> DecodeRoomList(std::span<const uint8_t>);
std::optional<RoomJoin> DecodeRoomJoin(std::span<const uint8_t>);
std::optional<RoomJoined> DecodeRoomJoined(std::span<const uint8_t>);
std::optional<RoomLeave> DecodeRoomLeave(std::span<const uint8_t>);
std::optional<RoomDelete> DecodeRoomDelete(std::span<const uint8_t>);
std::optional<RoomStart> DecodeRoomStart(std::span<const uint8_t>);
std::optional<RoomEnd> DecodeRoomEnd(std::span<const uint8_t>);
std::optional<RoomHeartbeat> DecodeRoomHeartbeat(std::span<const uint8_t>);
std::optional<CatalogSet> DecodeCatalogSet(std::span<const uint8_t>);
std::optional<RoomClaim> DecodeRoomClaim(std::span<const uint8_t>);
std::optional<StatsWrite> DecodeStatsWrite(std::span<const uint8_t>);
std::optional<StatsRead> DecodeStatsRead(std::span<const uint8_t>);
std::optional<Stats> DecodeStats(std::span<const uint8_t>);
std::optional<BoardRead> DecodeBoardRead(std::span<const uint8_t>);
std::optional<Board> DecodeBoard(std::span<const uint8_t>);
std::optional<RttReport> DecodeRttReport(std::span<const uint8_t>);
std::optional<Ping> DecodePing(std::span<const uint8_t>);
std::optional<Pong> DecodePong(std::span<const uint8_t>);
std::optional<Members> DecodeMembers(std::span<const uint8_t>);
std::optional<RoomGone> DecodeRoomGone(std::span<const uint8_t>);
std::optional<Replaced> DecodeReplaced(std::span<const uint8_t>);
std::optional<MemberCatalog> DecodeMemberCatalog(std::span<const uint8_t>);
std::optional<PromoList> DecodePromoList(std::span<const uint8_t>);
std::optional<Promos> DecodePromos(std::span<const uint8_t>);
std::optional<PromoClaim> DecodePromoClaim(std::span<const uint8_t>);
std::optional<PromoPresentClaim> DecodePromoPresentClaim(std::span<const uint8_t>);
std::optional<MatchStart> DecodeMatchStart(std::span<const uint8_t>);
std::optional<MatchResult> DecodeMatchResult(std::span<const uint8_t>);
std::optional<MatchSettled> DecodeMatchSettled(std::span<const uint8_t>);
std::optional<RoomBonusClaim> DecodeRoomBonusClaim(std::span<const uint8_t>);
std::optional<EconomyGet> DecodeEconomyGet(std::span<const uint8_t>);
std::optional<EconomyState> DecodeEconomyState(std::span<const uint8_t>);
std::optional<EconomyMigrate> DecodeEconomyMigrate(std::span<const uint8_t>);
std::optional<EconomyBuy> DecodeEconomyBuy(std::span<const uint8_t>);
std::optional<EconomyMilestone> DecodeEconomyMilestone(std::span<const uint8_t>);
std::optional<EconomyEquip> DecodeEconomyEquip(std::span<const uint8_t>);
std::optional<FriendsSync> DecodeFriendsSync(std::span<const uint8_t>);
std::optional<FriendsState> DecodeFriendsState(std::span<const uint8_t>);
std::optional<FriendSearch> DecodeFriendSearch(std::span<const uint8_t>);
std::optional<FriendSearchResult> DecodeFriendSearchResult(std::span<const uint8_t>);
std::optional<FriendAction> DecodeFriendAction(std::span<const uint8_t>);
std::optional<FriendActionResult> DecodeFriendActionResult(std::span<const uint8_t>);
std::optional<PresenceSet> DecodePresenceSet(std::span<const uint8_t>);
std::optional<FriendInvite> DecodeFriendInvite(std::span<const uint8_t>);
std::optional<FriendInviteResult> DecodeFriendInviteResult(std::span<const uint8_t>);
std::optional<RoomLookup> DecodeRoomLookup(std::span<const uint8_t>);
std::optional<RoomLookupResult> DecodeRoomLookupResult(std::span<const uint8_t>);
std::optional<FriendPresencePush> DecodeFriendPresencePush(std::span<const uint8_t>);
std::optional<FriendEventPush> DecodeFriendEventPush(std::span<const uint8_t>);
std::optional<FriendInvitePush> DecodeFriendInvitePush(std::span<const uint8_t>);
std::optional<ConnTypeSet> DecodeConnTypeSet(std::span<const uint8_t>);
std::optional<RoomProbeReq> DecodeRoomProbeReq(std::span<const uint8_t>);
std::optional<RoomProbeGrant> DecodeRoomProbeGrant(std::span<const uint8_t>);
std::optional<RoomJoinPing> DecodeRoomJoinPing(std::span<const uint8_t>);
std::optional<RoomRejoin> DecodeRoomRejoin(std::span<const uint8_t>);
std::optional<MatchStartEx> DecodeMatchStartEx(std::span<const uint8_t>);
std::optional<Hello0> DecodeHello0(std::span<const uint8_t>);
std::optional<Cookie> DecodeCookie(std::span<const uint8_t>);
std::optional<Hello1> DecodeHello1(std::span<const uint8_t>);
std::optional<HelloOk> DecodeHelloOk(std::span<const uint8_t>);
std::optional<UdpPing> DecodeUdpPing(std::span<const uint8_t>);
std::optional<UdpPong> DecodeUdpPong(std::span<const uint8_t>);
std::optional<Relay> DecodeRelay(std::span<const uint8_t>);
std::optional<Direct> DecodeDirect(std::span<const uint8_t>);
std::optional<PreProbe> DecodePreProbe(std::span<const uint8_t>);
std::optional<PrePong> DecodePrePong(std::span<const uint8_t>);

// ---- W1 frames ----
enum class FrameError {
  kNone,   // accepted
  kShort,  // fewer than the 4 bytes of `len`
  kLen,    // len below 21 or above 65535, or not the number of bytes after it
  kMac,    // wrong mac (with an empty key: not 16 zero bytes)
  kSeq,    // seq is not want_seq
};
struct FrameView {
  uint8_t type = 0;
  uint32_t seq = 0;
  std::span<const uint8_t> body;  // points into the bytes given to Unframe
};
// One whole frame. Empty key = the zero mac; otherwise mac16(key, dir | seq | type | body). A body over
// kMaxFrameBody gives an empty vector.
Bytes Frame(std::span<const uint8_t> key, uint8_t dir, uint8_t type, uint32_t seq, std::span<const uint8_t> body);
// `bytes` is exactly one whole frame (len included). Checks len, then the mac, then the seq (the Go ReadFrame's order).
// On refusal returns nullopt and sets *error (when given); on success *error is kNone.
std::optional<FrameView> Unframe(std::span<const uint8_t> key, uint8_t dir, uint32_t want_seq,
                                 std::span<const uint8_t> bytes, FrameError* error);

// ---- rp::meet::Record as a blob ----
Bytes EncodeRecord(const rp::meet::Record&);
std::optional<rp::meet::Record> DecodeRecord(std::span<const uint8_t>);

}  // namespace doa4::rpo::wire

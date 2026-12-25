package wire

import (
	"bytes"
	"crypto/hmac"
	"crypto/sha512"
	"encoding/binary"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"reflect"
	"strings"
	"testing"
)

// ---- fixture helpers -------------------------------------------------------

// seqBytes returns n bytes counting up from start, so neighbouring fields of
// the same width never hold equal bytes.
func seqBytes(n int, start byte) []byte {
	b := make([]byte, n)
	for i := range b {
		b[i] = start + byte(i)
	}
	return b
}

func a4(s byte) (a [4]byte)   { copy(a[:], seqBytes(4, s)); return }
func a8(s byte) (a [8]byte)   { copy(a[:], seqBytes(8, s)); return }
func a16(s byte) (a [16]byte) { copy(a[:], seqBytes(16, s)); return }
func a32(s byte) (a [32]byte) { copy(a[:], seqBytes(32, s)); return }
func a64(s byte) (a [64]byte) { copy(a[:], seqBytes(64, s)); return }

func mustHex(t testing.TB, s string) []byte {
	t.Helper()
	b, err := hex.DecodeString(s)
	if err != nil {
		t.Fatalf("bad hex literal %q: %v", s, err)
	}
	return b
}

// The UDP ticket the samples' macs are computed with (the vector file carries it).
var sampleTicket = a16(0xE7)

// sample is one message with every field set to a non-zero value, plus its decoder.
type sample struct {
	name   string
	side   string // "tcp" or "udp"
	typ    uint8  // TCP type or UDP kind, as WIRE.md numbers them
	msg    encoder
	decode func([]byte) (any, error)
	extra  [][2]string // extra vector fields (name, hex), e.g. the UDP ticket
}

func dec[T any](f func([]byte) (T, error)) func([]byte) (any, error) {
	return func(b []byte) (any, error) { v, err := f(b); return v, err }
}

func sampleView() View {
	return View{ViewId: 0x11223344, Props: []Prop{
		{PropId: 0x0102, Op: 1, Type: 3, Raw: a8(0x10)},
		{PropId: 0x0304, Op: 0, Type: 2, Raw: a8(0x20)},
	}}
}

func sampleBoardPage() BoardPage {
	return BoardPage{ViewId: 0x55667788, RatingProp: 0x0A0B, Total: 0x01020304, Rows: []BoardRow{
		{Rank: 0x00000007, Xuid: 0x0009000000010203, Name: "Alpha", Props: []Prop{{PropId: 0x0506, Op: 0, Type: 1, Raw: a8(0x30)}}},
		{Rank: 0x00000008, Xuid: 0x0009000000040506, Name: "Bravo"},
	}}
}

func samples() []sample {
	hello1 := Hello1{Number: 0x00123456, Cookie: a16(0x23), Counter: 0x00000042}
	hello1.Mac = Hello1Mac(sampleTicket, hello1.Number, hello1.Cookie, hello1.Counter)
	uping := UdpPing{Number: 0x00123456, TMs: 0x0001E240}
	uping.Mac = UdpPingMac(sampleTicket, uping.Number, uping.TMs)
	ticketExtra := [][2]string{{"udp_ticket", hex.EncodeToString(sampleTicket[:])}}

	return []sample{
		// W1 handshake
		{name: "hello", side: "tcp", typ: 1, msg: Hello{Proto: Proto, BuildId: "d4ro-build-0001", ClientEph: a32(0x40), ClientNonce: a16(0x80)}, decode: dec(UnmarshalHello)},
		{name: "challenge", side: "tcp", typ: 2, msg: Challenge{ServerEph: a32(0x21), ServerNonce: a16(0x61), Sig: a64(0x91)}, decode: dec(UnmarshalChallenge)},
		{name: "refuse", side: "tcp", typ: 3, msg: Refuse{Code: 3, Text: "server full, try later"}, decode: dec(UnmarshalRefuse)},
		{name: "signin", side: "tcp", typ: 4, msg: Signin{Pubkey: a32(0x31), Name: "Player One", HasFp: 1, Fp: a32(0x51), Sig: a64(0x71)}, decode: dec(UnmarshalSignin)},
		{name: "welcome", side: "tcp", typ: 5, msg: Welcome{Number: 0x00ABCD01, Xuid: 0x0009000000ABCD01, UdpTicket: a16(0xA1), UdpPort: 7400, HeartbeatS: 20,
			Views: []View{sampleView()}, Boards: []BoardPage{sampleBoardPage()}}, decode: dec(UnmarshalWelcome)},
		// W1 requests
		{name: "ack", side: "tcp", typ: 9, msg: Ack{Req: 0x01020304, Status: 7}, decode: dec(UnmarshalAck)},
		{name: "room_create", side: "tcp", typ: 10, msg: RoomCreate{Sid: a8(0x11), PublicSlots: 2, PrivateSlots: 5, HasToken: 1, Token: a16(0xB1),
			Record: seqBytes(40, 0x01), Qos: seqBytes(12, 0xC1)}, decode: dec(UnmarshalRoomCreate)},
		{name: "room_create_no_token", side: "tcp", typ: 10, msg: RoomCreate{Sid: a8(0x19), PublicSlots: 1, PrivateSlots: 3, HasToken: 0,
			Record: seqBytes(9, 0x31), Qos: seqBytes(4, 0xD1)}, decode: dec(UnmarshalRoomCreate)},
		{name: "room_created", side: "tcp", typ: 11, msg: RoomCreated{Req: 0x0A0B0C0D, Status: 4, Token: a16(0xD1)}, decode: dec(UnmarshalRoomCreated)},
		{name: "room_search", side: "tcp", typ: 12, msg: RoomSearch{Max: 9}, decode: dec(UnmarshalRoomSearch)},
		{name: "room_list", side: "tcp", typ: 13, msg: RoomList{Req: 0x31323334, Rooms: []RoomEntry{
			{Sid: a8(0x21), HostNumber: 0x00010203, Filled: 1, Total: 2, HostRttMs: 0x0123, Verdict: 2, Record: seqBytes(5, 0x41), Qos: seqBytes(3, 0x51)},
			{Sid: a8(0x29), HostNumber: 0x00040506, Filled: 3, Total: 4, HostRttMs: 0x0456, Verdict: 1, Record: seqBytes(6, 0x61), Qos: seqBytes(2, 0x71)},
		}}, decode: dec(UnmarshalRoomList)},
		{name: "room_join", side: "tcp", typ: 14, msg: RoomJoin{Sid: a8(0x31)}, decode: dec(UnmarshalRoomJoin)},
		{name: "room_joined", side: "tcp", typ: 15, msg: RoomJoined{Req: 0x41424344, Status: 5, Token: a16(0xE1)}, decode: dec(UnmarshalRoomJoined)},
		{name: "room_leave", side: "tcp", typ: 16, msg: RoomLeave{Sid: a8(0x41)}, decode: dec(UnmarshalRoomLeave)},
		{name: "room_delete", side: "tcp", typ: 17, msg: RoomDelete{Sid: a8(0x51)}, decode: dec(UnmarshalRoomDelete)},
		{name: "room_start", side: "tcp", typ: 18, msg: RoomStart{Sid: a8(0x61)}, decode: dec(UnmarshalRoomStart)},
		{name: "room_end", side: "tcp", typ: 19, msg: RoomEnd{Sid: a8(0x71)}, decode: dec(UnmarshalRoomEnd)},
		{name: "room_heartbeat", side: "tcp", typ: 20, msg: RoomHeartbeat{Sid: a8(0x81), Filled: 2, Qos: seqBytes(7, 0x91)}, decode: dec(UnmarshalRoomHeartbeat)},
		{name: "catalog_set", side: "tcp", typ: 21, msg: CatalogSet{Catalog: seqBytes(12, 0xA1)}, decode: dec(UnmarshalCatalogSet)},
		{name: "room_claim", side: "tcp", typ: 22, msg: RoomClaim{Sid: a8(0x22), PublicSlots: 4, PrivateSlots: 2,
			Record: seqBytes(24, 0x15), Qos: seqBytes(8, 0xE1)}, decode: dec(UnmarshalRoomClaim)},
		{name: "stats_write", side: "tcp", typ: 30, msg: StatsWrite{WriteId: a16(0x12), Xuid: 0x0009000000ABCD02,
			Views: []View{sampleView(), {ViewId: 0x99AABBCC}}}, decode: dec(UnmarshalStatsWrite)},
		{name: "stats_read", side: "tcp", typ: 31, msg: StatsRead{Xuid: 0x0009000000ABCD03, ViewIds: []uint32{0x01020304, 0x05060708}}, decode: dec(UnmarshalStatsRead)},
		{name: "stats", side: "tcp", typ: 32, msg: Stats{Req: 0x51525354, Views: []View{sampleView()}}, decode: dec(UnmarshalStats)},
		{name: "board_read", side: "tcp", typ: 33, msg: BoardRead{ViewId: 0x0D0C0B0A, RatingProp: 0x0201, Mode: 1, StartRank: 0x00000105,
			Xuid: 0x0009000000ABCD04, Rows: 10}, decode: dec(UnmarshalBoardRead)},
		{name: "board", side: "tcp", typ: 34, msg: Board{Req: 0x61626364, Page: sampleBoardPage()}, decode: dec(UnmarshalBoard)},
		{name: "rtt_report", side: "tcp", typ: 40, msg: RttReport{ServerRttMs: 0x0456}, decode: dec(UnmarshalRttReport)},
		{name: "ping", side: "tcp", typ: 41, msg: Ping{}, decode: dec(UnmarshalPing)},
		{name: "pong", side: "tcp", typ: 42, msg: Pong{Req: 0x11121314}, decode: dec(UnmarshalPong)},
		{name: "members", side: "tcp", typ: 50, msg: Members{Sid: a8(0x91), Token: a16(0xF1), Verdict: 1, Members: []Member{
			{Number: 0x000102AA, Xuid: 0x00090000000102AA, Name: "Host", Flags: 1, Ip: [4]byte{192, 0, 2, 10}, Port: 0xC350},
			{Number: 0x000203BB, Xuid: 0x00090000000203BB, Name: "Guest", Flags: 0, Ip: [4]byte{198, 51, 100, 20}, Port: 0xC351},
		}}, decode: dec(UnmarshalMembers)},
		{name: "members_conn_flags", side: "tcp", typ: 50, msg: Members{Sid: a8(0x95), Token: a16(0xF5), Verdict: 1, Members: []Member{
			{Number: 0x000102CC, Xuid: 0x00090000000102CC, Name: "HostWifi", Flags: MemberFlagHost | (ConnWifi << MemberFlagConnShift), Ip: [4]byte{192, 0, 2, 30}, Port: 0xC360},
			{Number: 0x000203DD, Xuid: 0x00090000000203DD, Name: "GuestWired", Flags: ConnWired << MemberFlagConnShift, Ip: [4]byte{198, 51, 100, 40}, Port: 0xC361},
		}}, decode: dec(UnmarshalMembers)},
		{name: "room_gone", side: "tcp", typ: 51, msg: RoomGone{Sid: a8(0xA1), Reason: 2}, decode: dec(UnmarshalRoomGone)},
		{name: "replaced", side: "tcp", typ: 52, msg: Replaced{}, decode: dec(UnmarshalReplaced)},
		{name: "member_catalog", side: "tcp", typ: 53, msg: MemberCatalog{Sid: a8(0xB1), Number: 0x000102AA, Catalog: seqBytes(14, 0xC1)}, decode: dec(UnmarshalMemberCatalog)},
		{name: "promo_list", side: "tcp", typ: 60, msg: PromoList{}, decode: dec(UnmarshalPromoList)},
		{name: "promos", side: "tcp", typ: 61, msg: Promos{ZackCashPct: 150, Items: []PromoItem{
			{
				Id:             "holiday-2026",
				Flags:          PromoFlagPopupPending | PromoFlagLobbyPending | PromoFlagLobbyFallbackPick,
				ZackCash:       10000,
				LobbyId:        7,
				PopupText:      "Happy Holidays! +10,000 Zack Cash — enjoy!",
				NikkiGrantText: "Welcome to the Holiday Lobby!",
				NikkiPickText:  "Holiday Lobby selected.",
			},
		}}, decode: dec(UnmarshalPromos)},
		{name: "promo_claim", side: "tcp", typ: 62, msg: PromoClaim{Id: "holiday-2026", Stage: PromoStageLobby, LobbyId: 7}, decode: dec(UnmarshalPromoClaim)},
		{name: "promo_present_claim", side: "tcp", typ: 63, msg: PromoPresentClaim{Id: "holiday-2026", OwnedZ: seqBytes(16, 0xA5)}, decode: dec(UnmarshalPromoPresentClaim)},
		// Proto 3 match attestation & economy
		{name: "match_start", side: "tcp", typ: 70, msg: MatchStart{Sid: a8(0xC1), MatchSeq: 0x01020304, Track: 1, Mode: 1, Rounds: 3,
			TeamA: []uint64{0x0009000000010203, 0x0009000000040506}, TeamB: []uint64{0x0009000000070809}}, decode: dec(UnmarshalMatchStart)},
		{name: "match_result", side: "tcp", typ: 71, msg: MatchResult{Sid: a8(0xC2), MatchSeq: 0x05060708, Outcome: MatchOutcomeForfeitByOther}, decode: dec(UnmarshalMatchResult)},
		{name: "match_settled", side: "tcp", typ: 72, msg: MatchSettled{Sid: a8(0xC3), MatchSeq: 0x090A0B0C, Track: 1, Status: MatchStatusSettled,
			NewGp: 9850, GpDelta: -150, NewCash: 25400, CashDelta: 400}, decode: dec(UnmarshalMatchSettled)},
		{name: "room_bonus_claim", side: "tcp", typ: 73, msg: RoomBonusClaim{Sid: a8(0xC4), Track: 1, Mode: 1, Rounds: 3}, decode: dec(UnmarshalRoomBonusClaim)},
		{name: "economy_get", side: "tcp", typ: 74, msg: EconomyGet{}, decode: dec(UnmarshalEconomyGet)},
		{name: "economy_state", side: "tcp", typ: 75, msg: EconomyState{Req: 0x11223344, Flags: EconomyFlagMigrated | EconomyFlagForceClearNewBadges,
			ResetEpoch: 2, Gp0e: 9850, Gp0f: 12500, ZackCash: 54321, PlaytimeSec: 7200, MilestoneSec: 3600,
			OwnedZ: seqBytes(16, 0xD1), EquipZ: seqBytes(12, 0xE1)}, decode: dec(UnmarshalEconomyState)},
		{name: "economy_migrate", side: "tcp", typ: 76, msg: EconomyMigrate{ZackCash: 45000, PlaytimeSec: 9000, MilestoneSec: 3600,
			OwnedZ: seqBytes(14, 0xB1), EquipZ: seqBytes(10, 0xC1)}, decode: dec(UnmarshalEconomyMigrate)},
		{name: "economy_buy", side: "tcp", typ: 77, msg: EconomyBuy{Cost: 5000, IsFreeStarter: 1, OwnedZ: seqBytes(18, 0xA1)}, decode: dec(UnmarshalEconomyBuy)},
		{name: "economy_milestone", side: "tcp", typ: 78, msg: EconomyMilestone{OwnedZ: seqBytes(20, 0x91)}, decode: dec(UnmarshalEconomyMilestone)},
		{name: "economy_equip", side: "tcp", typ: 79, msg: EconomyEquip{EquipZ: seqBytes(22, 0x81)}, decode: dec(UnmarshalEconomyEquip)},
		// Friends, presence, invites & room lookup (proto 3 additive)
		{name: "friends_sync", side: "tcp", typ: 80, msg: FriendsSync{}, decode: dec(UnmarshalFriendsSync)},
		{name: "friends_state", side: "tcp", typ: 81, msg: FriendsState{
			Req:          0x21222324,
			PrivacyFlags: PrivacyAppearOffline | PrivacyInviteOnlyRooms,
			Friends: []FriendEntry{
				{
					Number: 0x00010101, Xuid: 0x0009000000010101, Name: "Kasumi",
					Flags: FriendFlagOnline | FriendFlagInRoom | FriendFlagSameBuild | FriendFlagHasInvite,
					Activity: 9, Sid: a8(0xD1), PubSlots: 4, PrivSlots: 2, FilledPub: 2, FilledPriv: 1, EffectiveCap: 6,
				},
				{
					Number: 0x00020202, Xuid: 0x0009000000020202, Name: "Ryu",
					Flags: FriendFlagOnline | FriendFlagSameBuild, Activity: 1,
				},
			},
			Incoming: []FriendReqEntry{{Number: 0x00030303, Name: "Ayane"}},
			Outgoing: []FriendReqEntry{{Number: 0x00040404, Name: "Hayate"}},
			Invites: []FriendInviteEntry{{
				Sid: a8(0xD1), InviterNumber: 0x00010101, InviterName: "Kasumi",
				PubSlots: 4, PrivSlots: 2, FilledPub: 2, FilledPriv: 1, EffectiveCap: 6, ExpiresS: 295,
			}},
		}, decode: dec(UnmarshalFriendsState)},
		{name: "friend_search", side: "tcp", typ: 82, msg: FriendSearch{Prefix: "Kas"}, decode: dec(UnmarshalFriendSearch)},
		{name: "friend_search_result", side: "tcp", typ: 83, msg: FriendSearchResult{
			Req: 0x31323335,
			Hits: []FriendSearchHit{
				{Number: 0x00010101, Name: "Kasumi", Relation: FriendRelationFriend},
				{Number: 0x00050505, Name: "Kasumi2", Relation: FriendRelationNone},
			},
		}, decode: dec(UnmarshalFriendSearchResult)},
		{name: "friend_action", side: "tcp", typ: 84, msg: FriendAction{Op: FriendActionReqByName, TargetNumber: 0x00050505, TargetName: "Kasumi"}, decode: dec(UnmarshalFriendAction)},
		{name: "friend_action_result", side: "tcp", typ: 85, msg: FriendActionResult{Req: 0x41424345, Status: FriendActionStatusAutoAccepted, TargetNumber: 0x00050505, TargetName: "Kasumi"}, decode: dec(UnmarshalFriendActionResult)},
		{name: "presence_set", side: "tcp", typ: 86, msg: PresenceSet{Activity: 9, PrivacyFlags: PrivacyInviteOnlyRooms | PrivacyPersistOptions}, decode: dec(UnmarshalPresenceSet)},
		{name: "friend_invite", side: "tcp", typ: 87, msg: FriendInvite{Sid: a8(0xD2), TargetNumber: 0x00020202}, decode: dec(UnmarshalFriendInvite)},
		{name: "friend_invite_result", side: "tcp", typ: 88, msg: FriendInviteResult{Req: 0x51525355, Status: FriendInviteStatusOk, SentCount: 3}, decode: dec(UnmarshalFriendInviteResult)},
		{name: "room_lookup", side: "tcp", typ: 89, msg: RoomLookup{Sid: a8(0xD3)}, decode: dec(UnmarshalRoomLookup)},
		{name: "room_lookup_result", side: "tcp", typ: 90, msg: RoomLookupResult{
			Req: 0x61626365, Status: RoomLookupStatusOk, Flags: LookupFlagHasRoom | LookupFlagHasInvite,
			PubSlots: 2, PrivSlots: 2, FilledPub: 2, FilledPriv: 1, EffectiveCap: 4,
			Room: &RoomEntry{
				Sid: a8(0xD3), HostNumber: 0x00010101, Filled: 3, Total: 4, HostRttMs: 0x002A, Verdict: 1,
				Record: seqBytes(8, 0x41), Qos: seqBytes(4, 0x51),
			},
		}, decode: dec(UnmarshalRoomLookupResult)},
		{name: "room_lookup_result_no_room", side: "tcp", typ: 90, msg: RoomLookupResult{
			Req: 0x61626366, Status: RoomLookupStatusInviteOnly, Flags: LookupFlagInviteOnly,
			PubSlots: 4, PrivSlots: 0, FilledPub: 2, FilledPriv: 0, EffectiveCap: 4,
		}, decode: dec(UnmarshalRoomLookupResult)},
		{name: "friend_presence_push", side: "tcp", typ: 91, msg: FriendPresencePush{Entry: FriendEntry{
			Number: 0x00010101, Xuid: 0x0009000000010101, Name: "Kasumi",
			Flags: FriendFlagOnline | FriendFlagInRoom | FriendFlagInMatch | FriendFlagSameBuild | FriendFlagInviteOnly,
			Activity: 10, Sid: a8(0xD4), PubSlots: 2, PrivSlots: 2, FilledPub: 2, FilledPriv: 1, EffectiveCap: 4,
		}}, decode: dec(UnmarshalFriendPresencePush)},
		{name: "friend_event_push", side: "tcp", typ: 92, msg: FriendEventPush{Event: FriendEventReqReceived, Number: 0x00030303, Name: "Ayane"}, decode: dec(UnmarshalFriendEventPush)},
		{name: "friend_invite_push", side: "tcp", typ: 93, msg: FriendInvitePush{Invite: FriendInviteEntry{
			Sid: a8(0xD5), InviterNumber: 0x00010101, InviterName: "Kasumi",
			PubSlots: 2, PrivSlots: 2, FilledPub: 2, FilledPriv: 0, EffectiveCap: 4, ExpiresS: 300,
		}}, decode: dec(UnmarshalFriendInvitePush)},
		// Connection type, pre-join ping probe, and room rejoin (proto 3 additive)
		{name: "conn_type_set", side: "tcp", typ: 94, msg: ConnTypeSet{ConnType: ConnWifi}, decode: dec(UnmarshalConnTypeSet)},
		{name: "room_probe_req", side: "tcp", typ: 96, msg: RoomProbeReq{Sid: a8(0xE1)}, decode: dec(UnmarshalRoomProbeReq)},
		{name: "room_probe_grant", side: "tcp", typ: 97, msg: RoomProbeGrant{
			Req: 0x71727374, Status: StatusProbeRequired, MaxPingMs: 150,
			HostNumber: 0x00010203, HostIp: [4]byte{203, 0, 113, 10}, HostPort: 0xD440,
			ProbeToken: a16(0xE2),
		}, decode: dec(UnmarshalRoomProbeGrant)},
		{name: "room_join_ping", side: "tcp", typ: 98, msg: RoomJoinPing{
			Sid: a8(0xE3), ProbeToken: a16(0xE4), MeasuredRttMs: 84, Path: 2,
		}, decode: dec(UnmarshalRoomJoinPing)},
		{name: "room_rejoin", side: "tcp", typ: 99, msg: RoomRejoin{
			Sid: a8(0xE5), Token: a16(0xE6),
		}, decode: dec(UnmarshalRoomRejoin)},
		{name: "match_start_ex", side: "tcp", typ: 100, msg: MatchStartEx{
			Sid: a8(0xE7), MatchSeq: 0x05060708, Track: 0, Mode: 1, Rounds: 3,
			TeamA: []uint64{0x0009000000010203}, TeamB: []uint64{0x0009000000040506},
			Flags: MatchStartFlagUnrankedAlpha,
		}, decode: dec(UnmarshalMatchStartEx)},
		// W2 room side
		{name: "udp_hello0", side: "udp", typ: 1, msg: Hello0{Number: 0x00123456}, decode: dec(UnmarshalHello0)},
		{name: "udp_cookie", side: "udp", typ: 2, msg: Cookie{Cookie: a16(0x13)}, decode: dec(UnmarshalCookie)},
		{name: "udp_hello1", side: "udp", typ: 3, msg: hello1, decode: dec(UnmarshalHello1), extra: ticketExtra},
		{name: "udp_hello_ok", side: "udp", typ: 4, msg: HelloOk{Counter: 0x00000043, Ip: [4]byte{198, 51, 100, 7}, Port: 0xD431}, decode: dec(UnmarshalHelloOk)},
		{name: "udp_ping", side: "udp", typ: 5, msg: uping, decode: dec(UnmarshalUdpPing), extra: ticketExtra},
		{name: "udp_pong", side: "udp", typ: 6, msg: UdpPong{TMs: 0x0001E241}, decode: dec(UnmarshalUdpPong)},
		{name: "udp_relay", side: "udp", typ: 7, msg: Relay{Token: a16(0x33), From: 0x00000102, To: 0x00000203, Chan: 2, Payload: seqBytes(8, 0x01)}, decode: dec(UnmarshalRelay)},
		{name: "udp_relay_game", side: "udp", typ: 7, msg: Relay{Token: a16(0x35), From: 0x00000104, To: 0x00000205, Chan: 0, Payload: seqBytes(20, 0x21)}, decode: dec(UnmarshalRelay)},
		{name: "udp_direct", side: "udp", typ: 8, msg: Direct{Token: a16(0x43), From: 0x00000304, To: 0x00000405, Chan: 1, Payload: seqBytes(8, 0x11)}, decode: dec(UnmarshalDirect)},
		{name: "udp_pre_probe", side: "udp", typ: 9, msg: PreProbe{
			ProbeToken: a16(0x53), From: 0x00000501, To: 0x00000602, Id: 0x00000007, TMs: 0x0001E250,
			PeerIp: [4]byte{198, 51, 100, 55}, PeerPort: 0xC444,
		}, decode: dec(UnmarshalPreProbe)},
		{name: "udp_pre_pong", side: "udp", typ: 10, msg: PrePong{
			ProbeToken: a16(0x63), From: 0x00000602, To: 0x00000501, Id: 0x00000007, TMs: 0x0001E251,
		}, decode: dec(UnmarshalPrePong)},
	}
}

// marshal calls the message's public Marshal (Refuse's returns an error).
func marshal(t testing.TB, m encoder) []byte {
	t.Helper()
	switch v := m.(type) {
	case Refuse:
		b, err := v.Marshal()
		if err != nil {
			t.Fatalf("Refuse.Marshal: %v", err)
		}
		return b
	case interface{ Marshal() []byte }:
		return v.Marshal()
	}
	t.Fatalf("%T has no Marshal", m)
	return nil
}

// marshalPanics reports the panic text of a strict Marshal, or "" when it did not panic.
func marshalPanics(m encoder) (msg string) {
	defer func() {
		if r := recover(); r != nil {
			msg = fmt.Sprint(r)
		}
	}()
	switch v := m.(type) {
	case Refuse:
		_, _ = v.Marshal()
	case interface{ Marshal() []byte }:
		_ = v.Marshal()
	}
	return ""
}

// ---- WIRE.md numbering ------------------------------------------------------

func TestTypeNumbersFollowWire(t *testing.T) {
	// Literals copied from WIRE.md W1 and W2 tables.
	tcp := map[string][2]uint8{
		"hello": {TypeHello, 1}, "challenge": {TypeChallenge, 2}, "refuse": {TypeRefuse, 3}, "signin": {TypeSignin, 4},
		"welcome": {TypeWelcome, 5}, "ack": {TypeAck, 9}, "room_create": {TypeRoomCreate, 10}, "room_created": {TypeRoomCreated, 11},
		"room_search": {TypeRoomSearch, 12}, "room_list": {TypeRoomList, 13}, "room_join": {TypeRoomJoin, 14}, "room_joined": {TypeRoomJoined, 15},
		"room_leave": {TypeRoomLeave, 16}, "room_delete": {TypeRoomDelete, 17}, "room_start": {TypeRoomStart, 18}, "room_end": {TypeRoomEnd, 19},
		"room_heartbeat": {TypeRoomHeartbeat, 20}, "catalog_set": {TypeCatalogSet, 21}, "room_claim": {TypeRoomClaim, 22}, "stats_write": {TypeStatsWrite, 30}, "stats_read": {TypeStatsRead, 31}, "stats": {TypeStats, 32},
		"board_read": {TypeBoardRead, 33}, "board": {TypeBoard, 34}, "rtt_report": {TypeRttReport, 40}, "ping": {TypePing, 41},
		"pong": {TypePong, 42}, "members": {TypeMembers, 50}, "room_gone": {TypeRoomGone, 51}, "replaced": {TypeReplaced, 52},
		"member_catalog": {TypeMemberCatalog, 53},
		"promo_list":          {TypePromoList, 60},
		"promos":              {TypePromos, 61},
		"promo_claim":         {TypePromoClaim, 62},
		"promo_present_claim": {TypePromoPresentClaim, 63},
		"match_start":       {TypeMatchStart, 70},
		"match_result":      {TypeMatchResult, 71},
		"match_settled":     {TypeMatchSettled, 72},
		"room_bonus_claim":  {TypeRoomBonusClaim, 73},
		"economy_get":       {TypeEconomyGet, 74},
		"economy_state":     {TypeEconomyState, 75},
		"economy_migrate":   {TypeEconomyMigrate, 76},
		"economy_buy":       {TypeEconomyBuy, 77},
		"economy_milestone": {TypeEconomyMilestone, 78},
		"economy_equip":        {TypeEconomyEquip, 79},
		"friends_sync":         {TypeFriendsSync, 80},
		"friends_state":        {TypeFriendsState, 81},
		"friend_search":        {TypeFriendSearch, 82},
		"friend_search_result": {TypeFriendSearchResult, 83},
		"friend_action":        {TypeFriendAction, 84},
		"friend_action_result": {TypeFriendActionResult, 85},
		"presence_set":         {TypePresenceSet, 86},
		"friend_invite":        {TypeFriendInvite, 87},
		"friend_invite_result": {TypeFriendInviteResult, 88},
		"room_lookup":          {TypeRoomLookup, 89},
		"room_lookup_result":   {TypeRoomLookupResult, 90},
		"friend_presence_push": {TypeFriendPresencePush, 91},
		"friend_event_push":    {TypeFriendEventPush, 92},
		"friend_invite_push":   {TypeFriendInvitePush, 93},
		"conn_type_set":        {TypeConnTypeSet, 94},
		"room_probe_req":       {TypeRoomProbeReq, 96},
		"room_probe_grant":     {TypeRoomProbeGrant, 97},
		"room_join_ping":       {TypeRoomJoinPing, 98},
		"room_rejoin":          {TypeRoomRejoin, 99},
		"match_start_ex":       {TypeMatchStartEx, 100},
		"udp_hello0":        {KindHello0, 1}, "udp_cookie": {KindCookie, 2}, "udp_hello1": {KindHello1, 3}, "udp_hello_ok": {KindHelloOk, 4},
		"udp_ping": {KindPing, 5}, "udp_pong": {KindPong, 6}, "udp_relay": {KindRelay, 7}, "udp_direct": {KindDirect, 8},
		"udp_pre_probe": {KindPreProbe, 9}, "udp_pre_pong": {KindPrePong, 10},
	}
	for name, p := range tcp {
		if p[0] != p[1] {
			t.Errorf("%s: constant %d, WIRE.md says %d", name, p[0], p[1])
		}
	}
	if Proto != 3 || MagicTCP != 0x4F523444 || MagicUDP != 0x4D523444 || MaxFrame != 65535 || MaxGamePayload != 1210 || MaxCatalog != 32768 || MaxEconomyBlob != 16384 {
		t.Errorf("constants: Proto %d MagicTCP %#x MagicUDP %#x MaxFrame %d MaxGamePayload %d MaxCatalog %d MaxEconomyBlob %d", Proto, MagicTCP, MagicUDP, MaxFrame, MaxGamePayload, MaxCatalog, MaxEconomyBlob)
	}
	if DirClient != 0x43 || DirServer != 0x53 {
		t.Errorf("dir bytes %#x %#x", DirClient, DirServer)
	}
	// Every WIRE.md row has a sample.
	have := map[string]bool{}
	for _, s := range samples() {
		have[fmt.Sprintf("%s/%d", s.side, s.typ)] = true
	}
	for _, n := range []int{1, 2, 3, 4, 5, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 30, 31, 32, 33, 34, 40, 41, 42, 50, 51, 52, 53, 60, 61, 62, 63, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 96, 97, 98, 99, 100} {
		if !have[fmt.Sprintf("tcp/%d", n)] {
			t.Errorf("no sample for tcp type %d", n)
		}
	}
	for n := 1; n <= 10; n++ {
		if !have[fmt.Sprintf("udp/%d", n)] {
			t.Errorf("no sample for udp kind %d", n)
		}
	}
}

// ---- round trips, short input, trailing bytes --------------------------------

func TestRoundTrip(t *testing.T) {
	for _, s := range samples() {
		b := marshal(t, s.msg)
		got, err := s.decode(b)
		if err != nil {
			t.Errorf("%s: decode: %v", s.name, err)
			continue
		}
		if !reflect.DeepEqual(got, any(s.msg)) {
			t.Errorf("%s: round trip\n got  %#v\n want %#v", s.name, got, s.msg)
		}
		// Encoding the decoded value again gives the same bytes.
		if b2 := marshal(t, got.(encoder)); !bytes.Equal(b, b2) {
			t.Errorf("%s: re-encode differs", s.name)
		}
	}
}

// payloadTail: the message's last field takes the rest of the datagram, so a
// trailing byte or a cut inside the payload is still a well-formed message.
func payloadTail(s sample) bool { return s.side == "udp" && (s.typ == 7 || s.typ == 8) }

func TestShortInputFails(t *testing.T) {
	for _, s := range samples() {
		b := marshal(t, s.msg)
		limit := len(b)
		if payloadTail(s) {
			limit = 31 // the fixed part of RELAY / DIRECT
		}
		for n := 0; n < limit; n++ {
			_, err := s.decode(b[:n])
			if !errors.Is(err, ErrShort) {
				t.Errorf("%s: %d of %d bytes: got %v, want ErrShort", s.name, n, len(b), err)
				break
			}
		}
	}
}

func TestTrailingByteFails(t *testing.T) {
	for _, s := range samples() {
		if payloadTail(s) {
			continue
		}
		b := append(marshal(t, s.msg), 0x00)
		if _, err := s.decode(b); !errors.Is(err, ErrTrailing) {
			t.Errorf("%s: one trailing byte: got %v, want ErrTrailing", s.name, err)
		}
	}
}

// ---- layouts pinned from WIRE.md, independent of the code's own encoder -------

func TestLayoutHello(t *testing.T) {
	b := Hello{Proto: Proto, BuildId: "ab", ClientEph: a32(0x40), ClientNonce: a16(0x80)}.Marshal()
	want := append(mustHex(t, "4434524f"+"0300"+"02"+"6162"), seqBytes(32, 0x40)...)
	want = append(want, seqBytes(16, 0x80)...)
	if !bytes.Equal(b, want) {
		t.Fatalf("HELLO layout\n got  %x\n want %x", b, want)
	}
}

func TestLayoutCatalogSetAndMemberCatalog(t *testing.T) {
	// Empty CatalogSet encodes as u16(0) and round-trips to nil catalog.
	if b := (CatalogSet{}).Marshal(); !bytes.Equal(b, []byte{0x00, 0x00}) {
		t.Fatalf("empty CATALOG_SET layout %x, want 0000", b)
	} else if got, err := UnmarshalCatalogSet(b); err != nil || got.Catalog != nil {
		t.Fatalf("empty CATALOG_SET decode: %#v %v", got, err)
	}
	// Non-empty CatalogSet: u16 le length + payload.
	cs := CatalogSet{Catalog: []byte{0x01, 0x02, 0x03}}
	if b := cs.Marshal(); !bytes.Equal(b, []byte{0x03, 0x00, 0x01, 0x02, 0x03}) {
		t.Fatalf("CATALOG_SET layout %x", b)
	}
	// Empty MemberCatalog: sid[8] | u32 number | u16(0).
	mcEmpty := MemberCatalog{Sid: a8(0x11), Number: 0x04030201}
	wantEmpty := append(seqBytes(8, 0x11), 0x01, 0x02, 0x03, 0x04, 0x00, 0x00)
	if b := mcEmpty.Marshal(); !bytes.Equal(b, wantEmpty) {
		t.Fatalf("empty MEMBER_CATALOG layout\n got  %x\n want %x", b, wantEmpty)
	} else if got, err := UnmarshalMemberCatalog(b); err != nil || !reflect.DeepEqual(got, mcEmpty) {
		t.Fatalf("empty MEMBER_CATALOG decode: %#v %v", got, err)
	}
	// Non-empty MemberCatalog: sid[8] | u32 number | blob16(catalog).
	mc := MemberCatalog{Sid: a8(0x21), Number: 0x08070605, Catalog: []byte{0xAA, 0xBB, 0xCC}}
	wantMc := append(seqBytes(8, 0x21), 0x05, 0x06, 0x07, 0x08, 0x03, 0x00, 0xAA, 0xBB, 0xCC)
	if b := mc.Marshal(); !bytes.Equal(b, wantMc) {
		t.Fatalf("MEMBER_CATALOG layout\n got  %x\n want %x", b, wantMc)
	}
	// Max-size MemberCatalog fits comfortably inside MaxFrameBody (32782 <= 65514).
	maxMc := MemberCatalog{Sid: a8(0x31), Number: 1, Catalog: make([]byte, MaxCatalog)}.Marshal()
	if len(maxMc) != 8+4+2+MaxCatalog || len(maxMc) > MaxFrameBody {
		t.Fatalf("max MEMBER_CATALOG len %d, MaxFrameBody %d", len(maxMc), MaxFrameBody)
	}
}

func TestLayoutRoomCreate(t *testing.T) {
	m := RoomCreate{Sid: a8(0x11), PublicSlots: 2, PrivateSlots: 5, HasToken: 1, Token: a16(0xB1), Record: []byte{0xAA, 0xBB, 0xCC}, Qos: []byte{0xDD}}
	want := append([]byte{}, seqBytes(8, 0x11)...)
	want = append(want, 0x02, 0x05, 0x01)
	want = append(want, seqBytes(16, 0xB1)...)
	want = append(want, 0x03, 0x00, 0xAA, 0xBB, 0xCC, 0x01, 0x00, 0xDD)
	if b := m.Marshal(); !bytes.Equal(b, want) {
		t.Fatalf("ROOM_CREATE layout\n got  %x\n want %x", b, want)
	}
}

func TestLayoutMember(t *testing.T) {
	m := Members{Sid: a8(0x01), Token: a16(0x10), Verdict: 2, Members: []Member{
		{Number: 0x04030201, Xuid: 0x0807060504030201, Name: "Ab", Flags: 1, Ip: [4]byte{192, 0, 2, 9}, Port: 0x1234},
	}}
	want := append([]byte{}, seqBytes(8, 0x01)...)
	want = append(want, seqBytes(16, 0x10)...)
	want = append(want, 0x02, 0x01)
	want = append(want, mustHex(t, "01020304"+"0102030405060708"+"02"+"4162"+"01"+"c0000209"+"3412")...)
	if b := m.Marshal(); !bytes.Equal(b, want) {
		t.Fatalf("MEMBERS layout\n got  %x\n want %x", b, want)
	}
}

func TestLayoutUdp(t *testing.T) {
	b := Hello0{Number: 0x00123456}.Marshal()
	if len(b) != 64 || !bytes.Equal(b[:10], mustHex(t, "4434524d"+"01"+"01"+"56341200")) || !bytes.Equal(b[10:], make([]byte, 54)) {
		t.Errorf("HELLO0 layout %x", b)
	}
	sizes := map[string]int{"udp_cookie": 22, "udp_hello1": 64, "udp_hello_ok": 16, "udp_ping": 30, "udp_pong": 10, "udp_pre_probe": 44, "udp_pre_pong": 38}
	for _, s := range samples() {
		if want, ok := sizes[s.name]; ok {
			if got := len(marshal(t, s.msg)); got != want {
				t.Errorf("%s: %d bytes, WIRE.md says %d", s.name, got, want)
			}
		}
	}
	r := Relay{Token: a16(0x33), From: 0x0A0B0C0D, To: 0x01020304, Chan: 1, Payload: []byte{9, 8, 7, 6, 5, 4, 3, 2}}.Marshal()
	want := append(mustHex(t, "4434524d0107"), seqBytes(16, 0x33)...)
	want = append(want, mustHex(t, "0d0c0b0a"+"04030201"+"01"+"0908070605040302")...)
	if !bytes.Equal(r, want) {
		t.Errorf("RELAY layout\n got  %x\n want %x", r, want)
	}
	d := Direct{Token: a16(0x33), From: 0x0A0B0C0D, To: 0x01020304, Chan: 1, Payload: []byte{9, 8, 7, 6, 5, 4, 3, 2}}.Marshal()
	want[5] = 0x08
	if !bytes.Equal(d, want) {
		t.Errorf("DIRECT layout\n got  %x\n want %x", d, want)
	}
}

func TestUdpMacs(t *testing.T) {
	ticket := a16(0x01)
	cookie := a16(0x20)
	want := hm(ticket[:], append(append([]byte("udp-hello"), mustHex(t, "78563412")...), append(cookie[:], mustHex(t, "efbeadde")...)...))
	if got := Hello1Mac(ticket, 0x12345678, cookie, 0xDEADBEEF); got != want {
		t.Errorf("Hello1Mac %x want %x", got, want)
	}
	want = hm(ticket[:], append([]byte("udp-ping"), mustHex(t, "78563412"+"efbeadde")...))
	if got := UdpPingMac(ticket, 0x12345678, 0xDEADBEEF); got != want {
		t.Errorf("UdpPingMac %x want %x", got, want)
	}
}

// ---- UDP header checks ------------------------------------------------------

func TestUdpHeaderRefusals(t *testing.T) {
	good := Cookie{Cookie: a16(0x13)}.Marshal()
	bad := append([]byte{}, good...)
	bad[3] = 0x4F // "D4RO", the TCP magic
	if _, err := UnmarshalCookie(bad); !errors.Is(err, ErrMagic) {
		t.Errorf("wrong magic: %v", err)
	}
	bad = append([]byte{}, good...)
	bad[4] = 2
	if _, err := UnmarshalCookie(bad); !errors.Is(err, ErrVersion) {
		t.Errorf("ver 2: %v", err)
	}
	if _, err := UnmarshalHello0(good); !errors.Is(err, ErrKind) {
		t.Errorf("COOKIE read as HELLO0: %v", err)
	}
	h := Hello{Proto: Proto, BuildId: "x"}.Marshal()
	h[0] ^= 1
	if _, err := UnmarshalHello(h); !errors.Is(err, ErrMagic) {
		t.Errorf("HELLO wrong magic: %v", err)
	}
	// Proto is the receiver's decision (REFUSE code 5), not a decode error.
	if m, err := UnmarshalHello(Hello{Proto: 1, BuildId: "x"}.Marshal()); err != nil || m.Proto != 1 {
		t.Errorf("HELLO proto 1 must decode: %v %v", m, err)
	}
}

// ---- bounds: one value at the bound passes, one past it fails -----------------

type boundCase struct {
	name   string
	field  string // the field the refusal must name
	want   error  // ErrBound or ErrValue
	at     encoder
	past   encoder
	decode func([]byte) (any, error)
}

// zeros is n zero bytes, nil for 0 (a decoder gives nil for an empty field).
func zeros(n int) []byte {
	if n == 0 {
		return nil
	}
	return make([]byte, n)
}

func name(n int) string { return strings.Repeat("n", n) }

func propsN(n int) []Prop {
	p := make([]Prop, n)
	for i := range p {
		p[i] = Prop{PropId: uint16(i + 1), Op: 1, Type: 2, Raw: a8(byte(i))}
	}
	return p
}

func membersN(n int) []Member {
	m := make([]Member, n)
	for i := range m {
		m[i] = Member{Number: uint32(i + 1), Xuid: 0x0009000000000000 + uint64(i+1), Name: "m", Flags: 0, Ip: [4]byte{192, 0, 2, byte(i + 1)}, Port: uint16(1000 + i)}
	}
	return m
}

func rowsN(n int) []BoardRow {
	r := make([]BoardRow, n)
	for i := range r {
		r[i] = BoardRow{Rank: uint32(i + 1), Xuid: 0x0009000000000000 + uint64(i+1), Name: "r"}
	}
	return r
}

func boundCases() []boundCase {
	rc := func(rec, qos int) RoomCreate {
		return RoomCreate{Sid: a8(1), PublicSlots: 1, PrivateSlots: 1, HasToken: 1, Token: a16(2), Record: zeros(rec), Qos: zeros(qos)}
	}
	rl := func(rec, qos int) RoomList {
		return RoomList{Req: 1, Rooms: []RoomEntry{{Sid: a8(1), Record: zeros(rec), Qos: zeros(qos)}}}
	}
	br := func(rows uint8) BoardRead { return BoardRead{ViewId: 1, Rows: rows} }
	rs := func(max uint8) RoomSearch { return RoomSearch{Max: max} }
	mem := func(n int) Members { return Members{Sid: a8(1), Token: a16(2), Verdict: 1, Members: membersN(n)} }
	board := func(rows []BoardRow) Board { return Board{Req: 1, Page: BoardPage{ViewId: 1, Rows: rows}} }
	stats := func(n int) Stats { return Stats{Req: 1, Views: []View{{ViewId: 1, Props: propsN(n)}}} }
	relay := func(n int) Relay { return Relay{Token: a16(1), From: 1, To: 2, Chan: 0, Payload: make([]byte, n)} }
	direct := func(n int) Direct { return Direct{Token: a16(1), From: 1, To: 2, Chan: 0, Payload: make([]byte, n)} }
	promoItemsN := func(n int) []PromoItem {
		items := make([]PromoItem, n)
		for i := range items {
			items[i] = PromoItem{Id: fmt.Sprintf("promo-%d", i), Flags: PromoFlagPopupPending, ZackCash: 100, LobbyId: 1}
		}
		return items
	}
	promoWith := func(it PromoItem) Promos { return Promos{ZackCashPct: 100, Items: []PromoItem{it}} }
	validItem := PromoItem{Id: "ok-1", Flags: 0x0F, ZackCash: 500, LobbyId: 10}
	return []boundCase{
		{"hello build_id 32/33", "build_id", ErrBound, Hello{Proto: Proto, BuildId: name(32)}, Hello{Proto: Proto, BuildId: name(33)}, dec(UnmarshalHello)},
		{"refuse text 120/121", "text", ErrBound, Refuse{Code: 1, Text: name(120)}, Refuse{Code: 1, Text: name(121)}, dec(UnmarshalRefuse)},
		{"signin name 15/16", "name", ErrBound, Signin{Name: name(15)}, Signin{Name: name(16)}, dec(UnmarshalSignin)},
		{"room_create record 8192/8193", "record", ErrBound, rc(8192, 0), rc(8193, 0), dec(UnmarshalRoomCreate)},
		{"room_create qos 4096/4097", "qos", ErrBound, rc(0, 4096), rc(0, 4097), dec(UnmarshalRoomCreate)},
		{"room_create has_token 1/2", "has_token", ErrValue, RoomCreate{HasToken: 1}, RoomCreate{HasToken: 2}, dec(UnmarshalRoomCreate)},
		{"room_create token zero/non-zero with has_token 0", "token", ErrValue, RoomCreate{HasToken: 0}, RoomCreate{HasToken: 0, Token: a16(1)}, dec(UnmarshalRoomCreate)},
		{"room_search max 25/26", "max", ErrBound, rs(25), rs(26), dec(UnmarshalRoomSearch)},
		{"room_search max 1/0", "max", ErrBound, rs(1), rs(0), dec(UnmarshalRoomSearch)},
		{"room_list record 8192/8193", "record", ErrBound, rl(8192, 0), rl(8193, 0), dec(UnmarshalRoomList)},
		{"room_list qos 4096/4097", "qos", ErrBound, rl(0, 4096), rl(0, 4097), dec(UnmarshalRoomList)},
		{"room_heartbeat qos 4096/4097", "qos", ErrBound, RoomHeartbeat{Qos: make([]byte, 4096)}, RoomHeartbeat{Qos: make([]byte, 4097)}, dec(UnmarshalRoomHeartbeat)},
		{"catalog_set catalog 32768/32769", "catalog", ErrBound, CatalogSet{Catalog: make([]byte, MaxCatalog)}, CatalogSet{Catalog: make([]byte, MaxCatalog+1)}, dec(UnmarshalCatalogSet)},
		{"member_catalog catalog 32768/32769", "catalog", ErrBound, MemberCatalog{Sid: a8(1), Number: 7, Catalog: make([]byte, MaxCatalog)}, MemberCatalog{Sid: a8(1), Number: 7, Catalog: make([]byte, MaxCatalog+1)}, dec(UnmarshalMemberCatalog)},
		{"stats view n_props 64/65", "n_props", ErrBound, stats(64), stats(65), dec(UnmarshalStats)},
		{"stats_write view n_props 64/65", "n_props", ErrBound, StatsWrite{Views: []View{{Props: propsN(64)}}}, StatsWrite{Views: []View{{Props: propsN(65)}}}, dec(UnmarshalStatsWrite)},
		{"board_read rows 10/11", "rows", ErrBound, br(10), br(11), dec(UnmarshalBoardRead)},
		{"board_read rows 1/0", "rows", ErrBound, br(1), br(0), dec(UnmarshalBoardRead)},
		{"board page rows 10/11", "rows", ErrBound, board(rowsN(10)), board(rowsN(11)), dec(UnmarshalBoard)},
		{"board row name 15/16", "name", ErrBound, board([]BoardRow{{Name: name(15)}}), board([]BoardRow{{Name: name(16)}}), dec(UnmarshalBoard)},
		{"board row n_props 64/65", "n_props", ErrBound, board([]BoardRow{{Props: propsN(64)}}), board([]BoardRow{{Props: propsN(65)}}), dec(UnmarshalBoard)},
		{"members count 16/17", "count", ErrBound, mem(16), mem(17), dec(UnmarshalMembers)},
		{"members count 1/0", "count", ErrBound, mem(1), mem(0), dec(UnmarshalMembers)},
		{"member name 15/16", "name", ErrBound, Members{Members: []Member{{Name: name(15)}}}, Members{Members: []Member{{Name: name(16)}}}, dec(UnmarshalMembers)},
		{"relay payload 1210/1211", "payload", ErrBound, relay(1210), relay(1211), dec(UnmarshalRelay)},
		{"direct payload 1210/1211", "payload", ErrBound, direct(1210), direct(1211), dec(UnmarshalDirect)},
		{"promos zack_cash_pct 100/99", "zack_cash_pct", ErrValue, Promos{ZackCashPct: 100}, Promos{ZackCashPct: 99}, dec(UnmarshalPromos)},
		{"promos zack_cash_pct 1000/1001", "zack_cash_pct", ErrValue, Promos{ZackCashPct: 1000}, Promos{ZackCashPct: 1001}, dec(UnmarshalPromos)},
		{"promos count 8/9", "count", ErrBound, Promos{ZackCashPct: 100, Items: promoItemsN(8)}, Promos{ZackCashPct: 100, Items: promoItemsN(9)}, dec(UnmarshalPromos)},
		{"promos lobby_id 10/11", "lobby_id", ErrValue, promoWith(validItem), promoWith(PromoItem{Id: "ok-1", LobbyId: 11}), dec(UnmarshalPromos)},
		{"promos id len 1/0", "id", ErrBound, promoWith(PromoItem{Id: "a"}), promoWith(PromoItem{Id: ""}), dec(UnmarshalPromos)},
		{"promos id len 32/33", "id", ErrBound, promoWith(PromoItem{Id: strings.Repeat("a", 32)}), promoWith(PromoItem{Id: strings.Repeat("a", 33)}), dec(UnmarshalPromos)},
		{"promos id invalid char", "id", ErrValue, promoWith(PromoItem{Id: "a_b-0"}), promoWith(PromoItem{Id: "Bad Id"}), dec(UnmarshalPromos)},
		{"promos flags 0x0f/0x10", "flags", ErrValue, promoWith(PromoItem{Id: "ok-1", Flags: 0x0F}), promoWith(PromoItem{Id: "ok-1", Flags: 0x10}), dec(UnmarshalPromos)},
		{"promos popup_text 512/513", "popup_text", ErrBound, promoWith(PromoItem{Id: "ok-1", PopupText: strings.Repeat("x", 512)}), promoWith(PromoItem{Id: "ok-1", PopupText: strings.Repeat("x", 513)}), dec(UnmarshalPromos)},
		{"promos nikki_grant_text 512/513", "nikki_grant_text", ErrBound, promoWith(PromoItem{Id: "ok-1", NikkiGrantText: strings.Repeat("x", 512)}), promoWith(PromoItem{Id: "ok-1", NikkiGrantText: strings.Repeat("x", 513)}), dec(UnmarshalPromos)},
		{"promos nikki_pick_text 512/513", "nikki_pick_text", ErrBound, promoWith(PromoItem{Id: "ok-1", NikkiPickText: strings.Repeat("x", 512)}), promoWith(PromoItem{Id: "ok-1", NikkiPickText: strings.Repeat("x", 513)}), dec(UnmarshalPromos)},
		{"promos popup_text invalid utf8", "popup_text", ErrValue, promoWith(PromoItem{Id: "ok-1", PopupText: "ok"}), promoWith(PromoItem{Id: "ok-1", PopupText: string([]byte{0xff, 0xfe})}), dec(UnmarshalPromos)},
		{"promos nikki_grant_text invalid utf8", "nikki_grant_text", ErrValue, promoWith(PromoItem{Id: "ok-1", NikkiGrantText: "ok"}), promoWith(PromoItem{Id: "ok-1", NikkiGrantText: string([]byte{0xc0, 0xaf})}), dec(UnmarshalPromos)},
		{"promos nikki_pick_text invalid utf8", "nikki_pick_text", ErrValue, promoWith(PromoItem{Id: "ok-1", NikkiPickText: "ok"}), promoWith(PromoItem{Id: "ok-1", NikkiPickText: string([]byte{0x80})}), dec(UnmarshalPromos)},
		{"promo_claim stage 1/0", "stage", ErrValue, PromoClaim{Id: "ok-1", Stage: 1}, PromoClaim{Id: "ok-1", Stage: 0}, dec(UnmarshalPromoClaim)},
		{"promo_claim stage 2/3", "stage", ErrValue, PromoClaim{Id: "ok-1", Stage: 2}, PromoClaim{Id: "ok-1", Stage: 3}, dec(UnmarshalPromoClaim)},
		{"promo_claim id len 1/0", "id", ErrBound, PromoClaim{Id: "a", Stage: 1}, PromoClaim{Id: "", Stage: 1}, dec(UnmarshalPromoClaim)},
		{"promo_claim id len 32/33", "id", ErrBound, PromoClaim{Id: strings.Repeat("a", 32), Stage: 1}, PromoClaim{Id: strings.Repeat("a", 33), Stage: 1}, dec(UnmarshalPromoClaim)},
		{"promo_claim id invalid char", "id", ErrValue, PromoClaim{Id: "a_b-0", Stage: 2}, PromoClaim{Id: "Bad Id", Stage: 2}, dec(UnmarshalPromoClaim)},
		{"promo_claim lobby_id 10/11", "lobby_id", ErrValue, PromoClaim{Id: "ok-1", Stage: 2, LobbyId: 10}, PromoClaim{Id: "ok-1", Stage: 2, LobbyId: 11}, dec(UnmarshalPromoClaim)},
		{"promo_present_claim id len 1/0", "id", ErrBound, PromoPresentClaim{Id: "a"}, PromoPresentClaim{Id: ""}, dec(UnmarshalPromoPresentClaim)},
		{"promo_present_claim id len 32/33", "id", ErrBound, PromoPresentClaim{Id: strings.Repeat("a", 32)}, PromoPresentClaim{Id: strings.Repeat("a", 33)}, dec(UnmarshalPromoPresentClaim)},
		{"promo_present_claim id invalid char", "id", ErrValue, PromoPresentClaim{Id: "a_b-0"}, PromoPresentClaim{Id: "Bad Id"}, dec(UnmarshalPromoPresentClaim)},
		{"promo_present_claim owned_z 16384/16385", "owned_z", ErrBound, PromoPresentClaim{Id: "ok-1", OwnedZ: make([]byte, MaxEconomyBlob)}, PromoPresentClaim{Id: "ok-1", OwnedZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalPromoPresentClaim)},
		{"match_start team_a 1/0", "team_a", ErrBound, MatchStart{TeamA: []uint64{1}, TeamB: []uint64{2}}, MatchStart{TeamA: nil, TeamB: []uint64{2}}, dec(UnmarshalMatchStart)},
		{"match_start team_a 2/3", "team_a", ErrBound, MatchStart{TeamA: []uint64{1, 2}, TeamB: []uint64{3}}, MatchStart{TeamA: []uint64{1, 2, 3}, TeamB: []uint64{4}}, dec(UnmarshalMatchStart)},
		{"match_start team_b 1/0", "team_b", ErrBound, MatchStart{TeamA: []uint64{1}, TeamB: []uint64{2}}, MatchStart{TeamA: []uint64{1}, TeamB: nil}, dec(UnmarshalMatchStart)},
		{"match_start team_b 2/3", "team_b", ErrBound, MatchStart{TeamA: []uint64{1}, TeamB: []uint64{2, 3}}, MatchStart{TeamA: []uint64{1}, TeamB: []uint64{2, 3, 4}}, dec(UnmarshalMatchStart)},
		{"economy_state owned_z 16384/16385", "owned_z", ErrBound, EconomyState{OwnedZ: make([]byte, MaxEconomyBlob)}, EconomyState{OwnedZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalEconomyState)},
		{"economy_state equip_z 16384/16385", "equip_z", ErrBound, EconomyState{EquipZ: make([]byte, MaxEconomyBlob)}, EconomyState{EquipZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalEconomyState)},
		{"economy_migrate owned_z 16384/16385", "owned_z", ErrBound, EconomyMigrate{OwnedZ: make([]byte, MaxEconomyBlob)}, EconomyMigrate{OwnedZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalEconomyMigrate)},
		{"economy_migrate equip_z 16384/16385", "equip_z", ErrBound, EconomyMigrate{EquipZ: make([]byte, MaxEconomyBlob)}, EconomyMigrate{EquipZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalEconomyMigrate)},
		{"economy_buy owned_z 16384/16385", "owned_z", ErrBound, EconomyBuy{OwnedZ: make([]byte, MaxEconomyBlob)}, EconomyBuy{OwnedZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalEconomyBuy)},
		{"economy_milestone owned_z 16384/16385", "owned_z", ErrBound, EconomyMilestone{OwnedZ: make([]byte, MaxEconomyBlob)}, EconomyMilestone{OwnedZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalEconomyMilestone)},
		{"economy_equip equip_z 16384/16385", "equip_z", ErrBound, EconomyEquip{EquipZ: make([]byte, MaxEconomyBlob)}, EconomyEquip{EquipZ: make([]byte, MaxEconomyBlob+1)}, dec(UnmarshalEconomyEquip)},
		{"conn_type_set conn_type 2/3", "conn_type", ErrValue, ConnTypeSet{ConnType: ConnWifi}, ConnTypeSet{ConnType: 3}, dec(UnmarshalConnTypeSet)},
		{"room_join_ping path 2/3", "path", ErrValue, RoomJoinPing{Sid: a8(1), ProbeToken: a16(2), MeasuredRttMs: 50, Path: 2}, RoomJoinPing{Sid: a8(1), ProbeToken: a16(2), MeasuredRttMs: 50, Path: 3}, dec(UnmarshalRoomJoinPing)},
		{"match_start_ex team_a 1/0", "team_a", ErrBound, MatchStartEx{TeamA: []uint64{1}, TeamB: []uint64{2}}, MatchStartEx{TeamA: nil, TeamB: []uint64{2}}, dec(UnmarshalMatchStartEx)},
		{"match_start_ex team_a 2/3", "team_a", ErrBound, MatchStartEx{TeamA: []uint64{1, 2}, TeamB: []uint64{3}}, MatchStartEx{TeamA: []uint64{1, 2, 3}, TeamB: []uint64{4}}, dec(UnmarshalMatchStartEx)},
		{"match_start_ex team_b 1/0", "team_b", ErrBound, MatchStartEx{TeamA: []uint64{1}, TeamB: []uint64{2}}, MatchStartEx{TeamA: []uint64{1}, TeamB: nil}, dec(UnmarshalMatchStartEx)},
		{"match_start_ex team_b 2/3", "team_b", ErrBound, MatchStartEx{TeamA: []uint64{1}, TeamB: []uint64{2, 3}}, MatchStartEx{TeamA: []uint64{1}, TeamB: []uint64{2, 3, 4}}, dec(UnmarshalMatchStartEx)},
		{"match_start_ex flags 0x01/0x02", "flags", ErrValue, MatchStartEx{TeamA: []uint64{1}, TeamB: []uint64{2}, Flags: MatchStartFlagUnrankedAlpha}, MatchStartEx{TeamA: []uint64{1}, TeamB: []uint64{2}, Flags: 0x02}, dec(UnmarshalMatchStartEx)},
	}
}

func TestBounds(t *testing.T) {
	for _, c := range boundCases() {
		// At the bound: Marshal works and the bytes decode back to the value.
		b := marshal(t, c.at)
		got, err := c.decode(b)
		if err != nil {
			t.Errorf("%s: at the bound: %v", c.name, err)
		} else if !reflect.DeepEqual(got, any(c.at)) {
			t.Errorf("%s: at the bound: round trip differs", c.name)
		}
		// Past the bound: the bytes a careless sender would write are refused,
		// by the named field's check.
		lax := encodeLax(c.past)
		_, err = c.decode(lax)
		if !errors.Is(err, c.want) || !strings.Contains(err.Error(), c.field) {
			t.Errorf("%s: past the bound: decode got %v, want %v naming %q", c.name, err, c.want, c.field)
		}
		// And the strict encoder refuses to write them.
		if r, ok := c.past.(Refuse); ok {
			if _, err := r.Marshal(); !errors.Is(err, c.want) || !strings.Contains(err.Error(), c.field) {
				t.Errorf("%s: Refuse.Marshal got %v", c.name, err)
			}
		} else if p := marshalPanics(c.past); !strings.Contains(p, c.field) {
			t.Errorf("%s: Marshal past the bound: panic %q, want one naming %q", c.name, p, c.field)
		}
	}
}

func TestRelayFits(t *testing.T) {
	cases := []struct {
		ch   uint8
		n    int
		fits bool
	}{{0, 0, false}, {0, 1, true}, {0, 1210, true}, {1, 8, true}, {1, 7, false}, {1, 9, false}, {2, 8, true}, {2, 0, false}, {3, 8, false}}
	for _, c := range cases {
		if got := (Relay{Chan: c.ch, Payload: make([]byte, c.n)}).PayloadFits(); got != c.fits {
			t.Errorf("relay chan %d payload %d: fits %v, want %v", c.ch, c.n, got, c.fits)
		}
		if got := (Direct{Chan: c.ch, Payload: make([]byte, c.n)}).PayloadFits(); got != c.fits {
			t.Errorf("direct chan %d payload %d: fits %v, want %v", c.ch, c.n, got, c.fits)
		}
	}
}

func TestUdpPaddingMustBeZero(t *testing.T) {
	b := Hello0{Number: 5}.Marshal()
	b[63] = 1
	if _, err := UnmarshalHello0(b); !errors.Is(err, ErrValue) || !strings.Contains(err.Error(), "padding") {
		t.Errorf("HELLO0 non-zero padding: %v", err)
	}
	b = Hello1{Number: 5}.Marshal()
	b[46] = 1
	if _, err := UnmarshalHello1(b); !errors.Is(err, ErrValue) || !strings.Contains(err.Error(), "padding") {
		t.Errorf("HELLO1 non-zero padding: %v", err)
	}
}

// ---- REFUSE text: the sender's rule and the receiver's -----------------------

func TestRefuseText(t *testing.T) {
	// 0x20 and 0x7E are the edges the sender may use.
	if _, err := (Refuse{Code: 1, Text: "\x20ok\x7e"}).Marshal(); err != nil {
		t.Errorf("text with 0x20 and 0x7E refused: %v", err)
	}
	for _, c := range []byte{0x7F, 0x1F, 0x00, 0x80, 0xFF} {
		r := Refuse{Code: 2, Text: "bad" + string([]byte{c}) + "x"}
		if _, err := r.Marshal(); !errors.Is(err, ErrText) {
			t.Errorf("text byte %#x: Marshal got %v, want ErrText", c, err)
		}
	}
	// The receiver accepts any byte.
	raw := []byte{0x04, 0x03, 'a', 0x7F, 'b'}
	m, err := UnmarshalRefuse(raw)
	if err != nil || m.Code != 4 || m.Text != "a\x7fb" {
		t.Errorf("UnmarshalRefuse with 0x7F: %#v %v", m, err)
	}
}

func TestRoomCreateHasToken(t *testing.T) {
	for _, m := range []RoomCreate{
		{Sid: a8(1), PublicSlots: 1, PrivateSlots: 2, HasToken: 0, Record: []byte{1}, Qos: []byte{2}},
		{Sid: a8(1), PublicSlots: 1, PrivateSlots: 2, HasToken: 1, Token: a16(0x50), Record: []byte{1}, Qos: []byte{2}},
	} {
		got, err := UnmarshalRoomCreate(m.Marshal())
		if err != nil || !reflect.DeepEqual(got, m) {
			t.Errorf("has_token %d: %#v %v", m.HasToken, got, err)
		}
	}
}

// ---- frames -----------------------------------------------------------------

// hm is mac16 computed here, from the standard library, not through Mac16.
func hm(key, msg []byte) (out [16]byte) {
	h := hmac.New(sha512.New, key)
	h.Write(msg)
	copy(out[:], h.Sum(nil))
	return
}

func le32(v uint32) []byte { b := make([]byte, 4); binary.LittleEndian.PutUint32(b, v); return b }

func TestMac16KnownAnswer(t *testing.T) {
	// RFC 4231 test case 1, HMAC-SHA-512, first 16 bytes (also checked with Python's hmac).
	key := bytes.Repeat([]byte{0x0b}, 20)
	got := Mac16(key, []byte("Hi There"))
	if want := mustHex(t, "87aa7cdea5ef619d4ff0b4241a1d6cb0"); !bytes.Equal(got[:], want) {
		t.Errorf("Mac16 %x want %x", got, want)
	}
}

func TestFrameLayoutAndRoundTrip(t *testing.T) {
	key := seqBytes(32, 0x70)
	body := []byte{0xA1, 0xA2, 0xA3}
	for _, k := range [][]byte{nil, key} {
		var buf bytes.Buffer
		if err := WriteFrame(&buf, k, DirClient, Frame{Type: 12, Seq: 0x01020304, Body: body}); err != nil {
			t.Fatal(err)
		}
		b := buf.Bytes()
		head := mustHex(t, "18000000"+"0c"+"04030201"+"a1a2a3") // len 24 = 1+4+3+16
		if !bytes.Equal(b[:len(head)], head) || len(b) != len(head)+16 {
			t.Fatalf("frame layout %x", b)
		}
		var wantMac [16]byte
		if k != nil {
			wantMac = hm(k, append(append([]byte{0x43}, le32(0x01020304)...), 0x0c, 0xA1, 0xA2, 0xA3))
		}
		if !bytes.Equal(b[len(head):], wantMac[:]) {
			t.Errorf("key %v: mac %x want %x", k != nil, b[len(head):], wantMac)
		}
		f, err := ReadFrame(bytes.NewReader(b), k, DirClient, 0x01020304)
		if err != nil || f.Type != 12 || f.Seq != 0x01020304 || !bytes.Equal(f.Body, body) {
			t.Errorf("read back %#v %v", f, err)
		}
	}
}

func frameBytes(t *testing.T, key []byte, dir byte, f Frame) []byte {
	t.Helper()
	var buf bytes.Buffer
	if err := WriteFrame(&buf, key, dir, f); err != nil {
		t.Fatal(err)
	}
	return buf.Bytes()
}

func TestFrameRefusals(t *testing.T) {
	key := seqBytes(32, 0x70)
	good := frameBytes(t, key, DirServer, Frame{Type: 9, Seq: 1, Body: []byte{1, 0, 0, 0, 0}})
	if _, err := ReadFrame(bytes.NewReader(good), key, DirServer, 1); err != nil {
		t.Fatalf("control frame refused: %v", err)
	}
	flip := func(i int, bit byte) []byte { b := append([]byte{}, good...); b[i] ^= bit; return b }
	cases := []struct {
		name string
		b    []byte
		key  []byte
		dir  byte
		seq  uint32
		want error
	}{
		{"mac first bit flipped", flip(len(good)-16, 0x01), key, DirServer, 1, ErrFrameMac},
		{"mac last bit flipped", flip(len(good)-1, 0x80), key, DirServer, 1, ErrFrameMac},
		{"type changed", flip(4, 0x02), key, DirServer, 1, ErrFrameMac},
		{"body changed", flip(9, 0x01), key, DirServer, 1, ErrFrameMac},
		{"other direction", good, key, DirClient, 1, ErrFrameMac},
		{"other key", good, seqBytes(32, 0x71), DirServer, 1, ErrFrameMac},
		{"non-zero mac before the key", good, nil, DirServer, 1, ErrFrameMac},
		{"seq one too high", frameBytes(t, key, DirServer, Frame{Type: 9, Seq: 2}), key, DirServer, 1, ErrFrameSeq},
		{"seq repeated", good, key, DirServer, 2, ErrFrameSeq},
		{"seq one too low", frameBytes(t, key, DirServer, Frame{Type: 9, Seq: 4}), key, DirServer, 5, ErrFrameSeq},
		{"len 65536", le32(65536), key, DirServer, 1, ErrFrameLen},
		{"len 4", append(le32(4), 9, 1, 0, 0, 0), key, DirServer, 1, ErrFrameLen},
		{"len 20", append(le32(20), make([]byte, 20)...), key, DirServer, 1, ErrFrameLen},
		{"len 0", le32(0), key, DirServer, 1, ErrFrameLen},
	}
	for _, c := range cases {
		if _, err := ReadFrame(bytes.NewReader(c.b), c.key, c.dir, c.seq); !errors.Is(err, c.want) {
			t.Errorf("%s: got %v, want %v", c.name, err, c.want)
		}
	}
	// A cut frame is a short read.
	if _, err := ReadFrame(bytes.NewReader(good[:len(good)-1]), key, DirServer, 1); !errors.Is(err, io.ErrUnexpectedEOF) {
		t.Errorf("cut frame: %v", err)
	}
}

func TestFrameSizeEdges(t *testing.T) {
	// len 21 (empty body) and len 65535 (body 65514) are the accepted edges.
	for _, n := range []int{0, MaxFrame - 21} {
		b := frameBytes(t, nil, DirClient, Frame{Type: 41, Seq: 1, Body: make([]byte, n)})
		if got := binary.LittleEndian.Uint32(b); got != uint32(21+n) {
			t.Errorf("body %d: len field %d", n, got)
		}
		f, err := ReadFrame(bytes.NewReader(b), nil, DirClient, 1)
		if err != nil || len(f.Body) != n {
			t.Errorf("body %d: %v", n, err)
		}
	}
	// One more byte cannot be written.
	if err := WriteFrame(io.Discard, nil, DirClient, Frame{Type: 41, Seq: 1, Body: make([]byte, MaxFrame-20)}); !errors.Is(err, ErrFrameLen) {
		t.Errorf("body 65515: %v", err)
	}
}

// ---- the session key ----------------------------------------------------------

// RFC 7748 section 6.1.
const (
	rfcAliceSecret = "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a"
	rfcAlicePublic = "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"
	rfcBobSecret   = "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb"
	rfcBobPublic   = "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"
	rfcShared      = "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"
)

func TestSessionKey(t *testing.T) {
	hello, chal := seqBytes(70, 1), seqBytes(112, 2)
	kA, tA, err := SessionKey(mustHex(t, rfcAliceSecret), mustHex(t, rfcBobPublic), hello, chal)
	if err != nil {
		t.Fatal(err)
	}
	kB, tB, err := SessionKey(mustHex(t, rfcBobSecret), mustHex(t, rfcAlicePublic), hello, chal)
	if err != nil {
		t.Fatal(err)
	}
	wantT := sha512.Sum512(append(append([]byte{}, hello...), chal...))
	wantK := sha512.Sum512(append(mustHex(t, rfcShared), wantT[:]...))
	if tA != wantT || tB != wantT {
		t.Errorf("T differs from SHA-512(HELLO body + CHALLENGE body)")
	}
	if !bytes.Equal(kA[:], wantK[:32]) || kA != kB {
		t.Errorf("K %x / %x, want %x", kA, kB, wantK[:32])
	}
	// T covers HELLO before CHALLENGE: swapping them changes the key.
	kS, _, _ := SessionKey(mustHex(t, rfcAliceSecret), mustHex(t, rfcBobPublic), chal, hello)
	if kS == kA {
		t.Errorf("swapped transcript gave the same K")
	}
}

func TestSessionKeyRefusesZeroShared(t *testing.T) {
	// Low-order points: X25519 with u = 0 or u = 1 gives an all-zero result.
	for _, peer := range []string{strings.Repeat("00", 32), "01" + strings.Repeat("00", 31)} {
		_, _, err := SessionKey(mustHex(t, rfcAliceSecret), mustHex(t, peer), []byte{1}, []byte{2})
		if !errors.Is(err, ErrZeroShared) {
			t.Errorf("peer %s: got %v, want ErrZeroShared", peer[:4], err)
		}
	}
	if _, _, err := SessionKey(seqBytes(31, 1), mustHex(t, rfcBobPublic), nil, nil); !errors.Is(err, ErrKeySize) {
		t.Errorf("31-byte secret: %v", err)
	}
	if _, _, err := SessionKey(mustHex(t, rfcAliceSecret), seqBytes(33, 1), nil, nil); !errors.Is(err, ErrKeySize) {
		t.Errorf("33-byte public: %v", err)
	}
}

func TestSignedMessages(t *testing.T) {
	hello := []byte{1, 2, 3}
	got := ChallengeSignMsg(hello, a32(0x10), a16(0x40))
	want := append(append(append([]byte("D4RO-srv-v1"), hello...), seqBytes(32, 0x10)...), seqBytes(16, 0x40)...)
	if !bytes.Equal(got, want) {
		t.Errorf("challenge signed message %x", got)
	}
	var tr [64]byte
	copy(tr[:], seqBytes(64, 5))
	if got := SigninSignMsg(tr); !bytes.Equal(got, append([]byte("D4RO-cli-v1"), tr[:]...)) {
		t.Errorf("signin signed message %x", got)
	}
}

// ---- ruling R6: counts bounded only by their u8 width ------------------------

func roomsN(n int) []RoomEntry {
	r := make([]RoomEntry, n)
	for i := range r {
		r[i] = RoomEntry{Sid: a8(byte(i)), HostNumber: uint32(i + 1)}
	}
	return r
}

func viewsN(n int) []View {
	v := make([]View, n)
	for i := range v {
		v[i] = View{ViewId: uint32(i + 1)}
	}
	return v
}

func pagesN(n int) []BoardPage {
	p := make([]BoardPage, n)
	for i := range p {
		p[i] = BoardPage{ViewId: uint32(i + 1)}
	}
	return p
}

func TestU8CountsAtTheirWidth(t *testing.T) {
	// ROOM_LIST count is not capped at ROOM_SEARCH's 25: 26 and 255 decode.
	for _, n := range []int{26, 255} {
		m := RoomList{Req: 7, Rooms: roomsN(n)}
		got, err := UnmarshalRoomList(m.Marshal())
		if err != nil || len(got.Rooms) != n || !reflect.DeepEqual(got, m) {
			t.Errorf("ROOM_LIST count %d: %d rooms, %v", n, len(got.Rooms), err)
		}
	}
	// The other u8-width counts at 255 decode too.
	if got, err := UnmarshalStats(Stats{Req: 1, Views: viewsN(255)}.Marshal()); err != nil || len(got.Views) != 255 {
		t.Errorf("STATS n_views 255: %v", err)
	}
	if got, err := UnmarshalStatsRead(StatsRead{Xuid: 1, ViewIds: make([]uint32, 255)}.Marshal()); err != nil || len(got.ViewIds) != 255 {
		t.Errorf("STATS_READ n 255: %v", err)
	}
	if got, err := UnmarshalWelcome(Welcome{Number: 1, Boards: pagesN(255)}.Marshal()); err != nil || len(got.Boards) != 255 {
		t.Errorf("WELCOME n_boards 255: %v", err)
	}
	// 256 entries cannot be written: Marshal panics naming the field (a bare
	// uint8(len) would wrap the count to 0 and send a malformed message).
	cases := []struct {
		name, field string
		m           encoder
	}{
		{"ROOM_LIST count", "count", RoomList{Req: 1, Rooms: roomsN(256)}},
		{"WELCOME n_views", "n_views", Welcome{Number: 1, Views: viewsN(256)}},
		{"STATS_WRITE n_views", "n_views", StatsWrite{Xuid: 1, Views: viewsN(256)}},
		{"STATS n_views", "n_views", Stats{Req: 1, Views: viewsN(256)}},
		{"STATS_READ n", "n", StatsRead{Xuid: 1, ViewIds: make([]uint32, 256)}},
		{"WELCOME n_boards", "n_boards", Welcome{Number: 1, Boards: pagesN(256)}},
	}
	for _, c := range cases {
		if p := marshalPanics(c.m); !strings.Contains(p, "Marshal: "+c.field+":") {
			t.Errorf("%s with 256 entries: panic %q, want one naming %q", c.name, p, c.field)
		}
	}
}

// ---- ruling R6: enum fields decode at any value -------------------------------

func TestEnumFieldsDecodeAnyValue(t *testing.T) {
	signin := Signin{Pubkey: a32(1), Name: "p", HasFp: 200, Fp: a32(2), Sig: a64(3)}
	if got, err := UnmarshalSignin(signin.Marshal()); err != nil || got.HasFp != 200 || !reflect.DeepEqual(got, signin) {
		t.Errorf("SIGNIN has_fp 200: %#v %v", got, err)
	}
	br := BoardRead{ViewId: 1, RatingProp: 2, Mode: 200, StartRank: 3, Xuid: 4, Rows: 5}
	if got, err := UnmarshalBoardRead(br.Marshal()); err != nil || got.Mode != 200 || !reflect.DeepEqual(got, br) {
		t.Errorf("BOARD_READ mode 200: %#v %v", got, err)
	}
	gone := RoomGone{Sid: a8(1), Reason: 200}
	if got, err := UnmarshalRoomGone(gone.Marshal()); err != nil || got.Reason != 200 || !reflect.DeepEqual(got, gone) {
		t.Errorf("ROOM_GONE reason 200: %#v %v", got, err)
	}
	st := Stats{Req: 1, Views: []View{{ViewId: 2, Props: []Prop{{PropId: 3, Op: 200, Type: 201, Raw: a8(4)}}}}}
	got, err := UnmarshalStats(st.Marshal())
	if err != nil || !reflect.DeepEqual(got, st) {
		t.Fatalf("PROP op 200 type 201: %#v %v", got, err)
	}
	if p := got.Views[0].Props[0]; p.Op != 200 || p.Type != 201 {
		t.Errorf("PROP op %d type %d, want 200 and 201", p.Op, p.Type)
	}
	mr := MatchResult{Sid: a8(1), MatchSeq: 2, Outcome: 200}
	if got, err := UnmarshalMatchResult(mr.Marshal()); err != nil || !reflect.DeepEqual(got, mr) {
		t.Errorf("MATCH_RESULT outcome 200: %#v %v", got, err)
	}
	ms := MatchSettled{Sid: a8(1), MatchSeq: 2, Track: 200, Status: 201}
	if got, err := UnmarshalMatchSettled(ms.Marshal()); err != nil || !reflect.DeepEqual(got, ms) {
		t.Errorf("MATCH_SETTLED track 200 status 201: %#v %v", got, err)
	}
	es := EconomyState{Req: 1, Flags: 200}
	if got, err := UnmarshalEconomyState(es.Marshal()); err != nil || !reflect.DeepEqual(got, es) {
		t.Errorf("ECONOMY_STATE flags 200: %#v %v", got, err)
	}
	eb := EconomyBuy{Cost: 1, IsFreeStarter: 200}
	if got, err := UnmarshalEconomyBuy(eb.Marshal()); err != nil || !reflect.DeepEqual(got, eb) {
		t.Errorf("ECONOMY_BUY is_free_starter 200: %#v %v", got, err)
	}
}

func TestParseRelayHeader(t *testing.T) {
	valid := []Relay{
		{Token: a16(0x11), From: 101, To: 202, Chan: 0, Payload: []byte{0xAA}},
		{Token: a16(0x22), From: 101, To: 202, Chan: 0, Payload: seqBytes(MaxGamePayload, 1)},
		{Token: a16(0x33), From: 101, To: 202, Chan: 1, Payload: seqBytes(ProbePayload, 2)},
		{Token: a16(0x44), From: 101, To: 202, Chan: 2, Payload: seqBytes(ProbePayload, 3)},
	}
	for _, r := range valid {
		b := r.Marshal()
		h, ok := ParseRelayHeader(b)
		if !ok {
			t.Fatalf("ParseRelayHeader rejected valid chan=%d len=%d", r.Chan, len(r.Payload))
		}
		if h.Token != r.Token || h.From != r.From || h.To != r.To || h.Chan != r.Chan {
			t.Fatalf("ParseRelayHeader got %+v, want token=%x from=%d to=%d chan=%d", h, r.Token, r.From, r.To, r.Chan)
		}
	}

	// Ensure ParseRelayHeader matches UnmarshalRelay+PayloadFits on malformed inputs.
	base := valid[0].Marshal()
	badMagic := append([]byte(nil), base...)
	badMagic[0] ^= 0xFF
	badVer := append([]byte(nil), base...)
	badVer[4] = UdpVersion + 1
	badKind := append([]byte(nil), base...)
	badKind[5] = KindDirect
	badChan := append([]byte(nil), base...)
	badChan[30] = 3
	badProbeShort := append([]byte(nil), valid[2].Marshal()...)
	badProbeShort = badProbeShort[:len(badProbeShort)-1]
	badProbeLong := append(append([]byte(nil), valid[2].Marshal()...), 0)
	overMax := append(append([]byte(nil), valid[1].Marshal()...), 0)

	invalid := [][]byte{
		nil,
		base[:RelayHeader-1],
		base[:RelayHeader], // chan 0 with empty payload
		badMagic,
		badVer,
		badKind,
		badChan,
		badProbeShort,
		badProbeLong,
		overMax,
	}
	for i, b := range invalid {
		if _, ok := ParseRelayHeader(b); ok {
			t.Errorf("invalid case %d (len %d): ParseRelayHeader accepted", i, len(b))
		}
		if r, err := UnmarshalRelay(b); err == nil && r.PayloadFits() {
			t.Errorf("invalid case %d (len %d): test fixture unexpectedly valid", i, len(b))
		}
	}

	if allocs := testing.AllocsPerRun(100, func() {
		if _, ok := ParseRelayHeader(base); !ok {
			t.Fatal("ParseRelayHeader failed")
		}
	}); allocs != 0 {
		t.Errorf("ParseRelayHeader allocs = %v, want 0", allocs)
	}
}

func TestMac16MatchesStdlibHmac(t *testing.T) {
	keys := [][]byte{
		nil,
		seqBytes(16, 1),
		seqBytes(32, 2),
		seqBytes(sha512.BlockSize, 3),
		seqBytes(sha512.BlockSize+1, 4),
		seqBytes(200, 5),
	}
	bodies := [][]byte{nil, {}, seqBytes(1, 9), seqBytes(64, 10), seqBytes(512, 11)}
	for _, key := range keys {
		for _, body := range bodies {
			f := Frame{Type: 12, Seq: 0x12345678, Body: body}
			got := frameMac(key, DirServer, f)
			if key == nil {
				if got != ([16]byte{}) {
					t.Fatalf("nil key frameMac = %x, want zero", got)
				}
				continue
			}
			h := hmac.New(sha512.New, key)
			var hdr [6]byte
			hdr[0] = DirServer
			binary.LittleEndian.PutUint32(hdr[1:5], f.Seq)
			hdr[5] = f.Type
			h.Write(hdr[:])
			h.Write(body)
			var want [16]byte
			copy(want[:], h.Sum(nil))
			if got != want {
				t.Fatalf("key len %d body len %d: frameMac %x, want %x", len(key), len(body), got, want)
			}
			// Also verify Mac16 single-slice entry point.
			msg := append(append([]byte(nil), hdr[:]...), body...)
			if got2 := Mac16(key, msg); got2 != want {
				t.Fatalf("key len %d body len %d: Mac16 %x, want %x", len(key), len(body), got2, want)
			}
		}
	}
	k32 := seqBytes(32, 7)
	f64 := Frame{Type: 12, Seq: 42, Body: seqBytes(64, 1)}
	if allocs := testing.AllocsPerRun(100, func() {
		_ = frameMac(k32, DirServer, f64)
	}); allocs != 0 {
		t.Errorf("frameMac allocs = %v, want 0", allocs)
	}
}

func TestPromoCodecs(t *testing.T) {
	// promo_list: empty body round-trip; trailing byte rejected.
	plBytes := (PromoList{}).Marshal()
	if len(plBytes) != 0 {
		t.Fatalf("PromoList layout: got %x, want empty", plBytes)
	}
	if _, err := UnmarshalPromoList(plBytes); err != nil {
		t.Fatalf("UnmarshalPromoList(empty): %v", err)
	}
	if _, err := UnmarshalPromoList([]byte{0x00}); !errors.Is(err, ErrTrailing) {
		t.Fatalf("UnmarshalPromoList(trailing): got %v, want ErrTrailing", err)
	}

	// promos: 0 items round-trip (ZackCashPct: 200).
	pEmpty := Promos{ZackCashPct: 200}
	pEmptyBytes := pEmpty.Marshal()
	wantEmpty := []byte{0xc8, 0x00, 0x00} // u16(200) LE | u8(0)
	if !bytes.Equal(pEmptyBytes, wantEmpty) {
		t.Fatalf("empty Promos layout: got %x, want %x", pEmptyBytes, wantEmpty)
	}
	if got, err := UnmarshalPromos(pEmptyBytes); err != nil || !reflect.DeepEqual(got, pEmpty) {
		t.Fatalf("empty Promos round-trip: got %#v (%v), want %#v", got, err, pEmpty)
	}
	if _, err := UnmarshalPromos(append(pEmptyBytes, 0x01)); !errors.Is(err, ErrTrailing) {
		t.Fatalf("Promos trailing byte: got %v, want ErrTrailing", err)
	}

	// promos: 1 item round-trip with UTF-8 texts.
	pOne := Promos{
		ZackCashPct: 150,
		Items: []PromoItem{{
			Id:             "holiday-2026",
			Flags:          0x07,
			ZackCash:       10000,
			LobbyId:        7,
			PopupText:      "Happy Holidays! +10,000 Zack Cash — enjoy!",
			NikkiGrantText: "Welcome to the Holiday Lobby! ❄",
			NikkiPickText:  "Holiday Lobby selected.",
		}},
	}
	pOneBytes := pOne.Marshal()
	if got, err := UnmarshalPromos(pOneBytes); err != nil || !reflect.DeepEqual(got, pOne) {
		t.Fatalf("1-item Promos round-trip: got %#v (%v), want %#v", got, err, pOne)
	}

	// promo_claim: stage 1 and stage 2 (with default lobby_id=0 and explicit lobby_id=10) round-trip + trailing byte rejection.
	for _, pc := range []PromoClaim{
		{Id: "holiday-2026", Stage: PromoStagePopup},
		{Id: "holiday-2026", Stage: PromoStageLobby},
		{Id: "holiday-2026", Stage: PromoStageLobby, LobbyId: MaxLobbyId},
	} {
		b := pc.Marshal()
		got, err := UnmarshalPromoClaim(b)
		if err != nil || !reflect.DeepEqual(got, pc) {
			t.Fatalf("PromoClaim %#v round-trip: got %#v (%v)", pc, got, err)
		}
		if _, err := UnmarshalPromoClaim(append(b, 0x00)); !errors.Is(err, ErrTrailing) {
			t.Fatalf("PromoClaim %#v trailing byte: got %v, want ErrTrailing", pc, err)
		}
	}
}

func TestProto3MatchAndEconomyCodecs(t *testing.T) {
	if Proto != 3 {
		t.Fatalf("Proto = %d, want 3", Proto)
	}
	if MatchOutcomeTeamAWin != 1 || MatchOutcomeTeamBWin != 2 || MatchOutcomeDraw != 3 ||
		MatchOutcomeForfeitByOther != 4 || MatchOutcomeForfeitBySelf != 5 {
		t.Fatalf("unexpected MatchOutcome constants")
	}
	if MatchStatusSettled != 0 || MatchStatusConflict != 1 || MatchStatusTimeout != 2 || MatchStatusForfeit != 3 {
		t.Fatalf("unexpected MatchStatus constants")
	}
	if EconomyFlagMigrated != 1 || EconomyFlagMigrationEligible != 2 || EconomyFlagForceClearNewBadges != 4 {
		t.Fatalf("unexpected EconomyFlag constants")
	}

	// Round-trip all 10 new Proto 3 messages.
	msgs := []struct {
		name   string
		msg    encoder
		decode func([]byte) (any, error)
	}{
		{"match_start_1v1", MatchStart{Sid: a8(1), MatchSeq: 10, Track: 1, Mode: 0, Rounds: 2, TeamA: []uint64{101}, TeamB: []uint64{202}}, dec(UnmarshalMatchStart)},
		{"match_start_2v2", MatchStart{Sid: a8(2), MatchSeq: 11, Track: 0, Mode: 4, Rounds: 3, TeamA: []uint64{101, 102}, TeamB: []uint64{201, 202}}, dec(UnmarshalMatchStart)},
		{"match_result", MatchResult{Sid: a8(3), MatchSeq: 12, Outcome: MatchOutcomeTeamBWin}, dec(UnmarshalMatchResult)},
		{"match_settled_neg", MatchSettled{Sid: a8(4), MatchSeq: 13, Track: 1, Status: MatchStatusForfeit, NewGp: 9550, GpDelta: -450, NewCash: 10000, CashDelta: 0}, dec(UnmarshalMatchSettled)},
		{"match_settled_bonus", MatchSettled{Sid: a8(5), MatchSeq: 0, Track: 1, Status: MatchStatusSettled, NewGp: 10200, GpDelta: 200, NewCash: 10400, CashDelta: 400}, dec(UnmarshalMatchSettled)},
		{"room_bonus_claim", RoomBonusClaim{Sid: a8(6), Track: 1, Mode: 1, Rounds: 3}, dec(UnmarshalRoomBonusClaim)},
		{"economy_get", EconomyGet{}, dec(UnmarshalEconomyGet)},
		{"economy_state_empty_blobs", EconomyState{Req: 0, Flags: EconomyFlagMigrationEligible, ResetEpoch: 0, Gp0e: 10000, Gp0f: 10000, ZackCash: 10000}, dec(UnmarshalEconomyState)},
		{"economy_state_full", EconomyState{Req: 7, Flags: EconomyFlagMigrated | EconomyFlagForceClearNewBadges, ResetEpoch: 3, Gp0e: 9900, Gp0f: 15000, ZackCash: 25000, PlaytimeSec: 3600, MilestoneSec: 1800, OwnedZ: seqBytes(24, 0x10), EquipZ: seqBytes(16, 0x40)}, dec(UnmarshalEconomyState)},
		{"economy_migrate", EconomyMigrate{ZackCash: 50000, PlaytimeSec: 12000, MilestoneSec: 7200, OwnedZ: seqBytes(20, 0x20), EquipZ: seqBytes(14, 0x50)}, dec(UnmarshalEconomyMigrate)},
		{"economy_buy", EconomyBuy{Cost: 1500, IsFreeStarter: 0, OwnedZ: seqBytes(18, 0x30)}, dec(UnmarshalEconomyBuy)},
		{"economy_milestone", EconomyMilestone{OwnedZ: seqBytes(12, 0x60)}, dec(UnmarshalEconomyMilestone)},
		{"economy_equip", EconomyEquip{EquipZ: seqBytes(10, 0x70)}, dec(UnmarshalEconomyEquip)},
	}
	for _, tc := range msgs {
		b := marshal(t, tc.msg)
		got, err := tc.decode(b)
		if err != nil {
			t.Fatalf("%s decode: %v", tc.name, err)
		}
		if !reflect.DeepEqual(got, tc.msg) {
			t.Fatalf("%s round-trip:\n got  %#v\n want %#v", tc.name, got, tc.msg)
		}
		if _, err := tc.decode(append(append([]byte(nil), b...), 0x00)); !errors.Is(err, ErrTrailing) {
			t.Fatalf("%s trailing byte: got %v, want ErrTrailing", tc.name, err)
		}
	}

	// UnmarshalMatchStart rejects len(TeamA) == 0, len(TeamA) == 3, and trailing bytes.
	if _, err := UnmarshalMatchStart(encodeLax(MatchStart{Sid: a8(1), TeamA: nil, TeamB: []uint64{1}})); !errors.Is(err, ErrBound) {
		t.Fatalf("MatchStart TeamA=0: got %v, want ErrBound", err)
	}
	if _, err := UnmarshalMatchStart(encodeLax(MatchStart{Sid: a8(1), TeamA: []uint64{1, 2, 3}, TeamB: []uint64{4}})); !errors.Is(err, ErrBound) {
		t.Fatalf("MatchStart TeamA=3: got %v, want ErrBound", err)
	}

	// UnmarshalEconomyState and UnmarshalEconomyBuy reject OwnedZ / EquipZ > MaxEconomyBlob (16384).
	over := make([]byte, MaxEconomyBlob+1)
	if _, err := UnmarshalEconomyState(encodeLax(EconomyState{OwnedZ: over})); !errors.Is(err, ErrBound) {
		t.Fatalf("EconomyState OwnedZ>MaxEconomyBlob: got %v, want ErrBound", err)
	}
	if _, err := UnmarshalEconomyState(encodeLax(EconomyState{EquipZ: over})); !errors.Is(err, ErrBound) {
		t.Fatalf("EconomyState EquipZ>MaxEconomyBlob: got %v, want ErrBound", err)
	}
	if _, err := UnmarshalEconomyBuy(encodeLax(EconomyBuy{OwnedZ: over})); !errors.Is(err, ErrBound) {
		t.Fatalf("EconomyBuy OwnedZ>MaxEconomyBlob: got %v, want ErrBound", err)
	}
}

func TestRoomClaimBounds(t *testing.T) {
	empty := RoomClaim{Sid: a8(0x33), PublicSlots: 2, PrivateSlots: 1}
	b := empty.Marshal()
	got, err := UnmarshalRoomClaim(b)
	if err != nil {
		t.Fatalf("empty RoomClaim decode: %v", err)
	}
	if !reflect.DeepEqual(got, empty) {
		t.Fatalf("empty RoomClaim round-trip: got %#v want %#v", got, empty)
	}
	if _, err := UnmarshalRoomClaim(encodeLax(RoomClaim{Sid: a8(0x33), Record: make([]byte, MaxRecord+1)})); !errors.Is(err, ErrBound) {
		t.Fatalf("RoomClaim Record>MaxRecord: got %v, want ErrBound", err)
	}
	if _, err := UnmarshalRoomClaim(encodeLax(RoomClaim{Sid: a8(0x33), Qos: make([]byte, MaxQos+1)})); !errors.Is(err, ErrBound) {
		t.Fatalf("RoomClaim Qos>MaxQos: got %v, want ErrBound", err)
	}
	if msg := marshalPanics(RoomClaim{Sid: a8(0x33), Record: make([]byte, MaxRecord+1)}); msg == "" {
		t.Fatalf("RoomClaim.Marshal with Record>MaxRecord did not panic")
	}
	if msg := marshalPanics(RoomClaim{Sid: a8(0x33), Qos: make([]byte, MaxQos+1)}); msg == "" {
		t.Fatalf("RoomClaim.Marshal with Qos>MaxQos did not panic")
	}
}

func friendEntriesN(n int) []FriendEntry {
	out := make([]FriendEntry, n)
	for i := range out {
		out[i] = FriendEntry{Number: uint32(i + 1), Xuid: 0x0009000000000000 + uint64(i+1), Name: "f"}
	}
	return out
}

func friendReqsN(n int) []FriendReqEntry {
	out := make([]FriendReqEntry, n)
	for i := range out {
		out[i] = FriendReqEntry{Number: uint32(i + 1), Name: "r"}
	}
	return out
}

func friendInvitesN(n int) []FriendInviteEntry {
	out := make([]FriendInviteEntry, n)
	for i := range out {
		out[i] = FriendInviteEntry{Sid: a8(byte(i + 1)), InviterNumber: uint32(i + 1), InviterName: "i", ExpiresS: 60}
	}
	return out
}

func friendHitsN(n int) []FriendSearchHit {
	out := make([]FriendSearchHit, n)
	for i := range out {
		out[i] = FriendSearchHit{Number: uint32(i + 1), Name: "h", Relation: FriendRelationNone}
	}
	return out
}

func TestFriendsWireRoundTripAndBounds(t *testing.T) {
	// Constants pinned from spec.
	if MaxFriends != 100 || MaxFriendReqs != 50 || MaxFriendInvites != 32 || MaxFriendSearch != 20 {
		t.Fatalf("unexpected friend bounds: %d %d %d %d", MaxFriends, MaxFriendReqs, MaxFriendInvites, MaxFriendSearch)
	}
	if FriendFlagOnline != 1 || FriendFlagInRoom != 2 || FriendFlagInMatch != 4 ||
		FriendFlagSameBuild != 8 || FriendFlagInviteOnly != 16 || FriendFlagHasInvite != 32 {
		t.Fatalf("unexpected FriendFlag constants")
	}
	if FriendRelationNone != 0 || FriendRelationFriend != 1 || FriendRelationOutgoing != 2 || FriendRelationIncoming != 3 {
		t.Fatalf("unexpected FriendRelation constants")
	}
	if FriendActionReqByName != 1 || FriendActionReqByNum != 2 || FriendActionAccept != 3 ||
		FriendActionDecline != 4 || FriendActionCancel != 5 || FriendActionRemove != 6 ||
		FriendActionAcceptAll != 7 || FriendActionDeclineAll != 8 {
		t.Fatalf("unexpected FriendAction op constants")
	}
	if FriendActionStatusOk != 0 || FriendActionStatusAutoAccepted != 1 || FriendActionStatusNotFound != 2 ||
		FriendActionStatusSelf != 3 || FriendActionStatusAlreadyFriend != 4 || FriendActionStatusAlreadyRequested != 5 ||
		FriendActionStatusListFull != 6 || FriendActionStatusTargetFull != 7 || FriendActionStatusTooManyPending != 8 ||
		FriendActionStatusGone != 9 || FriendActionStatusInvalid != 10 {
		t.Fatalf("unexpected FriendActionStatus constants")
	}
	if PrivacyAppearOffline != 1 || PrivacyInviteOnlyRooms != 2 || PrivacyPersistOptions != 4 {
		t.Fatalf("unexpected Privacy flag constants")
	}
	if FriendInviteStatusOk != 0 || FriendInviteStatusNotInRoom != 1 || FriendInviteStatusRoomFull != 2 ||
		FriendInviteStatusNotFriend != 3 || FriendInviteStatusOffline != 4 || FriendInviteStatusAlreadyInRoom != 5 ||
		FriendInviteStatusCooldown != 6 {
		t.Fatalf("unexpected FriendInviteStatus constants")
	}
	if RoomLookupStatusOk != 0 || RoomLookupStatusNoRoom != 1 || RoomLookupStatusFull != 2 ||
		RoomLookupStatusInviteOnly != 3 || RoomLookupStatusWrongBuild != 4 {
		t.Fatalf("unexpected RoomLookupStatus constants")
	}
	if LookupFlagHasRoom != 1 || LookupFlagHasInvite != 2 || LookupFlagInviteOnly != 4 {
		t.Fatalf("unexpected LookupFlag constants")
	}
	if FriendEventReqReceived != 1 || FriendEventReqAccepted != 2 || FriendEventReqDeclined != 3 ||
		FriendEventReqCancelled != 4 || FriendEventFriendRemoved != 5 {
		t.Fatalf("unexpected FriendEvent constants")
	}

	// Round-trip, short-input, and trailing-byte checks for all 14 friend message types (80..93).
	friendMsgs := []struct {
		name   string
		msg    encoder
		decode func([]byte) (any, error)
	}{
		{"friends_sync", FriendsSync{}, dec(UnmarshalFriendsSync)},
		{"friends_state_empty", FriendsState{Req: 1, PrivacyFlags: PrivacyAppearOffline}, dec(UnmarshalFriendsState)},
		{"friends_state_full", FriendsState{
			Req: 2, PrivacyFlags: PrivacyInviteOnlyRooms,
			Friends:  []FriendEntry{{Number: 10, Xuid: 0x000900000000000A, Name: "Alice", Flags: FriendFlagOnline | FriendFlagInRoom, Activity: 9, Sid: a8(1), PubSlots: 2, PrivSlots: 2, FilledPub: 1, FilledPriv: 1, EffectiveCap: 4}},
			Incoming: []FriendReqEntry{{Number: 11, Name: "Bob"}},
			Outgoing: []FriendReqEntry{{Number: 12, Name: "Cara"}},
			Invites:  []FriendInviteEntry{{Sid: a8(1), InviterNumber: 10, InviterName: "Alice", PubSlots: 2, PrivSlots: 2, FilledPub: 1, FilledPriv: 1, EffectiveCap: 4, ExpiresS: 180}},
		}, dec(UnmarshalFriendsState)},
		{"friend_search", FriendSearch{Prefix: "Al"}, dec(UnmarshalFriendSearch)},
		{"friend_search_result", FriendSearchResult{Req: 3, Hits: []FriendSearchHit{{Number: 10, Name: "Alice", Relation: FriendRelationFriend}}}, dec(UnmarshalFriendSearchResult)},
		{"friend_action", FriendAction{Op: FriendActionAccept, TargetNumber: 11, TargetName: "Bob"}, dec(UnmarshalFriendAction)},
		{"friend_action_result", FriendActionResult{Req: 4, Status: FriendActionStatusOk, TargetNumber: 11, TargetName: "Bob"}, dec(UnmarshalFriendActionResult)},
		{"presence_set", PresenceSet{Activity: 10, PrivacyFlags: PrivacyPersistOptions}, dec(UnmarshalPresenceSet)},
		{"friend_invite", FriendInvite{Sid: a8(2), TargetNumber: 10}, dec(UnmarshalFriendInvite)},
		{"friend_invite_result", FriendInviteResult{Req: 5, Status: FriendInviteStatusOk, SentCount: 1}, dec(UnmarshalFriendInviteResult)},
		{"room_lookup", RoomLookup{Sid: a8(3)}, dec(UnmarshalRoomLookup)},
		{"room_lookup_result_with_room", RoomLookupResult{
			Req: 6, Status: RoomLookupStatusOk, Flags: LookupFlagHasRoom | LookupFlagHasInvite,
			PubSlots: 2, PrivSlots: 2, FilledPub: 2, FilledPriv: 0, EffectiveCap: 4,
			Room: &RoomEntry{Sid: a8(3), HostNumber: 10, Filled: 2, Total: 4, HostRttMs: 42, Verdict: 1, Record: []byte{1, 2}, Qos: []byte{3}},
		}, dec(UnmarshalRoomLookupResult)},
		{"room_lookup_result_no_room", RoomLookupResult{
			Req: 7, Status: RoomLookupStatusFull, Flags: 0,
			PubSlots: 2, PrivSlots: 2, FilledPub: 2, FilledPriv: 1, EffectiveCap: 4,
		}, dec(UnmarshalRoomLookupResult)},
		{"friend_presence_push", FriendPresencePush{Entry: FriendEntry{Number: 10, Xuid: 0x000900000000000A, Name: "Alice", Flags: FriendFlagOnline, Activity: 1}}, dec(UnmarshalFriendPresencePush)},
		{"friend_event_push", FriendEventPush{Event: FriendEventFriendRemoved, Number: 10, Name: "Alice"}, dec(UnmarshalFriendEventPush)},
		{"friend_invite_push", FriendInvitePush{Invite: FriendInviteEntry{Sid: a8(4), InviterNumber: 10, InviterName: "Alice", PubSlots: 4, PrivSlots: 0, FilledPub: 1, FilledPriv: 0, EffectiveCap: 4, ExpiresS: 300}}, dec(UnmarshalFriendInvitePush)},
	}
	for _, tc := range friendMsgs {
		b := marshal(t, tc.msg)
		got, err := tc.decode(b)
		if err != nil {
			t.Fatalf("%s decode: %v", tc.name, err)
		}
		if !reflect.DeepEqual(got, tc.msg) {
			t.Fatalf("%s round-trip:\n got  %#v\n want %#v", tc.name, got, tc.msg)
		}
		if _, err := tc.decode(append(append([]byte(nil), b...), 0x00)); !errors.Is(err, ErrTrailing) {
			t.Fatalf("%s trailing byte: got %v, want ErrTrailing", tc.name, err)
		}
		for n := 0; n < len(b); n++ {
			if _, err := tc.decode(b[:n]); !errors.Is(err, ErrShort) {
				t.Fatalf("%s short %d/%d: got %v, want ErrShort", tc.name, n, len(b), err)
			}
		}
	}

	// Count and string length bounds: at bound passes, past bound fails both Marshal and Unmarshal.
	bounds := []boundCase{
		{"friends_state friends 100/101", "n_friends", ErrBound, FriendsState{Friends: friendEntriesN(MaxFriends)}, FriendsState{Friends: friendEntriesN(MaxFriends + 1)}, dec(UnmarshalFriendsState)},
		{"friends_state incoming 50/51", "n_in", ErrBound, FriendsState{Incoming: friendReqsN(MaxFriendReqs)}, FriendsState{Incoming: friendReqsN(MaxFriendReqs + 1)}, dec(UnmarshalFriendsState)},
		{"friends_state outgoing 50/51", "n_out", ErrBound, FriendsState{Outgoing: friendReqsN(MaxFriendReqs)}, FriendsState{Outgoing: friendReqsN(MaxFriendReqs + 1)}, dec(UnmarshalFriendsState)},
		{"friends_state invites 32/33", "n_invites", ErrBound, FriendsState{Invites: friendInvitesN(MaxFriendInvites)}, FriendsState{Invites: friendInvitesN(MaxFriendInvites + 1)}, dec(UnmarshalFriendsState)},
		{"friend_search_result hits 20/21", "count", ErrBound, FriendSearchResult{Hits: friendHitsN(MaxFriendSearch)}, FriendSearchResult{Hits: friendHitsN(MaxFriendSearch + 1)}, dec(UnmarshalFriendSearchResult)},
		{"friend_search prefix 15/16", "prefix", ErrBound, FriendSearch{Prefix: name(15)}, FriendSearch{Prefix: name(16)}, dec(UnmarshalFriendSearch)},
		{"friend_search_result hit name 15/16", "name", ErrBound, FriendSearchResult{Hits: []FriendSearchHit{{Name: name(15)}}}, FriendSearchResult{Hits: []FriendSearchHit{{Name: name(16)}}}, dec(UnmarshalFriendSearchResult)},
		{"friend_action target_name 15/16", "target_name", ErrBound, FriendAction{Op: 1, TargetName: name(15)}, FriendAction{Op: 1, TargetName: name(16)}, dec(UnmarshalFriendAction)},
		{"friend_action_result target_name 15/16", "target_name", ErrBound, FriendActionResult{TargetName: name(15)}, FriendActionResult{TargetName: name(16)}, dec(UnmarshalFriendActionResult)},
		{"friend_presence_push name 15/16", "name", ErrBound, FriendPresencePush{Entry: FriendEntry{Name: name(15)}}, FriendPresencePush{Entry: FriendEntry{Name: name(16)}}, dec(UnmarshalFriendPresencePush)},
		{"friend_event_push name 15/16", "name", ErrBound, FriendEventPush{Event: 1, Name: name(15)}, FriendEventPush{Event: 1, Name: name(16)}, dec(UnmarshalFriendEventPush)},
		{"friend_invite_push inviter_name 15/16", "inviter_name", ErrBound, FriendInvitePush{Invite: FriendInviteEntry{InviterName: name(15)}}, FriendInvitePush{Invite: FriendInviteEntry{InviterName: name(16)}}, dec(UnmarshalFriendInvitePush)},
		{"room_lookup_result record 8192/8193", "record", ErrBound,
			RoomLookupResult{Flags: LookupFlagHasRoom, Room: &RoomEntry{Sid: a8(1), Record: zeros(MaxRecord)}},
			RoomLookupResult{Flags: LookupFlagHasRoom, Room: &RoomEntry{Sid: a8(1), Record: zeros(MaxRecord + 1)}},
			dec(UnmarshalRoomLookupResult)},
		{"room_lookup_result qos 4096/4097", "qos", ErrBound,
			RoomLookupResult{Flags: LookupFlagHasRoom, Room: &RoomEntry{Sid: a8(1), Qos: zeros(MaxQos)}},
			RoomLookupResult{Flags: LookupFlagHasRoom, Room: &RoomEntry{Sid: a8(1), Qos: zeros(MaxQos + 1)}},
			dec(UnmarshalRoomLookupResult)},
	}
	for _, c := range bounds {
		b := marshal(t, c.at)
		got, err := c.decode(b)
		if err != nil {
			t.Errorf("%s: at bound: %v", c.name, err)
		} else if !reflect.DeepEqual(got, any(c.at)) {
			t.Errorf("%s: at bound: round-trip differs", c.name)
		}
		lax := encodeLax(c.past)
		if _, err := c.decode(lax); !errors.Is(err, c.want) || !strings.Contains(err.Error(), c.field) {
			t.Errorf("%s: past bound decode got %v, want %v naming %q", c.name, err, c.want, c.field)
		}
		if p := marshalPanics(c.past); !strings.Contains(p, c.field) {
			t.Errorf("%s: Marshal past bound: panic %q, want one naming %q", c.name, p, c.field)
		}
	}

	// RoomLookupResult HasRoom mismatch rejection (both encode and decode).
	hasRoomNil := RoomLookupResult{Req: 9, Status: RoomLookupStatusOk, Flags: LookupFlagHasRoom, Room: nil}
	if p := marshalPanics(hasRoomNil); !strings.Contains(p, "room") {
		t.Errorf("RoomLookupResult HasRoom=1 with Room=nil: panic %q, want one naming room", p)
	}
	if _, err := UnmarshalRoomLookupResult(encodeLax(hasRoomNil)); !errors.Is(err, ErrShort) {
		t.Errorf("RoomLookupResult HasRoom=1 with missing RoomEntry: got %v, want ErrShort", err)
	}
	noRoomSet := RoomLookupResult{Req: 10, Status: RoomLookupStatusNoRoom, Flags: 0, Room: &RoomEntry{Sid: a8(9)}}
	if p := marshalPanics(noRoomSet); !strings.Contains(p, "room") {
		t.Errorf("RoomLookupResult HasRoom=0 with Room!=nil: panic %q, want one naming room", p)
	}
	if _, err := UnmarshalRoomLookupResult(encodeLax(noRoomSet)); !errors.Is(err, ErrTrailing) {
		t.Errorf("RoomLookupResult HasRoom=0 with trailing RoomEntry: got %v, want ErrTrailing", err)
	}
}

func TestLobbyUxConstantsAndLayouts(t *testing.T) {
	if MemberFlagHost != 1 || MemberFlagConnMask != 0x06 || MemberFlagConnShift != 1 {
		t.Fatalf("MemberFlag constants: host=%d mask=%#x shift=%d", MemberFlagHost, MemberFlagConnMask, MemberFlagConnShift)
	}
	if ConnUnknown != 0 || ConnWired != 1 || ConnWifi != 2 {
		t.Fatalf("Conn constants: unknown=%d wired=%d wifi=%d", ConnUnknown, ConnWired, ConnWifi)
	}
	if StatusPingTooHigh != 11 || StatusProbeRequired != 12 {
		t.Fatalf("Status constants: ping_too_high=%d probe_required=%d", StatusPingTooHigh, StatusProbeRequired)
	}

	// Member.Flags conn bits: 0x01 | (2 << 1) = 0x05.
	flags := MemberFlagHost | (ConnWifi << MemberFlagConnShift)
	if flags != (0x01 | (2 << 1)) {
		t.Fatalf("flags=%#x, want 0x05", flags)
	}
	m := Members{Sid: a8(1), Token: a16(2), Verdict: 1, Members: []Member{
		{Number: 1, Xuid: 0x0009000000000001, Name: "H", Flags: flags, Ip: [4]byte{192, 0, 2, 1}, Port: 5000},
	}}
	gotM, err := UnmarshalMembers(m.Marshal())
	if err != nil {
		t.Fatalf("Members decode: %v", err)
	}
	if gotF := gotM.Members[0].Flags; gotF != 0x05 || (gotF&MemberFlagHost) == 0 || ((gotF&MemberFlagConnMask)>>MemberFlagConnShift) != ConnWifi {
		t.Fatalf("Members flags=%#x, want 0x05 (host + wifi)", gotF)
	}

	// ConnTypeSet accepts 0..2 and rejects 3 and 255.
	for _, ct := range []uint8{ConnUnknown, ConnWired, ConnWifi} {
		b := ConnTypeSet{ConnType: ct}.Marshal()
		if !bytes.Equal(b, []byte{ct}) {
			t.Fatalf("ConnTypeSet(%d) bytes=%x", ct, b)
		}
		if got, err := UnmarshalConnTypeSet(b); err != nil || got.ConnType != ct {
			t.Fatalf("ConnTypeSet(%d) decode: %#v %v", ct, got, err)
		}
	}
	for _, bad := range []uint8{3, 255} {
		if _, err := UnmarshalConnTypeSet([]byte{bad}); !errors.Is(err, ErrValue) {
			t.Fatalf("ConnTypeSet(%d) decode: got %v, want ErrValue", bad, err)
		}
		if p := marshalPanics(ConnTypeSet{ConnType: bad}); !strings.Contains(p, "conn_type") {
			t.Fatalf("ConnTypeSet(%d) Marshal panic=%q, want conn_type", bad, p)
		}
	}

	// RoomJoinPing accepts path 0..2 and rejects 3 and 255.
	for _, path := range []uint8{0, 1, 2} {
		jp := RoomJoinPing{Sid: a8(0x11), ProbeToken: a16(0x22), MeasuredRttMs: 0x0123, Path: path}
		b := jp.Marshal()
		if got, err := UnmarshalRoomJoinPing(b); err != nil || !reflect.DeepEqual(got, jp) {
			t.Fatalf("RoomJoinPing(path=%d) round-trip: %#v %v", path, got, err)
		}
	}
	for _, bad := range []uint8{3, 255} {
		jp := RoomJoinPing{Sid: a8(0x11), ProbeToken: a16(0x22), MeasuredRttMs: 50, Path: bad}
		if _, err := UnmarshalRoomJoinPing(encodeLax(jp)); !errors.Is(err, ErrValue) {
			t.Fatalf("RoomJoinPing(path=%d) decode: got %v, want ErrValue", bad, err)
		}
		if p := marshalPanics(jp); !strings.Contains(p, "path") {
			t.Fatalf("RoomJoinPing(path=%d) Marshal panic=%q, want path", bad, p)
		}
	}

	// RoomProbeGrant accepts any u8 status (R6).
	pg := RoomProbeGrant{Req: 9, Status: 200, MaxPingMs: 150, HostNumber: 42, HostIp: [4]byte{192, 0, 2, 7}, HostPort: 9999, ProbeToken: a16(0x33)}
	if got, err := UnmarshalRoomProbeGrant(pg.Marshal()); err != nil || !reflect.DeepEqual(got, pg) {
		t.Fatalf("RoomProbeGrant status 200: %#v %v", got, err)
	}

	// Exact UDP wire layouts & header refusals for PreProbe (44 bytes) and PrePong (38 bytes).
	pp := PreProbe{ProbeToken: a16(0x10), From: 0x04030201, To: 0x08070605, Id: 0x0C0B0A09, TMs: 0x100F0E0D, PeerIp: [4]byte{192, 0, 2, 9}, PeerPort: 0x1234}
	ppBytes := pp.Marshal()
	wantPp := append(mustHex(t, "4434524d0109"), seqBytes(16, 0x10)...)
	wantPp = append(wantPp, mustHex(t, "01020304"+"05060708"+"090a0b0c"+"0d0e0f10"+"c0000209"+"3412")...)
	if len(ppBytes) != 44 || !bytes.Equal(ppBytes, wantPp) {
		t.Fatalf("PreProbe layout (%d bytes):\n got  %x\n want %x", len(ppBytes), ppBytes, wantPp)
	}
	pn := PrePong{ProbeToken: a16(0x20), From: 0x08070605, To: 0x04030201, Id: 0x0C0B0A09, TMs: 0x100F0E0D}
	pnBytes := pn.Marshal()
	wantPn := append(mustHex(t, "4434524d010a"), seqBytes(16, 0x20)...)
	wantPn = append(wantPn, mustHex(t, "05060708"+"01020304"+"090a0b0c"+"0d0e0f10")...)
	if len(pnBytes) != 38 || !bytes.Equal(pnBytes, wantPn) {
		t.Fatalf("PrePong layout (%d bytes):\n got  %x\n want %x", len(pnBytes), pnBytes, wantPn)
	}
	badMagic := append([]byte(nil), ppBytes...)
	badMagic[0] ^= 1
	if _, err := UnmarshalPreProbe(badMagic); !errors.Is(err, ErrMagic) {
		t.Errorf("PreProbe bad magic: %v", err)
	}
	badVer := append([]byte(nil), pnBytes...)
	badVer[4] = 2
	if _, err := UnmarshalPrePong(badVer); !errors.Is(err, ErrVersion) {
		t.Errorf("PrePong bad ver: %v", err)
	}
	if _, err := UnmarshalPrePong(ppBytes[:38]); !errors.Is(err, ErrKind) {
		t.Errorf("PreProbe read as PrePong: %v", err)
	}
	if _, err := UnmarshalPreProbe(append(append([]byte(nil), pnBytes...), 0, 0, 0, 0, 0, 0)); !errors.Is(err, ErrKind) {
		t.Errorf("PrePong read as PreProbe: %v", err)
	}
}

func TestPromoPresentClaimAndMatchStartEx(t *testing.T) {
	if TypePromoPresentClaim != 63 {
		t.Fatalf("TypePromoPresentClaim = %d, want 63", TypePromoPresentClaim)
	}
	if TypeMatchStartEx != 100 {
		t.Fatalf("TypeMatchStartEx = %d, want 100", TypeMatchStartEx)
	}
	if PromoFlagPresentPending != 1<<3 {
		t.Fatalf("PromoFlagPresentPending = %#x, want 0x08", PromoFlagPresentPending)
	}
	if MatchStartFlagUnrankedAlpha != 1<<0 {
		t.Fatalf("MatchStartFlagUnrankedAlpha = %#x, want 0x01", MatchStartFlagUnrankedAlpha)
	}

	// PromoItem with PromoFlagPresentPending (0x08) round-trips; unknown flag 0x10 rejected.
	pPresent := Promos{
		ZackCashPct: 100,
		Items: []PromoItem{{
			Id:    "holiday-2026",
			Flags: PromoFlagPresentPending,
		}},
	}
	if got, err := UnmarshalPromos(pPresent.Marshal()); err != nil || !reflect.DeepEqual(got, pPresent) {
		t.Fatalf("PromoItem Flags=0x08 round-trip: got %#v (%v), want %#v", got, err, pPresent)
	}
	pBadFlag := Promos{ZackCashPct: 100, Items: []PromoItem{{Id: "holiday-2026", Flags: 0x10}}}
	if _, err := UnmarshalPromos(encodeLax(pBadFlag)); !errors.Is(err, ErrValue) {
		t.Fatalf("PromoItem Flags=0x10 decode: got %v, want ErrValue", err)
	}
	if p := marshalPanics(pBadFlag); !strings.Contains(p, "flags") {
		t.Fatalf("PromoItem Flags=0x10 Marshal panic=%q, want flags", p)
	}

	// PromoPresentClaim: non-empty OwnedZ and empty OwnedZ (silent claim) round-trip.
	for _, tc := range []struct {
		name string
		msg  PromoPresentClaim
	}{
		{"non_empty", PromoPresentClaim{Id: "holiday-2026", OwnedZ: seqBytes(24, 0x31)}},
		{"empty_silent_claim", PromoPresentClaim{Id: "holiday-2026", OwnedZ: nil}},
		{"max_blob", PromoPresentClaim{Id: strings.Repeat("z", MaxPromoIdLen), OwnedZ: make([]byte, MaxEconomyBlob)}},
	} {
		b := tc.msg.Marshal()
		got, err := UnmarshalPromoPresentClaim(b)
		if err != nil || !reflect.DeepEqual(got, tc.msg) {
			t.Fatalf("PromoPresentClaim %s round-trip: got %#v (%v), want %#v", tc.name, got, err, tc.msg)
		}
		if _, err := UnmarshalPromoPresentClaim(append(append([]byte(nil), b...), 0x00)); !errors.Is(err, ErrTrailing) {
			t.Fatalf("PromoPresentClaim %s trailing byte: got %v, want ErrTrailing", tc.name, err)
		}
	}
	// Invalid promo ids and oversized OwnedZ rejected.
	for _, bad := range []struct {
		name string
		msg  PromoPresentClaim
		want error
	}{
		{"empty_id", PromoPresentClaim{Id: ""}, ErrBound},
		{"uppercase_id", PromoPresentClaim{Id: "Holiday-2026"}, ErrValue},
		{"long_id", PromoPresentClaim{Id: strings.Repeat("a", MaxPromoIdLen+1)}, ErrBound},
		{"oversized_owned_z", PromoPresentClaim{Id: "ok-1", OwnedZ: make([]byte, MaxEconomyBlob+1)}, ErrBound},
	} {
		if _, err := UnmarshalPromoPresentClaim(encodeLax(bad.msg)); !errors.Is(err, bad.want) {
			t.Fatalf("PromoPresentClaim %s decode: got %v, want %v", bad.name, err, bad.want)
		}
		if p := marshalPanics(bad.msg); p == "" {
			t.Fatalf("PromoPresentClaim %s Marshal did not panic", bad.name)
		}
	}

	// MatchStartEx: Flags=0 and Flags=MatchStartFlagUnrankedAlpha round-trip; arbitrary track/mode/rounds match MatchStart rules.
	for _, tc := range []struct {
		name string
		msg  MatchStartEx
	}{
		{"flags_0", MatchStartEx{Sid: a8(1), MatchSeq: 10, Track: 1, Mode: 0, Rounds: 2, TeamA: []uint64{101}, TeamB: []uint64{202}, Flags: 0}},
		{"flags_unranked_alpha", MatchStartEx{Sid: a8(2), MatchSeq: 11, Track: 0, Mode: 4, Rounds: 3, TeamA: []uint64{101, 102}, TeamB: []uint64{201, 202}, Flags: MatchStartFlagUnrankedAlpha}},
		{"enum_r6_any_u8", MatchStartEx{Sid: a8(3), MatchSeq: 12, Track: 200, Mode: 201, Rounds: 202, TeamA: []uint64{1}, TeamB: []uint64{2}, Flags: 0}},
	} {
		b := tc.msg.Marshal()
		got, err := UnmarshalMatchStartEx(b)
		if err != nil || !reflect.DeepEqual(got, tc.msg) {
			t.Fatalf("MatchStartEx %s round-trip: got %#v (%v), want %#v", tc.name, got, err, tc.msg)
		}
		if _, err := UnmarshalMatchStartEx(append(append([]byte(nil), b...), 0x00)); !errors.Is(err, ErrTrailing) {
			t.Fatalf("MatchStartEx %s trailing byte: got %v, want ErrTrailing", tc.name, err)
		}
	}
	// Unknown flag 0x02 and invalid team sizes rejected.
	for _, bad := range []struct {
		name string
		msg  MatchStartEx
		want error
	}{
		{"flag_0x02", MatchStartEx{Sid: a8(1), TeamA: []uint64{1}, TeamB: []uint64{2}, Flags: 0x02}, ErrValue},
		{"flag_0xff", MatchStartEx{Sid: a8(1), TeamA: []uint64{1}, TeamB: []uint64{2}, Flags: 0xFF}, ErrValue},
		{"team_a_0", MatchStartEx{Sid: a8(1), TeamA: nil, TeamB: []uint64{2}}, ErrBound},
		{"team_a_3", MatchStartEx{Sid: a8(1), TeamA: []uint64{1, 2, 3}, TeamB: []uint64{4}}, ErrBound},
		{"team_b_0", MatchStartEx{Sid: a8(1), TeamA: []uint64{1}, TeamB: nil}, ErrBound},
		{"team_b_3", MatchStartEx{Sid: a8(1), TeamA: []uint64{1}, TeamB: []uint64{2, 3, 4}}, ErrBound},
	} {
		if _, err := UnmarshalMatchStartEx(encodeLax(bad.msg)); !errors.Is(err, bad.want) {
			t.Fatalf("MatchStartEx %s decode: got %v, want %v", bad.name, err, bad.want)
		}
		if p := marshalPanics(bad.msg); p == "" {
			t.Fatalf("MatchStartEx %s Marshal did not panic", bad.name)
		}
	}
}

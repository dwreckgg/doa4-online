package wire

import (
	"fmt"
	"unicode/utf8"
)

// TCP frame types (WIRE.md W1).
const (
	TypeHello         uint8 = 1
	TypeChallenge     uint8 = 2
	TypeRefuse        uint8 = 3
	TypeSignin        uint8 = 4
	TypeWelcome       uint8 = 5
	TypeAck           uint8 = 9
	TypeRoomCreate    uint8 = 10
	TypeRoomCreated   uint8 = 11
	TypeRoomSearch    uint8 = 12
	TypeRoomList      uint8 = 13
	TypeRoomJoin      uint8 = 14
	TypeRoomJoined    uint8 = 15
	TypeRoomLeave     uint8 = 16
	TypeRoomDelete    uint8 = 17
	TypeRoomStart     uint8 = 18
	TypeRoomEnd       uint8 = 19
	TypeRoomHeartbeat uint8 = 20
	TypeCatalogSet    uint8 = 21
	TypeRoomClaim     uint8 = 22
	TypeStatsWrite    uint8 = 30
	TypeStatsRead     uint8 = 31
	TypeStats         uint8 = 32
	TypeBoardRead     uint8 = 33
	TypeBoard         uint8 = 34
	TypeRttReport     uint8 = 40
	TypePing          uint8 = 41
	TypePong          uint8 = 42
	TypeMembers       uint8 = 50
	TypeRoomGone      uint8 = 51
	TypeReplaced      uint8 = 52
	TypeMemberCatalog uint8 = 53
	TypePromoList         uint8 = 60
	TypePromos            uint8 = 61
	TypePromoClaim        uint8 = 62
	TypePromoPresentClaim uint8 = 63
	TypeMatchStart       uint8 = 70
	TypeMatchResult      uint8 = 71
	TypeMatchSettled     uint8 = 72
	TypeRoomBonusClaim   uint8 = 73
	TypeEconomyGet       uint8 = 74
	TypeEconomyState     uint8 = 75
	TypeEconomyMigrate   uint8 = 76
	TypeEconomyBuy       uint8 = 77
	TypeEconomyMilestone uint8 = 78
	TypeEconomyEquip     uint8 = 79
	TypeFriendsSync        uint8 = 80
	TypeFriendsState       uint8 = 81
	TypeFriendSearch       uint8 = 82
	TypeFriendSearchResult uint8 = 83
	TypeFriendAction       uint8 = 84
	TypeFriendActionResult uint8 = 85
	TypePresenceSet        uint8 = 86
	TypeFriendInvite       uint8 = 87
	TypeFriendInviteResult uint8 = 88
	TypeRoomLookup         uint8 = 89
	TypeRoomLookupResult   uint8 = 90
	TypeFriendPresencePush uint8 = 91
	TypeFriendEventPush    uint8 = 92
	TypeFriendInvitePush   uint8 = 93
	TypeConnTypeSet        uint8 = 94
	TypeRoomProbeReq       uint8 = 96
	TypeRoomProbeGrant     uint8 = 97
	TypeRoomJoinPing       uint8 = 98
	TypeRoomRejoin         uint8 = 99
	TypeMatchStartEx       uint8 = 100
)

// Member.Flags bits, connection types, and room reply statuses (proto 3 additive).
const (
	MemberFlagHost      uint8 = 1 << 0
	MemberFlagConnMask  uint8 = 0x06
	MemberFlagConnShift uint8 = 1

	ConnUnknown uint8 = 0
	ConnWired   uint8 = 1
	ConnWifi    uint8 = 2

	StatusPingTooHigh   uint8 = 11
	StatusProbeRequired uint8 = 12
)

// Promo flags and claim stages.
const (
	PromoFlagPopupPending      uint8 = 1 << 0
	PromoFlagLobbyPending      uint8 = 1 << 1
	PromoFlagLobbyFallbackPick uint8 = 1 << 2
	PromoFlagPresentPending    uint8 = 1 << 3

	promoFlagsMask uint8 = PromoFlagPopupPending | PromoFlagLobbyPending | PromoFlagLobbyFallbackPick | PromoFlagPresentPending

	PromoStagePopup uint8 = 1
	PromoStageLobby uint8 = 2
)

// Match outcomes (MATCH_RESULT), settled statuses (MATCH_SETTLED), and economy flags (ECONOMY_STATE).
const (
	MatchOutcomeTeamAWin       uint8 = 1
	MatchOutcomeTeamBWin       uint8 = 2
	MatchOutcomeDraw           uint8 = 3
	MatchOutcomeForfeitByOther uint8 = 4
	MatchOutcomeForfeitBySelf  uint8 = 5

	MatchStatusSettled  uint8 = 0
	MatchStatusConflict uint8 = 1
	MatchStatusTimeout  uint8 = 2
	MatchStatusForfeit  uint8 = 3

	EconomyFlagMigrated            uint8 = 1 << 0
	EconomyFlagMigrationEligible   uint8 = 1 << 1
	EconomyFlagForceClearNewBadges uint8 = 1 << 2

	MatchStartFlagUnrankedAlpha uint8 = 1 << 0
	matchStartFlagsMask         uint8 = MatchStartFlagUnrankedAlpha
)

// Friends, presence, invites, and room-lookup flags and enums (types 80..93).
const (
	// FriendEntry flag bits.
	FriendFlagOnline     uint8 = 1 << 0
	FriendFlagInRoom     uint8 = 1 << 1
	FriendFlagInMatch    uint8 = 1 << 2
	FriendFlagSameBuild  uint8 = 1 << 3
	FriendFlagInviteOnly uint8 = 1 << 4
	FriendFlagHasInvite  uint8 = 1 << 5

	// FriendSearchHit.Relation values.
	FriendRelationNone     uint8 = 0
	FriendRelationFriend   uint8 = 1
	FriendRelationOutgoing uint8 = 2
	FriendRelationIncoming uint8 = 3

	// FriendAction.Op values.
	FriendActionReqByName  uint8 = 1
	FriendActionReqByNum   uint8 = 2
	FriendActionAccept     uint8 = 3
	FriendActionDecline    uint8 = 4
	FriendActionCancel     uint8 = 5
	FriendActionRemove     uint8 = 6
	FriendActionAcceptAll  uint8 = 7
	FriendActionDeclineAll uint8 = 8

	// FriendActionResult.Status values.
	FriendActionStatusOk               uint8 = 0
	FriendActionStatusAutoAccepted     uint8 = 1
	FriendActionStatusNotFound         uint8 = 2
	FriendActionStatusSelf             uint8 = 3
	FriendActionStatusAlreadyFriend    uint8 = 4
	FriendActionStatusAlreadyRequested uint8 = 5
	FriendActionStatusListFull         uint8 = 6
	FriendActionStatusTargetFull       uint8 = 7
	FriendActionStatusTooManyPending   uint8 = 8
	FriendActionStatusGone             uint8 = 9
	FriendActionStatusInvalid          uint8 = 10

	// PresenceSet.PrivacyFlags / FriendsState.PrivacyFlags bits.
	PrivacyAppearOffline   uint8 = 1 << 0
	PrivacyInviteOnlyRooms uint8 = 1 << 1
	PrivacyPersistOptions  uint8 = 1 << 2

	// FriendInviteResult.Status values.
	FriendInviteStatusOk            uint8 = 0
	FriendInviteStatusNotInRoom     uint8 = 1
	FriendInviteStatusRoomFull      uint8 = 2
	FriendInviteStatusNotFriend     uint8 = 3
	FriendInviteStatusOffline       uint8 = 4
	FriendInviteStatusAlreadyInRoom uint8 = 5
	FriendInviteStatusCooldown      uint8 = 6

	// RoomLookupResult.Status values.
	RoomLookupStatusOk         uint8 = 0
	RoomLookupStatusNoRoom     uint8 = 1
	RoomLookupStatusFull       uint8 = 2
	RoomLookupStatusInviteOnly uint8 = 3
	RoomLookupStatusWrongBuild uint8 = 4

	// RoomLookupResult.Flags bits.
	LookupFlagHasRoom    uint8 = 1 << 0
	LookupFlagHasInvite  uint8 = 1 << 1
	LookupFlagInviteOnly uint8 = 1 << 2

	// FriendEventPush.Event values.
	FriendEventReqReceived   uint8 = 1
	FriendEventReqAccepted   uint8 = 2
	FriendEventReqDeclined   uint8 = 3
	FriendEventReqCancelled  uint8 = 4
	FriendEventFriendRemoved uint8 = 5
)

// Bounds from WIRE.md W1.
const (
	MaxBuildId     = 32    // str32 build_id
	MaxRefuseText  = 120   // str120 text
	MaxName        = 15    // str15 name
	MaxRecord      = 8192  // blob16(8192) record
	MaxQos         = 4096  // blob16(4096) qos
	MaxCatalog     = 32768 // blob16(32768) catalog
	MaxProps       = 64    // n_props
	MaxBoardRows   = 10    // rows
	MaxMembers     = 16    // MEMBERS count
	MaxSearchRooms  = 25    // ROOM_SEARCH max
	MaxPromos       = 8     // PROMOS count
	MinZackCashPct  uint16 = 100
	MaxZackCashPct  uint16 = 1000
	MaxPromoIdLen   = 32
	MaxPromoTextLen = 512
	MaxLobbyId      uint8 = 10
	MaxEconomyBlob        = 16384 // blob16(16384) owned_z / equip_z
	MaxTeamPlayers        = 2     // MATCH_START team_a / team_b
	MaxFriends            = 100   // FRIENDS_STATE n_friends
	MaxFriendReqs         = 50    // FRIENDS_STATE n_in / n_out
	MaxFriendInvites      = 32    // FRIENDS_STATE n_invites
	MaxFriendSearch       = 20    // FRIEND_SEARCH_RESULT count
	maxU8Count            = 255   // a u8 count WIRE.md bounds by its width only
)

// decodeWith runs f over b and refuses the whole message on any failure.
func decodeWith[T any](b []byte, f func(r *rd) T) (T, error) {
	r := &rd{b: b}
	v := f(r)
	if err := r.done(); err != nil {
		var zero T
		return zero, err
	}
	return v, nil
}

// ---- shared pieces ------------------------------------------------------------

// Prop is PROP: u16 prop_id, u8 op, u8 type, u8 raw[8].
type Prop struct {
	PropId uint16  `wire:"prop_id"`
	Op     uint8   `wire:"op"`
	Type   uint8   `wire:"type"`
	Raw    [8]byte `wire:"raw"`
}

func writeProps(w *wr, ps []Prop) {
	w.count("n_props", len(ps), 0, MaxProps)
	for _, p := range ps {
		w.u16(p.PropId)
		w.u8(p.Op)
		w.u8(p.Type)
		w.raw(p.Raw[:])
	}
}

func readProps(r *rd) []Prop {
	n := r.count("n_props", 0, MaxProps)
	if n == 0 {
		return nil
	}
	ps := make([]Prop, n)
	for i := range ps {
		ps[i].PropId = r.u16()
		ps[i].Op = r.u8()
		ps[i].Type = r.u8()
		r.fixed(ps[i].Raw[:])
	}
	return ps
}

// View is VIEW: u32 view_id, u8 n_props, n_props x PROP.
type View struct {
	ViewId uint32 `wire:"view_id"`
	Props  []Prop `wire:"props"`
}

func writeViews(w *wr, vs []View) {
	w.count("n_views", len(vs), 0, maxU8Count)
	for _, v := range vs {
		w.u32(v.ViewId)
		writeProps(w, v.Props)
	}
}

func readViews(r *rd) []View {
	n := r.count("n_views", 0, maxU8Count)
	if n == 0 {
		return nil
	}
	vs := make([]View, n)
	for i := range vs {
		vs[i].ViewId = r.u32()
		vs[i].Props = readProps(r)
	}
	return vs
}

// BoardRow is one row of a BOARDPAGE: u32 rank, u64 xuid, str15 name, u8 n_props, n_props x PROP.
type BoardRow struct {
	Rank  uint32 `wire:"rank"`
	Xuid  uint64 `wire:"xuid"`
	Name  string `wire:"name"`
	Props []Prop `wire:"props"`
}

// BoardPage is BOARDPAGE: u32 view_id, u16 rating_prop, u32 total, u8 rows (0 to 10), rows x BoardRow.
type BoardPage struct {
	ViewId     uint32     `wire:"view_id"`
	RatingProp uint16     `wire:"rating_prop"`
	Total      uint32     `wire:"total"`
	Rows       []BoardRow `wire:"rows"`
}

func writeBoardPage(w *wr, p BoardPage) {
	w.u32(p.ViewId)
	w.u16(p.RatingProp)
	w.u32(p.Total)
	w.count("rows", len(p.Rows), 0, MaxBoardRows)
	for _, row := range p.Rows {
		w.u32(row.Rank)
		w.u64(row.Xuid)
		w.str("name", row.Name, MaxName)
		writeProps(w, row.Props)
	}
}

func readBoardPage(r *rd) BoardPage {
	var p BoardPage
	p.ViewId = r.u32()
	p.RatingProp = r.u16()
	p.Total = r.u32()
	n := r.count("rows", 0, MaxBoardRows)
	if n == 0 {
		return p
	}
	p.Rows = make([]BoardRow, n)
	for i := range p.Rows {
		p.Rows[i].Rank = r.u32()
		p.Rows[i].Xuid = r.u64()
		p.Rows[i].Name = r.str("name", MaxName)
		p.Rows[i].Props = readProps(r)
	}
	return p
}

// Member is MEMBER: u32 number, u64 xuid, str15 name, u8 flags, u8 ip[4], u16 port.
type Member struct {
	Number uint32  `wire:"number"`
	Xuid   uint64  `wire:"xuid"`
	Name   string  `wire:"name"`
	Flags  uint8   `wire:"flags"`
	Ip     [4]byte `wire:"ip"`
	Port   uint16  `wire:"port"`
}

// ---- handshake ------------------------------------------------------------------

// Hello is HELLO (type 1). The magic is written and checked by the codec;
// Proto is the sender's value (a receiver refuses a wrong one with REFUSE code 5).
type Hello struct {
	Proto       uint16   `wire:"proto"`
	BuildId     string   `wire:"build_id"`
	ClientEph   [32]byte `wire:"client_eph"`
	ClientNonce [16]byte `wire:"client_nonce"`
}

func (m Hello) encode(w *wr) {
	w.u32(MagicTCP)
	w.u16(m.Proto)
	w.str("build_id", m.BuildId, MaxBuildId)
	w.raw(m.ClientEph[:])
	w.raw(m.ClientNonce[:])
}

func (m Hello) Marshal() []byte { return encodeStrict(m) }

func UnmarshalHello(b []byte) (Hello, error) {
	return decodeWith(b, func(r *rd) (m Hello) {
		if magic := r.u32(); r.err == nil && magic != MagicTCP {
			r.fail(ErrMagic, "magic", "%#08x", magic)
		}
		m.Proto = r.u16()
		m.BuildId = r.str("build_id", MaxBuildId)
		r.fixed(m.ClientEph[:])
		r.fixed(m.ClientNonce[:])
		return
	})
}

// Challenge is CHALLENGE (type 2).
type Challenge struct {
	ServerEph   [32]byte `wire:"server_eph"`
	ServerNonce [16]byte `wire:"server_nonce"`
	Sig         [64]byte `wire:"sig"`
}

func (m Challenge) encode(w *wr) {
	w.raw(m.ServerEph[:])
	w.raw(m.ServerNonce[:])
	w.raw(m.Sig[:])
}

func (m Challenge) Marshal() []byte { return encodeStrict(m) }

func UnmarshalChallenge(b []byte) (Challenge, error) {
	return decodeWith(b, func(r *rd) (m Challenge) {
		r.fixed(m.ServerEph[:])
		r.fixed(m.ServerNonce[:])
		r.fixed(m.Sig[:])
		return
	})
}

// Refuse is REFUSE (type 3). Codes: 1 build not served, 2 name refused,
// 3 server full, 4 bad proof, 5 proto.
type Refuse struct {
	Code uint8  `wire:"code"`
	Text string `wire:"text"`
}

func (m Refuse) encode(w *wr) {
	w.u8(m.Code)
	w.str("text", m.Text, MaxRefuseText)
}

// Marshal refuses a text over 120 bytes or holding a byte outside 0x20-0x7E
// (the sender's rule of WIRE.md W1).
func (m Refuse) Marshal() ([]byte, error) {
	if len(m.Text) > MaxRefuseText {
		return nil, fmt.Errorf("%w: text: %d bytes, at most %d", ErrBound, len(m.Text), MaxRefuseText)
	}
	for i := 0; i < len(m.Text); i++ {
		if c := m.Text[i]; c < 0x20 || c > 0x7E {
			return nil, fmt.Errorf("%w: text byte %d is %#02x", ErrText, i, c)
		}
	}
	return encodeStrict(m), nil
}

// UnmarshalRefuse accepts any text byte; the client replaces bytes outside
// 0x20-0x7E before showing the text.
func UnmarshalRefuse(b []byte) (Refuse, error) {
	return decodeWith(b, func(r *rd) (m Refuse) {
		m.Code = r.u8()
		m.Text = r.str("text", MaxRefuseText)
		return
	})
}

// Signin is SIGNIN (type 4).
type Signin struct {
	Pubkey [32]byte `wire:"pubkey"`
	Name   string   `wire:"name"`
	HasFp  uint8    `wire:"has_fp"`
	Fp     [32]byte `wire:"fp"`
	Sig    [64]byte `wire:"sig"`
}

func (m Signin) encode(w *wr) {
	w.raw(m.Pubkey[:])
	w.str("name", m.Name, MaxName)
	w.u8(m.HasFp)
	w.raw(m.Fp[:])
	w.raw(m.Sig[:])
}

func (m Signin) Marshal() []byte { return encodeStrict(m) }

func UnmarshalSignin(b []byte) (Signin, error) {
	return decodeWith(b, func(r *rd) (m Signin) {
		r.fixed(m.Pubkey[:])
		m.Name = r.str("name", MaxName)
		m.HasFp = r.u8()
		r.fixed(m.Fp[:])
		r.fixed(m.Sig[:])
		return
	})
}

// Welcome is WELCOME (type 5).
type Welcome struct {
	Number     uint32      `wire:"number"`
	Xuid       uint64      `wire:"xuid"`
	UdpTicket  [16]byte    `wire:"udp_ticket"`
	UdpPort    uint16      `wire:"udp_port"`
	HeartbeatS uint8       `wire:"heartbeat_s"`
	Views      []View      `wire:"views"`
	Boards     []BoardPage `wire:"boards"`
}

func (m Welcome) encode(w *wr) {
	w.u32(m.Number)
	w.u64(m.Xuid)
	w.raw(m.UdpTicket[:])
	w.u16(m.UdpPort)
	w.u8(m.HeartbeatS)
	writeViews(w, m.Views)
	w.count("n_boards", len(m.Boards), 0, maxU8Count)
	for _, p := range m.Boards {
		writeBoardPage(w, p)
	}
}

func (m Welcome) Marshal() []byte { return encodeStrict(m) }

func UnmarshalWelcome(b []byte) (Welcome, error) {
	return decodeWith(b, func(r *rd) (m Welcome) {
		m.Number = r.u32()
		m.Xuid = r.u64()
		r.fixed(m.UdpTicket[:])
		m.UdpPort = r.u16()
		m.HeartbeatS = r.u8()
		m.Views = readViews(r)
		if n := r.count("n_boards", 0, maxU8Count); n > 0 {
			m.Boards = make([]BoardPage, n)
			for i := range m.Boards {
				m.Boards[i] = readBoardPage(r)
			}
		}
		return
	})
}

// ---- requests and replies ---------------------------------------------------------

// Ack is ACK (type 9).
type Ack struct {
	Req    uint32 `wire:"req"`
	Status uint8  `wire:"status"`
}

func (m Ack) encode(w *wr)    { w.u32(m.Req); w.u8(m.Status) }
func (m Ack) Marshal() []byte { return encodeStrict(m) }
func UnmarshalAck(b []byte) (Ack, error) {
	return decodeWith(b, func(r *rd) (m Ack) { m.Req = r.u32(); m.Status = r.u8(); return })
}

// RoomCreate is ROOM_CREATE (type 10). HasToken is 0 or 1; Token is zero when HasToken is 0.
type RoomCreate struct {
	Sid          [8]byte  `wire:"sid"`
	PublicSlots  uint8    `wire:"public_slots"`
	PrivateSlots uint8    `wire:"private_slots"`
	HasToken     uint8    `wire:"has_token"`
	Token        [16]byte `wire:"token"`
	Record       []byte   `wire:"record"`
	Qos          []byte   `wire:"qos"`
}

func (m RoomCreate) encode(w *wr) {
	if m.HasToken > 1 {
		w.boundPanic("has_token", "%d, allowed 0 or 1", m.HasToken)
	}
	if m.HasToken == 0 && m.Token != ([16]byte{}) {
		w.boundPanic("token", "must be zero when has_token is 0")
	}
	w.raw(m.Sid[:])
	w.u8(m.PublicSlots)
	w.u8(m.PrivateSlots)
	w.u8(m.HasToken)
	w.raw(m.Token[:])
	w.blob16("record", m.Record, MaxRecord)
	w.blob16("qos", m.Qos, MaxQos)
}

func (m RoomCreate) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomCreate(b []byte) (RoomCreate, error) {
	return decodeWith(b, func(r *rd) (m RoomCreate) {
		r.fixed(m.Sid[:])
		m.PublicSlots = r.u8()
		m.PrivateSlots = r.u8()
		m.HasToken = r.u8()
		r.fixed(m.Token[:])
		if r.err == nil && m.HasToken > 1 {
			r.fail(ErrValue, "has_token", "%d, allowed 0 or 1", m.HasToken)
		}
		if r.err == nil && m.HasToken == 0 && m.Token != ([16]byte{}) {
			r.fail(ErrValue, "token", "must be zero when has_token is 0")
		}
		m.Record = r.blob16("record", MaxRecord)
		m.Qos = r.blob16("qos", MaxQos)
		return
	})
}

// RoomCreated is ROOM_CREATED (type 11).
type RoomCreated struct {
	Req    uint32   `wire:"req"`
	Status uint8    `wire:"status"`
	Token  [16]byte `wire:"token"`
}

func (m RoomCreated) encode(w *wr)    { w.u32(m.Req); w.u8(m.Status); w.raw(m.Token[:]) }
func (m RoomCreated) Marshal() []byte { return encodeStrict(m) }
func UnmarshalRoomCreated(b []byte) (RoomCreated, error) {
	return decodeWith(b, func(r *rd) (m RoomCreated) {
		m.Req = r.u32()
		m.Status = r.u8()
		r.fixed(m.Token[:])
		return
	})
}

// RoomSearch is ROOM_SEARCH (type 12): u8 max, 1 to 25.
type RoomSearch struct {
	Max uint8 `wire:"max"`
}

func (m RoomSearch) encode(w *wr)    { w.count("max", int(m.Max), 1, MaxSearchRooms) }
func (m RoomSearch) Marshal() []byte { return encodeStrict(m) }
func UnmarshalRoomSearch(b []byte) (RoomSearch, error) {
	return decodeWith(b, func(r *rd) (m RoomSearch) { m.Max = uint8(r.count("max", 1, MaxSearchRooms)); return })
}

// RoomEntry is one room of a ROOM_LIST.
type RoomEntry struct {
	Sid        [8]byte `wire:"sid"`
	HostNumber uint32  `wire:"host_number"`
	Filled     uint8   `wire:"filled"`
	Total      uint8   `wire:"total"`
	HostRttMs  uint16  `wire:"host_rtt_ms"`
	Verdict    uint8   `wire:"verdict"`
	Record     []byte  `wire:"record"`
	Qos        []byte  `wire:"qos"`
}

func writeRoomEntry(w *wr, e RoomEntry) {
	w.raw(e.Sid[:])
	w.u32(e.HostNumber)
	w.u8(e.Filled)
	w.u8(e.Total)
	w.u16(e.HostRttMs)
	w.u8(e.Verdict)
	w.blob16("record", e.Record, MaxRecord)
	w.blob16("qos", e.Qos, MaxQos)
}

func readRoomEntry(r *rd) (e RoomEntry) {
	r.fixed(e.Sid[:])
	e.HostNumber = r.u32()
	e.Filled = r.u8()
	e.Total = r.u8()
	e.HostRttMs = r.u16()
	e.Verdict = r.u8()
	e.Record = r.blob16("record", MaxRecord)
	e.Qos = r.blob16("qos", MaxQos)
	return
}

// RoomList is ROOM_LIST (type 13).
type RoomList struct {
	Req   uint32      `wire:"req"`
	Rooms []RoomEntry `wire:"rooms"`
}

func (m RoomList) encode(w *wr) {
	w.u32(m.Req)
	w.count("count", len(m.Rooms), 0, maxU8Count)
	for _, e := range m.Rooms {
		writeRoomEntry(w, e)
	}
}

func (m RoomList) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomList(b []byte) (RoomList, error) {
	return decodeWith(b, func(r *rd) (m RoomList) {
		m.Req = r.u32()
		n := r.count("count", 0, maxU8Count)
		if n == 0 {
			return
		}
		m.Rooms = make([]RoomEntry, n)
		for i := range m.Rooms {
			m.Rooms[i] = readRoomEntry(r)
		}
		return
	})
}

// The five requests whose body is one sid[8].
type (
	RoomJoin struct {
		Sid [8]byte `wire:"sid"`
	} // ROOM_JOIN (type 14)
	RoomLeave struct {
		Sid [8]byte `wire:"sid"`
	} // ROOM_LEAVE (type 16)
	RoomDelete struct {
		Sid [8]byte `wire:"sid"`
	} // ROOM_DELETE (type 17)
	RoomStart struct {
		Sid [8]byte `wire:"sid"`
	} // ROOM_START (type 18)
	RoomEnd struct {
		Sid [8]byte `wire:"sid"`
	} // ROOM_END (type 19)
)

func readSid(b []byte) ([8]byte, error) {
	return decodeWith(b, func(r *rd) (s [8]byte) { r.fixed(s[:]); return })
}

func (m RoomJoin) encode(w *wr)   { w.raw(m.Sid[:]) }
func (m RoomLeave) encode(w *wr)  { w.raw(m.Sid[:]) }
func (m RoomDelete) encode(w *wr) { w.raw(m.Sid[:]) }
func (m RoomStart) encode(w *wr)  { w.raw(m.Sid[:]) }
func (m RoomEnd) encode(w *wr)    { w.raw(m.Sid[:]) }

func (m RoomJoin) Marshal() []byte   { return encodeStrict(m) }
func (m RoomLeave) Marshal() []byte  { return encodeStrict(m) }
func (m RoomDelete) Marshal() []byte { return encodeStrict(m) }
func (m RoomStart) Marshal() []byte  { return encodeStrict(m) }
func (m RoomEnd) Marshal() []byte    { return encodeStrict(m) }

func UnmarshalRoomJoin(b []byte) (RoomJoin, error) {
	s, err := readSid(b)
	return RoomJoin{Sid: s}, err
}
func UnmarshalRoomLeave(b []byte) (RoomLeave, error) {
	s, err := readSid(b)
	return RoomLeave{Sid: s}, err
}
func UnmarshalRoomDelete(b []byte) (RoomDelete, error) {
	s, err := readSid(b)
	return RoomDelete{Sid: s}, err
}
func UnmarshalRoomStart(b []byte) (RoomStart, error) {
	s, err := readSid(b)
	return RoomStart{Sid: s}, err
}
func UnmarshalRoomEnd(b []byte) (RoomEnd, error) {
	s, err := readSid(b)
	return RoomEnd{Sid: s}, err
}

// RoomJoined is ROOM_JOINED (type 15).
type RoomJoined struct {
	Req    uint32   `wire:"req"`
	Status uint8    `wire:"status"`
	Token  [16]byte `wire:"token"`
}

func (m RoomJoined) encode(w *wr)    { w.u32(m.Req); w.u8(m.Status); w.raw(m.Token[:]) }
func (m RoomJoined) Marshal() []byte { return encodeStrict(m) }
func UnmarshalRoomJoined(b []byte) (RoomJoined, error) {
	return decodeWith(b, func(r *rd) (m RoomJoined) {
		m.Req = r.u32()
		m.Status = r.u8()
		r.fixed(m.Token[:])
		return
	})
}

// RoomHeartbeat is ROOM_HEARTBEAT (type 20); a qos of length 0 means unchanged.
type RoomHeartbeat struct {
	Sid    [8]byte `wire:"sid"`
	Filled uint8   `wire:"filled"`
	Qos    []byte  `wire:"qos"`
}

func (m RoomHeartbeat) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u8(m.Filled)
	w.blob16("qos", m.Qos, MaxQos)
}

func (m RoomHeartbeat) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomHeartbeat(b []byte) (RoomHeartbeat, error) {
	return decodeWith(b, func(r *rd) (m RoomHeartbeat) {
		r.fixed(m.Sid[:])
		m.Filled = r.u8()
		m.Qos = r.blob16("qos", MaxQos)
		return
	})
}

// CatalogSet is CATALOG_SET (type 21): blob16(32768) catalog.
type CatalogSet struct {
	Catalog []byte `wire:"catalog"`
}

func (m CatalogSet) encode(w *wr) {
	w.blob16("catalog", m.Catalog, MaxCatalog)
}

func (m CatalogSet) Marshal() []byte { return encodeStrict(m) }

func UnmarshalCatalogSet(b []byte) (CatalogSet, error) {
	return decodeWith(b, func(r *rd) (m CatalogSet) {
		m.Catalog = r.blob16("catalog", MaxCatalog)
		return
	})
}

// RoomClaim is ROOM_CLAIM (type 22): claim host ownership of an existing
// host-absent room in place, keeping its sid and token.
type RoomClaim struct {
	Sid          [8]byte `wire:"sid"`
	PublicSlots  uint8   `wire:"public_slots"`
	PrivateSlots uint8   `wire:"private_slots"`
	Record       []byte  `wire:"record"`
	Qos          []byte  `wire:"qos"`
}

func (m RoomClaim) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u8(m.PublicSlots)
	w.u8(m.PrivateSlots)
	w.blob16("record", m.Record, MaxRecord)
	w.blob16("qos", m.Qos, MaxQos)
}

func (m RoomClaim) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomClaim(b []byte) (RoomClaim, error) {
	return decodeWith(b, func(r *rd) (m RoomClaim) {
		r.fixed(m.Sid[:])
		m.PublicSlots = r.u8()
		m.PrivateSlots = r.u8()
		m.Record = r.blob16("record", MaxRecord)
		m.Qos = r.blob16("qos", MaxQos)
		return
	})
}

// StatsWrite is STATS_WRITE (type 30).
type StatsWrite struct {
	WriteId [16]byte `wire:"write_id"`
	Xuid    uint64   `wire:"xuid"`
	Views   []View   `wire:"views"`
}

func (m StatsWrite) encode(w *wr) {
	w.raw(m.WriteId[:])
	w.u64(m.Xuid)
	writeViews(w, m.Views)
}

func (m StatsWrite) Marshal() []byte { return encodeStrict(m) }

func UnmarshalStatsWrite(b []byte) (StatsWrite, error) {
	return decodeWith(b, func(r *rd) (m StatsWrite) {
		r.fixed(m.WriteId[:])
		m.Xuid = r.u64()
		m.Views = readViews(r)
		return
	})
}

// StatsRead is STATS_READ (type 31).
type StatsRead struct {
	Xuid    uint64   `wire:"xuid"`
	ViewIds []uint32 `wire:"view_ids"`
}

func (m StatsRead) encode(w *wr) {
	w.u64(m.Xuid)
	w.count("n", len(m.ViewIds), 0, maxU8Count)
	for _, v := range m.ViewIds {
		w.u32(v)
	}
}

func (m StatsRead) Marshal() []byte { return encodeStrict(m) }

func UnmarshalStatsRead(b []byte) (StatsRead, error) {
	return decodeWith(b, func(r *rd) (m StatsRead) {
		m.Xuid = r.u64()
		if n := r.count("n", 0, maxU8Count); n > 0 {
			m.ViewIds = make([]uint32, n)
			for i := range m.ViewIds {
				m.ViewIds[i] = r.u32()
			}
		}
		return
	})
}

// Stats is STATS (type 32).
type Stats struct {
	Req   uint32 `wire:"req"`
	Views []View `wire:"views"`
}

func (m Stats) encode(w *wr)    { w.u32(m.Req); writeViews(w, m.Views) }
func (m Stats) Marshal() []byte { return encodeStrict(m) }
func UnmarshalStats(b []byte) (Stats, error) {
	return decodeWith(b, func(r *rd) (m Stats) { m.Req = r.u32(); m.Views = readViews(r); return })
}

// BoardRead is BOARD_READ (type 33). Mode: 0 = from rank, 1 = around xuid
// (any value decodes; the receiver judges it). Rows: 1 to 10.
type BoardRead struct {
	ViewId     uint32 `wire:"view_id"`
	RatingProp uint16 `wire:"rating_prop"`
	Mode       uint8  `wire:"mode"`
	StartRank  uint32 `wire:"start_rank"`
	Xuid       uint64 `wire:"xuid"`
	Rows       uint8  `wire:"rows"`
}

func (m BoardRead) encode(w *wr) {
	w.u32(m.ViewId)
	w.u16(m.RatingProp)
	w.u8(m.Mode)
	w.u32(m.StartRank)
	w.u64(m.Xuid)
	w.count("rows", int(m.Rows), 1, MaxBoardRows)
}

func (m BoardRead) Marshal() []byte { return encodeStrict(m) }

func UnmarshalBoardRead(b []byte) (BoardRead, error) {
	return decodeWith(b, func(r *rd) (m BoardRead) {
		m.ViewId = r.u32()
		m.RatingProp = r.u16()
		m.Mode = r.u8()
		m.StartRank = r.u32()
		m.Xuid = r.u64()
		m.Rows = uint8(r.count("rows", 1, MaxBoardRows))
		return
	})
}

// Board is BOARD (type 34).
type Board struct {
	Req  uint32    `wire:"req"`
	Page BoardPage `wire:"page"`
}

func (m Board) encode(w *wr)    { w.u32(m.Req); writeBoardPage(w, m.Page) }
func (m Board) Marshal() []byte { return encodeStrict(m) }
func UnmarshalBoard(b []byte) (Board, error) {
	return decodeWith(b, func(r *rd) (m Board) { m.Req = r.u32(); m.Page = readBoardPage(r); return })
}

// RttReport is RTT_REPORT (type 40).
type RttReport struct {
	ServerRttMs uint16 `wire:"server_rtt_ms"`
}

func (m RttReport) encode(w *wr)    { w.u16(m.ServerRttMs) }
func (m RttReport) Marshal() []byte { return encodeStrict(m) }
func UnmarshalRttReport(b []byte) (RttReport, error) {
	return decodeWith(b, func(r *rd) (m RttReport) { m.ServerRttMs = r.u16(); return })
}

// Ping is PING (type 41): empty.
type Ping struct{}

func (m Ping) encode(w *wr)    {}
func (m Ping) Marshal() []byte { return encodeStrict(m) }
func UnmarshalPing(b []byte) (Ping, error) {
	return decodeWith(b, func(r *rd) (m Ping) { return })
}

// Pong is PONG (type 42).
type Pong struct {
	Req uint32 `wire:"req"`
}

func (m Pong) encode(w *wr)    { w.u32(m.Req) }
func (m Pong) Marshal() []byte { return encodeStrict(m) }
func UnmarshalPong(b []byte) (Pong, error) {
	return decodeWith(b, func(r *rd) (m Pong) { m.Req = r.u32(); return })
}

// Members is MEMBERS (type 50): count 1 to 16.
type Members struct {
	Sid     [8]byte  `wire:"sid"`
	Token   [16]byte `wire:"token"`
	Verdict uint8    `wire:"verdict"`
	Members []Member `wire:"members"`
}

func (m Members) encode(w *wr) {
	w.raw(m.Sid[:])
	w.raw(m.Token[:])
	w.u8(m.Verdict)
	w.count("count", len(m.Members), 1, MaxMembers)
	for _, e := range m.Members {
		w.u32(e.Number)
		w.u64(e.Xuid)
		w.str("name", e.Name, MaxName)
		w.u8(e.Flags)
		w.raw(e.Ip[:])
		w.u16(e.Port)
	}
}

func (m Members) Marshal() []byte { return encodeStrict(m) }

func UnmarshalMembers(b []byte) (Members, error) {
	return decodeWith(b, func(r *rd) (m Members) {
		r.fixed(m.Sid[:])
		r.fixed(m.Token[:])
		m.Verdict = r.u8()
		n := r.count("count", 1, MaxMembers)
		if n == 0 {
			return
		}
		m.Members = make([]Member, n)
		for i := range m.Members {
			e := &m.Members[i]
			e.Number = r.u32()
			e.Xuid = r.u64()
			e.Name = r.str("name", MaxName)
			e.Flags = r.u8()
			r.fixed(e.Ip[:])
			e.Port = r.u16()
		}
		return
	})
}

// RoomGone is ROOM_GONE (type 51). Reason: 1 expired, 2 deleted by host.
type RoomGone struct {
	Sid    [8]byte `wire:"sid"`
	Reason uint8   `wire:"reason"`
}

func (m RoomGone) encode(w *wr)    { w.raw(m.Sid[:]); w.u8(m.Reason) }
func (m RoomGone) Marshal() []byte { return encodeStrict(m) }
func UnmarshalRoomGone(b []byte) (RoomGone, error) {
	return decodeWith(b, func(r *rd) (m RoomGone) { r.fixed(m.Sid[:]); m.Reason = r.u8(); return })
}

// Replaced is REPLACED (type 52): empty.
type Replaced struct{}

func (m Replaced) encode(w *wr)    {}
func (m Replaced) Marshal() []byte { return encodeStrict(m) }
func UnmarshalReplaced(b []byte) (Replaced, error) {
	return decodeWith(b, func(r *rd) (m Replaced) { return })
}

// MemberCatalog is MEMBER_CATALOG (type 53): sid[8] | u32 number | blob16(32768) catalog.
type MemberCatalog struct {
	Sid     [8]byte `wire:"sid"`
	Number  uint32  `wire:"number"`
	Catalog []byte  `wire:"catalog"`
}

func (m MemberCatalog) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u32(m.Number)
	w.blob16("catalog", m.Catalog, MaxCatalog)
}

func (m MemberCatalog) Marshal() []byte { return encodeStrict(m) }

func UnmarshalMemberCatalog(b []byte) (MemberCatalog, error) {
	return decodeWith(b, func(r *rd) (m MemberCatalog) {
		r.fixed(m.Sid[:])
		m.Number = r.u32()
		m.Catalog = r.blob16("catalog", MaxCatalog)
		return
	})
}

// ---- promos --------------------------------------------------------------------

func isPromoIdByte(c byte) bool {
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'
}

func writePromoId(w *wr, s string) {
	if len(s) < 1 || len(s) > MaxPromoIdLen {
		w.boundPanic("id", "%d bytes, allowed 1 to %d", len(s), MaxPromoIdLen)
	}
	for i := 0; i < len(s); i++ {
		if !isPromoIdByte(s[i]) {
			w.boundPanic("id", "invalid byte %#02x", s[i])
		}
	}
	w.u8(uint8(len(s)))
	w.b = append(w.b, s...)
}

func readPromoId(r *rd) string {
	n := int(r.u8())
	if r.err != nil {
		return ""
	}
	if n < 1 || n > MaxPromoIdLen {
		r.fail(ErrBound, "id", "%d bytes, allowed 1 to %d", n, MaxPromoIdLen)
		return ""
	}
	p := r.take(n)
	if r.err != nil {
		return ""
	}
	for _, c := range p {
		if !isPromoIdByte(c) {
			r.fail(ErrValue, "id", "invalid byte %#02x", c)
			return ""
		}
	}
	return string(p)
}

func writePromoText(w *wr, field, s string) {
	if len(s) > MaxPromoTextLen {
		w.boundPanic(field, "%d bytes, at most %d", len(s), MaxPromoTextLen)
	}
	if !utf8.ValidString(s) {
		w.boundPanic(field, "invalid UTF-8")
	}
	w.u16(uint16(len(s)))
	w.b = append(w.b, s...)
}

func readPromoText(r *rd, field string) string {
	n := int(r.u16())
	if r.err != nil {
		return ""
	}
	if n > MaxPromoTextLen {
		r.fail(ErrBound, field, "%d bytes, at most %d", n, MaxPromoTextLen)
		return ""
	}
	p := r.take(n)
	if r.err != nil {
		return ""
	}
	if !utf8.Valid(p) {
		r.fail(ErrValue, field, "invalid UTF-8")
		return ""
	}
	return string(p)
}

// PromoList is PROMO_LIST (type 60): empty body.
type PromoList struct{}

func (m PromoList) encode(w *wr)    {}
func (m PromoList) Marshal() []byte { return encodeStrict(m) }
func UnmarshalPromoList(b []byte) (PromoList, error) {
	return decodeWith(b, func(r *rd) (m PromoList) { return })
}

// PromoItem is one promo entry inside PROMOS.
type PromoItem struct {
	Id             string `wire:"id"`
	Flags          uint8  `wire:"flags"`
	ZackCash       uint32 `wire:"zack_cash"`
	LobbyId        uint8  `wire:"lobby_id"`
	PopupText      string `wire:"popup_text"`
	NikkiGrantText string `wire:"nikki_grant_text"`
	NikkiPickText  string `wire:"nikki_pick_text"`
}

// Promos is PROMOS (type 61): zack_cash_pct | count | items.
type Promos struct {
	ZackCashPct uint16      `wire:"zack_cash_pct"`
	Items       []PromoItem `wire:"items"`
}

func (m Promos) encode(w *wr) {
	if m.ZackCashPct < MinZackCashPct || m.ZackCashPct > MaxZackCashPct {
		w.boundPanic("zack_cash_pct", "%d, allowed %d to %d", m.ZackCashPct, MinZackCashPct, MaxZackCashPct)
	}
	w.u16(m.ZackCashPct)
	w.count("count", len(m.Items), 0, MaxPromos)
	for _, it := range m.Items {
		writePromoId(w, it.Id)
		if it.Flags&^promoFlagsMask != 0 {
			w.boundPanic("flags", "%#02x, allowed bits 0..3", it.Flags)
		}
		w.u8(it.Flags)
		w.u32(it.ZackCash)
		if it.LobbyId > MaxLobbyId {
			w.boundPanic("lobby_id", "%d, at most %d", it.LobbyId, MaxLobbyId)
		}
		w.u8(it.LobbyId)
		writePromoText(w, "popup_text", it.PopupText)
		writePromoText(w, "nikki_grant_text", it.NikkiGrantText)
		writePromoText(w, "nikki_pick_text", it.NikkiPickText)
	}
}

func (m Promos) Marshal() []byte { return encodeStrict(m) }

func UnmarshalPromos(b []byte) (Promos, error) {
	return decodeWith(b, func(r *rd) (m Promos) {
		m.ZackCashPct = r.u16()
		if r.err == nil && (m.ZackCashPct < MinZackCashPct || m.ZackCashPct > MaxZackCashPct) {
			r.fail(ErrValue, "zack_cash_pct", "%d, allowed %d to %d", m.ZackCashPct, MinZackCashPct, MaxZackCashPct)
		}
		n := r.count("count", 0, MaxPromos)
		if n == 0 {
			return
		}
		m.Items = make([]PromoItem, n)
		for i := range m.Items {
			it := &m.Items[i]
			it.Id = readPromoId(r)
			it.Flags = r.u8()
			if r.err == nil && it.Flags&^promoFlagsMask != 0 {
				r.fail(ErrValue, "flags", "%#02x, allowed bits 0..3", it.Flags)
			}
			it.ZackCash = r.u32()
			it.LobbyId = r.u8()
			if r.err == nil && it.LobbyId > MaxLobbyId {
				r.fail(ErrValue, "lobby_id", "%d, at most %d", it.LobbyId, MaxLobbyId)
			}
			it.PopupText = readPromoText(r, "popup_text")
			it.NikkiGrantText = readPromoText(r, "nikki_grant_text")
			it.NikkiPickText = readPromoText(r, "nikki_pick_text")
		}
		return
	})
}

// PromoClaim is PROMO_CLAIM (type 62): id | stage | lobby_id.
type PromoClaim struct {
	Id      string `wire:"id"`
	Stage   uint8  `wire:"stage"`
	LobbyId uint8  `wire:"lobby_id"`
}

func (m PromoClaim) encode(w *wr) {
	writePromoId(w, m.Id)
	if m.Stage != PromoStagePopup && m.Stage != PromoStageLobby {
		w.boundPanic("stage", "%d, allowed %d or %d", m.Stage, PromoStagePopup, PromoStageLobby)
	}
	w.u8(m.Stage)
	if m.LobbyId > MaxLobbyId {
		w.boundPanic("lobby_id", "%d, at most %d", m.LobbyId, MaxLobbyId)
	}
	w.u8(m.LobbyId)
}

func (m PromoClaim) Marshal() []byte { return encodeStrict(m) }

func UnmarshalPromoClaim(b []byte) (PromoClaim, error) {
	return decodeWith(b, func(r *rd) (m PromoClaim) {
		m.Id = readPromoId(r)
		m.Stage = r.u8()
		if r.err == nil && m.Stage != PromoStagePopup && m.Stage != PromoStageLobby {
			r.fail(ErrValue, "stage", "%d, allowed %d or %d", m.Stage, PromoStagePopup, PromoStageLobby)
		}
		m.LobbyId = r.u8()
		if r.err == nil && m.LobbyId > MaxLobbyId {
			r.fail(ErrValue, "lobby_id", "%d, at most %d", m.LobbyId, MaxLobbyId)
		}
		return
	})
}

// PromoPresentClaim is PROMO_PRESENT_CLAIM (type 63): id | blob16(16384) owned_z.
// Empty owned_z is allowed for silent claim when all avatars are already owned.
type PromoPresentClaim struct {
	Id     string `wire:"id"`
	OwnedZ []byte `wire:"owned_z"`
}

func (m PromoPresentClaim) encode(w *wr) {
	writePromoId(w, m.Id)
	w.blob16("owned_z", m.OwnedZ, MaxEconomyBlob)
}

func (m PromoPresentClaim) Marshal() []byte { return encodeStrict(m) }

func UnmarshalPromoPresentClaim(b []byte) (PromoPresentClaim, error) {
	return decodeWith(b, func(r *rd) (m PromoPresentClaim) {
		m.Id = readPromoId(r)
		m.OwnedZ = r.blob16("owned_z", MaxEconomyBlob)
		return
	})
}

// ---- match attestation & economy (proto 3) -------------------------------------

func writeTeamXuids(w *wr, field string, xs []uint64) {
	w.count(field, len(xs), 1, MaxTeamPlayers)
	for _, x := range xs {
		w.u64(x)
	}
}

func readTeamXuids(r *rd, field string) []uint64 {
	n := r.count(field, 1, MaxTeamPlayers)
	if n == 0 {
		return nil
	}
	xs := make([]uint64, n)
	for i := range xs {
		xs[i] = r.u64()
	}
	return xs
}

// MatchStart is MATCH_START (type 70).
type MatchStart struct {
	Sid      [8]byte  `wire:"sid"`
	MatchSeq uint32   `wire:"match_seq"`
	Track    uint8    `wire:"track"`
	Mode     uint8    `wire:"mode"`
	Rounds   uint8    `wire:"rounds"`
	TeamA    []uint64 `wire:"team_a"`
	TeamB    []uint64 `wire:"team_b"`
}

func (m MatchStart) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u32(m.MatchSeq)
	w.u8(m.Track)
	w.u8(m.Mode)
	w.u8(m.Rounds)
	writeTeamXuids(w, "team_a", m.TeamA)
	writeTeamXuids(w, "team_b", m.TeamB)
}

func (m MatchStart) Marshal() []byte { return encodeStrict(m) }

func UnmarshalMatchStart(b []byte) (MatchStart, error) {
	return decodeWith(b, func(r *rd) (m MatchStart) {
		r.fixed(m.Sid[:])
		m.MatchSeq = r.u32()
		m.Track = r.u8()
		m.Mode = r.u8()
		m.Rounds = r.u8()
		m.TeamA = readTeamXuids(r, "team_a")
		m.TeamB = readTeamXuids(r, "team_b")
		return
	})
}

// MatchResult is MATCH_RESULT (type 71).
type MatchResult struct {
	Sid      [8]byte `wire:"sid"`
	MatchSeq uint32  `wire:"match_seq"`
	Outcome  uint8   `wire:"outcome"`
}

func (m MatchResult) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u32(m.MatchSeq)
	w.u8(m.Outcome)
}

func (m MatchResult) Marshal() []byte { return encodeStrict(m) }

func UnmarshalMatchResult(b []byte) (MatchResult, error) {
	return decodeWith(b, func(r *rd) (m MatchResult) {
		r.fixed(m.Sid[:])
		m.MatchSeq = r.u32()
		m.Outcome = r.u8()
		return
	})
}

// MatchSettled is MATCH_SETTLED (type 72). MatchSeq is 0 for ROOM_BONUS_CLAIM.
type MatchSettled struct {
	Sid       [8]byte `wire:"sid"`
	MatchSeq  uint32  `wire:"match_seq"`
	Track     uint8   `wire:"track"`
	Status    uint8   `wire:"status"`
	NewGp     int64   `wire:"new_gp"`
	GpDelta   int64   `wire:"gp_delta"`
	NewCash   uint64  `wire:"new_cash"`
	CashDelta uint64  `wire:"cash_delta"`
}

func (m MatchSettled) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u32(m.MatchSeq)
	w.u8(m.Track)
	w.u8(m.Status)
	w.i64(m.NewGp)
	w.i64(m.GpDelta)
	w.u64(m.NewCash)
	w.u64(m.CashDelta)
}

func (m MatchSettled) Marshal() []byte { return encodeStrict(m) }

func UnmarshalMatchSettled(b []byte) (MatchSettled, error) {
	return decodeWith(b, func(r *rd) (m MatchSettled) {
		r.fixed(m.Sid[:])
		m.MatchSeq = r.u32()
		m.Track = r.u8()
		m.Status = r.u8()
		m.NewGp = r.i64()
		m.GpDelta = r.i64()
		m.NewCash = r.u64()
		m.CashDelta = r.u64()
		return
	})
}

// RoomBonusClaim is ROOM_BONUS_CLAIM (type 73).
type RoomBonusClaim struct {
	Sid    [8]byte `wire:"sid"`
	Track  uint8   `wire:"track"`
	Mode   uint8   `wire:"mode"`
	Rounds uint8   `wire:"rounds"`
}

func (m RoomBonusClaim) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u8(m.Track)
	w.u8(m.Mode)
	w.u8(m.Rounds)
}

func (m RoomBonusClaim) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomBonusClaim(b []byte) (RoomBonusClaim, error) {
	return decodeWith(b, func(r *rd) (m RoomBonusClaim) {
		r.fixed(m.Sid[:])
		m.Track = r.u8()
		m.Mode = r.u8()
		m.Rounds = r.u8()
		return
	})
}

// EconomyGet is ECONOMY_GET (type 74): empty body.
type EconomyGet struct{}

func (m EconomyGet) encode(w *wr)    {}
func (m EconomyGet) Marshal() []byte { return encodeStrict(m) }
func UnmarshalEconomyGet(b []byte) (EconomyGet, error) {
	return decodeWith(b, func(r *rd) (m EconomyGet) { return })
}

// EconomyState is ECONOMY_STATE (type 75).
type EconomyState struct {
	Req          uint32 `wire:"req"`
	Flags        uint8  `wire:"flags"`
	ResetEpoch   uint32 `wire:"reset_epoch"`
	Gp0e         int64  `wire:"gp_0e"`
	Gp0f         int64  `wire:"gp_0f"`
	ZackCash     uint64 `wire:"zack_cash"`
	PlaytimeSec  uint64 `wire:"playtime_sec"`
	MilestoneSec uint64 `wire:"milestone_sec"`
	OwnedZ       []byte `wire:"owned_z"`
	EquipZ       []byte `wire:"equip_z"`
}

func (m EconomyState) encode(w *wr) {
	w.u32(m.Req)
	w.u8(m.Flags)
	w.u32(m.ResetEpoch)
	w.i64(m.Gp0e)
	w.i64(m.Gp0f)
	w.u64(m.ZackCash)
	w.u64(m.PlaytimeSec)
	w.u64(m.MilestoneSec)
	w.blob16("owned_z", m.OwnedZ, MaxEconomyBlob)
	w.blob16("equip_z", m.EquipZ, MaxEconomyBlob)
}

func (m EconomyState) Marshal() []byte { return encodeStrict(m) }

func UnmarshalEconomyState(b []byte) (EconomyState, error) {
	return decodeWith(b, func(r *rd) (m EconomyState) {
		m.Req = r.u32()
		m.Flags = r.u8()
		m.ResetEpoch = r.u32()
		m.Gp0e = r.i64()
		m.Gp0f = r.i64()
		m.ZackCash = r.u64()
		m.PlaytimeSec = r.u64()
		m.MilestoneSec = r.u64()
		m.OwnedZ = r.blob16("owned_z", MaxEconomyBlob)
		m.EquipZ = r.blob16("equip_z", MaxEconomyBlob)
		return
	})
}

// EconomyMigrate is ECONOMY_MIGRATE (type 76).
type EconomyMigrate struct {
	ZackCash     uint64 `wire:"zack_cash"`
	PlaytimeSec  uint64 `wire:"playtime_sec"`
	MilestoneSec uint64 `wire:"milestone_sec"`
	OwnedZ       []byte `wire:"owned_z"`
	EquipZ       []byte `wire:"equip_z"`
}

func (m EconomyMigrate) encode(w *wr) {
	w.u64(m.ZackCash)
	w.u64(m.PlaytimeSec)
	w.u64(m.MilestoneSec)
	w.blob16("owned_z", m.OwnedZ, MaxEconomyBlob)
	w.blob16("equip_z", m.EquipZ, MaxEconomyBlob)
}

func (m EconomyMigrate) Marshal() []byte { return encodeStrict(m) }

func UnmarshalEconomyMigrate(b []byte) (EconomyMigrate, error) {
	return decodeWith(b, func(r *rd) (m EconomyMigrate) {
		m.ZackCash = r.u64()
		m.PlaytimeSec = r.u64()
		m.MilestoneSec = r.u64()
		m.OwnedZ = r.blob16("owned_z", MaxEconomyBlob)
		m.EquipZ = r.blob16("equip_z", MaxEconomyBlob)
		return
	})
}

// EconomyBuy is ECONOMY_BUY (type 77).
type EconomyBuy struct {
	Cost          uint64 `wire:"cost"`
	IsFreeStarter uint8  `wire:"is_free_starter"`
	OwnedZ        []byte `wire:"owned_z"`
}

func (m EconomyBuy) encode(w *wr) {
	w.u64(m.Cost)
	w.u8(m.IsFreeStarter)
	w.blob16("owned_z", m.OwnedZ, MaxEconomyBlob)
}

func (m EconomyBuy) Marshal() []byte { return encodeStrict(m) }

func UnmarshalEconomyBuy(b []byte) (EconomyBuy, error) {
	return decodeWith(b, func(r *rd) (m EconomyBuy) {
		m.Cost = r.u64()
		m.IsFreeStarter = r.u8()
		m.OwnedZ = r.blob16("owned_z", MaxEconomyBlob)
		return
	})
}

// EconomyMilestone is ECONOMY_MILESTONE (type 78).
type EconomyMilestone struct {
	OwnedZ []byte `wire:"owned_z"`
}

func (m EconomyMilestone) encode(w *wr) {
	w.blob16("owned_z", m.OwnedZ, MaxEconomyBlob)
}

func (m EconomyMilestone) Marshal() []byte { return encodeStrict(m) }

func UnmarshalEconomyMilestone(b []byte) (EconomyMilestone, error) {
	return decodeWith(b, func(r *rd) (m EconomyMilestone) {
		m.OwnedZ = r.blob16("owned_z", MaxEconomyBlob)
		return
	})
}

// EconomyEquip is ECONOMY_EQUIP (type 79).
type EconomyEquip struct {
	EquipZ []byte `wire:"equip_z"`
}

func (m EconomyEquip) encode(w *wr) {
	w.blob16("equip_z", m.EquipZ, MaxEconomyBlob)
}

func (m EconomyEquip) Marshal() []byte { return encodeStrict(m) }

func UnmarshalEconomyEquip(b []byte) (EconomyEquip, error) {
	return decodeWith(b, func(r *rd) (m EconomyEquip) {
		m.EquipZ = r.blob16("equip_z", MaxEconomyBlob)
		return
	})
}

// ---- friends, presence, invites & room lookup (types 80..93) -------------------

// FriendEntry is one friend's live state inside FRIENDS_STATE or FRIEND_PRESENCE_PUSH.
type FriendEntry struct {
	Number       uint32  `wire:"number"`
	Xuid         uint64  `wire:"xuid"`
	Name         string  `wire:"name"`
	Flags        uint8   `wire:"flags"`
	Activity     uint8   `wire:"activity"`
	Sid          [8]byte `wire:"sid"`
	PubSlots     uint8   `wire:"pub_slots"`
	PrivSlots    uint8   `wire:"priv_slots"`
	FilledPub    uint8   `wire:"filled_pub"`
	FilledPriv   uint8   `wire:"filled_priv"`
	EffectiveCap uint8   `wire:"effective_cap"`
}

func writeFriendEntry(w *wr, e FriendEntry) {
	w.u32(e.Number)
	w.u64(e.Xuid)
	w.str("name", e.Name, MaxName)
	w.u8(e.Flags)
	w.u8(e.Activity)
	w.raw(e.Sid[:])
	w.u8(e.PubSlots)
	w.u8(e.PrivSlots)
	w.u8(e.FilledPub)
	w.u8(e.FilledPriv)
	w.u8(e.EffectiveCap)
}

func readFriendEntry(r *rd) (e FriendEntry) {
	e.Number = r.u32()
	e.Xuid = r.u64()
	e.Name = r.str("name", MaxName)
	e.Flags = r.u8()
	e.Activity = r.u8()
	r.fixed(e.Sid[:])
	e.PubSlots = r.u8()
	e.PrivSlots = r.u8()
	e.FilledPub = r.u8()
	e.FilledPriv = r.u8()
	e.EffectiveCap = r.u8()
	return
}

// FriendReqEntry is one incoming or outgoing friend request in FRIENDS_STATE.
type FriendReqEntry struct {
	Number uint32 `wire:"number"`
	Name   string `wire:"name"`
}

func writeFriendReqs(w *wr, field string, rs []FriendReqEntry) {
	w.count(field, len(rs), 0, MaxFriendReqs)
	for _, e := range rs {
		w.u32(e.Number)
		w.str("name", e.Name, MaxName)
	}
}

func readFriendReqs(r *rd, field string) []FriendReqEntry {
	n := r.count(field, 0, MaxFriendReqs)
	if n == 0 {
		return nil
	}
	rs := make([]FriendReqEntry, n)
	for i := range rs {
		rs[i].Number = r.u32()
		rs[i].Name = r.str("name", MaxName)
	}
	return rs
}

// FriendInviteEntry is one active lobby invite in FRIENDS_STATE or FRIEND_INVITE_PUSH.
type FriendInviteEntry struct {
	Sid           [8]byte `wire:"sid"`
	InviterNumber uint32  `wire:"inviter_number"`
	InviterName   string  `wire:"inviter_name"`
	PubSlots      uint8   `wire:"pub_slots"`
	PrivSlots     uint8   `wire:"priv_slots"`
	FilledPub     uint8   `wire:"filled_pub"`
	FilledPriv    uint8   `wire:"filled_priv"`
	EffectiveCap  uint8   `wire:"effective_cap"`
	ExpiresS      uint16  `wire:"expires_s"`
}

func writeFriendInviteEntry(w *wr, e FriendInviteEntry) {
	w.raw(e.Sid[:])
	w.u32(e.InviterNumber)
	w.str("inviter_name", e.InviterName, MaxName)
	w.u8(e.PubSlots)
	w.u8(e.PrivSlots)
	w.u8(e.FilledPub)
	w.u8(e.FilledPriv)
	w.u8(e.EffectiveCap)
	w.u16(e.ExpiresS)
}

func readFriendInviteEntry(r *rd) (e FriendInviteEntry) {
	r.fixed(e.Sid[:])
	e.InviterNumber = r.u32()
	e.InviterName = r.str("inviter_name", MaxName)
	e.PubSlots = r.u8()
	e.PrivSlots = r.u8()
	e.FilledPub = r.u8()
	e.FilledPriv = r.u8()
	e.EffectiveCap = r.u8()
	e.ExpiresS = r.u16()
	return
}

// FriendSearchHit is one gamertag match in FRIEND_SEARCH_RESULT.
type FriendSearchHit struct {
	Number   uint32 `wire:"number"`
	Name     string `wire:"name"`
	Relation uint8  `wire:"relation"`
}

// FriendsSync is FRIENDS_SYNC (type 80): empty body.
type FriendsSync struct{}

func (m FriendsSync) encode(w *wr)    {}
func (m FriendsSync) Marshal() []byte { return encodeStrict(m) }
func UnmarshalFriendsSync(b []byte) (FriendsSync, error) {
	return decodeWith(b, func(r *rd) (m FriendsSync) { return })
}

// FriendsState is FRIENDS_STATE (type 81).
type FriendsState struct {
	Req          uint32              `wire:"req"`
	PrivacyFlags uint8               `wire:"privacy_flags"`
	Friends      []FriendEntry       `wire:"friends"`
	Incoming     []FriendReqEntry    `wire:"incoming"`
	Outgoing     []FriendReqEntry    `wire:"outgoing"`
	Invites      []FriendInviteEntry `wire:"invites"`
}

func (m FriendsState) encode(w *wr) {
	w.u32(m.Req)
	w.u8(m.PrivacyFlags)
	w.count("n_friends", len(m.Friends), 0, MaxFriends)
	for _, e := range m.Friends {
		writeFriendEntry(w, e)
	}
	writeFriendReqs(w, "n_in", m.Incoming)
	writeFriendReqs(w, "n_out", m.Outgoing)
	w.count("n_invites", len(m.Invites), 0, MaxFriendInvites)
	for _, e := range m.Invites {
		writeFriendInviteEntry(w, e)
	}
}

func (m FriendsState) Marshal() []byte { return encodeStrict(m) }

func UnmarshalFriendsState(b []byte) (FriendsState, error) {
	return decodeWith(b, func(r *rd) (m FriendsState) {
		m.Req = r.u32()
		m.PrivacyFlags = r.u8()
		if n := r.count("n_friends", 0, MaxFriends); n > 0 {
			m.Friends = make([]FriendEntry, n)
			for i := range m.Friends {
				m.Friends[i] = readFriendEntry(r)
			}
		}
		m.Incoming = readFriendReqs(r, "n_in")
		m.Outgoing = readFriendReqs(r, "n_out")
		if n := r.count("n_invites", 0, MaxFriendInvites); n > 0 {
			m.Invites = make([]FriendInviteEntry, n)
			for i := range m.Invites {
				m.Invites[i] = readFriendInviteEntry(r)
			}
		}
		return
	})
}

// FriendSearch is FRIEND_SEARCH (type 82).
type FriendSearch struct {
	Prefix string `wire:"prefix"`
}

func (m FriendSearch) encode(w *wr)    { w.str("prefix", m.Prefix, MaxName) }
func (m FriendSearch) Marshal() []byte { return encodeStrict(m) }
func UnmarshalFriendSearch(b []byte) (FriendSearch, error) {
	return decodeWith(b, func(r *rd) (m FriendSearch) { m.Prefix = r.str("prefix", MaxName); return })
}

// FriendSearchResult is FRIEND_SEARCH_RESULT (type 83).
type FriendSearchResult struct {
	Req  uint32            `wire:"req"`
	Hits []FriendSearchHit `wire:"hits"`
}

func (m FriendSearchResult) encode(w *wr) {
	w.u32(m.Req)
	w.count("count", len(m.Hits), 0, MaxFriendSearch)
	for _, h := range m.Hits {
		w.u32(h.Number)
		w.str("name", h.Name, MaxName)
		w.u8(h.Relation)
	}
}

func (m FriendSearchResult) Marshal() []byte { return encodeStrict(m) }

func UnmarshalFriendSearchResult(b []byte) (FriendSearchResult, error) {
	return decodeWith(b, func(r *rd) (m FriendSearchResult) {
		m.Req = r.u32()
		if n := r.count("count", 0, MaxFriendSearch); n > 0 {
			m.Hits = make([]FriendSearchHit, n)
			for i := range m.Hits {
				m.Hits[i].Number = r.u32()
				m.Hits[i].Name = r.str("name", MaxName)
				m.Hits[i].Relation = r.u8()
			}
		}
		return
	})
}

// FriendAction is FRIEND_ACTION (type 84).
type FriendAction struct {
	Op           uint8  `wire:"op"`
	TargetNumber uint32 `wire:"target_number"`
	TargetName   string `wire:"target_name"`
}

func (m FriendAction) encode(w *wr) {
	w.u8(m.Op)
	w.u32(m.TargetNumber)
	w.str("target_name", m.TargetName, MaxName)
}

func (m FriendAction) Marshal() []byte { return encodeStrict(m) }

func UnmarshalFriendAction(b []byte) (FriendAction, error) {
	return decodeWith(b, func(r *rd) (m FriendAction) {
		m.Op = r.u8()
		m.TargetNumber = r.u32()
		m.TargetName = r.str("target_name", MaxName)
		return
	})
}

// FriendActionResult is FRIEND_ACTION_RESULT (type 85).
type FriendActionResult struct {
	Req          uint32 `wire:"req"`
	Status       uint8  `wire:"status"`
	TargetNumber uint32 `wire:"target_number"`
	TargetName   string `wire:"target_name"`
}

func (m FriendActionResult) encode(w *wr) {
	w.u32(m.Req)
	w.u8(m.Status)
	w.u32(m.TargetNumber)
	w.str("target_name", m.TargetName, MaxName)
}

func (m FriendActionResult) Marshal() []byte { return encodeStrict(m) }

func UnmarshalFriendActionResult(b []byte) (FriendActionResult, error) {
	return decodeWith(b, func(r *rd) (m FriendActionResult) {
		m.Req = r.u32()
		m.Status = r.u8()
		m.TargetNumber = r.u32()
		m.TargetName = r.str("target_name", MaxName)
		return
	})
}

// PresenceSet is PRESENCE_SET (type 86). Server replies ACK (type 9).
type PresenceSet struct {
	Activity     uint8 `wire:"activity"`
	PrivacyFlags uint8 `wire:"privacy_flags"`
}

func (m PresenceSet) encode(w *wr)    { w.u8(m.Activity); w.u8(m.PrivacyFlags) }
func (m PresenceSet) Marshal() []byte { return encodeStrict(m) }
func UnmarshalPresenceSet(b []byte) (PresenceSet, error) {
	return decodeWith(b, func(r *rd) (m PresenceSet) { m.Activity = r.u8(); m.PrivacyFlags = r.u8(); return })
}

// FriendInvite is FRIEND_INVITE (type 87). TargetNumber == 0 invites all online friends.
type FriendInvite struct {
	Sid          [8]byte `wire:"sid"`
	TargetNumber uint32  `wire:"target_number"`
}

func (m FriendInvite) encode(w *wr)    { w.raw(m.Sid[:]); w.u32(m.TargetNumber) }
func (m FriendInvite) Marshal() []byte { return encodeStrict(m) }
func UnmarshalFriendInvite(b []byte) (FriendInvite, error) {
	return decodeWith(b, func(r *rd) (m FriendInvite) { r.fixed(m.Sid[:]); m.TargetNumber = r.u32(); return })
}

// FriendInviteResult is FRIEND_INVITE_RESULT (type 88).
type FriendInviteResult struct {
	Req       uint32 `wire:"req"`
	Status    uint8  `wire:"status"`
	SentCount uint8  `wire:"sent_count"`
}

func (m FriendInviteResult) encode(w *wr)    { w.u32(m.Req); w.u8(m.Status); w.u8(m.SentCount) }
func (m FriendInviteResult) Marshal() []byte { return encodeStrict(m) }
func UnmarshalFriendInviteResult(b []byte) (FriendInviteResult, error) {
	return decodeWith(b, func(r *rd) (m FriendInviteResult) {
		m.Req = r.u32()
		m.Status = r.u8()
		m.SentCount = r.u8()
		return
	})
}

// RoomLookup is ROOM_LOOKUP (type 89).
type RoomLookup struct {
	Sid [8]byte `wire:"sid"`
}

func (m RoomLookup) encode(w *wr)    { w.raw(m.Sid[:]) }
func (m RoomLookup) Marshal() []byte { return encodeStrict(m) }
func UnmarshalRoomLookup(b []byte) (RoomLookup, error) {
	s, err := readSid(b)
	return RoomLookup{Sid: s}, err
}

// RoomLookupResult is ROOM_LOOKUP_RESULT (type 90).
// Strict invariant: Room must be non-nil iff (Flags & LookupFlagHasRoom) != 0.
type RoomLookupResult struct {
	Req          uint32     `wire:"req"`
	Status       uint8      `wire:"status"`
	Flags        uint8      `wire:"flags"`
	PubSlots     uint8      `wire:"pub_slots"`
	PrivSlots    uint8      `wire:"priv_slots"`
	FilledPub    uint8      `wire:"filled_pub"`
	FilledPriv   uint8      `wire:"filled_priv"`
	EffectiveCap uint8      `wire:"effective_cap"`
	Room         *RoomEntry `wire:"room"`
}

func (m RoomLookupResult) encode(w *wr) {
	hasRoom := m.Flags&LookupFlagHasRoom != 0
	if hasRoom && m.Room == nil {
		w.boundPanic("room", "must be present when has_room flag is set")
	}
	if !hasRoom && m.Room != nil {
		w.boundPanic("room", "must be nil when has_room flag is clear")
	}
	w.u32(m.Req)
	w.u8(m.Status)
	w.u8(m.Flags)
	w.u8(m.PubSlots)
	w.u8(m.PrivSlots)
	w.u8(m.FilledPub)
	w.u8(m.FilledPriv)
	w.u8(m.EffectiveCap)
	if m.Room != nil {
		writeRoomEntry(w, *m.Room)
	}
}

func (m RoomLookupResult) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomLookupResult(b []byte) (RoomLookupResult, error) {
	return decodeWith(b, func(r *rd) (m RoomLookupResult) {
		m.Req = r.u32()
		m.Status = r.u8()
		m.Flags = r.u8()
		m.PubSlots = r.u8()
		m.PrivSlots = r.u8()
		m.FilledPub = r.u8()
		m.FilledPriv = r.u8()
		m.EffectiveCap = r.u8()
		if r.err == nil && m.Flags&LookupFlagHasRoom != 0 {
			e := readRoomEntry(r)
			if r.err == nil {
				m.Room = &e
			}
		}
		return
	})
}

// FriendPresencePush is FRIEND_PRESENCE_PUSH (type 91).
type FriendPresencePush struct {
	Entry FriendEntry `wire:"entry"`
}

func (m FriendPresencePush) encode(w *wr)    { writeFriendEntry(w, m.Entry) }
func (m FriendPresencePush) Marshal() []byte { return encodeStrict(m) }
func UnmarshalFriendPresencePush(b []byte) (FriendPresencePush, error) {
	return decodeWith(b, func(r *rd) (m FriendPresencePush) { m.Entry = readFriendEntry(r); return })
}

// FriendEventPush is FRIEND_EVENT_PUSH (type 92).
type FriendEventPush struct {
	Event  uint8  `wire:"event"`
	Number uint32 `wire:"number"`
	Name   string `wire:"name"`
}

func (m FriendEventPush) encode(w *wr) {
	w.u8(m.Event)
	w.u32(m.Number)
	w.str("name", m.Name, MaxName)
}

func (m FriendEventPush) Marshal() []byte { return encodeStrict(m) }

func UnmarshalFriendEventPush(b []byte) (FriendEventPush, error) {
	return decodeWith(b, func(r *rd) (m FriendEventPush) {
		m.Event = r.u8()
		m.Number = r.u32()
		m.Name = r.str("name", MaxName)
		return
	})
}

// FriendInvitePush is FRIEND_INVITE_PUSH (type 93).
type FriendInvitePush struct {
	Invite FriendInviteEntry `wire:"invite"`
}

func (m FriendInvitePush) encode(w *wr)    { writeFriendInviteEntry(w, m.Invite) }
func (m FriendInvitePush) Marshal() []byte { return encodeStrict(m) }
func UnmarshalFriendInvitePush(b []byte) (FriendInvitePush, error) {
	return decodeWith(b, func(r *rd) (m FriendInvitePush) { m.Invite = readFriendInviteEntry(r); return })
}

// ---- connection type, pre-join ping probe & room rejoin (types 94, 96..99) ----

// ConnTypeSet is CONN_TYPE_SET (type 94): u8 conn_type (0..2).
type ConnTypeSet struct {
	ConnType uint8 `wire:"conn_type"`
}

func (m ConnTypeSet) encode(w *wr) {
	if m.ConnType > ConnWifi {
		w.boundPanic("conn_type", "%d, allowed 0 to %d", m.ConnType, ConnWifi)
	}
	w.u8(m.ConnType)
}

func (m ConnTypeSet) Marshal() []byte { return encodeStrict(m) }

func UnmarshalConnTypeSet(b []byte) (ConnTypeSet, error) {
	return decodeWith(b, func(r *rd) (m ConnTypeSet) {
		m.ConnType = r.u8()
		if r.err == nil && m.ConnType > ConnWifi {
			r.fail(ErrValue, "conn_type", "%d, allowed 0 to %d", m.ConnType, ConnWifi)
		}
		return
	})
}

// RoomProbeReq is ROOM_PROBE_REQ (type 96): sid[8].
type RoomProbeReq struct {
	Sid [8]byte `wire:"sid"`
}

func (m RoomProbeReq) encode(w *wr)    { w.raw(m.Sid[:]) }
func (m RoomProbeReq) Marshal() []byte { return encodeStrict(m) }
func UnmarshalRoomProbeReq(b []byte) (RoomProbeReq, error) {
	s, err := readSid(b)
	return RoomProbeReq{Sid: s}, err
}

// RoomProbeGrant is ROOM_PROBE_GRANT (type 97).
type RoomProbeGrant struct {
	Req        uint32   `wire:"req"`
	Status     uint8    `wire:"status"`
	MaxPingMs  uint16   `wire:"max_ping_ms"`
	HostNumber uint32   `wire:"host_number"`
	HostIp     [4]byte  `wire:"host_ip"`
	HostPort   uint16   `wire:"host_port"`
	ProbeToken [16]byte `wire:"probe_token"`
}

func (m RoomProbeGrant) encode(w *wr) {
	w.u32(m.Req)
	w.u8(m.Status)
	w.u16(m.MaxPingMs)
	w.u32(m.HostNumber)
	w.raw(m.HostIp[:])
	w.u16(m.HostPort)
	w.raw(m.ProbeToken[:])
}

func (m RoomProbeGrant) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomProbeGrant(b []byte) (RoomProbeGrant, error) {
	return decodeWith(b, func(r *rd) (m RoomProbeGrant) {
		m.Req = r.u32()
		m.Status = r.u8()
		m.MaxPingMs = r.u16()
		m.HostNumber = r.u32()
		r.fixed(m.HostIp[:])
		m.HostPort = r.u16()
		r.fixed(m.ProbeToken[:])
		return
	})
}

// RoomJoinPing is ROOM_JOIN_PING (type 98). Path is 0..2 (0=none, 1=relay, 2=direct).
type RoomJoinPing struct {
	Sid           [8]byte  `wire:"sid"`
	ProbeToken    [16]byte `wire:"probe_token"`
	MeasuredRttMs uint16   `wire:"measured_rtt_ms"`
	Path          uint8    `wire:"path"`
}

func (m RoomJoinPing) encode(w *wr) {
	if m.Path > 2 {
		w.boundPanic("path", "%d, allowed 0 to 2", m.Path)
	}
	w.raw(m.Sid[:])
	w.raw(m.ProbeToken[:])
	w.u16(m.MeasuredRttMs)
	w.u8(m.Path)
}

func (m RoomJoinPing) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomJoinPing(b []byte) (RoomJoinPing, error) {
	return decodeWith(b, func(r *rd) (m RoomJoinPing) {
		r.fixed(m.Sid[:])
		r.fixed(m.ProbeToken[:])
		m.MeasuredRttMs = r.u16()
		m.Path = r.u8()
		if r.err == nil && m.Path > 2 {
			r.fail(ErrValue, "path", "%d, allowed 0 to 2", m.Path)
		}
		return
	})
}

// RoomRejoin is ROOM_REJOIN (type 99): sid[8], token[16].
type RoomRejoin struct {
	Sid   [8]byte  `wire:"sid"`
	Token [16]byte `wire:"token"`
}

func (m RoomRejoin) encode(w *wr) {
	w.raw(m.Sid[:])
	w.raw(m.Token[:])
}

func (m RoomRejoin) Marshal() []byte { return encodeStrict(m) }

func UnmarshalRoomRejoin(b []byte) (RoomRejoin, error) {
	return decodeWith(b, func(r *rd) (m RoomRejoin) {
		r.fixed(m.Sid[:])
		r.fixed(m.Token[:])
		return
	})
}

// MatchStartEx is MATCH_START_EX (type 100): additive proto-3 match attestation
// with trailing u8 flags (bit 0 = MatchStartFlagUnrankedAlpha).
type MatchStartEx struct {
	Sid      [8]byte  `wire:"sid"`
	MatchSeq uint32   `wire:"match_seq"`
	Track    uint8    `wire:"track"`
	Mode     uint8    `wire:"mode"`
	Rounds   uint8    `wire:"rounds"`
	TeamA    []uint64 `wire:"team_a"`
	TeamB    []uint64 `wire:"team_b"`
	Flags    uint8    `wire:"flags"`
}

func (m MatchStartEx) encode(w *wr) {
	w.raw(m.Sid[:])
	w.u32(m.MatchSeq)
	w.u8(m.Track)
	w.u8(m.Mode)
	w.u8(m.Rounds)
	writeTeamXuids(w, "team_a", m.TeamA)
	writeTeamXuids(w, "team_b", m.TeamB)
	if m.Flags&^matchStartFlagsMask != 0 {
		w.boundPanic("flags", "%#02x, allowed bit 0", m.Flags)
	}
	w.u8(m.Flags)
}

func (m MatchStartEx) Marshal() []byte { return encodeStrict(m) }

func UnmarshalMatchStartEx(b []byte) (MatchStartEx, error) {
	return decodeWith(b, func(r *rd) (m MatchStartEx) {
		r.fixed(m.Sid[:])
		m.MatchSeq = r.u32()
		m.Track = r.u8()
		m.Mode = r.u8()
		m.Rounds = r.u8()
		m.TeamA = readTeamXuids(r, "team_a")
		m.TeamB = readTeamXuids(r, "team_b")
		m.Flags = r.u8()
		if r.err == nil && m.Flags&^matchStartFlagsMask != 0 {
			r.fail(ErrValue, "flags", "%#02x, allowed bit 0", m.Flags)
		}
		return
	})
}

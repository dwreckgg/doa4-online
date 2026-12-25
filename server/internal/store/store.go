// Package store keeps the real-online server's players in one JSON file,
// <dir>/players.json (design 7.4, G5). The file holds two tables: "keys",
// a public key as 64 lower-case hex characters to a player number, and
// "players", a number (decimal string) to the player's record. A record holds
// no key, so a later password account can add a second way to the same number.
// A record also holds the player's stats ("stats": view id to prop id to
// value) and the last 512 applied STATS_WRITE ids ("applied"), both saved in
// the same file write (Task 5; the rules are in package stats).
//
// Every save writes the whole file to players.json.tmp, fsyncs it and renames
// it over players.json; a leftover players.json.tmp is never read.
package store

import (
	"bytes"
	"encoding/base64"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"math"
	"os"
	"path/filepath"
	"runtime"
	"slices"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"

	"d4ro/internal/economy"
	"d4ro/internal/matches"
	"d4ro/internal/names"
	"d4ro/internal/stats"
	"d4ro/internal/wire"
)

const (
	fileName = "players.json"
	tmpName  = "players.json.tmp"

	// XuidBase + number is the player's xuid (WIRE.md W3).
	XuidBase uint64 = 0x0009000000000000
	// MaxNumber is the highest number ever issued (WIRE.md W3: 1 to 16,777,214).
	MaxNumber uint32 = 16777214
	// Numbers is how many numbers the server can ever issue: validNumber over
	// 1..MaxNumber (65,536 blocks of 256, each without its x00 and xFF).
	// Untyped, so it compares with an int setting (ruling SL-T8c).
	Numbers = 16646144
	// DefaultMaxPlayers is WIRE.md W4's "Players stored".
	DefaultMaxPlayers = 100000
	// maxNameLen is WIRE.md's str15.
	maxNameLen = 15

	// ProbeName is exempt from gamertag uniqueness and player search so
	// d4ro-probe and automated probes continue signing in cleanly.
	ProbeName = "PROBE"

	// Friends, pending requests, and search bounds (aligned with package wire).
	MaxFriends         = wire.MaxFriends
	MaxPendingRequests = wire.MaxFriendReqs
	MaxSearchResults   = wire.MaxFriendSearch

	viewWins uint32 = 0x0C
	viewGP0e uint32 = 0x0E
	viewGP0f uint32 = 0x0F

	propWins uint16 = 0x2009
	propGP   uint16 = 0x2018

	// DefaultGP is a player's starting Grade Points before any rated match.
	DefaultGP int64 = 10_000
)

var (
	ErrClosed          = errors.New("store: closed")
	ErrCorrupt         = errors.New("store: players.json cannot be used")
	ErrEconomyNotReady = errors.New("store: player economy not migrated")
	ErrFull            = errors.New("store: player limit reached")
	ErrInvalidEconomy  = errors.New("store: invalid economy update")
	ErrName            = errors.New("store: name empty or longer than 15 bytes")
	ErrNameTaken       = errors.New("store: gamertag already taken")
	ErrNotFound        = errors.New("store: player not found")
	ErrPromoKey        = errors.New("store: promo key empty")
)

var (
	defaultOwnedB64 string
	defaultEquipB64 string
)

func init() {
	oz, err := economy.Compress(economy.DefaultOwned())
	if err != nil {
		panic(err)
	}
	ez, err := economy.Compress(economy.DefaultEquip())
	if err != nil {
		panic(err)
	}
	defaultOwnedB64 = base64.StdEncoding.EncodeToString(oz)
	defaultEquipB64 = base64.StdEncoding.EncodeToString(ez)
}

// Player is what a sign-in returns.
type Player struct {
	Number uint32
	Xuid   uint64
	Name   string
}

// PrivacyOptions stores a player's persisted presence and room-join privacy settings.
type PrivacyOptions struct {
	AppearOffline  bool
	RoomJoinPolicy uint8
}

// SearchHit is one gamertag match returned by SearchPlayers.
type SearchHit struct {
	Number   uint32
	Name     string
	Relation uint8
}

// FriendActionOutcome describes the result of a friend request/friendship mutation.
// Status uses wire.FriendActionStatus* constants; PeerEvent uses wire.FriendEvent* (0 if none).
type FriendActionOutcome struct {
	Status       uint8
	TargetNumber uint32
	TargetName   string
	PeerEvent    uint8
}

// MaxApplied is how many applied write_ids a player's record remembers
// (WIRE.md W4: the last 512).
const MaxApplied = 512

// WriteId is a STATS_WRITE write_id. In players.json it is 32 lower-case hex
// characters.
type WriteId [16]byte

func (w WriteId) MarshalText() ([]byte, error) { return []byte(hex.EncodeToString(w[:])), nil }

func (w *WriteId) UnmarshalText(b []byte) error {
	r, err := hex.DecodeString(string(b))
	if err != nil || len(r) != 16 || hex.EncodeToString(r) != string(b) {
		return fmt.Errorf("applied: %q is not 32 lower-case hex characters", b)
	}
	copy(w[:], r)
	return nil
}

// EconomyRecord stores a player's server-authoritative cash, win streaks,
// playtime milestones, and zlib+base64 shop/customization state in players.json.
type EconomyRecord struct {
	Migrated            bool   `json:"migrated"`
	ResetEpoch          uint32 `json:"reset_epoch"`
	ForceClearNewBadges bool   `json:"force_clear_new_badges,omitempty"`
	ZackCash            uint64 `json:"zack_cash"`
	PlaytimeSec         uint64 `json:"playtime_sec"`
	MilestoneSec        uint64 `json:"milestone_sec"`
	WinStreak0e         uint32 `json:"win_streak_0e"`
	WinStreak0f         uint32 `json:"win_streak_0f"`
	OwnedZ              string `json:"owned_z"`
	EquipZ              string `json:"equip_z"`
}

// SettledPush is a per-player MATCH_SETTLED notification produced by ApplyMatchSettlement.
type SettledPush struct {
	Number uint32
	Xuid   uint64
	Msg    wire.MatchSettled
}

// AdminResetOpts configures an administrative player reset.
type AdminResetOpts struct {
	Number               uint32
	SetGP                *int64
	SetCash              *uint64
	WipeShop             bool
	ActivePromoClaimKeys []string
}

// InspectResult summarizes a player's stored grade, economy, and promo state.
type InspectResult struct {
	Number              uint32   `json:"number"`
	Xuid                uint64   `json:"xuid"`
	Name                string   `json:"name"`
	Created             string   `json:"created,omitempty"`
	Gp0e                int64    `json:"gp_0e"`
	Gp0f                int64    `json:"gp_0f"`
	HasEconomy          bool     `json:"has_economy"`
	Migrated            bool     `json:"migrated"`
	ResetEpoch          uint32   `json:"reset_epoch"`
	ForceClearNewBadges bool     `json:"force_clear_new_badges"`
	ZackCash            uint64   `json:"zack_cash"`
	PlaytimeSec         uint64   `json:"playtime_sec"`
	MilestoneSec        uint64   `json:"milestone_sec"`
	WinStreak0e         uint32   `json:"win_streak_0e"`
	WinStreak0f         uint32   `json:"win_streak_0f"`
	OwnedLobbiesMask    uint32   `json:"owned_lobbies_mask"`
	ClaimedPromos       []string `json:"claimed_promos,omitempty"`
}

// record is one entry of the "players" table. It never holds a key. Stats
// and Applied (Task 5) are left out of the file while empty, so a record
// written by Task 3's code and one without stats look the same.
type record struct {
	Number           uint32         `json:"number"`
	Xuid             uint64         `json:"xuid"`
	Name             string         `json:"name"`
	Created          string         `json:"created,omitempty"`
	Stats            stats.Views    `json:"stats,omitempty"`          // view id -> prop id -> value
	Applied          []WriteId      `json:"applied,omitempty"`        // the last 512 applied write_ids, oldest first
	ClaimedPromos    []string       `json:"claimed_promos,omitempty"` // claimed promo keys
	Economy          *EconomyRecord `json:"economy,omitempty"`        // server-authoritative economy state
	Friends          []uint32       `json:"friends,omitempty"`
	IncomingRequests []uint32       `json:"incoming_requests,omitempty"`
	OutgoingRequests []uint32       `json:"outgoing_requests,omitempty"`
	AppearOffline    bool           `json:"appear_offline,omitempty"`
	RoomJoinPolicy   uint8          `json:"room_join_policy,omitempty"` // 0 = Open, 1 = InviteOnly
}

// fileData is players.json.
type fileData struct {
	LastNumber uint32             `json:"last_number"`
	Keys       map[string]uint32  `json:"keys"`
	Players    map[string]*record `json:"players"`
}

// Store is the player store. Every exported method takes mu for its whole body.
type Store struct {
	mu                sync.Mutex
	dir               string
	now               func() time.Time
	data              fileData
	nameOwners        map[string]uint32 // normName -> player Number
	maxPlayers        int
	boardHidePlayers  map[uint32]bool
	boardHideNames    map[string]bool
	shopPrices        economy.Prices
	cashBonusExcluded map[uint32]bool
	closed            bool
	playtimePending   bool   // playtime was added since the last save (AddPlaytime)
	backupDay         string // the UTC day of the last backup (BackupDaily)

	link        func(from, to string) error // os.Link (tests replace it)
	syncDir     func(dir string) error // the step after the rename (tests replace it)
	syncErrs    int
	lastSyncErr error
}

func normName(name string) string {
	return strings.ToLower(strings.TrimSpace(name))
}

func isProbeName(name string) bool {
	return normName(name) == strings.ToLower(ProbeName)
}

// Open reads <dir>/players.json (creating dir when missing). A missing file is
// an empty store, or ErrMissing when there are backups of it; a file that
// cannot be parsed or breaks a rule is an error and is left as it is.
func Open(dir string, now func() time.Time) (*Store, error) { return open(dir, now, false) }

func open(dir string, now func() time.Time, allowMissing bool) (*Store, error) {
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return nil, err
	}
	s := &Store{
		dir:        dir,
		now:        now,
		maxPlayers: DefaultMaxPlayers,
		syncDir:    syncDir,
		link:       os.Link,
		data:       fileData{Keys: map[string]uint32{}, Players: map[string]*record{}},
		nameOwners: map[string]uint32{},
	}
	b, err := os.ReadFile(filepath.Join(dir, fileName))
	if errors.Is(err, os.ErrNotExist) {
		if !allowMissing {
			if err := checkMissing(dir); err != nil {
				return nil, err
			}
		}
		return s, nil
	}
	if err != nil {
		return nil, err
	}
	var d fileData
	dec := json.NewDecoder(bytes.NewReader(b))
	if err := dec.Decode(&d); err != nil {
		return nil, fmt.Errorf("%w: %s: %v", ErrCorrupt, fileName, err)
	}
	if dec.More() {
		return nil, fmt.Errorf("%w: %s: more than one JSON value", ErrCorrupt, fileName)
	}
	if err := validate(&d); err != nil {
		return nil, err
	}
	repairFriendsGraph(&d)
	s.data = d
	s.rebuildNameOwners()
	return s, nil
}

func validNumber(n uint32) bool {
	return n >= 1 && n <= MaxNumber && n&0xFF != 0 && n&0xFF != 0xFF
}

func validate(d *fileData) error {
	if d.Keys == nil {
		d.Keys = map[string]uint32{}
	}
	if d.Players == nil {
		d.Players = map[string]*record{}
	}
	for k, r := range d.Players {
		if r == nil {
			return fmt.Errorf("%w: players[%s]: null", ErrCorrupt, k)
		}
		if !validNumber(r.Number) {
			return fmt.Errorf("%w: players[%s]: number %d is not one the server issues", ErrCorrupt, k, r.Number)
		}
		if k != strconv.FormatUint(uint64(r.Number), 10) {
			return fmt.Errorf("%w: players[%s]: holds number %d", ErrCorrupt, k, r.Number)
		}
		if r.Xuid != XuidBase+uint64(r.Number) {
			return fmt.Errorf("%w: players[%s]: xuid %#x, want %#x", ErrCorrupt, k, r.Xuid, XuidBase+uint64(r.Number))
		}
		if len(r.Name) == 0 || len(r.Name) > maxNameLen {
			return fmt.Errorf("%w: players[%s]: name of %d bytes", ErrCorrupt, k, len(r.Name))
		}
		if r.Number > d.LastNumber {
			return fmt.Errorf("%w: last_number %d is below players[%s]", ErrCorrupt, d.LastNumber, k)
		}
		if err := stats.Check(r.Stats); err != nil {
			return fmt.Errorf("%w: players[%s]: stats: %v", ErrCorrupt, k, err)
		}
		if len(r.Applied) > MaxApplied {
			return fmt.Errorf("%w: players[%s]: applied holds %d ids, at most %d", ErrCorrupt, k, len(r.Applied), MaxApplied)
		}
		seen := make(map[WriteId]bool, len(r.Applied))
		for _, a := range r.Applied {
			if seen[a] {
				return fmt.Errorf("%w: players[%s]: applied holds %x twice", ErrCorrupt, k, a[:])
			}
			seen[a] = true
		}
		seenPromos := make(map[string]bool, len(r.ClaimedPromos))
		for _, pk := range r.ClaimedPromos {
			if pk == "" {
				return fmt.Errorf("%w: players[%s]: claimed_promos holds empty key", ErrCorrupt, k)
			}
			if seenPromos[pk] {
				return fmt.Errorf("%w: players[%s]: claimed_promos holds %q twice", ErrCorrupt, k, pk)
			}
			seenPromos[pk] = true
		}
		if r.Economy != nil {
			if err := validateEconomy(k, r.Economy); err != nil {
				return err
			}
		}
	}
	if d.LastNumber > MaxNumber {
		return fmt.Errorf("%w: last_number %d above %d", ErrCorrupt, d.LastNumber, MaxNumber)
	}
	for k, n := range d.Keys {
		if b, err := hex.DecodeString(k); err != nil || len(b) != 32 || hex.EncodeToString(b) != k {
			return fmt.Errorf("%w: keys: %q is not 64 lower-case hex characters", ErrCorrupt, k)
		}
		if _, ok := d.Players[strconv.FormatUint(uint64(n), 10)]; !ok {
			return fmt.Errorf("%w: keys: a key names player %d, which has no record", ErrCorrupt, n)
		}
	}
	return nil
}

// Close ends the store; later calls return ErrClosed. Every save was already
// complete when its call returned, so Close writes only pending playtime.
func (s *Store) Close() error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil
	}
	s.closed = true
	return s.savePendingLocked()
}

func (s *Store) savePendingLocked() error {
	if !s.playtimePending {
		return nil
	}
	return s.save()
}

// MaxPlayers returns the player limit.
func (s *Store) MaxPlayers() int {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.maxPlayers
}

// Known reports whether pub already has a player: it reads the keys table
// SignIn's lookup reads (ruling SL-T3a), so a key whose SignIn made no player
// (store full, failed save) is not Known. A closed store answers false.
func (s *Store) Known(pub [32]byte) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return false
	}
	_, ok := s.data.Keys[hex.EncodeToString(pub[:])]
	return ok
}

// Players returns how many players the store holds. A closed store returns
// the count it held (ruling SL-T3b: a gauge reads it while the server stops).
func (s *Store) Players() int {
	s.mu.Lock()
	defer s.mu.Unlock()
	return len(s.data.Players)
}

// SetMaxPlayers sets the player limit (WIRE.md W4 "Players stored").
func (s *Store) SetMaxPlayers(n int) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.maxPlayers = n
}

// SetBoardExclusions sets the player numbers and names (matched case-insensitively)
// omitted from Board results. Players whose stored name fails names.Check are always
// omitted regardless of this list.
func (s *Store) SetBoardExclusions(players []uint32, hiddenNames []string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if len(players) > 0 {
		m := make(map[uint32]bool, len(players))
		for _, n := range players {
			m[n] = true
		}
		s.boardHidePlayers = m
	} else {
		s.boardHidePlayers = nil
	}
	if len(hiddenNames) > 0 {
		m := make(map[string]bool, len(hiddenNames))
		for _, name := range hiddenNames {
			if k := strings.ToLower(strings.TrimSpace(name)); k != "" {
				m[k] = true
			}
		}
		s.boardHideNames = m
	} else {
		s.boardHideNames = nil
	}
}

// SetShopPrices sets the price list ApplyBuy checks purchases against; nil (as
// a new store has) takes the game's own price.
func (s *Store) SetShopPrices(p economy.Prices) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.shopPrices = p
}

// ShopPrices returns the price list in use (tests).
func (s *Store) ShopPrices() economy.Prices {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.shopPrices
}

// SetCashBonusExclusions sets the player numbers excluded from online Zack Cash
// multipliers above 100% (1x). Excluded players receive MinZackCashPct (100%) on
// PROMO_LIST and match/room-bonus settlements while other players receive the full rate.
func (s *Store) SetCashBonusExclusions(players []uint32) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if len(players) > 0 {
		m := make(map[uint32]bool, len(players))
		for _, n := range players {
			m[n] = true
		}
		s.cashBonusExcluded = m
	} else {
		s.cashBonusExcluded = nil
	}
}

// CashBonusExcluded reports whether player number is excluded from bonus Zack Cash multipliers.
func (s *Store) CashBonusExcluded(number uint32) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.cashBonusExcluded[number]
}

// boardHidden reports whether r must be omitted from leaderboards. Caller holds mu.
func (s *Store) boardHidden(r *record) bool {
	if names.Check(r.Name) != nil {
		return true
	}
	if s.boardHidePlayers[r.Number] {
		return true
	}
	if len(s.boardHideNames) > 0 && s.boardHideNames[strings.ToLower(strings.TrimSpace(r.Name))] {
		return true
	}
	return false
}

// nextNumber returns the number after last that the server may issue.
func nextNumber(last uint32) (uint32, bool) {
	for n := last + 1; n <= MaxNumber; n++ {
		if validNumber(n) {
			return n, true
		}
	}
	return 0, false
}

// SignIn returns the record of a known key, with its name set to name, or
// makes a new record for a new key. The change is saved before SignIn returns;
// a failed save leaves the store as it was.
func (s *Store) SignIn(pub [32]byte, name string) (Player, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return Player{}, ErrClosed
	}
	if len(name) == 0 || len(name) > maxNameLen {
		return Player{}, ErrName
	}
	hk := hex.EncodeToString(pub[:])
	norm := normName(name)
	probe := isProbeName(name)
	if n, ok := s.data.Keys[hk]; ok {
		r := s.data.Players[strconv.FormatUint(uint64(n), 10)]
		if !probe {
			if owner, taken := s.nameOwners[norm]; taken && owner != n {
				return Player{}, ErrNameTaken
			}
		}
		old := r.Name
		if r.Name != name {
			r.Name = name
			if err := s.save(); err != nil {
				r.Name = old
				return Player{}, err
			}
		}
		oldNorm := normName(old)
		if (probe || oldNorm != norm) && s.nameOwners[oldNorm] == n {
			delete(s.nameOwners, oldNorm)
		}
		if !probe {
			s.nameOwners[norm] = n
		}
		return Player{Number: r.Number, Xuid: r.Xuid, Name: r.Name}, nil
	}
	if !probe {
		if _, taken := s.nameOwners[norm]; taken {
			return Player{}, ErrNameTaken
		}
	}
	if len(s.data.Players) >= s.maxPlayers {
		return Player{}, ErrFull
	}
	n, ok := nextNumber(s.data.LastNumber)
	if !ok {
		return Player{}, ErrFull
	}
	ns := strconv.FormatUint(uint64(n), 10)
	r := &record{
		Number:  n,
		Xuid:    XuidBase + uint64(n),
		Name:    name,
		Created: s.now().UTC().Format(time.RFC3339),
		Economy: newDefaultEconomy(economy.DefaultNewCash),
	}
	oldLast := s.data.LastNumber
	s.data.LastNumber = n
	s.data.Keys[hk] = n
	s.data.Players[ns] = r
	if err := s.save(); err != nil {
		s.data.LastNumber = oldLast
		delete(s.data.Keys, hk)
		delete(s.data.Players, ns)
		return Player{}, err
	}
	if !probe {
		s.nameOwners[norm] = n
	}
	return Player{Number: r.Number, Xuid: r.Xuid, Name: r.Name}, nil
}

// save writes the whole file to players.json.tmp, fsyncs it and renames it
// over players.json (os.Rename replaces an existing file on Windows too).
// It returns an error only when players.json was not changed, so a caller
// that rolls back on an error never disagrees with the file. The caller
// holds mu.
func (s *Store) save() error {
	b, err := json.Marshal(&s.data)
	if err != nil {
		return err
	}
	b = append(b, '\n')
	tmp := filepath.Join(s.dir, tmpName)
	f, err := os.OpenFile(tmp, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o600)
	if err != nil {
		return err
	}
	if _, err := f.Write(b); err != nil {
		f.Close()
		return err
	}
	if err := f.Sync(); err != nil {
		f.Close()
		return err
	}
	if err := f.Close(); err != nil {
		return err
	}
	if err := os.Rename(tmp, filepath.Join(s.dir, fileName)); err != nil {
		return err
	}
	s.playtimePending = false
	// The rename is the commit: players.json now holds the change, so a
	// failure after it is not rolled back. It is counted for the server's
	// log (SyncErrors) instead of failing the call.
	if err := s.syncDir(s.dir); err != nil {
		s.syncErrs++
		s.lastSyncErr = err
	}
	return nil
}

// SyncErrors returns how many saves were committed (renamed) but could not
// be made durable afterwards, and the last such error.
func (s *Store) SyncErrors() (int, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.syncErrs, s.lastSyncErr
}

// recordOf returns the record of a xuid, or nil. The caller holds mu.
func (s *Store) recordOf(xuid uint64) *record {
	if xuid <= XuidBase || xuid-XuidBase > uint64(MaxNumber) {
		return nil
	}
	return s.data.Players[strconv.FormatUint(xuid-XuidBase, 10)]
}

func (s *Store) player(number uint32) *record {
	return s.data.Players[strconv.FormatUint(uint64(number), 10)]
}

func newDefaultEconomy(cash uint64) *EconomyRecord {
	return &EconomyRecord{
		Migrated: true,
		ZackCash: cash,
		OwnedZ:   defaultOwnedB64,
		EquipZ:   defaultEquipB64,
	}
}

func cloneEcon(e *EconomyRecord) *EconomyRecord {
	if e == nil {
		return nil
	}
	cp := *e
	return &cp
}

func decodeEconomyBlob(b64 string, wantLen int) (z []byte, raw []byte, err error) {
	z, err = base64.StdEncoding.DecodeString(b64)
	if err != nil {
		return nil, nil, err
	}
	if len(z) > wire.MaxEconomyBlob {
		return nil, nil, fmt.Errorf("compressed blob %d bytes exceeds %d", len(z), wire.MaxEconomyBlob)
	}
	raw, err = economy.DecompressExact(z, wantLen)
	if err != nil {
		return nil, nil, err
	}
	return z, raw, nil
}

func validateEconomy(k string, e *EconomyRecord) error {
	if e.ZackCash > economy.MaxZackCash {
		return fmt.Errorf("%w: players[%s]: economy: zack_cash %d exceeds %d", ErrCorrupt, k, e.ZackCash, economy.MaxZackCash)
	}
	if _, _, err := decodeEconomyBlob(e.OwnedZ, economy.OwnedSize); err != nil {
		return fmt.Errorf("%w: players[%s]: economy: owned_z: %v", ErrCorrupt, k, err)
	}
	if _, _, err := decodeEconomyBlob(e.EquipZ, economy.EquipSize); err != nil {
		return fmt.Errorf("%w: players[%s]: economy: equip_z: %v", ErrCorrupt, k, err)
	}
	return nil
}

func readIntProp(st stats.Views, viewID uint32, propID uint16, def int64) int64 {
	p, ok := st[viewID][propID]
	if !ok {
		return def
	}
	switch p.Type {
	case stats.Int32:
		return int64(int32(binary.LittleEndian.Uint32(p.Raw[:4])))
	case stats.Int64:
		return int64(binary.LittleEndian.Uint64(p.Raw[:]))
	default:
		return def
	}
}

func gpViewID(track uint8) (uint32, bool) {
	switch track {
	case 0:
		return viewGP0e, true
	case 1:
		return viewGP0f, true
	default:
		return 0, false
	}
}

func gpProp(gp int64) wire.Prop {
	p := wire.Prop{PropId: propGP, Op: stats.OpSet, Type: stats.Int64}
	binary.LittleEndian.PutUint64(p.Raw[:], uint64(gp))
	return p
}

func scaleOnlineCash(gpDelta int64, zackCashPct uint16) uint64 {
	if gpDelta <= 0 {
		return 0
	}
	pct := zackCashPct
	if pct < wire.MinZackCashPct {
		pct = wire.MinZackCashPct
	} else if pct > wire.MaxZackCashPct {
		pct = wire.MaxZackCashPct
	}
	d := uint64(gpDelta)
	if d > economy.MaxZackCash {
		return economy.MaxZackCash
	}
	scaled := (d * uint64(pct)) / 100
	if scaled > economy.MaxZackCash {
		return economy.MaxZackCash
	}
	return scaled
}

func addZackCashClamped(current, add uint64) uint64 {
	if current >= economy.MaxZackCash {
		return economy.MaxZackCash
	}
	room := economy.MaxZackCash - current
	if add >= room {
		return economy.MaxZackCash
	}
	return current + add
}

func stripProtectedGPProps(views []wire.View) []wire.View {
	var out []wire.View
	for _, v := range views {
		if v.ViewId != viewGP0e && v.ViewId != viewGP0f {
			out = append(out, v)
			continue
		}
		var kept []wire.Prop
		for _, p := range v.Props {
			if p.PropId != propGP {
				kept = append(kept, p)
			}
		}
		if len(kept) > 0 {
			out = append(out, wire.View{ViewId: v.ViewId, Props: kept})
		}
	}
	return out
}

func (s *Store) economyStateLocked(r *record) (wire.EconomyState, error) {
	gp0e := readIntProp(r.Stats, viewGP0e, propGP, DefaultGP)
	gp0f := readIntProp(r.Stats, viewGP0f, propGP, DefaultGP)
	if r.Economy == nil {
		return wire.EconomyState{
			Flags: wire.EconomyFlagMigrationEligible,
			Gp0e:  gp0e,
			Gp0f:  gp0f,
		}, nil
	}
	ownedZ, err := base64.StdEncoding.DecodeString(r.Economy.OwnedZ)
	if err != nil {
		return wire.EconomyState{}, fmt.Errorf("store: decode owned_z: %w", err)
	}
	equipZ, err := base64.StdEncoding.DecodeString(r.Economy.EquipZ)
	if err != nil {
		return wire.EconomyState{}, fmt.Errorf("store: decode equip_z: %w", err)
	}
	var flags uint8
	if r.Economy.Migrated {
		flags |= wire.EconomyFlagMigrated
	}
	if r.Economy.ForceClearNewBadges {
		flags |= wire.EconomyFlagForceClearNewBadges
	}
	return wire.EconomyState{
		Flags:        flags,
		ResetEpoch:   r.Economy.ResetEpoch,
		Gp0e:         gp0e,
		Gp0f:         gp0f,
		ZackCash:     r.Economy.ZackCash,
		PlaytimeSec:  r.Economy.PlaytimeSec,
		MilestoneSec: r.Economy.MilestoneSec,
		OwnedZ:       ownedZ,
		EquipZ:       equipZ,
	}, nil
}

// ApplyWrite applies a STATS_WRITE from the signed-in player numbered writer.
// A decided outcome returns its ACK status (WIRE.md W1) and a nil error:
// 0 applied and saved; 1 the write_id is one of the writer's last 512
// (nothing changes); 2 refused, with nothing changed and the write_id not
// remembered: the xuid is not the writer's own (plan D8), the writer has no
// record, or a PROP breaks a rule of stats.Apply (bad op or type,
// wrap-around, a sum of another type, more than 64 props in a view, 255 views
// or MaxPlayerProps). The values and the write_id are saved in one file write.
//
// A non-nil error means nothing was decided (ledger R27): the save failed
// before the rename, or the store is closed (ErrClosed). The status is then
// stats.StatusNone (255), never a WIRE.md status (R30). Memory and file are as
// they were and the write_id is not remembered, so the caller sends no ACK and
// the game's resend applies it.
func (s *Store) ApplyWrite(writer uint32, w wire.StatsWrite) (uint8, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return stats.StatusNone, ErrClosed
	}
	r := s.data.Players[strconv.FormatUint(uint64(writer), 10)]
	if r == nil || w.Xuid != r.Xuid {
		return stats.StatusRefused, nil
	}
	for _, a := range r.Applied {
		if a == WriteId(w.WriteId) {
			return stats.StatusAlready, nil
		}
	}
	ns, err := stats.Apply(r.Stats, stripProtectedGPProps(w.Views))
	if err != nil {
		return stats.StatusRefused, nil
	}
	keep := r.Applied
	if len(keep) >= MaxApplied {
		keep = keep[len(keep)-(MaxApplied-1):]
	}
	na := make([]WriteId, 0, len(keep)+1)
	na = append(append(na, keep...), WriteId(w.WriteId))
	oldStats, oldApplied := r.Stats, r.Applied
	r.Stats, r.Applied = ns, na
	if err := s.save(); err != nil {
		r.Stats, r.Applied = oldStats, oldApplied
		return stats.StatusNone, err
	}
	return stats.StatusDone, nil
}

// statsReplyFixed is the size of a STATS body without its views.
var statsReplyFixed = len(wire.Stats{}.Marshal())

// ReadViews answers a STATS_READ: one VIEW per asked view id, in the asked
// order (at most 255), with 0 props where the player has no row; an unknown
// xuid gets every view empty. Reads are not limited to the reader's own
// player. A list that names the same view so often that the STATS reply would
// not fit one frame is cut at the last view that fits (255 distinct ids always
// fit: stats.MaxPlayerProps). A closed store answers ErrClosed, never empty
// views a game would take for real data (ledger R31).
func (s *Store) ReadViews(xuid uint64, views []uint32) ([]wire.View, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil, ErrClosed
	}
	if len(views) > stats.MaxViews {
		views = views[:stats.MaxViews]
	}
	var st stats.Views
	if r := s.recordOf(xuid); r != nil {
		st = r.Stats
	}
	out := make([]wire.View, 0, len(views))
	size := statsReplyFixed
	for _, v := range views {
		size += 5 + 12*len(st[v])
		if size > wire.MaxFrameBody {
			break
		}
		out = append(out, stats.WireView(v, st[v]))
	}
	return out, nil
}

// AllViews returns every stored view of a player, sorted by view id (at most
// 255): the views WELCOME carries (plan D11, ledger R23). A closed store
// answers ErrClosed (ledger R31).
func (s *Store) AllViews(xuid uint64) ([]wire.View, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil, ErrClosed
	}
	r := s.recordOf(xuid)
	if r == nil || len(r.Stats) == 0 {
		return nil, nil
	}
	ids := make([]uint32, 0, len(r.Stats))
	for v := range r.Stats {
		ids = append(ids, v)
	}
	sort.Slice(ids, func(i, j int) bool { return ids[i] < ids[j] })
	if len(ids) > stats.MaxViews {
		ids = ids[:stats.MaxViews]
	}
	out := make([]wire.View, len(ids))
	for i, v := range ids {
		out[i] = stats.WireView(v, r.Stats[v])
	}
	return out, nil
}

// World character-statistics aggregate views (WORLD RANKING > Popularity / Strength).
// Retail DOA4 writes per-player character play/win deltas to views 0x16-0x19 (summed
// per player in players.json) and reads the world/regional totals from views 0x12-0x15
// (originally published by ui_OnlineIdleScreen_StatsTaskStep):
//   0x12 <- 0x18 (World / all regions)
//   0x13 <- 0x16 (Japan / Asia)
//   0x14 <- 0x17 (North America)
//   0x15 <- 0x19 (Europe)
// Columns 0x2019..0x2046 are the 46 int64 character play/win counters; rating prop
// 0x2047 carries the 64-bit Windows FILETIME ("Last Updated") of the aggregation.
const (
	aggregateFirstProp  uint16 = 0x2019
	aggregateLastProp   uint16 = 0x2046
	aggregateRatingProp uint16 = 0x2047
	fileTimeEpochOffset int64  = 116444736000000000 // 100ns ticks from 1601-01-01 to 1970-01-01
)

var aggregateSourceView = map[uint32]uint32{
	0x12: 0x18,
	0x13: 0x16,
	0x14: 0x17,
	0x15: 0x19,
}

func (s *Store) aggregateBoard(view, srcView uint32, rating uint16, mode uint8, startRank uint32, rows int) wire.BoardPage {
	page := wire.BoardPage{ViewId: view, RatingProp: rating, Total: 1}
	if rows < 1 || rows > wire.MaxBoardRows {
		return page
	}
	switch mode {
	case stats.ModeFromRank:
		if startRank > 1 {
			return page
		}
	case stats.ModeAround:
	default:
		return page
	}
	var totals [aggregateLastProp - aggregateFirstProp + 1]int64
	for _, r := range s.data.Players {
		if s.boardHidden(r) {
			continue
		}
		src := r.Stats[srcView]
		if len(src) == 0 {
			continue
		}
		for pid, p := range src {
			if pid < aggregateFirstProp || pid > aggregateLastProp || p.Type != stats.Int64 {
				continue
			}
			v := int64(binary.LittleEndian.Uint64(p.Raw[:]))
			if v <= 0 {
				continue
			}
			idx := pid - aggregateFirstProp
			if totals[idx] > math.MaxInt64-v {
				totals[idx] = math.MaxInt64
			} else {
				totals[idx] += v
			}
		}
	}
	aggProps := make(map[uint16]stats.Prop, int(aggregateLastProp-aggregateFirstProp+2))
	for pid := aggregateFirstProp; pid <= aggregateLastProp; pid++ {
		var p stats.Prop
		p.Type = stats.Int64
		binary.LittleEndian.PutUint64(p.Raw[:], uint64(totals[pid-aggregateFirstProp]))
		aggProps[pid] = p
	}
	now := s.now().UTC()
	ft := now.Unix()*10_000_000 + int64(now.Nanosecond()/100) + fileTimeEpochOffset
	var rp stats.Prop
	rp.Type = stats.Int64
	binary.LittleEndian.PutUint64(rp.Raw[:], uint64(ft))
	aggProps[aggregateRatingProp] = rp

	v := stats.WireView(view, aggProps)
	page.Rows = []wire.BoardRow{{Rank: 1, Xuid: 0, Name: "", Props: v.Props}}
	return page
}

// Board answers a BOARD_READ. The board of (view, rating) holds every player
// whose view holds the rating prop, ordered by stats.SortBoard (rating
// descending, ties by the lower number); rank starts at 1 and total counts
// the whole board. Mode 0 gives rows from startRank, mode 1 the page of rows
// rows holding xuid's rank (stats.PageStart); each row carries the player's
// whole view. rows outside 1 to 10, another mode, a start past the end or a
// player not on the board give a page with no rows. A closed store answers
// ErrClosed, never a page a game would cache (ledger R31).
// For aggregate views 0x12-0x15 with rating 0x2047, Board returns a single
// virtual rank-1 row summing the corresponding per-player source view
// (0x18/0x16/0x17/0x19) across all non-hidden players.
func (s *Store) Board(view uint32, rating uint16, mode uint8, startRank uint32, xuid uint64, rows int) (wire.BoardPage, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return wire.BoardPage{}, ErrClosed
	}
	if srcView, ok := aggregateSourceView[view]; ok && rating == aggregateRatingProp {
		return s.aggregateBoard(view, srcView, rating, mode, startRank, rows), nil
	}
	page := wire.BoardPage{ViewId: view, RatingProp: rating}
	var es []stats.Entry
	for _, r := range s.data.Players {
		if s.boardHidden(r) {
			continue
		}
		if p, ok := r.Stats[view][rating]; ok {
			es = append(es, stats.Entry{Number: r.Number, Rating: p})
		}
	}
	stats.SortBoard(es)
	page.Total = uint32(len(es))
	var own uint32
	for i, e := range es {
		if XuidBase+uint64(e.Number) == xuid {
			own = uint32(i + 1)
		}
	}
	start := stats.PageStart(mode, startRank, own, rows, page.Total)
	if start == 0 {
		return page, nil
	}
	for rank := start; rank <= page.Total && len(page.Rows) < rows; rank++ {
		r := s.data.Players[strconv.FormatUint(uint64(es[rank-1].Number), 10)]
		v := stats.WireView(view, r.Stats[view])
		page.Rows = append(page.Rows, wire.BoardRow{Rank: rank, Xuid: r.Xuid, Name: r.Name, Props: v.Props})
	}
	return page, nil
}

// ClaimedPromos returns a fresh copy of the player's claimed promo keys, or
// nil when none have been claimed.
func (s *Store) ClaimedPromos(number uint32) ([]string, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil, ErrClosed
	}
	r := s.data.Players[strconv.FormatUint(uint64(number), 10)]
	if r == nil {
		return nil, ErrNotFound
	}
	if len(r.ClaimedPromos) == 0 {
		return nil, nil
	}
	out := make([]string, len(r.ClaimedPromos))
	copy(out, r.ClaimedPromos)
	return out, nil
}

// ClaimPromo idempotently records key as claimed by the player and atomically
// saves players.json. If key is already recorded it returns nil without writing
// to disk. A failed save leaves the store unchanged.
func (s *Store) ClaimPromo(number uint32, key string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return ErrClosed
	}
	if key == "" {
		return ErrPromoKey
	}
	r := s.data.Players[strconv.FormatUint(uint64(number), 10)]
	if r == nil {
		return ErrNotFound
	}
	for _, existing := range r.ClaimedPromos {
		if existing == key {
			return nil
		}
	}
	old := r.ClaimedPromos
	next := make([]string, len(old)+1)
	copy(next, old)
	next[len(old)] = key
	r.ClaimedPromos = next
	if err := s.save(); err != nil {
		r.ClaimedPromos = old
		return err
	}
	return nil
}

// MatchSnapshot returns a participant's authoritative GP and win streak on track
// (0 = view 0x0E, 1 = view 0x0F), defaulting to DefaultGP (10000) and 0 streak.
func (s *Store) MatchSnapshot(xuid uint64, track uint8) matches.PlayerSnapshot {
	s.mu.Lock()
	defer s.mu.Unlock()
	out := matches.PlayerSnapshot{Xuid: xuid, Gp: DefaultGP}
	if s.closed {
		return out
	}
	vid, ok := gpViewID(track)
	if !ok {
		return out
	}
	r := s.recordOf(xuid)
	if r == nil {
		return out
	}
	out.Gp = readIntProp(r.Stats, vid, propGP, DefaultGP)
	if r.Economy != nil {
		if track == 0 {
			out.Streak = r.Economy.WinStreak0e
		} else {
			out.Streak = r.Economy.WinStreak0f
		}
	}
	return out
}

// GetEconomy returns a player's current economy state and GP tracks.
// Pre-rollout accounts with no Economy record receive EconomyFlagMigrationEligible.
func (s *Store) GetEconomy(number uint32) (wire.EconomyState, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return wire.EconomyState{}, ErrClosed
	}
	r := s.player(number)
	if r == nil {
		return wire.EconomyState{}, ErrNotFound
	}
	return s.economyStateLocked(r)
}

// MigrateEconomy performs one-time Option A migration for a pre-rollout player,
// capping Zack Cash using view 0x0C prop 0x2009 wins and playtime to 180,000s.
func (s *Store) MigrateEconomy(number uint32, m wire.EconomyMigrate) (wire.EconomyState, uint8, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return wire.EconomyState{}, stats.StatusNone, ErrClosed
	}
	r := s.player(number)
	if r == nil {
		return wire.EconomyState{}, stats.StatusNone, ErrNotFound
	}
	if r.Economy != nil {
		st, err := s.economyStateLocked(r)
		if err != nil {
			return wire.EconomyState{}, stats.StatusNone, err
		}
		return st, stats.StatusAlready, nil
	}
	if len(m.OwnedZ) > wire.MaxEconomyBlob || len(m.EquipZ) > wire.MaxEconomyBlob {
		return wire.EconomyState{}, stats.StatusRefused, nil
	}
	if _, err := economy.DecompressExact(m.OwnedZ, economy.OwnedSize); err != nil {
		return wire.EconomyState{}, stats.StatusRefused, nil
	}
	if _, err := economy.DecompressExact(m.EquipZ, economy.EquipSize); err != nil {
		return wire.EconomyState{}, stats.StatusRefused, nil
	}

	wins := readIntProp(r.Stats, viewWins, propWins, 0)
	cash := min(m.ZackCash, economy.MigrationCashCap(wins))
	playtime := min(m.PlaytimeSec, economy.MaxMigrationPlaytimeSec)
	milestone := min(m.MilestoneSec, playtime)

	oldEcon := r.Economy
	r.Economy = &EconomyRecord{
		Migrated:     true,
		ZackCash:     cash,
		PlaytimeSec:  playtime,
		MilestoneSec: milestone,
		OwnedZ:       base64.StdEncoding.EncodeToString(m.OwnedZ),
		EquipZ:       base64.StdEncoding.EncodeToString(m.EquipZ),
	}
	if err := s.save(); err != nil {
		r.Economy = oldEcon
		return wire.EconomyState{}, stats.StatusNone, err
	}
	st, err := s.economyStateLocked(r)
	if err != nil {
		return wire.EconomyState{}, stats.StatusNone, err
	}
	return st, stats.StatusDone, nil
}

// ApplyMatchSettlement atomically applies a match or room-bonus settlement across
// all participants in one players.json save, returning per-player MATCH_SETTLED pushes.
// Each change is applied to what the player has now, not to the snapshot the
// match began with: another match, or an administrator, may have changed it
// since. GpDelta is added (never below 0); the streak counts settlements in the
// order they arrive (a win adds one, a loss or forfeit sets 0). A change that
// moves neither writes nothing.
func (s *Store) ApplyMatchSettlement(settlement matches.Settlement, zackCashPct uint16) ([]SettledPush, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil, ErrClosed
	}
	vid, ok := gpViewID(settlement.Track)
	if !ok {
		return nil, fmt.Errorf("store: invalid settlement track %d", settlement.Track)
	}

	type snap struct {
		stats stats.Views
		econ  *EconomyRecord
	}
	saved := make(map[*record]snap, len(settlement.Changes))
	pushes := make([]SettledPush, 0, len(settlement.Changes))
	dirty := false

	rollback := func() {
		for rec, prev := range saved {
			rec.Stats = prev.stats
			rec.Economy = prev.econ
		}
	}

	for _, ch := range settlement.Changes {
		r := s.recordOf(ch.Xuid)
		if r == nil {
			rollback()
			return nil, fmt.Errorf("%w: xuid %#x", ErrNotFound, ch.Xuid)
		}
		if _, seen := saved[r]; !seen {
			saved[r] = snap{stats: r.Stats, econ: cloneEcon(r.Economy)}
		}

		curGP := readIntProp(r.Stats, vid, propGP, DefaultGP)
		newGP := max(curGP+ch.GpDelta, 0)
		if ch.GpDelta == 0 {
			newGP = curGP
		}
		if newGP != curGP {
			ns, err := stats.Apply(r.Stats, []wire.View{{ViewId: vid, Props: []wire.Prop{gpProp(newGP)}}})
			if err != nil {
				rollback()
				return nil, err
			}
			r.Stats = ns
			dirty = true
		}

		var newCash, cashDelta uint64
		if r.Economy != nil {
			streak := &r.Economy.WinStreak0f
			if settlement.Track == 0 {
				streak = &r.Economy.WinStreak0e
			}
			switch {
			case ch.KeepStreak:
			case ch.Won:
				*streak++
				dirty = true
			case *streak != 0:
				*streak = 0
				dirty = true
			}
			oldCash := r.Economy.ZackCash
			cashBase := ch.CashBase
			if cashBase == 0 {
				cashBase = ch.GpDelta
			}
			if cashBase > 0 {
				pct := zackCashPct
				if s.cashBonusExcluded[r.Number] {
					pct = wire.MinZackCashPct
				}
				add := scaleOnlineCash(cashBase, pct)
				newCash = addZackCashClamped(oldCash, add)
				cashDelta = newCash - oldCash
				if cashDelta > 0 {
					r.Economy.ZackCash = newCash
					dirty = true
				}
			} else {
				newCash = oldCash
			}
		}

		seq := ch.MatchSeq
		if seq == 0 {
			seq = settlement.MatchSeq
		}
		pushes = append(pushes, SettledPush{
			Number: r.Number,
			Xuid:   r.Xuid,
			Msg: wire.MatchSettled{
				Sid:       settlement.Sid,
				MatchSeq:  seq,
				Track:     settlement.Track,
				Status:    settlement.Status,
				NewGp:     newGP,
				GpDelta:   newGP - curGP,
				NewCash:   newCash,
				CashDelta: cashDelta,
			},
		})
	}

	if dirty {
		if err := s.save(); err != nil {
			rollback()
			return nil, err
		}
	}
	return pushes, nil
}

func (s *Store) applyOwnedChange(number uint32, newOwnedZ []byte, validate func(econ *EconomyRecord, oldOwned, newOwned []byte) error) (wire.EconomyState, uint8, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return wire.EconomyState{}, stats.StatusNone, ErrClosed
	}
	r := s.player(number)
	if r == nil {
		return wire.EconomyState{}, stats.StatusNone, ErrNotFound
	}
	curState, err := s.economyStateLocked(r)
	if err != nil {
		return wire.EconomyState{}, stats.StatusNone, err
	}
	if r.Economy == nil || len(newOwnedZ) > wire.MaxEconomyBlob {
		return curState, stats.StatusRefused, nil
	}
	_, oldOwned, err := decodeEconomyBlob(r.Economy.OwnedZ, economy.OwnedSize)
	if err != nil {
		return wire.EconomyState{}, stats.StatusNone, err
	}
	newOwned, err := economy.DecompressExact(newOwnedZ, economy.OwnedSize)
	if err != nil {
		return curState, stats.StatusRefused, nil
	}
	oldEcon := *r.Economy
	if err := validate(r.Economy, oldOwned, newOwned); err != nil {
		*r.Economy = oldEcon
		return curState, stats.StatusRefused, nil
	}
	r.Economy.OwnedZ = base64.StdEncoding.EncodeToString(newOwnedZ)
	r.Economy.ForceClearNewBadges = false
	if err := s.save(); err != nil {
		*r.Economy = oldEcon
		return wire.EconomyState{}, stats.StatusNone, err
	}
	st, err := s.economyStateLocked(r)
	if err != nil {
		return wire.EconomyState{}, stats.StatusNone, err
	}
	return st, stats.StatusDone, nil
}

// ApplyBuy validates and persists a Zack Shop purchase (or free starter lobby pick).
// A purchase at another price than SetShopPrices' list has is refused.
func (s *Store) ApplyBuy(number uint32, m wire.EconomyBuy) (wire.EconomyState, uint8, error) {
	return s.applyOwnedChange(number, m.OwnedZ, func(econ *EconomyRecord, oldOwned, newOwned []byte) error {
		if m.IsFreeStarter > 1 {
			return fmt.Errorf("store: invalid is_free_starter %d", m.IsFreeStarter)
		}
		newBal, err := economy.ValidateBuy(oldOwned, newOwned, econ.ZackCash, m.Cost, m.IsFreeStarter == 1)
		if err != nil {
			return err
		}
		if m.IsFreeStarter == 0 {
			if err := s.shopPrices.Check(oldOwned, newOwned, m.Cost); err != nil {
				return err
			}
		}
		econ.ZackCash = newBal
		return nil
	})
}

// ApplyMilestone validates and persists an online playtime milestone unlock.
func (s *Store) ApplyMilestone(number uint32, m wire.EconomyMilestone, thresholds []uint64) (wire.EconomyState, uint8, error) {
	return s.applyOwnedChange(number, m.OwnedZ, func(econ *EconomyRecord, oldOwned, newOwned []byte) error {
		nextMs, err := economy.ValidateMilestone(oldOwned, newOwned, econ.PlaytimeSec, econ.MilestoneSec, thresholds)
		if err != nil {
			return err
		}
		econ.MilestoneSec = nextMs
		return nil
	})
}

// UpdateEquip validates and persists updated avatar/lobby customization bytes.
func (s *Store) UpdateEquip(number uint32, equipZ []byte) (uint8, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return stats.StatusNone, ErrClosed
	}
	r := s.player(number)
	if r == nil {
		return stats.StatusNone, ErrNotFound
	}
	if r.Economy == nil || len(equipZ) > wire.MaxEconomyBlob {
		return stats.StatusRefused, nil
	}
	if _, err := economy.DecompressExact(equipZ, economy.EquipSize); err != nil {
		return stats.StatusRefused, nil
	}
	nextB64 := base64.StdEncoding.EncodeToString(equipZ)
	if r.Economy.EquipZ == nextB64 && !r.Economy.ForceClearNewBadges {
		return stats.StatusDone, nil
	}
	oldEcon := *r.Economy
	r.Economy.EquipZ = nextB64
	r.Economy.ForceClearNewBadges = false
	if err := s.save(); err != nil {
		*r.Economy = oldEcon
		return stats.StatusNone, err
	}
	return stats.StatusDone, nil
}

// SavePending writes the file when playtime was added since the last save.
func (s *Store) SavePending() error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return ErrClosed
	}
	return s.savePendingLocked()
}

// AddPlaytime adds server-tracked online seconds to a player's economy record.
// It is kept in memory and written with the next save of anything, by
// SavePending (the program calls it every minute) or by Close, so a crash loses
// what was added since then; everything else is still saved before it is
// answered.
func (s *Store) AddPlaytime(number uint32, deltaSec uint64) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return ErrClosed
	}
	r := s.player(number)
	if r == nil {
		return ErrNotFound
	}
	if deltaSec == 0 || r.Economy == nil {
		return nil
	}
	old := r.Economy.PlaytimeSec
	if deltaSec > math.MaxUint64-old {
		r.Economy.PlaytimeSec = math.MaxUint64
	} else {
		r.Economy.PlaytimeSec = old + deltaSec
	}
	if r.Economy.PlaytimeSec != old {
		s.playtimePending = true
	}
	return nil
}

// OwnedLobbiesMask returns the player's owned lobby bitmask (bits 1..10), or 0 if not migrated.
func (s *Store) OwnedLobbiesMask(number uint32) (uint32, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return 0, ErrClosed
	}
	r := s.player(number)
	if r == nil {
		return 0, ErrNotFound
	}
	if r.Economy == nil {
		return 0, nil
	}
	_, raw, err := decodeEconomyBlob(r.Economy.OwnedZ, economy.OwnedSize)
	if err != nil {
		return 0, err
	}
	return economy.LobbyMask(raw)
}

// ClaimPromoWithEconomy idempotently records claimKey and credits grantCash / sets
// grantLobbyId bit atomically in one save, returning (state, newlyClaimed, err).
func (s *Store) ClaimPromoWithEconomy(number uint32, claimKey string, grantCash uint32, grantLobbyId uint8) (wire.EconomyState, bool, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return wire.EconomyState{}, false, ErrClosed
	}
	if claimKey == "" {
		return wire.EconomyState{}, false, ErrPromoKey
	}
	if grantLobbyId > economy.MaxLobbyId {
		return wire.EconomyState{}, false, fmt.Errorf("store: lobbyId %d out of range [0, %d]", grantLobbyId, economy.MaxLobbyId)
	}
	r := s.player(number)
	if r == nil {
		return wire.EconomyState{}, false, ErrNotFound
	}
	if slices.Contains(r.ClaimedPromos, claimKey) {
		st, err := s.economyStateLocked(r)
		return st, false, err
	}
	if r.Economy == nil && (grantCash > 0 || grantLobbyId > 0) {
		return wire.EconomyState{}, false, ErrEconomyNotReady
	}

	var nextOwnedB64 string
	if r.Economy != nil && grantLobbyId > 0 {
		_, rawOwned, err := decodeEconomyBlob(r.Economy.OwnedZ, economy.OwnedSize)
		if err != nil {
			return wire.EconomyState{}, false, err
		}
		nextOwned, err := economy.GrantLobbyBit(rawOwned, grantLobbyId)
		if err != nil {
			return wire.EconomyState{}, false, err
		}
		nextZ, err := economy.Compress(nextOwned)
		if err != nil {
			return wire.EconomyState{}, false, err
		}
		nextOwnedB64 = base64.StdEncoding.EncodeToString(nextZ)
	}

	oldPromos := r.ClaimedPromos
	oldEcon := cloneEcon(r.Economy)

	nextPromos := make([]string, len(oldPromos)+1)
	copy(nextPromos, oldPromos)
	nextPromos[len(oldPromos)] = claimKey
	r.ClaimedPromos = nextPromos

	if r.Economy != nil {
		if grantCash > 0 {
			r.Economy.ZackCash = addZackCashClamped(r.Economy.ZackCash, uint64(grantCash))
		}
		if nextOwnedB64 != "" {
			r.Economy.OwnedZ = nextOwnedB64
		}
	}

	if err := s.save(); err != nil {
		r.ClaimedPromos = oldPromos
		r.Economy = oldEcon
		return wire.EconomyState{}, false, err
	}
	st, err := s.economyStateLocked(r)
	if err != nil {
		return wire.EconomyState{}, false, err
	}
	return st, true, nil
}

// ClaimPromoPresent idempotently records claimKey and (when ownedZ is non-empty)
// validates and commits an avatar-only owned-bitset diff atomically in one save,
// returning (state, newlyClaimed, err).
func (s *Store) ClaimPromoPresent(number uint32, claimKey string, ownedZ []byte) (wire.EconomyState, bool, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return wire.EconomyState{}, false, ErrClosed
	}
	if claimKey == "" {
		return wire.EconomyState{}, false, ErrPromoKey
	}
	r := s.player(number)
	if r == nil {
		return wire.EconomyState{}, false, ErrNotFound
	}
	if slices.Contains(r.ClaimedPromos, claimKey) {
		st, err := s.economyStateLocked(r)
		return st, false, err
	}
	if r.Economy == nil {
		return wire.EconomyState{}, false, ErrEconomyNotReady
	}

	var nextOwnedB64 string
	if len(ownedZ) > 0 {
		if len(ownedZ) > wire.MaxEconomyBlob {
			return wire.EconomyState{}, false, fmt.Errorf("%w: compressed blob %d bytes exceeds %d", ErrInvalidEconomy, len(ownedZ), wire.MaxEconomyBlob)
		}
		_, oldOwned, err := decodeEconomyBlob(r.Economy.OwnedZ, economy.OwnedSize)
		if err != nil {
			return wire.EconomyState{}, false, err
		}
		newOwned, err := economy.DecompressExact(ownedZ, economy.OwnedSize)
		if err != nil {
			return wire.EconomyState{}, false, fmt.Errorf("%w: %v", ErrInvalidEconomy, err)
		}
		if err := economy.ValidateAvatarPresent(oldOwned, newOwned); err != nil {
			return wire.EconomyState{}, false, fmt.Errorf("%w: %v", ErrInvalidEconomy, err)
		}
		nextOwnedB64 = base64.StdEncoding.EncodeToString(ownedZ)
	}

	oldPromos := r.ClaimedPromos
	oldEcon := cloneEcon(r.Economy)

	nextPromos := make([]string, len(oldPromos)+1)
	copy(nextPromos, oldPromos)
	nextPromos[len(oldPromos)] = claimKey
	r.ClaimedPromos = nextPromos

	if nextOwnedB64 != "" {
		r.Economy.OwnedZ = nextOwnedB64
		r.Economy.ForceClearNewBadges = false
	}

	if err := s.save(); err != nil {
		r.ClaimedPromos = oldPromos
		r.Economy = oldEcon
		return wire.EconomyState{}, false, err
	}
	st, err := s.economyStateLocked(r)
	if err != nil {
		return wire.EconomyState{}, false, err
	}
	return st, true, nil
}

func (s *Store) inspectLocked(r *record) (InspectResult, error) {
	res := InspectResult{
		Number:  r.Number,
		Xuid:    r.Xuid,
		Name:    r.Name,
		Created: r.Created,
		Gp0e:    readIntProp(r.Stats, viewGP0e, propGP, DefaultGP),
		Gp0f:    readIntProp(r.Stats, viewGP0f, propGP, DefaultGP),
	}
	if len(r.ClaimedPromos) > 0 {
		res.ClaimedPromos = slices.Clone(r.ClaimedPromos)
	}
	if r.Economy != nil {
		res.HasEconomy = true
		res.Migrated = r.Economy.Migrated
		res.ResetEpoch = r.Economy.ResetEpoch
		res.ForceClearNewBadges = r.Economy.ForceClearNewBadges
		res.ZackCash = r.Economy.ZackCash
		res.PlaytimeSec = r.Economy.PlaytimeSec
		res.MilestoneSec = r.Economy.MilestoneSec
		res.WinStreak0e = r.Economy.WinStreak0e
		res.WinStreak0f = r.Economy.WinStreak0f
		_, rawOwned, err := decodeEconomyBlob(r.Economy.OwnedZ, economy.OwnedSize)
		if err != nil {
			return InspectResult{}, err
		}
		mask, err := economy.LobbyMask(rawOwned)
		if err != nil {
			return InspectResult{}, err
		}
		res.OwnedLobbiesMask = mask
	}
	return res, nil
}

// InspectPlayer returns a snapshot of a player's GP, economy, and claimed promos.
func (s *Store) InspectPlayer(number uint32) (InspectResult, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return InspectResult{}, ErrClosed
	}
	r := s.player(number)
	if r == nil {
		return InspectResult{}, ErrNotFound
	}
	return s.inspectLocked(r)
}

func appendClaimedPromos(existing, keys []string) []string {
	if len(keys) == 0 {
		return existing
	}
	seen := make(map[string]bool, len(existing)+len(keys))
	for _, pk := range existing {
		seen[pk] = true
	}
	out := existing
	for _, pk := range keys {
		if pk != "" && !seen[pk] {
			seen[pk] = true
			out = append(out, pk)
		}
	}
	return out
}

// ApplyMigrationBlocks pre-initializes unmigrated pre-rollout accounts listed
// in players to a wiped, zero-cash default economy (Migrated=true, ResetEpoch=1,
// ForceClearNewBadges=true, ZackCash=0, default owned/equip), resets their GP
// to DefaultGP (10,000), and marks any activePromoClaimKeys as claimed so their
// local save cannot migrate and their online balance starts at 0. Accounts not
// present in the store or already having an Economy record are left untouched,
// making repeated startup calls idempotent.
func (s *Store) ApplyMigrationBlocks(players []uint32, activePromoClaimKeys []string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return ErrClosed
	}
	if len(players) == 0 {
		return nil
	}
	type rollbackEntry struct {
		r         *record
		oldStats  stats.Views
		oldPromos []string
	}
	var modified []rollbackEntry
	rollbackAll := func() {
		for _, m := range modified {
			m.r.Stats = m.oldStats
			m.r.Economy = nil
			m.r.ClaimedPromos = m.oldPromos
		}
	}
	for _, n := range players {
		r := s.player(n)
		if r == nil || r.Economy != nil {
			continue
		}
		views := []wire.View{{ViewId: viewGP0f, Props: []wire.Prop{gpProp(DefaultGP)}}}
		if _, has0e := r.Stats[viewGP0e][propGP]; has0e {
			views = append(views, wire.View{ViewId: viewGP0e, Props: []wire.Prop{gpProp(DefaultGP)}})
		}
		ns, err := stats.Apply(r.Stats, views)
		if err != nil {
			rollbackAll()
			return err
		}
		modified = append(modified, rollbackEntry{
			r:         r,
			oldStats:  r.Stats,
			oldPromos: slices.Clone(r.ClaimedPromos),
		})
		r.Stats = ns
		r.Economy = &EconomyRecord{
			Migrated:            true,
			ResetEpoch:          1,
			ForceClearNewBadges: true,
			ZackCash:            0,
			OwnedZ:              defaultOwnedB64,
			EquipZ:              defaultEquipB64,
		}
		r.ClaimedPromos = appendClaimedPromos(r.ClaimedPromos, activePromoClaimKeys)
	}
	if len(modified) == 0 {
		return nil
	}
	if err := s.save(); err != nil {
		rollbackAll()
		return err
	}
	return nil
}

// AdminResetPlayer resets a player's GP, cash, and/or online shop inventory atomically.
func (s *Store) AdminResetPlayer(opts AdminResetOpts) (InspectResult, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return InspectResult{}, ErrClosed
	}
	r := s.player(opts.Number)
	if r == nil {
		return InspectResult{}, ErrNotFound
	}
	if opts.SetGP != nil && *opts.SetGP < 0 {
		return InspectResult{}, fmt.Errorf("store: negative gp %d", *opts.SetGP)
	}
	if opts.SetCash != nil && *opts.SetCash > economy.MaxZackCash {
		return InspectResult{}, fmt.Errorf("store: zack_cash %d exceeds %d", *opts.SetCash, economy.MaxZackCash)
	}

	oldStats := r.Stats
	oldEcon := cloneEcon(r.Economy)
	oldPromos := slices.Clone(r.ClaimedPromos)

	rollback := func() {
		r.Stats = oldStats
		r.Economy = oldEcon
		r.ClaimedPromos = oldPromos
	}

	if opts.SetGP != nil {
		views := []wire.View{{ViewId: viewGP0f, Props: []wire.Prop{gpProp(*opts.SetGP)}}}
		if _, has0e := r.Stats[viewGP0e][propGP]; has0e {
			views = append(views, wire.View{ViewId: viewGP0e, Props: []wire.Prop{gpProp(*opts.SetGP)}})
		}
		ns, err := stats.Apply(r.Stats, views)
		if err != nil {
			rollback()
			return InspectResult{}, err
		}
		r.Stats = ns
		if r.Economy != nil {
			r.Economy.WinStreak0e = 0
			r.Economy.WinStreak0f = 0
		}
	}

	if opts.WipeShop {
		cash := uint64(0)
		if opts.SetCash != nil {
			cash = *opts.SetCash
		} else if r.Economy != nil {
			cash = r.Economy.ZackCash
		}
		var nextEpoch uint32 = 1
		var streak0e, streak0f uint32
		if r.Economy != nil {
			nextEpoch = r.Economy.ResetEpoch + 1
			streak0e = r.Economy.WinStreak0e
			streak0f = r.Economy.WinStreak0f
		}
		r.Economy = &EconomyRecord{
			Migrated:            true,
			ResetEpoch:          nextEpoch,
			ForceClearNewBadges: true,
			ZackCash:            cash,
			WinStreak0e:         streak0e,
			WinStreak0f:         streak0f,
			OwnedZ:              defaultOwnedB64,
			EquipZ:              defaultEquipB64,
		}
		r.ClaimedPromos = appendClaimedPromos(r.ClaimedPromos, opts.ActivePromoClaimKeys)
	} else if opts.SetCash != nil {
		if r.Economy == nil {
			r.Economy = newDefaultEconomy(*opts.SetCash)
		} else {
			r.Economy.ZackCash = *opts.SetCash
		}
	}

	if opts.SetGP != nil || opts.SetCash != nil || opts.WipeShop {
		if err := s.save(); err != nil {
			rollback()
			return InspectResult{}, err
		}
	}
	return s.inspectLocked(r)
}

// syncDir makes the rename durable where the system allows it (a directory
// cannot be fsynced on Windows).
func syncDir(dir string) error {
	if runtime.GOOS == "windows" {
		return nil
	}
	d, err := os.Open(dir)
	if err != nil {
		return err
	}
	defer d.Close()
	return d.Sync()
}

// ---- Gamertag ownership & Friends graph ---------------------------------------

func (s *Store) rebuildNameOwners() {
	s.nameOwners = make(map[string]uint32, len(s.data.Players))
	recs := make([]*record, 0, len(s.data.Players))
	for _, r := range s.data.Players {
		recs = append(recs, r)
	}
	sort.Slice(recs, func(i, j int) bool { return recs[i].Number < recs[j].Number })
	for _, r := range recs {
		if isProbeName(r.Name) || names.Check(r.Name) != nil {
			continue
		}
		norm := normName(r.Name)
		if _, exists := s.nameOwners[norm]; !exists {
			s.nameOwners[norm] = r.Number
		}
	}
}

func dedupValidTargets(self uint32, ids []uint32, players map[string]*record) []uint32 {
	if len(ids) == 0 {
		return nil
	}
	seen := make(map[uint32]bool, len(ids))
	out := make([]uint32, 0, len(ids))
	for _, id := range ids {
		if id == self || seen[id] {
			continue
		}
		if _, ok := players[strconv.FormatUint(uint64(id), 10)]; !ok {
			continue
		}
		seen[id] = true
		out = append(out, id)
	}
	if len(out) == 0 {
		return nil
	}
	return out
}

func repairFriendsGraph(d *fileData) {
	if len(d.Players) == 0 {
		return
	}
	recs := make([]*record, 0, len(d.Players))
	for _, r := range d.Players {
		recs = append(recs, r)
	}
	sort.Slice(recs, func(i, j int) bool { return recs[i].Number < recs[j].Number })

	// 1. Clamp RoomJoinPolicy and prune self/dangling/duplicate entries.
	for _, r := range recs {
		if r.RoomJoinPolicy > 1 {
			r.RoomJoinPolicy = 0
		}
		r.Friends = dedupValidTargets(r.Number, r.Friends, d.Players)
		r.IncomingRequests = dedupValidTargets(r.Number, r.IncomingRequests, d.Players)
		r.OutgoingRequests = dedupValidTargets(r.Number, r.OutgoingRequests, d.Players)
	}

	// 2. Enforce Friends symmetry (A in B.Friends <=> B in A.Friends) and MaxFriends cap.
	intersectFriends := func() {
		friendSets := make(map[uint32]map[uint32]bool, len(recs))
		for _, r := range recs {
			if len(r.Friends) == 0 {
				continue
			}
			m := make(map[uint32]bool, len(r.Friends))
			for _, id := range r.Friends {
				m[id] = true
			}
			friendSets[r.Number] = m
		}
		for _, r := range recs {
			if len(r.Friends) == 0 {
				continue
			}
			kept := make([]uint32, 0, len(r.Friends))
			for _, id := range r.Friends {
				if friendSets[id][r.Number] {
					kept = append(kept, id)
				}
			}
			if len(kept) == 0 {
				r.Friends = nil
			} else {
				r.Friends = kept
			}
		}
	}
	intersectFriends()
	cappedFriends := false
	for _, r := range recs {
		if len(r.Friends) > MaxFriends {
			r.Friends = r.Friends[:MaxFriends]
			cappedFriends = true
		}
	}
	if cappedFriends {
		intersectFriends()
	}

	// Build final friend lookup sets so requests never overlap with friends.
	friendSets := make(map[uint32]map[uint32]bool, len(recs))
	for _, r := range recs {
		if len(r.Friends) == 0 {
			continue
		}
		m := make(map[uint32]bool, len(r.Friends))
		for _, id := range r.Friends {
			m[id] = true
		}
		friendSets[r.Number] = m
	}

	// 3. Enforce request symmetry (A in B.Incoming <=> B in A.Outgoing),
	//    disjoint from Friends, and MaxPendingRequests cap.
	intersectRequests := func() {
		inSets := make(map[uint32]map[uint32]bool, len(recs))
		outSets := make(map[uint32]map[uint32]bool, len(recs))
		for _, r := range recs {
			if len(r.IncomingRequests) > 0 {
				m := make(map[uint32]bool, len(r.IncomingRequests))
				for _, id := range r.IncomingRequests {
					m[id] = true
				}
				inSets[r.Number] = m
			}
			if len(r.OutgoingRequests) > 0 {
				m := make(map[uint32]bool, len(r.OutgoingRequests))
				for _, id := range r.OutgoingRequests {
					m[id] = true
				}
				outSets[r.Number] = m
			}
		}
		for _, r := range recs {
			if len(r.OutgoingRequests) > 0 {
				kept := make([]uint32, 0, len(r.OutgoingRequests))
				for _, id := range r.OutgoingRequests {
					if !friendSets[r.Number][id] && inSets[id][r.Number] {
						kept = append(kept, id)
					}
				}
				if len(kept) == 0 {
					r.OutgoingRequests = nil
				} else {
					r.OutgoingRequests = kept
				}
			}
			if len(r.IncomingRequests) > 0 {
				kept := make([]uint32, 0, len(r.IncomingRequests))
				for _, id := range r.IncomingRequests {
					if !friendSets[r.Number][id] && outSets[id][r.Number] {
						kept = append(kept, id)
					}
				}
				if len(kept) == 0 {
					r.IncomingRequests = nil
				} else {
					r.IncomingRequests = kept
				}
			}
		}
	}
	intersectRequests()
	cappedReqs := false
	for _, r := range recs {
		if len(r.IncomingRequests) > MaxPendingRequests {
			r.IncomingRequests = r.IncomingRequests[:MaxPendingRequests]
			cappedReqs = true
		}
		if len(r.OutgoingRequests) > MaxPendingRequests {
			r.OutgoingRequests = r.OutgoingRequests[:MaxPendingRequests]
			cappedReqs = true
		}
	}
	if cappedReqs {
		intersectRequests()
	}
}

func appendUint32(s []uint32, v uint32) []uint32 {
	out := make([]uint32, len(s)+1)
	copy(out, s)
	out[len(s)] = v
	return out
}

func removeUint32(s []uint32, v uint32) []uint32 {
	if !slices.Contains(s, v) {
		return s
	}
	out := make([]uint32, 0, len(s)-1)
	for _, x := range s {
		if x != v {
			out = append(out, x)
		}
	}
	if len(out) == 0 {
		return nil
	}
	return out
}

// PlayerByNumber returns the player record for num, or false if unknown/closed.
func (s *Store) PlayerByNumber(num uint32) (Player, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return Player{}, false
	}
	r := s.player(num)
	if r == nil {
		return Player{}, false
	}
	return Player{Number: r.Number, Xuid: r.Xuid, Name: r.Name}, true
}

// PlayerByKey returns the player record for pub, or false if unknown/closed.
func (s *Store) PlayerByKey(pub [32]byte) (Player, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return Player{}, false
	}
	n, ok := s.data.Keys[hex.EncodeToString(pub[:])]
	if !ok {
		return Player{}, false
	}
	r := s.player(n)
	if r == nil {
		return Player{}, false
	}
	return Player{Number: r.Number, Xuid: r.Xuid, Name: r.Name}, true
}

// PlayerByName returns the player who currently owns name (case-insensitive),
// or false if unclaimed, a probe name, or closed.
func (s *Store) PlayerByName(name string) (Player, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed || isProbeName(name) {
		return Player{}, false
	}
	n, ok := s.nameOwners[normName(name)]
	if !ok {
		return Player{}, false
	}
	r := s.player(n)
	if r == nil {
		return Player{}, false
	}
	return Player{Number: r.Number, Xuid: r.Xuid, Name: r.Name}, true
}

// FriendsOf returns a player's friends, incoming requests, outgoing requests, and privacy options.
func (s *Store) FriendsOf(num uint32) (friends []Player, incoming []Player, outgoing []Player, privacy PrivacyOptions, ok bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil, nil, nil, PrivacyOptions{}, false
	}
	r := s.player(num)
	if r == nil {
		return nil, nil, nil, PrivacyOptions{}, false
	}
	toPlayers := func(nums []uint32) []Player {
		if len(nums) == 0 {
			return nil
		}
		out := make([]Player, 0, len(nums))
		for _, id := range nums {
			if p := s.player(id); p != nil {
				out = append(out, Player{Number: p.Number, Xuid: p.Xuid, Name: p.Name})
			}
		}
		return out
	}
	return toPlayers(r.Friends),
		toPlayers(r.IncomingRequests),
		toPlayers(r.OutgoingRequests),
		PrivacyOptions{AppearOffline: r.AppearOffline, RoomJoinPolicy: r.RoomJoinPolicy},
		true
}

// FriendNumbers returns a copy of num's friend numbers for fast push fanout.
func (s *Store) FriendNumbers(num uint32) []uint32 {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil
	}
	r := s.player(num)
	if r == nil || len(r.Friends) == 0 {
		return nil
	}
	return slices.Clone(r.Friends)
}

// Privacy returns a player's persisted privacy options.
func (s *Store) Privacy(num uint32) (PrivacyOptions, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return PrivacyOptions{}, false
	}
	r := s.player(num)
	if r == nil {
		return PrivacyOptions{}, false
	}
	return PrivacyOptions{AppearOffline: r.AppearOffline, RoomJoinPolicy: r.RoomJoinPolicy}, true
}

// SetPrivacy validates and persists a player's privacy options atomically.
func (s *Store) SetPrivacy(num uint32, p PrivacyOptions) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return ErrClosed
	}
	if p.RoomJoinPolicy > 1 {
		return fmt.Errorf("store: invalid room_join_policy %d", p.RoomJoinPolicy)
	}
	r := s.player(num)
	if r == nil {
		return ErrNotFound
	}
	if r.AppearOffline == p.AppearOffline && r.RoomJoinPolicy == p.RoomJoinPolicy {
		return nil
	}
	oldOffline, oldPolicy := r.AppearOffline, r.RoomJoinPolicy
	r.AppearOffline, r.RoomJoinPolicy = p.AppearOffline, p.RoomJoinPolicy
	if err := s.save(); err != nil {
		r.AppearOffline, r.RoomJoinPolicy = oldOffline, oldPolicy
		return err
	}
	return nil
}

// SendFriendRequest sends a friend request from fromNum to targetNum, or
// auto-accepts if targetNum already has a pending request to fromNum.
func (s *Store) SendFriendRequest(fromNum, targetNum uint32) (FriendActionOutcome, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return FriendActionOutcome{}, ErrClosed
	}
	return s.sendFriendRequestLocked(fromNum, targetNum)
}

// SendFriendRequestByName resolves targetName via nameOwners (case-insensitive)
// and sends a friend request, returning StatusNotFound if unclaimed or PROBE.
func (s *Store) SendFriendRequestByName(fromNum uint32, targetName string) (FriendActionOutcome, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return FriendActionOutcome{}, ErrClosed
	}
	if s.player(fromNum) == nil {
		return FriendActionOutcome{}, ErrNotFound
	}
	if isProbeName(targetName) {
		return FriendActionOutcome{Status: wire.FriendActionStatusNotFound}, nil
	}
	targetNum, ok := s.nameOwners[normName(targetName)]
	if !ok {
		return FriendActionOutcome{Status: wire.FriendActionStatusNotFound}, nil
	}
	return s.sendFriendRequestLocked(fromNum, targetNum)
}

func (s *Store) sendFriendRequestLocked(fromNum, targetNum uint32) (FriendActionOutcome, error) {
	from := s.player(fromNum)
	if from == nil {
		return FriendActionOutcome{}, ErrNotFound
	}
	if fromNum == targetNum {
		return FriendActionOutcome{
			Status:       wire.FriendActionStatusSelf,
			TargetNumber: from.Number,
			TargetName:   from.Name,
		}, nil
	}
	target := s.player(targetNum)
	if target == nil {
		return FriendActionOutcome{
			Status:       wire.FriendActionStatusNotFound,
			TargetNumber: targetNum,
		}, nil
	}
	out := FriendActionOutcome{
		TargetNumber: target.Number,
		TargetName:   target.Name,
	}
	if slices.Contains(from.Friends, targetNum) {
		out.Status = wire.FriendActionStatusAlreadyFriend
		return out, nil
	}
	if slices.Contains(from.OutgoingRequests, targetNum) {
		out.Status = wire.FriendActionStatusAlreadyRequested
		return out, nil
	}

	// Mutual auto-accept: target already requested from.
	if slices.Contains(from.IncomingRequests, targetNum) {
		if len(from.Friends) >= MaxFriends {
			out.Status = wire.FriendActionStatusListFull
			return out, nil
		}
		if len(target.Friends) >= MaxFriends {
			out.Status = wire.FriendActionStatusTargetFull
			return out, nil
		}
		oldFromIn, oldFromFr := from.IncomingRequests, from.Friends
		oldTgtOut, oldTgtFr := target.OutgoingRequests, target.Friends
		from.IncomingRequests = removeUint32(from.IncomingRequests, targetNum)
		target.OutgoingRequests = removeUint32(target.OutgoingRequests, fromNum)
		from.Friends = appendUint32(from.Friends, targetNum)
		target.Friends = appendUint32(target.Friends, fromNum)
		if err := s.save(); err != nil {
			from.IncomingRequests, from.Friends = oldFromIn, oldFromFr
			target.OutgoingRequests, target.Friends = oldTgtOut, oldTgtFr
			return FriendActionOutcome{}, err
		}
		out.Status = wire.FriendActionStatusAutoAccepted
		out.PeerEvent = wire.FriendEventReqAccepted
		return out, nil
	}

	if len(from.Friends) >= MaxFriends {
		out.Status = wire.FriendActionStatusListFull
		return out, nil
	}
	if len(target.Friends) >= MaxFriends {
		out.Status = wire.FriendActionStatusTargetFull
		return out, nil
	}
	if len(from.OutgoingRequests) >= MaxPendingRequests || len(target.IncomingRequests) >= MaxPendingRequests {
		out.Status = wire.FriendActionStatusTooManyPending
		return out, nil
	}

	oldFromOut, oldTgtIn := from.OutgoingRequests, target.IncomingRequests
	from.OutgoingRequests = appendUint32(from.OutgoingRequests, targetNum)
	target.IncomingRequests = appendUint32(target.IncomingRequests, fromNum)
	if err := s.save(); err != nil {
		from.OutgoingRequests, target.IncomingRequests = oldFromOut, oldTgtIn
		return FriendActionOutcome{}, err
	}
	out.Status = wire.FriendActionStatusOk
	out.PeerEvent = wire.FriendEventReqReceived
	return out, nil
}

// AcceptFriendRequest accepts a pending incoming request from fromNum to selfNum.
func (s *Store) AcceptFriendRequest(selfNum, fromNum uint32) (FriendActionOutcome, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return FriendActionOutcome{}, ErrClosed
	}
	self := s.player(selfNum)
	if self == nil {
		return FriendActionOutcome{}, ErrNotFound
	}
	from := s.player(fromNum)
	out := FriendActionOutcome{TargetNumber: fromNum}
	if from != nil {
		out.TargetName = from.Name
	}
	if from == nil || !slices.Contains(self.IncomingRequests, fromNum) {
		out.Status = wire.FriendActionStatusGone
		return out, nil
	}
	if len(self.Friends) >= MaxFriends {
		out.Status = wire.FriendActionStatusListFull
		return out, nil
	}
	if len(from.Friends) >= MaxFriends {
		out.Status = wire.FriendActionStatusTargetFull
		return out, nil
	}
	oldSelfIn, oldSelfOut, oldSelfFr := self.IncomingRequests, self.OutgoingRequests, self.Friends
	oldFromIn, oldFromOut, oldFromFr := from.IncomingRequests, from.OutgoingRequests, from.Friends

	self.IncomingRequests = removeUint32(self.IncomingRequests, fromNum)
	self.OutgoingRequests = removeUint32(self.OutgoingRequests, fromNum)
	from.OutgoingRequests = removeUint32(from.OutgoingRequests, selfNum)
	from.IncomingRequests = removeUint32(from.IncomingRequests, selfNum)
	if !slices.Contains(self.Friends, fromNum) {
		self.Friends = appendUint32(self.Friends, fromNum)
	}
	if !slices.Contains(from.Friends, selfNum) {
		from.Friends = appendUint32(from.Friends, selfNum)
	}
	if err := s.save(); err != nil {
		self.IncomingRequests, self.OutgoingRequests, self.Friends = oldSelfIn, oldSelfOut, oldSelfFr
		from.IncomingRequests, from.OutgoingRequests, from.Friends = oldFromIn, oldFromOut, oldFromFr
		return FriendActionOutcome{}, err
	}
	out.Status = wire.FriendActionStatusOk
	out.PeerEvent = wire.FriendEventReqAccepted
	return out, nil
}

// DeclineFriendRequest declines a pending incoming request from fromNum to selfNum.
func (s *Store) DeclineFriendRequest(selfNum, fromNum uint32) (FriendActionOutcome, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return FriendActionOutcome{}, ErrClosed
	}
	self := s.player(selfNum)
	if self == nil {
		return FriendActionOutcome{}, ErrNotFound
	}
	from := s.player(fromNum)
	out := FriendActionOutcome{TargetNumber: fromNum}
	if from != nil {
		out.TargetName = from.Name
	}
	if !slices.Contains(self.IncomingRequests, fromNum) {
		out.Status = wire.FriendActionStatusGone
		return out, nil
	}
	oldSelfIn := self.IncomingRequests
	var oldFromOut []uint32
	self.IncomingRequests = removeUint32(self.IncomingRequests, fromNum)
	if from != nil {
		oldFromOut = from.OutgoingRequests
		from.OutgoingRequests = removeUint32(from.OutgoingRequests, selfNum)
	}
	if err := s.save(); err != nil {
		self.IncomingRequests = oldSelfIn
		if from != nil {
			from.OutgoingRequests = oldFromOut
		}
		return FriendActionOutcome{}, err
	}
	out.Status = wire.FriendActionStatusOk
	out.PeerEvent = wire.FriendEventReqDeclined
	return out, nil
}

// CancelFriendRequest cancels a pending outgoing request from selfNum to targetNum.
func (s *Store) CancelFriendRequest(selfNum, targetNum uint32) (FriendActionOutcome, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return FriendActionOutcome{}, ErrClosed
	}
	self := s.player(selfNum)
	if self == nil {
		return FriendActionOutcome{}, ErrNotFound
	}
	target := s.player(targetNum)
	out := FriendActionOutcome{TargetNumber: targetNum}
	if target != nil {
		out.TargetName = target.Name
	}
	if !slices.Contains(self.OutgoingRequests, targetNum) {
		out.Status = wire.FriendActionStatusGone
		return out, nil
	}
	oldSelfOut := self.OutgoingRequests
	var oldTgtIn []uint32
	self.OutgoingRequests = removeUint32(self.OutgoingRequests, targetNum)
	if target != nil {
		oldTgtIn = target.IncomingRequests
		target.IncomingRequests = removeUint32(target.IncomingRequests, selfNum)
	}
	if err := s.save(); err != nil {
		self.OutgoingRequests = oldSelfOut
		if target != nil {
			target.IncomingRequests = oldTgtIn
		}
		return FriendActionOutcome{}, err
	}
	out.Status = wire.FriendActionStatusOk
	out.PeerEvent = wire.FriendEventReqCancelled
	return out, nil
}

// RemoveFriend removes a friendship symmetrically between selfNum and friendNum.
func (s *Store) RemoveFriend(selfNum, friendNum uint32) (FriendActionOutcome, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return FriendActionOutcome{}, ErrClosed
	}
	self := s.player(selfNum)
	if self == nil {
		return FriendActionOutcome{}, ErrNotFound
	}
	peer := s.player(friendNum)
	out := FriendActionOutcome{TargetNumber: friendNum}
	if peer != nil {
		out.TargetName = peer.Name
	}
	if !slices.Contains(self.Friends, friendNum) {
		out.Status = wire.FriendActionStatusGone
		return out, nil
	}
	oldSelfFr := self.Friends
	var oldPeerFr []uint32
	self.Friends = removeUint32(self.Friends, friendNum)
	if peer != nil {
		oldPeerFr = peer.Friends
		peer.Friends = removeUint32(peer.Friends, selfNum)
	}
	if err := s.save(); err != nil {
		self.Friends = oldSelfFr
		if peer != nil {
			peer.Friends = oldPeerFr
		}
		return FriendActionOutcome{}, err
	}
	out.Status = wire.FriendActionStatusOk
	out.PeerEvent = wire.FriendEventFriendRemoved
	return out, nil
}

// AcceptAllRequests accepts pending incoming requests in order until MaxFriends
// is reached, saving atomically in one write. Requests whose sender is already
// at MaxFriends are left pending in remaining.
func (s *Store) AcceptAllRequests(selfNum uint32) (accepted []Player, remaining int, err error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil, 0, ErrClosed
	}
	self := s.player(selfNum)
	if self == nil {
		return nil, 0, ErrNotFound
	}
	if len(self.IncomingRequests) == 0 {
		return nil, 0, nil
	}
	type peerSnap struct {
		r      *record
		oldIn  []uint32
		oldOut []uint32
		oldFr  []uint32
	}
	oldSelfIn, oldSelfOut, oldSelfFr := self.IncomingRequests, self.OutgoingRequests, self.Friends
	var modified []peerSnap
	var kept []uint32
	dirty := false

	for i, fromNum := range self.IncomingRequests {
		if len(self.Friends) >= MaxFriends {
			kept = append(kept, self.IncomingRequests[i:]...)
			break
		}
		peer := s.player(fromNum)
		if peer == nil {
			dirty = true
			continue
		}
		if len(peer.Friends) >= MaxFriends {
			kept = append(kept, fromNum)
			continue
		}
		modified = append(modified, peerSnap{
			r:      peer,
			oldIn:  peer.IncomingRequests,
			oldOut: peer.OutgoingRequests,
			oldFr:  peer.Friends,
		})
		self.OutgoingRequests = removeUint32(self.OutgoingRequests, fromNum)
		peer.OutgoingRequests = removeUint32(peer.OutgoingRequests, selfNum)
		peer.IncomingRequests = removeUint32(peer.IncomingRequests, selfNum)
		if !slices.Contains(self.Friends, fromNum) {
			self.Friends = appendUint32(self.Friends, fromNum)
		}
		if !slices.Contains(peer.Friends, selfNum) {
			peer.Friends = appendUint32(peer.Friends, selfNum)
		}
		accepted = append(accepted, Player{Number: peer.Number, Xuid: peer.Xuid, Name: peer.Name})
		dirty = true
	}

	if !dirty {
		return nil, len(self.IncomingRequests), nil
	}
	if len(kept) == 0 {
		self.IncomingRequests = nil
	} else {
		self.IncomingRequests = kept
	}
	if err := s.save(); err != nil {
		self.IncomingRequests, self.OutgoingRequests, self.Friends = oldSelfIn, oldSelfOut, oldSelfFr
		for _, m := range modified {
			m.r.IncomingRequests, m.r.OutgoingRequests, m.r.Friends = m.oldIn, m.oldOut, m.oldFr
		}
		return nil, 0, err
	}
	return accepted, len(self.IncomingRequests), nil
}

// DeclineAllRequests declines all pending incoming requests for selfNum in one atomic save.
func (s *Store) DeclineAllRequests(selfNum uint32) (declined []uint32, err error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil, ErrClosed
	}
	self := s.player(selfNum)
	if self == nil {
		return nil, ErrNotFound
	}
	if len(self.IncomingRequests) == 0 {
		return nil, nil
	}
	type peerSnap struct {
		r      *record
		oldOut []uint32
	}
	oldSelfIn := self.IncomingRequests
	declined = slices.Clone(self.IncomingRequests)
	var modified []peerSnap
	for _, fromNum := range declined {
		if peer := s.player(fromNum); peer != nil {
			modified = append(modified, peerSnap{r: peer, oldOut: peer.OutgoingRequests})
			peer.OutgoingRequests = removeUint32(peer.OutgoingRequests, selfNum)
		}
	}
	self.IncomingRequests = nil
	if err := s.save(); err != nil {
		self.IncomingRequests = oldSelfIn
		for _, m := range modified {
			m.r.OutgoingRequests = m.oldOut
		}
		return nil, err
	}
	return declined, nil
}

// SearchPlayers performs a case-insensitive prefix search over claimed gamertags,
// excluding selfNum, probe names, and names failing names.Check. Results are sorted
// with exact matches first, then online players, then alphabetical, and capped at
// MaxSearchResults (20).
func (s *Store) SearchPlayers(selfNum uint32, prefix string, isOnline func(uint32) bool) []SearchHit {
	q := normName(prefix)
	if len(q) == 0 {
		return nil
	}

	type candidate struct {
		hit    SearchHit
		norm   string
		exact  bool
		online bool
	}

	s.mu.Lock()
	if s.closed {
		s.mu.Unlock()
		return nil
	}
	var friendSet, outSet, inSet map[uint32]bool
	if self := s.player(selfNum); self != nil {
		if len(self.Friends) > 0 {
			friendSet = make(map[uint32]bool, len(self.Friends))
			for _, id := range self.Friends {
				friendSet[id] = true
			}
		}
		if len(self.OutgoingRequests) > 0 {
			outSet = make(map[uint32]bool, len(self.OutgoingRequests))
			for _, id := range self.OutgoingRequests {
				outSet[id] = true
			}
		}
		if len(self.IncomingRequests) > 0 {
			inSet = make(map[uint32]bool, len(self.IncomingRequests))
			for _, id := range self.IncomingRequests {
				inSet[id] = true
			}
		}
	}
	var cands []candidate
	for norm, num := range s.nameOwners {
		if num == selfNum || !strings.HasPrefix(norm, q) {
			continue
		}
		r := s.player(num)
		if r == nil || isProbeName(r.Name) || names.Check(r.Name) != nil {
			continue
		}
		rel := wire.FriendRelationNone
		if friendSet[num] {
			rel = wire.FriendRelationFriend
		} else if outSet[num] {
			rel = wire.FriendRelationOutgoing
		} else if inSet[num] {
			rel = wire.FriendRelationIncoming
		}
		cands = append(cands, candidate{
			hit:   SearchHit{Number: r.Number, Name: r.Name, Relation: rel},
			norm:  norm,
			exact: norm == q,
		})
	}
	s.mu.Unlock()

	if len(cands) == 0 {
		return nil
	}
	if isOnline != nil {
		for i := range cands {
			cands[i].online = isOnline(cands[i].hit.Number)
		}
	}
	sort.Slice(cands, func(i, j int) bool {
		if cands[i].exact != cands[j].exact {
			return cands[i].exact
		}
		if cands[i].online != cands[j].online {
			return cands[i].online
		}
		if cands[i].norm != cands[j].norm {
			return cands[i].norm < cands[j].norm
		}
		return cands[i].hit.Number < cands[j].hit.Number
	})
	if len(cands) > MaxSearchResults {
		cands = cands[:MaxSearchResults]
	}
	out := make([]SearchHit, len(cands))
	for i, c := range cands {
		out[i] = c.hit
	}
	return out
}

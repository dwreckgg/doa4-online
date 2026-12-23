// Package app is the d4ro-server program (plan Task 7): its settings file,
// keygen, start and stop. cmd/d4ro-server's main calls Main; the end-to-end
// test calls LoadSettings and Start, so it runs the same wiring as the program.
package app

import (
	"bytes"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"math"
	"net"
	"os"
	"os/signal"
	"path/filepath"
	"reflect"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"

	"d4ro/internal/admin"
	"d4ro/internal/economy"
	"d4ro/internal/limits"
	"d4ro/internal/logx"
	"d4ro/internal/promos"
	"d4ro/internal/reqside"
	"d4ro/internal/rooms"
	"d4ro/internal/store"
	"d4ro/internal/udpside"
	"d4ro/internal/wire"
)

// Version is the program's version ("d4ro-server m1-<n> proto 3").
const Version = "m1-3"

// CounterEvery is how often the counter line is written.
const CounterEvery = time.Minute

// MinRoomExpiryS is the least room_expiry_s: two of the game's fixed 5 s
// heartbeats (review L3).
const MinRoomExpiryS = 2 * 5

// Build is one entry of the "builds" setting; an empty refuse_text means served.
type Build struct {
	Id         string `json:"id"`
	RefuseText string `json:"refuse_text"`
}

// Settings is the settings file. Every key is optional; Defaults gives the
// WIRE.md W4 values. Each key is the snake_case of its Go field's name
// (ledger R49; a test holds them equal). Durations are whole seconds (_s) or
// milliseconds (_ms).
type Settings struct {
	ListenTcp              string             `json:"listen_tcp"`
	ListenUdp              string             `json:"listen_udp"`
	DataDir                string             `json:"data_dir"`
	KeyFile                string             `json:"key_file"`
	Builds                 []Build            `json:"builds"`
	RoomCap                int                `json:"room_cap"`
	MaxRooms               int                `json:"max_rooms"`
	MaxRoomsPerAddr        int                `json:"max_rooms_per_addr"`
	RoomExpiryS            int                `json:"room_expiry_s"`
	TcpConnsPerAddr        int                `json:"tcp_conns_per_addr"`
	TcpConns               int                `json:"tcp_conns"`
	TcpReqRate             float64            `json:"tcp_req_rate"`
	TcpReqBurst            float64            `json:"tcp_req_burst"`
	TcpIdleS               int                `json:"tcp_idle_s"`
	TcpPingS               int                `json:"tcp_ping_s"`
	HandshakesPerAddr      int                `json:"handshakes_per_addr"`
	Handshakes             int                `json:"handshakes"`
	RefuseSlots            int                `json:"refuse_slots"`
	UdpHelloRate           float64            `json:"udp_hello_rate"`
	UdpHelloBurst          float64            `json:"udp_hello_burst"`
	UdpRelayRate           float64            `json:"udp_relay_rate"`
	UdpRelayBurst          float64            `json:"udp_relay_burst"`
	UdpForgetS             int                `json:"udp_forget_s"`
	UdpMaxHelloSources     int                `json:"udp_max_hello_sources"`
	RelayBytesPerPlayerDay int64              `json:"relay_bytes_per_player_day"`
	HandshakeS             int                `json:"handshake_s"`
	MaxPlayers             int                `json:"max_players"`
	NewPlayersPerAddrBurst float64            `json:"new_players_per_addr_burst"`
	NewPlayersPerAddrPerH  float64            `json:"new_players_per_addr_per_h"`
	NewPlayersBurst        float64            `json:"new_players_burst"`
	NewPlayersPerH         float64            `json:"new_players_per_h"`
	HeartbeatS             int                `json:"heartbeat_s"`
	DebugDelayMs           int                `json:"debug_delay_ms"`
	ZackCashBasePct        int                `json:"zack_cash_base_pct"`
	CashEvents             []promos.CashEvent `json:"cash_events"`
	Promos                 []promos.Promo     `json:"promos"`
	BoardExcludedPlayers     []uint32           `json:"board_excluded_players"`
	BoardExcludedNames       []string           `json:"board_excluded_names"`
	MigrationBlockedPlayers  []uint32           `json:"migration_blocked_players"`
	CashBonusExcludedPlayers []uint32           `json:"cash_bonus_excluded_players"`
	AdminSocket              string             `json:"admin_socket"`
	MilestoneThresholdsSec   []uint64           `json:"milestone_thresholds_sec"`
	MatchMinS                int                `json:"match_min_s"`
	MatchPairWinsPerH        int                `json:"match_pair_wins_per_h"`
	ShopPriceFile            string             `json:"shop_price_file"`
	BackupKeep               int                `json:"backup_keep"`
	AllowMissingPlayers      bool               `json:"allow_missing_players"`
}

// Defaults returns the settings every absent key takes (WIRE.md W2, W4).
// data_dir and key_file are relative to the settings file's folder.
func Defaults() Settings {
	return Settings{
		ListenTcp:              "127.0.0.1:7400",
		ListenUdp:              "127.0.0.1:7400",
		DataDir:                "data",
		KeyFile:                "server.key",
		Builds:                 nil,
		RoomCap:                2,
		MaxRooms:               64,
		MaxRoomsPerAddr:        4,
		RoomExpiryS:            15,
		TcpConnsPerAddr:        32,
		TcpConns:               256,
		TcpReqRate:             50,
		TcpReqBurst:            100,
		TcpIdleS:               60,
		TcpPingS:               20,
		HandshakesPerAddr:      4,
		Handshakes:             64,
		RefuseSlots:            16,
		UdpHelloRate:           10,
		UdpHelloBurst:          10,
		UdpRelayRate:           240,
		UdpRelayBurst:          480,
		UdpForgetS:             45,
		UdpMaxHelloSources:     65536,
		RelayBytesPerPlayerDay: 4000000000,
		HandshakeS:             5,
		MaxPlayers:             100000,
		NewPlayersPerAddrBurst: 5,
		NewPlayersPerAddrPerH:  6,
		NewPlayersBurst:        1000,
		NewPlayersPerH:         1000,
		HeartbeatS:             5,
		DebugDelayMs:           0,
		ZackCashBasePct:        100,
		CashEvents:             nil,
		Promos:                 nil,
		AdminSocket:            "",
		MilestoneThresholdsSec: nil,
		MatchMinS:              5,
		MatchPairWinsPerH:      150, // Survival: 100 wins in a row against one opponent at 30 s each is 120 an hour
	}
}

// LoadSettings reads a settings file. An unknown key, a value of the wrong
// type, trailing data or a value out of range stops it with a message naming
// the file and the key; nothing falls back to a default.
func LoadSettings(path string) (Settings, error) {
	b, err := os.ReadFile(path)
	if err != nil {
		return Settings{}, fmt.Errorf("settings %s: %v", path, err)
	}
	st := Defaults()
	dec := json.NewDecoder(bytes.NewReader(b))
	dec.DisallowUnknownFields()
	if err := dec.Decode(&st); err != nil {
		return Settings{}, fmt.Errorf("settings %s: %v", path, err)
	}
	if dec.More() {
		return Settings{}, fmt.Errorf("settings %s: more than one JSON value", path)
	}
	base := filepath.Dir(path)
	if !filepath.IsAbs(st.DataDir) {
		st.DataDir = filepath.Join(base, st.DataDir)
	}
	if !filepath.IsAbs(st.KeyFile) {
		st.KeyFile = filepath.Join(base, st.KeyFile)
	}
	if st.ShopPriceFile != "" && !filepath.IsAbs(st.ShopPriceFile) {
		st.ShopPriceFile = filepath.Join(base, st.ShopPriceFile)
	}
	if err := st.Check(); err != nil {
		return Settings{}, fmt.Errorf("settings %s: %v", path, err)
	}
	return st, nil
}

// Check reports the first setting out of range, by its key.
func (st Settings) Check() error {
	var ports [2]uint64
	for i, a := range []struct{ key, v string }{{"listen_tcp", st.ListenTcp}, {"listen_udp", st.ListenUdp}} {
		_, p, err := net.SplitHostPort(a.v)
		if err != nil {
			return fmt.Errorf("%s %q: %v", a.key, a.v, err)
		}
		if ports[i], err = strconv.ParseUint(p, 10, 16); err != nil {
			return fmt.Errorf("%s %q: port: %v", a.key, a.v, err)
		}
	}
	// The game takes the server's UDP port from the TCP port in DOA4_RPO_SERVER
	// (ruling R89; review L3), so a different listen_udp port would get no
	// HELLO0 at all. (Port 0 on both, a test's choice, binds two free ports;
	// the probe and the tests read WELCOME's udp_port.)
	if ports[0] != ports[1] {
		return fmt.Errorf("listen_udp port %d differs from listen_tcp port %d: the game sends UDP to the TCP port", ports[1], ports[0])
	}
	if st.DataDir == "" {
		return errors.New("data_dir is empty")
	}
	if st.KeyFile == "" {
		return errors.New("key_file is empty")
	}
	for i, b := range st.Builds {
		if b.Id == "" || len(b.Id) > wire.MaxBuildId {
			return fmt.Errorf("builds[%d].id: %d bytes, must be 1 to %d", i, len(b.Id), wire.MaxBuildId)
		}
		for j := 0; j < len(b.RefuseText); j++ {
			if c := b.RefuseText[j]; c < 0x20 || c > 0x7E {
				return fmt.Errorf("builds[%d].refuse_text: byte %d outside 0x20-0x7E", i, j)
			}
		}
		if len(b.RefuseText) > wire.MaxRefuseText {
			return fmt.Errorf("builds[%d].refuse_text: %d bytes, at most %d", i, len(b.RefuseText), wire.MaxRefuseText)
		}
	}
	if st.RoomCap < 1 || st.RoomCap > rooms.MaxCap {
		return fmt.Errorf("room_cap is %d, must be 1 to %d", st.RoomCap, rooms.MaxCap)
	}
	if st.HeartbeatS < 1 || st.HeartbeatS > 255 {
		return fmt.Errorf("heartbeat_s is %d, must be 1 to 255", st.HeartbeatS)
	}
	pos := []struct {
		key string
		v   float64
	}{
		{"max_rooms", float64(st.MaxRooms)}, {"max_rooms_per_addr", float64(st.MaxRoomsPerAddr)},
		{"room_expiry_s", float64(st.RoomExpiryS)}, {"tcp_conns_per_addr", float64(st.TcpConnsPerAddr)},
		{"tcp_conns", float64(st.TcpConns)}, {"tcp_req_rate", st.TcpReqRate}, {"tcp_req_burst", st.TcpReqBurst},
		{"tcp_idle_s", float64(st.TcpIdleS)}, {"tcp_ping_s", float64(st.TcpPingS)},
		{"udp_hello_rate", st.UdpHelloRate}, {"udp_hello_burst", st.UdpHelloBurst},
		{"udp_relay_rate", st.UdpRelayRate}, {"udp_relay_burst", st.UdpRelayBurst},
		{"udp_forget_s", float64(st.UdpForgetS)}, {"udp_max_hello_sources", float64(st.UdpMaxHelloSources)},
		{"handshake_s", float64(st.HandshakeS)}, {"max_players", float64(st.MaxPlayers)},
		{"handshakes_per_addr", float64(st.HandshakesPerAddr)}, {"handshakes", float64(st.Handshakes)},
		{"refuse_slots", float64(st.RefuseSlots)}, {"relay_bytes_per_player_day", float64(st.RelayBytesPerPlayerDay)},
	}
	for _, p := range pos {
		if !(p.v > 0) {
			return fmt.Errorf("%s is %v, must be above 0", p.key, p.v)
		}
	}
	// The new-player throttle's buckets need at least one token, and a finite
	// rate (ruling SL-T8b): reqside would refuse 0 < v < 1 with a message
	// naming no key, and accept +Inf.
	for _, p := range []struct {
		key string
		v   float64
	}{
		{"new_players_per_addr_burst", st.NewPlayersPerAddrBurst}, {"new_players_per_addr_per_h", st.NewPlayersPerAddrPerH},
		{"new_players_burst", st.NewPlayersBurst}, {"new_players_per_h", st.NewPlayersPerH},
	} {
		if !(p.v >= 1) || math.IsInf(p.v, 1) {
			return fmt.Errorf("%s is %v, must be at least 1 and finite", p.key, p.v)
		}
	}
	if st.MaxPlayers > store.Numbers {
		return fmt.Errorf("max_players is %d, must be at most %d (the numbers the server can issue)", st.MaxPlayers, store.Numbers)
	}
	// The game sends ROOM_HEARTBEAT every 5 s whatever WELCOME's heartbeat_s
	// says (kHeartbeatMs in src/retail/rpo_live.h; review L3), so an expiry
	// under two of its heartbeats would end live rooms after one late or lost
	// heartbeat.
	if st.RoomExpiryS < MinRoomExpiryS {
		return fmt.Errorf("room_expiry_s is %d, must be at least %d (2 x the game's fixed 5 s heartbeat)", st.RoomExpiryS, MinRoomExpiryS)
	}
	// The limits on rated wins: 0 is off. Over a minute, or under one win a
	// minute, real matches would stay unrated.
	if st.MatchMinS < 0 || st.MatchMinS > 60 {
		return fmt.Errorf("match_min_s is %d, must be 0 (off) to 60", st.MatchMinS)
	}
	if st.MatchPairWinsPerH != 0 && st.MatchPairWinsPerH < 60 {
		return fmt.Errorf("match_pair_wins_per_h is %d, must be 0 (off) or at least 60", st.MatchPairWinsPerH)
	}
	if st.BackupKeep < 0 {
		return fmt.Errorf("backup_keep is %d, must be 0 (keep all) or more", st.BackupKeep)
	}
	if st.DebugDelayMs < 0 {
		return fmt.Errorf("debug_delay_ms is %d, must be 0 or more", st.DebugDelayMs)
	}
	if err := reqside.CheckDebugDelay(time.Duration(st.DebugDelayMs)*time.Millisecond, st.DataDir); err != nil {
		return err
	}
	if _, err := promos.New(st.ZackCashBasePct, st.CashEvents, st.Promos); err != nil {
		return err
	}
	for i, n := range st.BoardExcludedPlayers {
		if n == 0 || n > store.MaxNumber {
			return fmt.Errorf("board_excluded_players[%d] is %d, must be 1 to %d", i, n, store.MaxNumber)
		}
	}
	for i, name := range st.BoardExcludedNames {
		if strings.TrimSpace(name) == "" {
			return fmt.Errorf("board_excluded_names[%d] is empty", i)
		}
	}
	for i, n := range st.MigrationBlockedPlayers {
		if n == 0 || n > store.MaxNumber {
			return fmt.Errorf("migration_blocked_players[%d] is %d, must be 1 to %d", i, n, store.MaxNumber)
		}
	}
	for i, n := range st.CashBonusExcludedPlayers {
		if n == 0 || n > store.MaxNumber {
			return fmt.Errorf("cash_bonus_excluded_players[%d] is %d, must be 1 to %d", i, n, store.MaxNumber)
		}
	}
	return nil
}

// readShopPrices reads the price file and says in a few words what is in use.
// No file is no list; a file that does not parse is an error.
func readShopPrices(path string) (economy.Prices, string, error) {
	const own = ", the game's own prices are taken"
	if path == "" {
		return nil, "no shop_price_file set" + own, nil
	}
	b, err := os.ReadFile(path)
	if errors.Is(err, os.ErrNotExist) {
		return nil, filepath.Base(path) + " does not exist" + own, nil
	}
	if err != nil {
		return nil, "", fmt.Errorf("shop_price_file: %v", err)
	}
	p, err := economy.ParsePrices(b)
	if err != nil {
		return nil, "", fmt.Errorf("shop_price_file %s: %v", path, err)
	}
	return p, fmt.Sprintf("%d items from %s", len(p), filepath.Base(path)), nil
}

// ReadKey reads the server's private key: a file of exactly the 32-byte seed.
func ReadKey(path string) (ed25519.PrivateKey, error) {
	b, err := os.ReadFile(path)
	if err != nil {
		return nil, fmt.Errorf("key_file: %v", err)
	}
	if len(b) != ed25519.SeedSize {
		return nil, fmt.Errorf("key_file %s: %d bytes, want the %d-byte seed", path, len(b), ed25519.SeedSize)
	}
	return ed25519.NewKeyFromSeed(b), nil
}

// Keygen writes <dir>/server.key (a new 32-byte seed, mode 0600; an existing
// file is never replaced) and returns the public key as 64 hex characters.
func Keygen(dir string) (string, error) {
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return "", err
	}
	seed := make([]byte, ed25519.SeedSize)
	if _, err := rand.Read(seed); err != nil {
		return "", err
	}
	path := filepath.Join(dir, "server.key")
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o600)
	if err != nil {
		return "", err
	}
	if _, err := f.Write(seed); err != nil {
		f.Close()
		return "", err
	}
	if err := f.Close(); err != nil {
		return "", err
	}
	pub := ed25519.NewKeyFromSeed(seed).Public().(ed25519.PublicKey)
	return hex.EncodeToString(pub), nil
}

// ---- running -------------------------------------------------------------------

// Running is a started server.
type Running struct {
	TcpAddr, UdpAddr string // the bound addresses
	srv              *reqside.Server
	side             *udpside.Side
	adm              *admin.Server
	tl               net.Listener
	uc               net.PacketConn
	st               *store.Store
	lg               *logx.Log
	sweep            func() // the tick's new-player throttle sweep (srv.Sweep; a test wraps it)
	backupKeep       int
	wg               sync.WaitGroup

	mu        sync.Mutex
	stopTick  func() bool
	closed    bool
	closeOnce sync.Once
}

func realAfterFunc(d time.Duration, f func()) func() bool { return time.AfterFunc(d, f).Stop }

// shownAddr is the configured host with the bound port: ":7400" stays
// ":7400", "127.0.0.1:0" becomes "127.0.0.1:<port>".
func shownAddr(configured string, bound net.Addr) string {
	host, _, _ := net.SplitHostPort(configured)
	_, port, err := net.SplitHostPort(bound.String())
	if err != nil {
		return bound.String()
	}
	return net.JoinHostPort(host, port)
}

// Start opens the store, binds TCP and UDP (IPv4: the game's addresses are
// IPv4, WIRE.md W1 MEMBER), writes the first log line
// "listening tcp <addr> udp <addr>" to logw and serves until Close.
func Start(st Settings, logw io.Writer) (*Running, error) {
	if err := st.Check(); err != nil {
		return nil, err
	}
	promoEng, err := promos.New(st.ZackCashBasePct, st.CashEvents, st.Promos)
	if err != nil {
		return nil, err
	}
	key, err := ReadKey(st.KeyFile)
	if err != nil {
		return nil, err
	}
	prices, pricesLine, err := readShopPrices(st.ShopPriceFile)
	if err != nil {
		return nil, err
	}
	open := store.Open
	if st.AllowMissingPlayers {
		open = store.OpenAllowMissing
	}
	sto, err := open(st.DataDir, time.Now)
	if err != nil {
		return nil, err
	}
	// Before anything below writes. A failed backup is no reason to keep the
	// players out: it is logged, and tried again every minute.
	backupErr := sto.BackupDaily(st.BackupKeep)
	sto.SetShopPrices(prices)
	sto.SetMaxPlayers(st.MaxPlayers)
	sto.SetBoardExclusions(st.BoardExcludedPlayers, st.BoardExcludedNames)
	sto.SetCashBonusExclusions(st.CashBonusExcludedPlayers)
	if len(st.MigrationBlockedPlayers) > 0 {
		if err := sto.ApplyMigrationBlocks(st.MigrationBlockedPlayers, promoEng.ActiveClaimKeys(time.Now())); err != nil {
			sto.Close()
			return nil, err
		}
	}
	fail := func(err error, cs ...io.Closer) (*Running, error) {
		for _, c := range cs {
			c.Close()
		}
		sto.Close()
		return nil, err
	}
	tl, err := net.Listen("tcp4", st.ListenTcp)
	if err != nil {
		return fail(err)
	}
	uc, err := net.ListenPacket("udp4", st.ListenUdp)
	if err != nil {
		return fail(err, tl)
	}
	// Best-effort 4 MiB socket buffers to absorb bursty game traffic without
	// kernel drops; ignore errors on hosts with lower OS limits.
	if u, ok := uc.(*net.UDPConn); ok {
		const udpSocketBuf = 4 << 20
		_ = u.SetReadBuffer(udpSocketBuf)
		_ = u.SetWriteBuffer(udpSocketBuf)
	}
	lg := logx.New(logw)
	builds := make([]reqside.Build, len(st.Builds))
	for i, b := range st.Builds {
		builds[i] = reqside.Build{Id: b.Id, RefuseText: b.RefuseText}
	}
	sec := func(n int) time.Duration { return time.Duration(n) * time.Second }
	srv, err := reqside.NewServer(reqside.ServeConfig{
		Handshake: reqside.Config{
			ServerKey:  key,
			Builds:     builds,
			UdpPort:    uint16(uc.LocalAddr().(*net.UDPAddr).Port),
			HeartbeatS: uint8(st.HeartbeatS),
			Now:        time.Now,
			AfterFunc:  realAfterFunc,
			Limit:      sec(st.HandshakeS),
		},
		Store:                  sto,
		Rooms:                  rooms.Config{Cap: st.RoomCap, MaxRooms: st.MaxRooms, MaxPerAddr: st.MaxRoomsPerAddr, Expiry: sec(st.RoomExpiryS)},
		Promos:                 promoEng,
		MilestoneThresholdsSec: st.MilestoneThresholdsSec,
		Tcp: reqside.TcpLimits{ConnsPerAddr: st.TcpConnsPerAddr, Conns: st.TcpConns, ReqRate: st.TcpReqRate,
			ReqBurst: st.TcpReqBurst, Idle: sec(st.TcpIdleS), PingAfter: sec(st.TcpPingS),
			HandshakesPerAddr: st.HandshakesPerAddr, Handshakes: st.Handshakes, RefuseSlots: st.RefuseSlots},
		Signups: limits.SignupLimits{PerAddrBurst: st.NewPlayersPerAddrBurst, PerAddrPerH: st.NewPlayersPerAddrPerH,
			Burst: st.NewPlayersBurst, PerH: st.NewPlayersPerH},
		MatchLimits: limits.MatchLimits{MinDuration: sec(st.MatchMinS), PairPerHour: st.MatchPairWinsPerH},
		DebugDelay:  time.Duration(st.DebugDelayMs) * time.Millisecond,
		DataDir:     st.DataDir,
		Log:        lg,
	})
	if err != nil {
		return fail(err, tl, uc)
	}
	side := udpside.New(uc, srv.UdpDeps(UdpLimits(st)), time.Now)
	srv.SetEndpoint(side.Endpoint)
	srv.SetPreProbeStore(side)
	var adm *admin.Server
	if st.AdminSocket != "" {
		adm, err = admin.Listen(st.AdminSocket, admin.Deps{
			Store:  sto,
			Promos: promoEng,
			Kick:   srv.KickPlayer,
			Now:    time.Now,
			Log:    lg,
		})
		if err != nil {
			srv.Close()
			return fail(err, tl, uc)
		}
	}
	lg.Gauge("store_sync_errors", func() int64 { n, _ := sto.SyncErrors(); return int64(n) })
	lg.Gauge("players", func() int64 { return int64(sto.Players()) })
	for _, g := range []struct {
		name string
		f    func(udpside.Counts) uint64
	}{
		{"udp_malformed", func(c udpside.Counts) uint64 { return c.Malformed }},
		{"udp_rate", func(c udpside.Counts) uint64 { return c.Rate }},
		{"udp_auth", func(c udpside.Counts) uint64 { return c.Auth }},
		{"udp_not_member", func(c udpside.Counts) uint64 { return c.NotMember }},
		{"udp_no_endpoint", func(c udpside.Counts) uint64 { return c.NoEndpoint }},
		{"udp_wrong_source", func(c udpside.Counts) uint64 { return c.WrongSource }},
		{"udp_read_errors", func(c udpside.Counts) uint64 { return c.ReadErrors }},
		{"udp_write_errors", func(c udpside.Counts) uint64 { return c.WriteErrors }},
		{"udp_relayed", func(c udpside.Counts) uint64 { return c.Relayed }},
		{"udp_relay_allowance", func(c udpside.Counts) uint64 { return c.Allowance }},
		{"relay_bytes_today", func(c udpside.Counts) uint64 { return c.RelayBytesToday }},
	} {
		g := g
		lg.Gauge(g.name, func() int64 { return int64(g.f(side.Counts())) })
	}

	r := &Running{TcpAddr: tl.Addr().String(), UdpAddr: uc.LocalAddr().String(), srv: srv, side: side, adm: adm, tl: tl, uc: uc, st: sto, lg: lg,
		sweep: srv.Sweep, backupKeep: st.BackupKeep}
	// The first line names the server's own bind addresses (ledger R5); it is
	// the only line that ever holds an address.
	out := log.New(logw, "", log.LstdFlags)
	out.Printf("listening tcp %s udp %s", shownAddr(st.ListenTcp, tl.Addr()), shownAddr(st.ListenUdp, uc.LocalAddr()))
	out.Printf("shop prices: %s", pricesLine)
	if backupErr != nil {
		lg.Error("backup", backupErr)
	}
	r.wg.Add(2)
	go func() { defer r.wg.Done(); srv.Serve(tl) }()
	go func() { defer r.wg.Done(); side.Serve() }()
	r.mu.Lock()
	r.stopTick = time.AfterFunc(CounterEvery, r.tick).Stop
	r.mu.Unlock()
	return r, nil
}

// UdpLimits maps the settings to the UDP side's limits.
func UdpLimits(st Settings) udpside.Limits {
	return udpside.Limits{HelloRate: st.UdpHelloRate, HelloBurst: st.UdpHelloBurst, RelayRate: st.UdpRelayRate,
		RelayBurst: st.UdpRelayBurst, ForgetAfter: time.Duration(st.UdpForgetS) * time.Second,
		MaxHelloSources: st.UdpMaxHelloSources, RelayBytesPerPlayerDay: st.RelayBytesPerPlayerDay}
}

// tick sweeps the new-player throttle's refilled address entries, saves
// playtime no other save has written yet, keeps the day's backup, then writes
// the counter line.
func (r *Running) tick() {
	r.sweep()
	if err := r.st.SavePending(); err != nil && !errors.Is(err, store.ErrClosed) {
		r.lg.Error("playtime save", err)
	}
	if err := r.st.BackupDaily(r.backupKeep); err != nil && !errors.Is(err, store.ErrClosed) {
		r.lg.Error("backup", err)
	}
	r.lg.Tick()
	r.mu.Lock()
	defer r.mu.Unlock()
	if !r.closed {
		r.stopTick = time.AfterFunc(CounterEvery, r.tick).Stop
	}
}

// Server returns the request side (tests).
func (r *Running) Server() *reqside.Server { return r.srv }

// UdpLimitsInUse returns the UDP side's limits in use, defaults applied (tests).
func (r *Running) UdpLimitsInUse() udpside.Limits { return r.side.Limits() }

// Close stops serving, closes every connection and the store, and writes a
// last counter line.
func (r *Running) Close() {
	r.closeOnce.Do(func() {
		r.mu.Lock()
		r.closed = true
		stop := r.stopTick
		r.mu.Unlock()
		stop()
		if r.adm != nil {
			_ = r.adm.Close()
		}
		r.tl.Close()
		r.uc.Close()
		r.srv.Close()
		r.wg.Wait()
		if err := r.st.Close(); err != nil {
			r.lg.Error("playtime save", err)
		}
		r.lg.Tick()
	})
}

// ---- the command line ------------------------------------------------------------

func usage(w io.Writer) {
	fmt.Fprintf(w, `usage:
  d4ro-server -config <file>     serve with the settings in <file> (JSON)
  d4ro-server -admin <sock> reset-player -number <n> [-gp <v>] [-cash <v>] [-wipe-shop]
  d4ro-server -admin <sock> inspect-player -number <n>
  d4ro-server -version           print the version
  d4ro-server keygen -out <dir>  write <dir>/server.key and print the public key (64 hex)

settings (every key optional; default shown; data_dir and key_file are relative
to the settings file's folder; builds is [{"id": "...", "refuse_text": ""}],
an empty refuse_text means served):
`)
	d := reflect.ValueOf(Defaults())
	t := d.Type()
	for i := 0; i < t.NumField(); i++ {
		v, _ := json.Marshal(d.Field(i).Interface())
		fmt.Fprintf(w, "  %-27s %s\n", t.Field(i).Tag.Get("json"), v)
	}
	fmt.Fprintf(w, `shop_price_file (relative to the settings file's folder) is a JSON object,
{"<item id>": <Zack Cash>, ...}, read at start. An item id is the item's bit in
the owned area: 32 * <big-endian 32-bit word> + <bit, 0 = lowest>; lobby n is
%d + n. A purchase at another price is refused; an item not listed is sold at
the game's own price, and so is everything when there is no file.
`, 32*(economy.LobbyMaskOffset/4))
	fmt.Fprintf(w, `At start and once a day players.json is kept as backups/players-<UTC time>.json
in data_dir. backup_keep above 0 removes the oldest beyond that many; 0 keeps
all. If players.json is missing while backups exist the server does not start:
copy a backup to players.json and keep its owner (cp -p), or set
allow_missing_players to true once.
`)
	fmt.Fprintf(w, "match_min_s and match_pair_wins_per_h at 0 are off.\n")
	fmt.Fprintf(w, "debug_delay_ms above 0 needs a data_dir with a path element named np_runs.\n")
}

// RunAdmin executes an administrative CLI subcommand against a live Unix admin socket.
func RunAdmin(sockPath string, args []string, stdout, stderr io.Writer) int {
	if len(args) == 0 {
		fmt.Fprintln(stderr, "d4ro-server -admin: subcommand required (reset-player | inspect-player)")
		return 2
	}
	switch args[0] {
	case admin.CmdInspectPlayer:
		sfs := flag.NewFlagSet("d4ro-server -admin inspect-player", flag.ContinueOnError)
		sfs.SetOutput(stderr)
		num := sfs.Uint64("number", 0, "player number")
		if err := sfs.Parse(args[1:]); err != nil {
			return 2
		}
		if *num == 0 || *num > math.MaxUint32 || sfs.NArg() != 0 {
			fmt.Fprintln(stderr, "d4ro-server -admin inspect-player: valid -number <n> is required")
			return 2
		}
		resp, err := admin.Call(sockPath, admin.Request{Cmd: admin.CmdInspectPlayer, Number: uint32(*num)})
		if err != nil {
			fmt.Fprintf(stderr, "d4ro-server -admin: %v\n", err)
			return 1
		}
		if !resp.Ok {
			fmt.Fprintf(stderr, "d4ro-server -admin: %s\n", resp.Error)
			return 1
		}
		b, _ := json.MarshalIndent(resp, "", "  ")
		fmt.Fprintln(stdout, string(b))
		return 0

	case admin.CmdResetPlayer:
		sfs := flag.NewFlagSet("d4ro-server -admin reset-player", flag.ContinueOnError)
		sfs.SetOutput(stderr)
		num := sfs.Uint64("number", 0, "player number")
		gp := sfs.Int64("gp", 0, "new grade points")
		cash := sfs.Uint64("cash", 0, "new Zack Cash balance")
		wipeShop := sfs.Bool("wipe-shop", false, "wipe shop inventory, increment reset epoch, and block active promos")
		if err := sfs.Parse(args[1:]); err != nil {
			return 2
		}
		var hasGP, hasCash bool
		sfs.Visit(func(fl *flag.Flag) {
			switch fl.Name {
			case "gp":
				hasGP = true
			case "cash":
				hasCash = true
			}
		})
		if *num == 0 || *num > math.MaxUint32 || sfs.NArg() != 0 {
			fmt.Fprintln(stderr, "d4ro-server -admin reset-player: valid -number <n> is required")
			return 2
		}
		if !hasGP && !hasCash && !*wipeShop {
			fmt.Fprintln(stderr, "d4ro-server -admin reset-player: specify at least one of -gp, -cash, or -wipe-shop")
			return 2
		}
		if hasGP && *gp < 0 {
			fmt.Fprintln(stderr, "d4ro-server -admin reset-player: -gp must be >= 0")
			return 2
		}
		req := admin.Request{Cmd: admin.CmdResetPlayer, Number: uint32(*num), WipeShop: *wipeShop}
		if hasGP {
			req.SetGP = gp
		}
		if hasCash {
			req.SetCash = cash
		}
		resp, err := admin.Call(sockPath, req)
		if err != nil {
			fmt.Fprintf(stderr, "d4ro-server -admin: %v\n", err)
			return 1
		}
		if !resp.Ok {
			fmt.Fprintf(stderr, "d4ro-server -admin: %s\n", resp.Error)
			return 1
		}
		b, _ := json.MarshalIndent(resp, "", "  ")
		fmt.Fprintln(stdout, string(b))
		return 0

	default:
		fmt.Fprintf(stderr, "d4ro-server -admin: unknown subcommand %q (want reset-player or inspect-player)\n", args[0])
		return 2
	}
}

// Main runs the program and returns its exit code.
func Main(args []string, stdout, stderr io.Writer) int {
	if len(args) > 0 && args[0] == "keygen" {
		fs := flag.NewFlagSet("d4ro-server keygen", flag.ContinueOnError)
		fs.SetOutput(stderr)
		out := fs.String("out", "", "folder for server.key")
		if err := fs.Parse(args[1:]); err != nil {
			return 2
		}
		if *out == "" || fs.NArg() != 0 {
			fmt.Fprintln(stderr, "d4ro-server keygen: -out <dir> is required")
			return 2
		}
		pub, err := Keygen(*out)
		if err != nil {
			fmt.Fprintf(stderr, "d4ro-server keygen: %v\n", err)
			return 1
		}
		fmt.Fprintln(stdout, pub)
		return 0
	}
	fs := flag.NewFlagSet("d4ro-server", flag.ContinueOnError)
	fs.SetOutput(stderr)
	fs.Usage = func() { usage(stderr) }
	cfg := fs.String("config", "", "settings file")
	adminSock := fs.String("admin", "", "admin unix socket path")
	ver := fs.Bool("version", false, "print the version")
	if err := fs.Parse(args); err != nil {
		if errors.Is(err, flag.ErrHelp) {
			return 0
		}
		return 2
	}
	if *adminSock != "" {
		if *cfg != "" || *ver {
			fmt.Fprintln(stderr, "d4ro-server: -admin cannot be combined with -config or -version")
			return 2
		}
		return RunAdmin(*adminSock, fs.Args(), stdout, stderr)
	}
	if *ver {
		fmt.Fprintf(stdout, "d4ro-server %s proto %d\n", Version, wire.Proto)
		return 0
	}
	if *cfg == "" || fs.NArg() != 0 {
		usage(stderr)
		return 2
	}
	st, err := LoadSettings(*cfg)
	if err != nil {
		fmt.Fprintf(stderr, "d4ro-server: %v\n", err)
		return 1
	}
	r, err := Start(st, stderr)
	if err != nil {
		fmt.Fprintf(stderr, "d4ro-server: %v\n", err)
		return 1
	}
	sig := make(chan os.Signal, 1)
	signal.Notify(sig, os.Interrupt, syscall.SIGTERM)
	<-sig
	r.Close()
	return 0
}

package app

import (
	"bytes"
	"crypto/ed25519"
	"encoding/hex"
	"encoding/json"
	"math"
	"net"
	"os"
	"path/filepath"
	"reflect"
	"strconv"
	"strings"
	"testing"
	"time"
	"unicode"

	"d4ro/internal/admin"
	"d4ro/internal/limits"
	"d4ro/internal/promos"
	"d4ro/internal/reqside"
	"d4ro/internal/store"
	"d4ro/internal/udpside"
	"d4ro/internal/wire"
)

// snake is the snake_case of a Go field name (TcpReqRate -> tcp_req_rate).
func snake(s string) string {
	var b strings.Builder
	for i, r := range s {
		if unicode.IsUpper(r) {
			if i > 0 {
				b.WriteByte('_')
			}
			r = unicode.ToLower(r)
		}
		b.WriteRune(r)
	}
	return b.String()
}

// Every key is the snake_case of its Go field (ledger R49).
func TestSettingKeysAreSnakeCaseOfFields(t *testing.T) {
	ty := reflect.TypeOf(Settings{})
	for i := 0; i < ty.NumField(); i++ {
		f := ty.Field(i)
		if got, want := f.Tag.Get("json"), snake(f.Name); got != want {
			t.Errorf("field %s has key %q, want %q", f.Name, got, want)
		}
	}
	if snake("UdpMaxHelloSources") != "udp_max_hello_sources" {
		t.Fatalf("snake helper is wrong")
	}
}

// Each W4 default, written here from WIRE.md W4 (and W2's 45 s forget), and
// the values the components end up with when the program starts on defaults.
func TestDefaultsAreW4(t *testing.T) {
	d := Defaults()
	want := Settings{
		ListenTcp: "127.0.0.1:7400", ListenUdp: "127.0.0.1:7400", DataDir: "data", KeyFile: "server.key",
		RoomCap: 2, MaxRooms: 64, MaxRoomsPerAddr: 4, RoomExpiryS: 15,
		TcpConnsPerAddr: 32, TcpConns: 256, TcpReqRate: 50, TcpReqBurst: 100, TcpIdleS: 60, TcpPingS: 20,
		HandshakesPerAddr: 4, Handshakes: 64, RefuseSlots: 16,
		UdpHelloRate: 10, UdpHelloBurst: 10, UdpRelayRate: 240, UdpRelayBurst: 480, UdpForgetS: 45, UdpMaxHelloSources: 65536,
		HandshakeS: 5, MaxPlayers: 100000, RelayBytesPerPlayerDay: 4000000000,
		NewPlayersPerAddrBurst: 5, NewPlayersPerAddrPerH: 6, NewPlayersBurst: 1000, NewPlayersPerH: 1000,
		HeartbeatS: 5, DebugDelayMs: 0, ZackCashBasePct: 100,
		AdminSocket: "", MilestoneThresholdsSec: nil,
		MatchMinS: 5, MatchPairWinsPerH: 150,
	}
	if !reflect.DeepEqual(d, want) {
		t.Fatalf("Defaults() = %+v\nwant       %+v", d, want)
	}
	if got := UdpLimits(d); got != (udpside.Limits{HelloRate: 10, HelloBurst: 10, RelayRate: 240, RelayBurst: 480,
		ForgetAfter: 45 * time.Second, MaxHelloSources: 65536, RelayBytesPerPlayerDay: 4000000000}) {
		t.Errorf("UdpLimits(defaults) = %+v", got)
	}

	// Started on defaults (bound to port 0): the components hold the W4 values.
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	st := d
	st.ListenTcp, st.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	st.DataDir, st.KeyFile = filepath.Join(dir, "data"), filepath.Join(dir, "server.key")
	var log bytes.Buffer
	r, err := Start(st, &log)
	if err != nil {
		t.Fatal(err)
	}
	defer r.Close()
	if got := r.Server().Limits(); got != (reqside.TcpLimits{ConnsPerAddr: 32, Conns: 256, ReqRate: 50, ReqBurst: 100,
		Idle: 60 * time.Second, PingAfter: 20 * time.Second, WriteStall: reqside.DefaultWriteStall,
		JoinerGrace: 5 * time.Second, ExpireEvery: time.Second,
		HandshakesPerAddr: 4, Handshakes: 64, RefuseSlots: 16, RefuseWait: 2 * time.Second}) {
		t.Errorf("TCP limits in use %+v", got)
	}
	rc := r.Server().Rooms().Settings()
	if rc.Cap != 2 || rc.MaxRooms != 64 || rc.MaxPerAddr != 4 || rc.Expiry != 15*time.Second {
		t.Errorf("room settings in use %+v", rc)
	}
	if got := r.Server().Signups(); got != (limits.SignupLimits{PerAddrBurst: 5, PerAddrPerH: 6, Burst: 1000, PerH: 1000}) {
		t.Errorf("new-player limits in use %+v", got)
	}
	if got := r.Server().Matches().Limits(); got != (limits.MatchLimits{MinDuration: 5 * time.Second, PairPerHour: 150}) {
		t.Errorf("match limits in use %+v", got)
	}
	if got := r.UdpLimitsInUse(); got != (udpside.Limits{HelloRate: 10, HelloBurst: 10, RelayRate: 240, RelayBurst: 480,
		ForgetAfter: 45 * time.Second, MaxHelloSources: 65536, RelayBytesPerPlayerDay: 4000000000}) {
		t.Errorf("UDP limits in use %+v", got)
	}
}

// Every setting reaches its component: each is set to a value no default has,
// so a value left out of the wiring (and defaulted downstream) shows.
func TestSettingsReachComponents(t *testing.T) {
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	sockDir, err := os.MkdirTemp("", "d4")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(sockDir) })
	st := Settings{
		ListenTcp: "127.0.0.1:0", ListenUdp: "127.0.0.1:0", DataDir: filepath.Join(dir, "data"), KeyFile: filepath.Join(dir, "server.key"),
		Builds:  []Build{{Id: "m1-a"}, {Id: "m1-old", RefuseText: "Update."}},
		RoomCap: 3, MaxRooms: 65, MaxRoomsPerAddr: 3, RoomExpiryS: 16,
		TcpConnsPerAddr: 5, TcpConns: 257, TcpReqRate: 51, TcpReqBurst: 101, TcpIdleS: 61, TcpPingS: 21,
		HandshakesPerAddr: 9, Handshakes: 67, RefuseSlots: 17,
		UdpHelloRate: 11, UdpHelloBurst: 12, UdpRelayRate: 241, UdpRelayBurst: 481, UdpForgetS: 46, UdpMaxHelloSources: 65537,
		HandshakeS: 6, MaxPlayers: 100001, RelayBytesPerPlayerDay: 4000000001,
		NewPlayersPerAddrBurst: 13, NewPlayersPerAddrPerH: 14, NewPlayersBurst: 1003, NewPlayersPerH: 1004,
		HeartbeatS:      7,
		ZackCashBasePct: 150,
		CashEvents: []promos.CashEvent{
			{Id: "ev1", StartsAt: "2026-12-01T00:00:00Z", EndsAt: "2026-12-02T00:00:00Z", ZackCashPct: 200},
		},
		Promos: []promos.Promo{
			{Id: "p1", StartsAt: "2026-12-01T00:00:00Z", EndsAt: "2026-12-02T00:00:00Z", ZackCash: 1000, PopupText: "hi"},
		},
		BoardExcludedPlayers:     []uint32{42},
		BoardExcludedNames:       []string{"Tears"},
		MigrationBlockedPlayers:  []uint32{42},
		CashBonusExcludedPlayers: []uint32{42},
		AdminSocket:              filepath.Join(sockDir, "a.sock"),
		MilestoneThresholdsSec:   []uint64{3600, 7200},
		MatchMinS:                9, MatchPairWinsPerH: 91,
	}
	if got := UdpLimits(st); got != (udpside.Limits{HelloRate: 11, HelloBurst: 12, RelayRate: 241, RelayBurst: 481,
		ForgetAfter: 46 * time.Second, MaxHelloSources: 65537, RelayBytesPerPlayerDay: 4000000001}) {
		t.Errorf("UdpLimits = %+v", got)
	}
	var log bytes.Buffer
	r, err := Start(st, &log)
	if err != nil {
		t.Fatal(err)
	}
	defer r.Close()
	if got := r.Server().Limits(); got != (reqside.TcpLimits{ConnsPerAddr: 5, Conns: 257, ReqRate: 51, ReqBurst: 101,
		Idle: 61 * time.Second, PingAfter: 21 * time.Second, WriteStall: reqside.DefaultWriteStall,
		JoinerGrace: 5 * time.Second, ExpireEvery: time.Second,
		HandshakesPerAddr: 9, Handshakes: 67, RefuseSlots: 17, RefuseWait: reqside.DefaultRefuseWait}) {
		t.Errorf("TCP limits in use %+v", got)
	}
	if rc := r.Server().Rooms().Settings(); rc.Cap != 3 || rc.MaxRooms != 65 || rc.MaxPerAddr != 3 || rc.Expiry != 16*time.Second {
		t.Errorf("room settings in use %+v", rc)
	}
	if got := r.Server().Signups(); got != (limits.SignupLimits{PerAddrBurst: 13, PerAddrPerH: 14, Burst: 1003, PerH: 1004}) {
		t.Errorf("new-player limits in use %+v", got)
	}
	if got := r.Server().Matches().Limits(); got != (limits.MatchLimits{MinDuration: 9 * time.Second, PairPerHour: 91}) {
		t.Errorf("match limits in use %+v", got)
	}
	if got := r.UdpLimitsInUse(); got != (udpside.Limits{HelloRate: 11, HelloBurst: 12, RelayRate: 241, RelayBurst: 481,
		ForgetAfter: 46 * time.Second, MaxHelloSources: 65537, RelayBytesPerPlayerDay: 4000000001}) {
		t.Errorf("UDP limits in use %+v", got)
	}
	hc := r.Server().SignInConfig()
	_, port, _ := net.SplitHostPort(r.UdpAddr)
	if hc.Limit != 6*time.Second || hc.HeartbeatS != 7 || strconv.Itoa(int(hc.UdpPort)) != port ||
		!reflect.DeepEqual(hc.Builds, []reqside.Build{{Id: "m1-a"}, {Id: "m1-old", RefuseText: "Update."}}) {
		t.Errorf("sign-in config in use: limit %v heartbeat %d udp_port %d (bound %s) builds %+v", hc.Limit, hc.HeartbeatS, hc.UdpPort, port, hc.Builds)
	}
	if n := r.st.MaxPlayers(); n != 100001 {
		t.Errorf("store player limit %d", n)
	}
	if pe := r.Server().Promos(); pe == nil || pe.EffectiveCashPct(time.Date(2026, 12, 1, 12, 0, 0, 0, time.UTC)) != 200 ||
		pe.EffectiveCashPct(time.Date(2026, 12, 3, 0, 0, 0, 0, time.UTC)) != 150 {
		t.Errorf("promos engine in use = %v, want base=150 and ev1=200", pe)
	}
	// Board exclusions reached the store (Tears has a rating on view 16, yet is omitted from Board).
	tp, err := r.st.SignIn([32]byte{1}, "Tears")
	if err != nil {
		t.Fatal(err)
	}
	var raw [8]byte
	raw[0] = 100
	if st, err := r.st.ApplyWrite(tp.Number, wire.StatsWrite{
		WriteId: [16]byte{1},
		Xuid:    tp.Xuid,
		Views:   []wire.View{{ViewId: 16, Props: []wire.Prop{{PropId: 3, Type: 2, Op: 0, Raw: raw}}}},
	}); st != 0 || err != nil {
		t.Fatalf("ApplyWrite(Tears): (%d, %v)", st, err)
	}
	if page, err := r.st.Board(16, 3, 0, 1, 0, 10); err != nil || page.Total != 0 {
		t.Errorf("board exclusions did not reach store: page=%+v err=%v", page, err)
	}
	if !r.st.CashBonusExcluded(42) || r.st.CashBonusExcluded(43) {
		t.Errorf("cash bonus exclusions did not reach store: 42=%v 43=%v", r.st.CashBonusExcluded(42), r.st.CashBonusExcluded(43))
	}
	if _, err := os.Stat(st.AdminSocket); err != nil {
		t.Errorf("admin socket not created at %s: %v", st.AdminSocket, err)
	}
	if got := r.Server().MilestoneThresholds(); !reflect.DeepEqual(got, []uint64{3600, 7200}) {
		t.Errorf("milestone thresholds in use = %v, want [3600 7200]", got)
	}
}

func writeSettings(t *testing.T, body string) string {
	t.Helper()
	p := filepath.Join(t.TempDir(), "d4ro.json")
	if err := os.WriteFile(p, []byte(body), 0o600); err != nil {
		t.Fatal(err)
	}
	return p
}

// A file that cannot be used stops the start with a message naming the key
// (or the file); nothing falls back to defaults.
func TestBadSettingsStopTheStart(t *testing.T) {
	for _, c := range []struct{ body, needle string }{
		{`{"listen_tcp": "127.0.0.1:0", "bogus_key": 1}`, `unknown field "bogus_key"`},
		{`{`, "unexpected EOF"},
		{`{"room_cap": "two"}`, "room_cap"},
		{`{"room_cap": 17}`, "room_cap is 17"},
		{`{"tcp_req_rate": 0}`, "tcp_req_rate is 0"},
		{`{"udp_max_hello_sources": -1}`, "udp_max_hello_sources is -1"},
		{`{"debug_delay_ms": 3000}`, "debug_delay_ms is 3000"},
		{`{} {}`, "more than one JSON value"},
		// Review L3: the game sends UDP to the TCP port (R89) and heartbeats every 5 s.
		{`{"listen_tcp": "127.0.0.1:17400", "listen_udp": "127.0.0.1:17401"}`,
			"listen_udp port 17401 differs from listen_tcp port 17400"},
		{`{"listen_tcp": ":17400", "listen_udp": ":0"}`, "listen_udp port 0 differs from listen_tcp port 17400"},
		{`{"listen_tcp": "127.0.0.1:0", "listen_udp": "127.0.0.1:0", "room_expiry_s": 9}`,
			"room_expiry_s is 9, must be at least 10"},
		// The server limits plan's new keys (Task 8, SL-T8i).
		{`{"handshakes": 0}`, "handshakes is 0"},
		{`{"new_players_burst": 0.5}`, "new_players_burst is 0.5"},
	} {
		p := writeSettings(t, c.body)
		_, err := LoadSettings(p)
		if err == nil || !strings.Contains(err.Error(), c.needle) || !strings.Contains(err.Error(), p) {
			t.Errorf("%s: LoadSettings error %v, want one naming %q and the file", c.body, err, c.needle)
		}
		if err == nil {
			continue // Main would serve this file and wait for a signal
		}
		var out, errb bytes.Buffer
		if code := Main([]string{"-config", p}, &out, &errb); code != 1 || !strings.Contains(errb.String(), c.needle) {
			t.Errorf("%s: Main exit %d stderr %q, want 1 and %q", c.body, code, errb.String(), c.needle)
		}
	}
	// The control: a known key with a good value loads.
	p := writeSettings(t, `{"room_cap": 3, "builds": [{"id": "m1-x", "refuse_text": ""}]}`)
	st, err := LoadSettings(p)
	if err != nil || st.RoomCap != 3 || len(st.Builds) != 1 || st.DataDir != filepath.Join(filepath.Dir(p), "data") {
		t.Errorf("good file: %+v %v", st, err)
	}
}

// Review L3's accept side, through LoadSettings only (nothing is bound): an
// expiry of exactly 10 s, the same port on two hosts, the shipped
// deploy/d4ro.json, and the file tools/rpo_server.py writes (its keys and
// values copied from rpo_server.py's settings dict) all load.
func TestL3SettingsThatLoad(t *testing.T) {
	dir := t.TempDir()
	for _, body := range []string{
		`{"room_expiry_s": 10}`,
		`{"listen_tcp": "127.0.0.1:17400", "listen_udp": ":17400"}`,
		`{"listen_tcp": "127.0.0.1:7400", "listen_udp": "127.0.0.1:7400", "data_dir": ` + strconv.Quote(filepath.Join(dir, "data")) +
			`, "key_file": ` + strconv.Quote(filepath.Join(dir, "server.key")) + `, "builds": [{"id": "m1-dev", "refuse_text": ""}], "debug_delay_ms": 0}`,
	} {
		if _, err := LoadSettings(writeSettings(t, body)); err != nil {
			t.Errorf("%s: %v, want it to load", body, err)
		}
	}
	st, err := LoadSettings(filepath.Join("..", "..", "deploy", "d4ro.json"))
	if err != nil || st.ListenTcp != ":7400" || st.ListenUdp != ":7400" || st.RoomExpiryS != 15 {
		t.Errorf("deploy/d4ro.json: %+v %v", st, err)
	}
}

// The first line shows the configured host with the bound port: ":7400" on
// the droplet, "127.0.0.1:<port>" for a port-0 test.
func TestShownAddr(t *testing.T) {
	if got := shownAddr(":7400", &net.TCPAddr{IP: net.IPv4zero, Port: 7400}); got != ":7400" {
		t.Errorf("shownAddr(:7400) = %q", got)
	}
	if got := shownAddr("127.0.0.1:0", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1), Port: 51234}); got != "127.0.0.1:51234" {
		t.Errorf("shownAddr(127.0.0.1:0) = %q", got)
	}
}

func TestVersionLine(t *testing.T) {
	var out, errb bytes.Buffer
	if code := Main([]string{"-version"}, &out, &errb); code != 0 || out.String() != "d4ro-server m1-3 proto 3\n" {
		t.Fatalf("-version: exit %d out %q", code, out.String())
	}
}

// setKey sets the Settings field whose json key is key (an int, int64 or
// float64 field) to v.
func setKey(t *testing.T, st *Settings, key string, v float64) {
	t.Helper()
	rv := reflect.ValueOf(st).Elem()
	for i := 0; i < rv.NumField(); i++ {
		if rv.Type().Field(i).Tag.Get("json") != key {
			continue
		}
		switch f := rv.Field(i); f.Kind() {
		case reflect.Int, reflect.Int64:
			f.SetInt(int64(v))
		case reflect.Float64:
			f.SetFloat(v)
		default:
			t.Fatalf("setKey: %s is a %s", key, f.Kind())
		}
		return
	}
	t.Fatalf("setKey: no key %s", key)
}

// The server limits plan's new keys (SL-T8b, SL-T8c, SL-T8i): each refused
// at 0 naming its key; relay_bytes_per_player_day refused below 0; each
// new_players_* key refused under 1 and at +Inf, accepted at exactly 1;
// max_players accepted at store.Numbers and refused one above.
func TestCheckNewKeys(t *testing.T) {
	base := Defaults()
	base.ListenTcp, base.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	if err := base.Check(); err != nil {
		t.Fatalf("the control: Defaults() with the two ports: %v", err)
	}
	newPlayers := []string{"new_players_per_addr_burst", "new_players_per_addr_per_h", "new_players_burst", "new_players_per_h"}
	type row struct {
		key    string
		v      float64
		needle string // "" = accepted
	}
	var rows []row
	for _, k := range append([]string{"handshakes_per_addr", "handshakes", "refuse_slots", "relay_bytes_per_player_day"}, newPlayers...) {
		rows = append(rows, row{k, 0, k + " is 0"})
	}
	rows = append(rows, row{"relay_bytes_per_player_day", -1, "relay_bytes_per_player_day is -1"})
	for _, k := range newPlayers {
		rows = append(rows, row{k, 0.5, k + " is 0.5"}, row{k, math.Inf(1), k + " is +Inf"}, row{k, 1, ""})
	}
	rows = append(rows, row{"backup_keep", 0, ""}, row{"backup_keep", 1, ""}, row{"backup_keep", -1, "backup_keep is -1"})
	rows = append(rows, row{"match_min_s", 0, ""}, row{"match_min_s", 60, ""},
		row{"match_min_s", -1, "match_min_s is -1"}, row{"match_min_s", 61, "match_min_s is 61"},
		row{"match_pair_wins_per_h", 0, ""}, row{"match_pair_wins_per_h", 60, ""},
		row{"match_pair_wins_per_h", -1, "match_pair_wins_per_h is -1"},
		row{"match_pair_wins_per_h", 59, "match_pair_wins_per_h is 59"})
	rows = append(rows, row{"max_players", store.Numbers, ""},
		row{"max_players", store.Numbers + 1, "max_players is 16646145, must be at most 16646144"})
	for _, c := range rows {
		st := base
		setKey(t, &st, c.key, c.v)
		err := st.Check()
		switch {
		case c.needle == "" && err != nil:
			t.Errorf("%s = %v: %v, want it accepted", c.key, c.v, err)
		case c.needle != "" && (err == nil || !strings.Contains(err.Error(), c.needle)):
			t.Errorf("%s = %v: %v, want an error holding %q", c.key, c.v, err, c.needle)
		}
	}
}

// startTest starts the server on defaults, bound to port 0, in a new folder.
func startTest(t *testing.T, log *bytes.Buffer) *Running {
	t.Helper()
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	st := Defaults()
	st.ListenTcp, st.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	st.DataDir, st.KeyFile = filepath.Join(dir, "data"), filepath.Join(dir, "server.key")
	r, err := Start(st, log)
	if err != nil {
		t.Fatal(err)
	}
	return r
}

// Design 5.1 and 5.7: the counter line holds the gauges players,
// relay_bytes_today and udp_relay_allowance (0 on a fresh start; the e2e test
// carries real values).
func TestCounterLineHasNewGauges(t *testing.T) {
	var log bytes.Buffer
	r := startTest(t, &log)
	defer r.Close()
	r.tick()
	lines := strings.Split(strings.TrimRight(log.String(), "\n"), "\n")
	last := lines[len(lines)-1]
	if !strings.Contains(last, " counts ") {
		t.Fatalf("last log line %q is not the counter line", last)
	}
	for _, c := range []string{"players=0", "relay_bytes_today=0", "udp_relay_allowance=0"} {
		if !strings.Contains(last, " "+c) {
			t.Errorf("counter line %q lacks %q", last, c)
		}
	}
}

// SL-T8f: the tick sweeps the new-player throttle, then writes the counter
// line; Start wires the sweep to the server's Sweep.
func TestTickSweepsBeforeCounterLine(t *testing.T) {
	var log bytes.Buffer
	r := startTest(t, &log)
	defer r.Close()
	if r.sweep == nil || reflect.ValueOf(r.sweep).Pointer() != reflect.ValueOf(r.srv.Sweep).Pointer() {
		t.Fatalf("Start did not set the tick's sweep to the server's Sweep")
	}
	calls, at := 0, -1
	orig := r.sweep
	r.sweep = func() { calls++; at = log.Len(); orig() }
	r.tick()
	if calls != 1 {
		t.Fatalf("the tick swept %d times, want 1", calls)
	}
	s := log.String()
	if strings.Contains(s[:at], "counts ") || !strings.Contains(s[at:], "counts ") {
		t.Errorf("the counter line is not written after the sweep (sweep at byte %d): %q", at, s)
	}
}

// SL-T8h: usage lists every key with its default, the key column 27 wide
// (the longest key, relay_bytes_per_player_day, is 26).
func TestUsageListsEveryKey(t *testing.T) {
	var b bytes.Buffer
	usage(&b)
	lines := map[string]bool{}
	for _, l := range strings.Split(b.String(), "\n") {
		lines[l] = true
	}
	d := reflect.ValueOf(Defaults())
	for i := 0; i < d.NumField(); i++ {
		key := d.Type().Field(i).Tag.Get("json")
		v, err := json.Marshal(d.Field(i).Interface())
		if err != nil {
			t.Fatal(err)
		}
		want := "  " + key + strings.Repeat(" ", 27-len(key)) + " " + string(v)
		if !lines[want] {
			t.Errorf("usage lacks the line %q:\n%s", want, b.String())
		}
	}
	if !lines["  relay_bytes_per_player_day  4000000000"] {
		t.Errorf("usage lacks the relay_bytes_per_player_day line with two spaces after the key")
	}
}

// keygen writes the 32-byte seed (0600) and prints its public key; it never
// replaces an existing key.
func TestKeygen(t *testing.T) {
	dir := t.TempDir()
	var out, errb bytes.Buffer
	if code := Main([]string{"keygen", "-out", dir}, &out, &errb); code != 0 {
		t.Fatalf("keygen exit %d: %s", code, errb.String())
	}
	seed, err := os.ReadFile(filepath.Join(dir, "server.key"))
	if err != nil || len(seed) != 32 {
		t.Fatalf("server.key: %d bytes, %v", len(seed), err)
	}
	pub := hex.EncodeToString(ed25519.NewKeyFromSeed(seed).Public().(ed25519.PublicKey))
	if strings.TrimSpace(out.String()) != pub || len(pub) != 64 {
		t.Fatalf("printed %q, want %s", out.String(), pub)
	}
	k, err := ReadKey(filepath.Join(dir, "server.key"))
	if err != nil || hex.EncodeToString(k.Public().(ed25519.PublicKey)) != pub {
		t.Fatalf("ReadKey: %v", err)
	}
	out.Reset()
	if code := Main([]string{"keygen", "-out", dir}, &out, &errb); code == 0 {
		t.Fatalf("a second keygen into the same folder succeeded")
	}
	if again, _ := os.ReadFile(filepath.Join(dir, "server.key")); !bytes.Equal(again, seed) {
		t.Fatalf("the second keygen changed the key")
	}
}

func TestLoadSettingsPromosAndValidation(t *testing.T) {
	goodJSON := `{
		"zack_cash_base_pct": 150,
		"cash_events": [
			{"id": "x2-weekend", "starts_at": "2026-12-12T00:00:00Z", "ends_at": "2026-12-14T00:00:00Z", "zack_cash_pct": 200}
		],
		"promos": [
			{
				"id": "holiday-2026",
				"starts_at": "2026-12-01T00:00:00Z",
				"ends_at": "2027-01-08T00:00:00Z",
				"zack_cash": 10000,
				"lobby_id": 7,
				"lobby_fallback_pick": true,
				"popup_text": "Happy Holidays!",
				"nikki_grant_text": "Free lobby!",
				"nikki_pick_text": "Pick one!"
			}
		]
	}`
	st, err := LoadSettings(writeSettings(t, goodJSON))
	if err != nil {
		t.Fatalf("LoadSettings(good promo JSON): %v", err)
	}
	if st.ZackCashBasePct != 150 || len(st.CashEvents) != 1 || st.CashEvents[0].Id != "x2-weekend" ||
		len(st.Promos) != 1 || st.Promos[0].Id != "holiday-2026" || st.Promos[0].ZackCash != 10000 ||
		st.Promos[0].LobbyId != 7 || !st.Promos[0].LobbyFallbackPick {
		t.Fatalf("parsed settings = %+v", st)
	}

	for _, tc := range []struct {
		name string
		body string
	}{
		{"base pct below 100", `{"zack_cash_base_pct": 50}`},
		{"base pct above 1000", `{"zack_cash_base_pct": 1001}`},
		{"cash event bad window", `{"cash_events": [{"id": "ev", "starts_at": "2026-12-02T00:00:00Z", "ends_at": "2026-12-01T00:00:00Z", "zack_cash_pct": 200}]}`},
		{"cash event bad pct", `{"cash_events": [{"id": "ev", "starts_at": "2026-12-01T00:00:00Z", "ends_at": "2026-12-02T00:00:00Z", "zack_cash_pct": 50}]}`},
		{"promo invalid lobby_id", `{"promos": [{"id": "p1", "starts_at": "2026-12-01T00:00:00Z", "ends_at": "2026-12-02T00:00:00Z", "lobby_id": 11}]}`},
		{"promo duplicate id", `{"promos": [{"id": "dup", "starts_at": "2026-12-01T00:00:00Z", "ends_at": "2026-12-02T00:00:00Z"}, {"id": "dup", "starts_at": "2026-12-03T00:00:00Z", "ends_at": "2026-12-04T00:00:00Z"}]}`},
		{"board excluded player 0", `{"board_excluded_players": [0]}`},
		{"board excluded player out of range", `{"board_excluded_players": [16777215]}`},
		{"board excluded empty name", `{"board_excluded_names": ["   "]}`},
		{"migration blocked player 0", `{"migration_blocked_players": [0]}`},
		{"migration blocked player out of range", `{"migration_blocked_players": [16777215]}`},
		{"cash bonus excluded player 0", `{"cash_bonus_excluded_players": [0]}`},
		{"cash bonus excluded player out of range", `{"cash_bonus_excluded_players": [16777215]}`},
	} {
		if _, err := LoadSettings(writeSettings(t, tc.body)); err == nil {
			t.Errorf("%s: LoadSettings succeeded, want error", tc.name)
		}
	}

	// Shipped server/deploy/d4ro.json loads, passes Check(), and carries the Holiday 2026 config.
	deploy, err := LoadSettings(filepath.Join("..", "..", "deploy", "d4ro.json"))
	if err != nil {
		t.Fatalf("LoadSettings(deploy/d4ro.json): %v", err)
	}
	if deploy.ZackCashBasePct != 200 {
		t.Errorf("deploy/d4ro.json zack_cash_base_pct = %d, want 200", deploy.ZackCashBasePct)
	}
	if deploy.AdminSocket != "/run/d4ro/admin.sock" {
		t.Errorf("deploy/d4ro.json admin_socket = %q, want %q", deploy.AdminSocket, "/run/d4ro/admin.sock")
	}
	if len(deploy.MilestoneThresholdsSec) != 0 {
		t.Errorf("deploy/d4ro.json milestone_thresholds_sec = %v, want empty [] in repo", deploy.MilestoneThresholdsSec)
	}
	if len(deploy.Promos) != 2 {
		t.Fatalf("deploy/d4ro.json len(promos) = %d, want 2", len(deploy.Promos))
	}
	p := deploy.Promos[0]
	if p.Id != "holiday-2026" || p.StartsAt != "2026-12-01T00:00:00Z" || p.EndsAt != "2027-01-08T00:00:00Z" ||
		p.ZackCash != 10000 || p.LobbyId != 8 || !p.LobbyFallbackPick ||
		p.PopupText == "" || p.NikkiGrantText == "" || p.NikkiPickText == "" {
		t.Errorf("deploy/d4ro.json holiday-2026 = %+v", p)
	}
	p2 := deploy.Promos[1]
	if p2.Id != "holiday-gift-2026" || p2.StartsAt != "2026-12-25T12:00:00Z" || p2.EndsAt != "2026-12-27T12:00:00Z" ||
		p2.ZackCash != 30000 || p2.LobbyId != 0 || !p2.AvatarPresent ||
		p2.PopupText == "" || p2.NikkiPresentText == "" {
		t.Errorf("deploy/d4ro.json holiday-gift-2026 = %+v", p2)
	}
	if !reflect.DeepEqual(deploy.BoardExcludedPlayers, []uint32{140, 431}) {
		t.Errorf("deploy/d4ro.json board_excluded_players = %v, want [140 431]", deploy.BoardExcludedPlayers)
	}
	if !reflect.DeepEqual(deploy.BoardExcludedNames, []string{"Tears", "MoistHoleFaggot"}) {
		t.Errorf("deploy/d4ro.json board_excluded_names = %v, want [Tears MoistHoleFaggot]", deploy.BoardExcludedNames)
	}
	if !reflect.DeepEqual(deploy.MigrationBlockedPlayers, []uint32{431}) {
		t.Errorf("deploy/d4ro.json migration_blocked_players = %v, want [431]", deploy.MigrationBlockedPlayers)
	}
	if !reflect.DeepEqual(deploy.CashBonusExcludedPlayers, []uint32{431}) {
		t.Errorf("deploy/d4ro.json cash_bonus_excluded_players = %v, want [431]", deploy.CashBonusExcludedPlayers)
	}
}

func TestStartAppliesMigrationBlocks(t *testing.T) {
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	dataDir := filepath.Join(dir, "data")
	if err := os.MkdirAll(dataDir, 0o700); err != nil {
		t.Fatal(err)
	}
	var pub [32]byte
	copy(pub[:], ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x42}, 32)).Public().(ed25519.PublicKey))
	seed := `{
  "last_number": 431,
  "keys": {
    "` + hex.EncodeToString(pub[:]) + `": 431
  },
  "players": {
    "431": {
      "number": 431,
      "xuid": 2533274790396335,
      "name": "Tears",
      "stats": {
        "15": {"8216": {"type": 2, "raw": "92b6020000000000"}}
      }
    }
  }
}`
	if err := os.WriteFile(filepath.Join(dataDir, "players.json"), []byte(seed), 0o600); err != nil {
		t.Fatal(err)
	}

	now := time.Now().UTC()
	st := Defaults()
	st.ListenTcp, st.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	st.DataDir, st.KeyFile = dataDir, filepath.Join(dir, "server.key")
	st.MigrationBlockedPlayers = []uint32{431}
	st.Promos = []promos.Promo{{
		Id:        "active-gift",
		StartsAt:  now.Add(-time.Hour).Format(time.RFC3339),
		EndsAt:    now.Add(time.Hour).Format(time.RFC3339),
		ZackCash:  10000,
		PopupText: "Gift",
	}}

	var log bytes.Buffer
	r, err := Start(st, &log)
	if err != nil {
		t.Fatal(err)
	}
	defer r.Close()

	insp, err := r.st.InspectPlayer(431)
	if err != nil {
		t.Fatalf("InspectPlayer(431): %v", err)
	}
	if !insp.HasEconomy || !insp.Migrated || insp.ResetEpoch != 1 || !insp.ForceClearNewBadges ||
		insp.ZackCash != 0 || insp.OwnedLobbiesMask != 0 || insp.Gp0e != store.DefaultGP || insp.Gp0f != store.DefaultGP {
		t.Fatalf("InspectPlayer(431) = %+v, want wiped zero-cash migrated economy with DefaultGP", insp)
	}
	if !reflect.DeepEqual(insp.ClaimedPromos, []string{"active-gift:popup"}) {
		t.Fatalf("ClaimedPromos(431) = %v, want [active-gift:popup]", insp.ClaimedPromos)
	}
}

func TestAdminCLISubcommands(t *testing.T) {
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	sockDir, err := os.MkdirTemp("", "d4")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(sockDir) })
	sockPath := filepath.Join(sockDir, "a.sock")
	st := Defaults()
	st.ListenTcp, st.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	st.DataDir, st.KeyFile = filepath.Join(dir, "data"), filepath.Join(dir, "server.key")
	st.AdminSocket = sockPath

	var srvLog bytes.Buffer
	r, err := Start(st, &srvLog)
	if err != nil {
		t.Fatal(err)
	}
	defer r.Close()

	var pub [32]byte
	copy(pub[:], ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x41}, 32)).Public().(ed25519.PublicKey))
	pl, err := r.st.SignIn(pub, "TEARS")
	if err != nil {
		t.Fatal(err)
	}

	var out, errb bytes.Buffer
	if code := Main([]string{"-admin", sockPath, "inspect-player", "-number", strconv.FormatUint(uint64(pl.Number), 10)}, &out, &errb); code != 0 {
		t.Fatalf("inspect-player exit %d stderr=%q", code, errb.String())
	}
	var insp admin.Response
	if err := json.Unmarshal(out.Bytes(), &insp); err != nil || !insp.Ok || insp.Player == nil || insp.Player.Number != pl.Number {
		t.Fatalf("inspect-player output = %q (%v)", out.String(), err)
	}

	out.Reset()
	errb.Reset()
	if code := Main([]string{"-admin", sockPath, "reset-player", "-number", strconv.FormatUint(uint64(pl.Number), 10), "-gp", "10000", "-cash", "0", "-wipe-shop"}, &out, &errb); code != 0 {
		t.Fatalf("reset-player exit %d stderr=%q", code, errb.String())
	}
	var reset admin.Response
	if err := json.Unmarshal(out.Bytes(), &reset); err != nil || !reset.Ok || reset.Player == nil || reset.Player.ZackCash != 0 || reset.Player.ResetEpoch != 1 {
		t.Fatalf("reset-player output = %q (%v)", out.String(), err)
	}

	// Bad CLI usages return exit 2 / 1 cleanly.
	out.Reset()
	errb.Reset()
	if code := Main([]string{"-admin", sockPath, "unknown"}, &out, &errb); code != 2 {
		t.Fatalf("unknown admin subcommand exit %d, want 2", code)
	}
	out.Reset()
	errb.Reset()
	if code := Main([]string{"-admin", sockPath, "reset-player", "-number", "1"}, &out, &errb); code != 2 {
		t.Fatalf("reset-player with no action exit %d, want 2", code)
	}
}

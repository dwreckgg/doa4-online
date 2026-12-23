package d4ro_test

// The whole server (internal/app's Start: settings file, store, TCP and UDP
// sides, log) on 127.0.0.1:0, driven by two clients written against
// internal/wire only. Plan Task 7 Step 1; Review Focus 1 and 4, D20; the log
// rule (ledger R5).

import (
	"bytes"
	"crypto/ecdh"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/hex"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"testing"
	"time"

	"d4ro/internal/admin"
	"d4ro/internal/app"
	"d4ro/internal/economy"
	"d4ro/internal/matches"
	"d4ro/internal/rooms"
	"d4ro/internal/stats"
	"d4ro/internal/wire"
)

const e2eBuild = "m1-e2e"

// syncBuf is the captured log.
type syncBuf struct {
	mu sync.Mutex
	b  bytes.Buffer
}

func (s *syncBuf) Write(p []byte) (int, error) { s.mu.Lock(); defer s.mu.Unlock(); return s.b.Write(p) }
func (s *syncBuf) String() string              { s.mu.Lock(); defer s.mu.Unlock(); return s.b.String() }

// ---- a client of the request side ------------------------------------------------

type tcli struct {
	t       *testing.T
	name    string
	player  ed25519.PrivateKey
	conn    net.Conn
	key     [32]byte
	sendSeq uint32
	recvSeq uint32
	w       wire.Welcome
	frames  chan wire.Frame
}

// signIn connects and runs HELLO to WELCOME as WIRE.md W1 says, then reads frames in a goroutine.
func signIn(t *testing.T, addr string, srvPub ed25519.PublicKey, player ed25519.PrivateKey, name string, fp *[32]byte) *tcli {
	t.Helper()
	conn, err := net.DialTimeout("tcp", addr, 5*time.Second)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { conn.Close() })
	conn.SetDeadline(time.Now().Add(10 * time.Second))
	eph, err := ecdh.X25519().GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	h := wire.Hello{Proto: wire.Proto, BuildId: e2eBuild}
	copy(h.ClientEph[:], eph.PublicKey().Bytes())
	rand.Read(h.ClientNonce[:])
	hb := h.Marshal()
	if err := wire.WriteFrame(conn, nil, wire.DirClient, wire.Frame{Type: wire.TypeHello, Seq: 1, Body: hb}); err != nil {
		t.Fatal(err)
	}
	f, err := wire.ReadFrame(conn, nil, wire.DirServer, 1)
	if err != nil || f.Type != wire.TypeChallenge {
		t.Fatalf("CHALLENGE: %+v %v", f, err)
	}
	ch, err := wire.UnmarshalChallenge(f.Body)
	if err != nil || !ed25519.Verify(srvPub, wire.ChallengeSignMsg(hb, ch.ServerEph, ch.ServerNonce), ch.Sig[:]) {
		t.Fatalf("CHALLENGE does not verify with the server key (%v)", err)
	}
	key, tr, err := wire.SessionKey(eph.Bytes(), ch.ServerEph[:], hb, f.Body)
	if err != nil {
		t.Fatal(err)
	}
	si := wire.Signin{Name: name}
	copy(si.Pubkey[:], player.Public().(ed25519.PublicKey))
	if fp != nil {
		si.HasFp, si.Fp = 1, *fp
	}
	copy(si.Sig[:], ed25519.Sign(player, wire.SigninSignMsg(tr)))
	if err := wire.WriteFrame(conn, key[:], wire.DirClient, wire.Frame{Type: wire.TypeSignin, Seq: 2, Body: si.Marshal()}); err != nil {
		t.Fatal(err)
	}
	f, err = wire.ReadFrame(conn, key[:], wire.DirServer, 2)
	if err != nil || f.Type != wire.TypeWelcome {
		t.Fatalf("WELCOME: %+v %v", f, err)
	}
	w, err := wire.UnmarshalWelcome(f.Body)
	if err != nil {
		t.Fatal(err)
	}
	conn.SetDeadline(time.Time{})
	c := &tcli{t: t, name: name, player: player, conn: conn, key: key, sendSeq: 2, recvSeq: 2, w: w, frames: make(chan wire.Frame, 256)}
	go func() {
		defer close(c.frames)
		for {
			f, err := wire.ReadFrame(conn, key[:], wire.DirServer, c.recvSeq+1)
			if err != nil {
				return
			}
			c.recvSeq++
			c.frames <- f
		}
	}()
	return c
}

func (c *tcli) send(typ uint8, body []byte) uint32 {
	c.t.Helper()
	c.sendSeq++
	if err := wire.WriteFrame(c.conn, c.key[:], wire.DirClient, wire.Frame{Type: typ, Seq: c.sendSeq, Body: body}); err != nil {
		c.t.Fatalf("%s: write type %d: %v", c.name, typ, err)
	}
	return c.sendSeq
}

func (c *tcli) next() wire.Frame {
	c.t.Helper()
	select {
	case f, ok := <-c.frames:
		if !ok {
			c.t.Fatalf("%s: connection closed", c.name)
		}
		return f
	case <-time.After(5 * time.Second):
		c.t.Fatalf("%s: no frame within 5 s", c.name)
	}
	return wire.Frame{}
}

// until returns the first frame of type typ for which ok holds, skipping others.
func (c *tcli) until(typ uint8, ok func(wire.Frame) bool) wire.Frame {
	c.t.Helper()
	for {
		if f := c.next(); f.Type == typ && (ok == nil || ok(f)) {
			return f
		}
	}
}

func mustMembers(t *testing.T, f wire.Frame) wire.Members {
	t.Helper()
	m, err := wire.UnmarshalMembers(f.Body)
	if err != nil {
		t.Fatal(err)
	}
	return m
}

func ackStatus(t *testing.T, f wire.Frame, req uint32) uint8 {
	t.Helper()
	a, err := wire.UnmarshalAck(f.Body)
	if f.Type != wire.TypeAck || err != nil || a.Req != req {
		t.Fatalf("want ACK for req %d, got type %d %+v %v", req, f.Type, a, err)
	}
	return a.Status
}

// ---- a client of the room side ---------------------------------------------------

type ucli struct {
	t       *testing.T
	conn    *net.UDPConn
	counter uint32
}

func newUcli(t *testing.T) *ucli {
	c, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { c.Close() })
	return &ucli{t: t, conn: c}
}

func (u *ucli) port() uint16 { return uint16(u.conn.LocalAddr().(*net.UDPAddr).Port) }

func (u *ucli) read() []byte {
	u.t.Helper()
	b := make([]byte, 2048)
	u.conn.SetReadDeadline(time.Now().Add(5 * time.Second))
	n, _, err := u.conn.ReadFromUDP(b)
	if err != nil {
		u.t.Fatalf("udp read: %v", err)
	}
	return b[:n]
}

// hello registers number at the server (HELLO0, COOKIE, HELLO1, HELLO_OK).
func (u *ucli) hello(srv *net.UDPAddr, number uint32, ticket [16]byte) wire.HelloOk {
	u.t.Helper()
	if _, err := u.conn.WriteToUDP(wire.Hello0{Number: number}.Marshal(), srv); err != nil {
		u.t.Fatal(err)
	}
	ck, err := wire.UnmarshalCookie(u.read())
	if err != nil {
		u.t.Fatalf("COOKIE: %v", err)
	}
	u.counter++
	h1 := wire.Hello1{Number: number, Cookie: ck.Cookie, Counter: u.counter, Mac: wire.Hello1Mac(ticket, number, ck.Cookie, u.counter)}
	if _, err := u.conn.WriteToUDP(h1.Marshal(), srv); err != nil {
		u.t.Fatal(err)
	}
	ok, err := wire.UnmarshalHelloOk(u.read())
	if err != nil || ok.Counter != u.counter || ok.Port != u.port() || ok.Ip != [4]byte{127, 0, 0, 1} {
		u.t.Fatalf("HELLO_OK %+v %v", ok, err)
	}
	return ok
}

// ---- the scenario ----------------------------------------------------------------

type world struct {
	t        *testing.T
	settings string
	srvPub   ed25519.PublicKey
}

func newWorld(t *testing.T) *world {
	dir := t.TempDir()
	pubHex, err := app.Keygen(dir)
	if err != nil {
		t.Fatal(err)
	}
	pub, _ := hex.DecodeString(pubHex)
	p := filepath.Join(dir, "d4ro.json")
	body := fmt.Sprintf(`{"listen_tcp": "127.0.0.1:0", "listen_udp": "127.0.0.1:0", "data_dir": "data", "key_file": "server.key",
 "builds": [{"id": %q, "refuse_text": ""}]}`, e2eBuild)
	if err := os.WriteFile(p, []byte(body), 0o600); err != nil {
		t.Fatal(err)
	}
	return &world{t: t, settings: p, srvPub: ed25519.PublicKey(pub)}
}

func (w *world) start(log *syncBuf) (*app.Running, *net.UDPAddr) {
	w.t.Helper()
	st, err := app.LoadSettings(w.settings)
	if err != nil {
		w.t.Fatal(err)
	}
	r, err := app.Start(st, log)
	if err != nil {
		w.t.Fatal(err)
	}
	ua, err := net.ResolveUDPAddr("udp4", r.UdpAddr)
	if err != nil {
		w.t.Fatal(err)
	}
	return r, ua
}

var dotted = regexp.MustCompile(`\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}`)

// checkLog: the first line is "listening tcp <addr> udp <addr>" with the bound
// addresses and is the only line holding a dotted address; no other line holds
// 127.0.0.1 or either player's name (ledger R5). The counter line written at
// Close shows the capture saw the scenario.
func checkLog(t *testing.T, log string, r *app.Running, names []string, wantCounts []string) {
	t.Helper()
	lines := strings.Split(strings.TrimRight(log, "\n"), "\n")
	first := regexp.MustCompile(`^\d{4}/\d\d/\d\d \d\d:\d\d:\d\d listening tcp (\S+) udp (\S+)$`).FindStringSubmatch(lines[0])
	if first == nil || first[1] != r.TcpAddr || first[2] != r.UdpAddr || !strings.Contains(first[1], "127.0.0.1:") {
		t.Fatalf("first log line %q, want listening tcp %s udp %s", lines[0], r.TcpAddr, r.UdpAddr)
	}
	if len(lines) < 2 {
		t.Fatalf("the log holds only the first line: the capture missed the counter line")
	}
	for i, l := range lines[1:] {
		if dotted.MatchString(l) || strings.Contains(l, "127.0.0.1") {
			t.Errorf("log line %d holds an address: %q", i+2, l)
		}
		for _, n := range names {
			if strings.Contains(l, n) {
				t.Errorf("log line %d holds the name %s: %q", i+2, n, l)
			}
		}
	}
	last := lines[len(lines)-1]
	for _, c := range wantCounts {
		if !strings.Contains(last, " "+c) {
			t.Errorf("counter line %q lacks %q", last, c)
		}
	}
}

func portOf(t *testing.T, addr string) uint16 {
	_, p, _ := net.SplitHostPort(addr)
	n, err := strconv.Atoi(p)
	if err != nil {
		t.Fatal(err)
	}
	return uint16(n)
}

func scenario(t *testing.T, withFp bool) {
	w := newWorld(t)
	log1 := &syncBuf{}
	r, udpSrv := w.start(log1)
	defer r.Close()

	var fp *[32]byte
	wantVerdict := uint8(2) // no fingerprints: "sets differ"
	if withFp {
		fp = &[32]byte{0xF0, 0x0D}
		wantVerdict = 1
	}
	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xA1}, 32))
	keyB := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xB2}, 32))
	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "RYUHAYABUSA", fp)
	b := signIn(t, r.TcpAddr, w.srvPub, keyB, "KOKORO", fp)
	if a.w.UdpPort != portOf(t, r.UdpAddr) {
		t.Fatalf("WELCOME udp_port %d, the server's UDP port is %s", a.w.UdpPort, r.UdpAddr)
	}
	ua, ub := newUcli(t), newUcli(t)

	// A reports its RTT, creates; both register their UDP endpoints.
	a.send(wire.TypeRttReport, wire.RttReport{ServerRttMs: 37}.Marshal())
	sid := [8]byte{'E', '2', 'E', 1}
	seq := a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 2, PrivateSlots: 0, Record: []byte("r"), Qos: []byte("q")}.Marshal())
	f := a.until(wire.TypeRoomCreated, nil)
	rc, _ := wire.UnmarshalRoomCreated(f.Body)
	if rc.Req != seq || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED %+v", rc)
	}
	token := rc.Token
	ua.hello(udpSrv, a.w.Number, a.w.UdpTicket)
	ub.hello(udpSrv, b.w.Number, b.w.UdpTicket)

	// B searches: A's room with host_rtt_ms as A reported it.
	seq = b.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 25}.Marshal())
	f = b.until(wire.TypeRoomList, nil)
	rl, _ := wire.UnmarshalRoomList(f.Body)
	if rl.Req != seq || len(rl.Rooms) != 1 || rl.Rooms[0].Sid != sid || rl.Rooms[0].HostRttMs != 37 || rl.Rooms[0].HostNumber != a.w.Number {
		t.Fatalf("ROOM_LIST %+v", rl)
	}

	// B joins: MEMBERS (each other's loopback endpoint, the verdict) before ROOM_JOINED.
	checkMembers := func(c *tcli, m wire.Members, tok [16]byte) {
		t.Helper()
		if m.Sid != sid || m.Token != tok || m.Verdict != wantVerdict || len(m.Members) != 2 {
			t.Fatalf("%s: MEMBERS %+v, want sid, token %x, verdict %d, 2 members", c.name, m, tok, wantVerdict)
		}
		for _, e := range []struct {
			mm   wire.Member
			n    uint32
			port uint16
			host uint8
		}{{m.Members[0], a.w.Number, ua.port(), 1}, {m.Members[1], b.w.Number, ub.port(), 0}} {
			if e.mm.Number != e.n || e.mm.Ip != [4]byte{127, 0, 0, 1} || e.mm.Port != e.port || e.mm.Flags != e.host {
				t.Fatalf("%s: MEMBER %+v, want number %d at 127.0.0.1:%d flags %d", c.name, e.mm, e.n, e.port, e.host)
			}
		}
	}
	// join: B joins; with endpoints, the MEMBERS each side gets must already
	// carry both (registered before the join); without, they carry the token.
	join := func(wantTok [16]byte, endpoints bool) {
		t.Helper()
		seq := b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
		f := b.next()
		if f.Type != wire.TypeMembers {
			t.Fatalf("joiner's first frame type %d, want MEMBERS before ROOM_JOINED", f.Type)
		}
		if m := mustMembers(t, f); endpoints {
			checkMembers(b, m, wantTok)
		} else if m.Token != wantTok || len(m.Members) != 2 {
			t.Fatalf("joiner's MEMBERS %+v, want token %x and 2 members", m, wantTok)
		}
		f = b.next()
		rj, _ := wire.UnmarshalRoomJoined(f.Body)
		if f.Type != wire.TypeRoomJoined || rj.Req != seq || rj.Status != 0 || rj.Token != wantTok {
			t.Fatalf("ROOM_JOINED type %d %+v", f.Type, rj)
		}
		hm := mustMembers(t, a.until(wire.TypeMembers, func(f wire.Frame) bool { return len(mustMembers(t, f).Members) == 2 }))
		if endpoints {
			checkMembers(a, hm, wantTok)
		} else if hm.Token != wantTok {
			t.Fatalf("host's MEMBERS token %x, want %x", hm.Token, wantTok)
		}
	}
	join(token, true)

	relayLen := 0 // the relayed datagram's length: relay_bytes_today after one relay
	relay := func() {
		t.Helper()
		dg := wire.Relay{Token: token, From: a.w.Number, To: b.w.Number, Chan: 0, Payload: []byte("one game datagram")}.Marshal()
		relayLen = len(dg)
		if _, err := ua.conn.WriteToUDP(dg, udpSrv); err != nil {
			t.Fatal(err)
		}
		if got := ub.read(); !bytes.Equal(got, dg) {
			t.Fatalf("B received % x, want A's RELAY unchanged % x", got, dg)
		}
	}
	relay()

	// The server stops and starts again on the same data folder.
	r.Close()
	// The gauges (design 5.1, 5.7), each with its trailing space so the value
	// is whole: two players stored, one datagram's bytes relayed today, none
	// dropped for the allowance.
	gauges := func() []string {
		return []string{"players=2 ", fmt.Sprintf("relay_bytes_today=%d ", relayLen), "udp_relay_allowance=0 "}
	}
	checkLog(t, log1.String(), r, []string{"RYUHAYABUSA", "KOKORO"}, append([]string{"signins=2", "udp_relayed=1"}, gauges()...))
	log2 := &syncBuf{}
	r2, udpSrv2 := w.start(log2)
	defer r2.Close()
	udpSrv = udpSrv2

	a2 := signIn(t, r2.TcpAddr, w.srvPub, keyA, "RYUHAYABUSA", fp)
	b2 := signIn(t, r2.TcpAddr, w.srvPub, keyB, "KOKORO", fp)
	if a2.w.Number != a.w.Number || b2.w.Number != b.w.Number {
		t.Fatalf("after the restart: numbers %d, %d, want the old %d, %d", a2.w.Number, b2.w.Number, a.w.Number, b.w.Number)
	}
	a, b = a2, b2
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	f = b.next()
	if rj, _ := wire.UnmarshalRoomJoined(f.Body); f.Type != wire.TypeRoomJoined || rj.Req != seq || rj.Status != 3 {
		t.Fatalf("ROOM_JOIN after the restart: type %d %+v, want status 3", f.Type, rj)
	}
	seq = a.send(wire.TypeRoomHeartbeat, wire.RoomHeartbeat{Sid: sid, Filled: 2}.Marshal())
	if st := ackStatus(t, a.next(), seq); st != 3 {
		t.Fatalf("ROOM_HEARTBEAT after the restart: status %d, want 3", st)
	}
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 2, PrivateSlots: 0, HasToken: 1, Token: token}.Marshal())
	f = a.until(wire.TypeRoomCreated, nil)
	if rc, _ := wire.UnmarshalRoomCreated(f.Body); rc.Req != seq || rc.Status != 0 || rc.Token != token {
		t.Fatalf("re-create with the old token: %+v, want status 0 and token %x", rc, token)
	}
	// B joins with the old token, then both register again (new tickets, the
	// counter starts over): each registration re-sends MEMBERS (the UDP side's
	// EndpointChanged), so both end up holding each other's endpoint.
	join(token, false)
	ua.counter, ub.counter = 0, 0
	ua.hello(udpSrv, a.w.Number, a.w.UdpTicket)
	ub.hello(udpSrv, b.w.Number, b.w.UdpTicket)
	for _, c := range []*tcli{a, b} {
		f := c.until(wire.TypeMembers, func(f wire.Frame) bool {
			m := mustMembers(t, f)
			return len(m.Members) == 2 && m.Members[0].Port != 0 && m.Members[1].Port != 0
		})
		checkMembers(c, mustMembers(t, f), token)
	}
	relay()

	r2.Close()
	checkLog(t, log2.String(), r2, []string{"RYUHAYABUSA", "KOKORO"}, append([]string{"signins=2", "udp_relayed=1"}, gauges()...))
}

func TestE2ENoFingerprints(t *testing.T)    { scenario(t, false) }
func TestE2EEqualFingerprints(t *testing.T) { scenario(t, true) }

// Design 5.7 through the program (ruling SL-T8k): with
// relay_bytes_per_player_day one byte below a datagram's length, A's first
// RELAY is dropped for the allowance: B receives nothing, and the counter
// line shows udp_relay_allowance=1, udp_relayed=0 and relay_bytes_today=0.
func TestE2ERelayAllowanceDrop(t *testing.T) {
	payload := []byte("one game datagram")
	dgLen := len(wire.Relay{Payload: payload}.Marshal())
	w := newWorld(t)
	body := fmt.Sprintf(`{"listen_tcp": "127.0.0.1:0", "listen_udp": "127.0.0.1:0", "data_dir": "data", "key_file": "server.key",
 "builds": [{"id": %q, "refuse_text": ""}], "relay_bytes_per_player_day": %d}`, e2eBuild, dgLen-1)
	if err := os.WriteFile(w.settings, []byte(body), 0o600); err != nil {
		t.Fatal(err)
	}
	log := &syncBuf{}
	r, udpSrv := w.start(log)
	defer r.Close()
	if got := r.UdpLimitsInUse().RelayBytesPerPlayerDay; got != int64(dgLen-1) {
		t.Fatalf("relay_bytes_per_player_day in use %d, want %d", got, dgLen-1)
	}

	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xA1}, 32))
	keyB := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xB2}, 32))
	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "RYUHAYABUSA", nil)
	b := signIn(t, r.TcpAddr, w.srvPub, keyB, "KOKORO", nil)
	ua, ub := newUcli(t), newUcli(t)
	sid := [8]byte{'E', '2', 'E', 2}
	seq := a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 2, PrivateSlots: 0, Record: []byte("r"), Qos: []byte("q")}.Marshal())
	rc, _ := wire.UnmarshalRoomCreated(a.until(wire.TypeRoomCreated, nil).Body)
	if rc.Req != seq || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED %+v", rc)
	}
	ua.hello(udpSrv, a.w.Number, a.w.UdpTicket)
	ub.hello(udpSrv, b.w.Number, b.w.UdpTicket)
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	if rj, _ := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body); rj.Req != seq || rj.Status != 0 {
		t.Fatalf("ROOM_JOINED %+v", rj)
	}

	dg := wire.Relay{Token: rc.Token, From: a.w.Number, To: b.w.Number, Chan: 0, Payload: payload}.Marshal()
	if len(dg) != dgLen {
		t.Fatalf("RELAY is %d bytes, the allowance was set from %d", len(dg), dgLen)
	}
	if _, err := ua.conn.WriteToUDP(dg, udpSrv); err != nil {
		t.Fatal(err)
	}
	buf := make([]byte, 2048)
	ub.conn.SetReadDeadline(time.Now().Add(time.Second))
	if n, _, err := ub.conn.ReadFromUDP(buf); err == nil {
		t.Fatalf("B received % x, want nothing (over the allowance)", buf[:n])
	} else if ne, ok := err.(net.Error); !ok || !ne.Timeout() {
		t.Fatalf("B's read: %v, want a timeout", err)
	}

	r.Close()
	checkLog(t, log.String(), r, []string{"RYUHAYABUSA", "KOKORO"},
		[]string{"signins=2", "udp_relay_allowance=1 ", "udp_relayed=0 ", "relay_bytes_today=0 "})
}

// End-to-end over real TCP: CATALOG_SET uploads opaque catalogs, MEMBER_CATALOG
// arrives strictly ahead of MEMBERS on room join, and live CATALOG_SET updates
// push MEMBER_CATALOG to peers in the same room.
func TestE2ECatalogSetAndMemberCatalogBeforeMembers(t *testing.T) {
	w := newWorld(t)
	log := &syncBuf{}
	r, _ := w.start(log)
	defer r.Close()

	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xC1}, 32))
	keyB := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xD2}, 32))
	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "KASUMI", nil)
	b := signIn(t, r.TcpAddr, w.srvPub, keyB, "AYANE", nil)

	catA := []byte{1, 1, 0, 1, 1, 5, 12, 1, 1, 0xAA, 0xBB, 0xCC}
	catB := []byte{1, 1, 2, 1, 1, 6, 14, 2, 2, 0xDD, 0xEE, 0xFF}
	catA2 := []byte{1, 1, 0, 1, 1, 5, 13, 1, 1, 0x99, 0x88, 0x77}

	seq := a.send(wire.TypeCatalogSet, wire.CatalogSet{Catalog: catA}.Marshal())
	if st := ackStatus(t, a.next(), seq); st != 0 {
		t.Fatalf("A CATALOG_SET status %d, want 0", st)
	}
	seq = b.send(wire.TypeCatalogSet, wire.CatalogSet{Catalog: catB}.Marshal())
	if st := ackStatus(t, b.next(), seq); st != 0 {
		t.Fatalf("B CATALOG_SET status %d, want 0", st)
	}

	sid := [8]byte{'C', 'A', 'T', 1}
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 2, PrivateSlots: 0, Record: []byte("r"), Qos: []byte("q")}.Marshal())
	f := a.next()
	if f.Type != wire.TypeMembers {
		t.Fatalf("A create first frame type %d, want MEMBERS (%d)", f.Type, wire.TypeMembers)
	}
	f = a.next()
	rc, err := wire.UnmarshalRoomCreated(f.Body)
	if f.Type != wire.TypeRoomCreated || err != nil || rc.Req != seq || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED type %d %+v %v", f.Type, rc, err)
	}

	// B joins: B MUST receive MEMBER_CATALOG(A) strictly before MEMBERS, then ROOM_JOINED.
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	f = b.next()
	if f.Type != wire.TypeMemberCatalog {
		t.Fatalf("B join first frame type %d, want MEMBER_CATALOG (%d) before MEMBERS", f.Type, wire.TypeMemberCatalog)
	}
	mcB, err := wire.UnmarshalMemberCatalog(f.Body)
	if err != nil || mcB.Sid != sid || mcB.Number != a.w.Number || !bytes.Equal(mcB.Catalog, catA) {
		t.Fatalf("B MEMBER_CATALOG %+v %v, want A's catA", mcB, err)
	}
	f = b.next()
	if f.Type != wire.TypeMembers {
		t.Fatalf("B join second frame type %d, want MEMBERS (%d)", f.Type, wire.TypeMembers)
	}
	if m := mustMembers(t, f); m.Sid != sid || m.Token != rc.Token || len(m.Members) != 2 {
		t.Fatalf("B MEMBERS %+v", m)
	}
	f = b.next()
	rj, err := wire.UnmarshalRoomJoined(f.Body)
	if f.Type != wire.TypeRoomJoined || err != nil || rj.Req != seq || rj.Status != 0 || rj.Token != rc.Token {
		t.Fatalf("B ROOM_JOINED type %d %+v %v", f.Type, rj, err)
	}

	// A MUST receive MEMBER_CATALOG(B) strictly before MEMBERS.
	f = a.next()
	if f.Type != wire.TypeMemberCatalog {
		t.Fatalf("A join push first frame type %d, want MEMBER_CATALOG (%d)", f.Type, wire.TypeMemberCatalog)
	}
	mcA, err := wire.UnmarshalMemberCatalog(f.Body)
	if err != nil || mcA.Sid != sid || mcA.Number != b.w.Number || !bytes.Equal(mcA.Catalog, catB) {
		t.Fatalf("A MEMBER_CATALOG %+v %v, want B's catB", mcA, err)
	}
	f = a.next()
	if f.Type != wire.TypeMembers {
		t.Fatalf("A join push second frame type %d, want MEMBERS (%d)", f.Type, wire.TypeMembers)
	}

	// Live mid-room CATALOG_SET from A pushes MEMBER_CATALOG(A, catA2) to B.
	seq = a.send(wire.TypeCatalogSet, wire.CatalogSet{Catalog: catA2}.Marshal())
	if st := ackStatus(t, a.next(), seq); st != 0 {
		t.Fatalf("A live CATALOG_SET status %d, want 0", st)
	}
	f = b.next()
	if f.Type != wire.TypeMemberCatalog {
		t.Fatalf("B live push frame type %d, want MEMBER_CATALOG (%d)", f.Type, wire.TypeMemberCatalog)
	}
	mcLive, err := wire.UnmarshalMemberCatalog(f.Body)
	if err != nil || mcLive.Sid != sid || mcLive.Number != a.w.Number || !bytes.Equal(mcLive.Catalog, catA2) {
		t.Fatalf("B live MEMBER_CATALOG %+v %v, want A's catA2", mcLive, err)
	}
}

// End-to-end over real TCP: sign-in -> PROMO_LIST (150% + holiday-2026 both stages) ->
// PROMO_CLAIM(1) -> disconnect & reconnect -> PROMO_LIST (lobby_pending only) ->
// PROMO_CLAIM(2) -> PROMO_LIST (0 promos, 150%).
func TestE2EPromosFlow(t *testing.T) {
	w := newWorld(t)
	now := time.Now().UTC()
	startsAt := now.Add(-time.Hour).Format(time.RFC3339)
	endsAt := now.Add(24 * time.Hour).Format(time.RFC3339)
	body := fmt.Sprintf(`{
  "listen_tcp": "127.0.0.1:0",
  "listen_udp": "127.0.0.1:0",
  "data_dir": "data",
  "key_file": "server.key",
  "builds": [{"id": %q, "refuse_text": ""}],
  "zack_cash_base_pct": 150,
  "cash_events": [],
  "promos": [
    {
      "id": "holiday-2026",
      "starts_at": %q,
      "ends_at": %q,
      "zack_cash": 10000,
      "lobby_id": 1,
      "lobby_fallback_pick": true,
      "popup_text": "Thank you for playing DOA4 Online!\nAs a holiday gift, you have received 10,000 Zack Cash\nand a free Winter Wonderland lobby at Zack's Shop.",
      "nikki_grant_text": "Happy Holidays! As a thank-you for playing,\nhere is the Winter Wonderland lobby for free!",
      "nikki_pick_text": "Happy Holidays! You already own Winter Wonderland,\nso please pick another lobby for free!"
    }
  ]
}`, e2eBuild, startsAt, endsAt)
	if err := os.WriteFile(w.settings, []byte(body), 0o600); err != nil {
		t.Fatal(err)
	}

	log := &syncBuf{}
	r, _ := w.start(log)
	defer r.Close()

	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xE1}, 32))
	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "KASUMI", nil)

	queryPromos := func(c *tcli) wire.Promos {
		t.Helper()
		c.send(wire.TypePromoList, wire.PromoList{}.Marshal())
		f := c.next()
		if f.Type != wire.TypePromos {
			t.Fatalf("got frame type %d, want PROMOS (%d)", f.Type, wire.TypePromos)
		}
		p, err := wire.UnmarshalPromos(f.Body)
		if err != nil {
			t.Fatalf("UnmarshalPromos: %v", err)
		}
		return p
	}

	// 1. Initial PROMO_LIST sees 150% and holiday-2026 with both stages pending.
	p1 := queryPromos(a)
	wantBoth := uint8(wire.PromoFlagPopupPending | wire.PromoFlagLobbyPending | wire.PromoFlagLobbyFallbackPick)
	if p1.ZackCashPct != 150 || len(p1.Items) != 1 || p1.Items[0].Id != "holiday-2026" ||
		p1.Items[0].Flags != wantBoth || p1.Items[0].ZackCash != 10000 || p1.Items[0].LobbyId != 1 {
		t.Fatalf("initial PROMOS = %+v, want pct=150 holiday-2026 flags=%#02x", p1, wantBoth)
	}

	// 2. Claim stage 1 (popup) -> ACK(0) + ECONOMY_STATE(Req=0, ZackCash=20000).
	seq := a.send(wire.TypePromoClaim, wire.PromoClaim{Id: "holiday-2026", Stage: wire.PromoStagePopup}.Marshal())
	if st := ackStatus(t, a.next(), seq); st != 0 {
		t.Fatalf("PROMO_CLAIM(1) status = %d, want 0", st)
	}
	es1, err := wire.UnmarshalEconomyState(a.until(wire.TypeEconomyState, nil).Body)
	if err != nil || es1.Req != 0 || es1.ZackCash != 20000 {
		t.Fatalf("after PROMO_CLAIM(1) ECONOMY_STATE = (%+v, %v), want ZackCash=20000", es1, err)
	}

	// 3. Disconnect and reconnect as the same player.
	a.conn.Close()
	a2 := signIn(t, r.TcpAddr, w.srvPub, keyA, "KASUMI", nil)

	// 4. PROMO_LIST after reconnect sees only lobby_pending (popup_pending cleared).
	p2 := queryPromos(a2)
	wantLobbyOnly := uint8(wire.PromoFlagLobbyPending | wire.PromoFlagLobbyFallbackPick)
	if p2.ZackCashPct != 150 || len(p2.Items) != 1 || p2.Items[0].Id != "holiday-2026" || p2.Items[0].Flags != wantLobbyOnly {
		t.Fatalf("reconnected PROMOS = %+v, want pct=150 holiday-2026 flags=%#02x", p2, wantLobbyOnly)
	}

	// 5. Claim stage 2 (lobby) -> ACK(0) + ECONOMY_STATE(Req=0, lobby bit 1 set).
	seq = a2.send(wire.TypePromoClaim, wire.PromoClaim{Id: "holiday-2026", Stage: wire.PromoStageLobby}.Marshal())
	if st := ackStatus(t, a2.next(), seq); st != 0 {
		t.Fatalf("PROMO_CLAIM(2) status = %d, want 0", st)
	}
	es2, err := wire.UnmarshalEconomyState(a2.until(wire.TypeEconomyState, nil).Body)
	if err != nil || es2.Req != 0 {
		t.Fatalf("after PROMO_CLAIM(2) ECONOMY_STATE = (%+v, %v)", es2, err)
	}
	owned2, err := economy.DecompressExact(es2.OwnedZ, economy.OwnedSize)
	if err != nil {
		t.Fatal(err)
	}
	if mask, err := economy.LobbyMask(owned2); err != nil || mask != (1<<1) {
		t.Fatalf("after PROMO_CLAIM(2) lobby mask = %#x (%v), want %#x", mask, err, 1<<1)
	}

	// 6. Final PROMO_LIST sees 0 promos and zack_cash_pct == 150.
	p3 := queryPromos(a2)
	if p3.ZackCashPct != 150 || len(p3.Items) != 0 {
		t.Fatalf("final PROMOS = %+v, want pct=150 and 0 items", p3)
	}
}

func TestE2EMatchAttestationEconomyAndAdminReset(t *testing.T) {
	if wire.Proto != 3 {
		t.Fatalf("wire.Proto = %d, want 3", wire.Proto)
	}
	w := newWorld(t)
	sockDir, err := os.MkdirTemp("", "d4")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(sockDir) })
	sockPath := filepath.Join(sockDir, "a.sock")
	body := fmt.Sprintf(`{
  "listen_tcp": "127.0.0.1:0",
  "listen_udp": "127.0.0.1:0",
  "data_dir": "data",
  "key_file": "server.key",
  "builds": [{"id": %q, "refuse_text": ""}],
  "zack_cash_base_pct": 200,
  "admin_socket": %q,
  "match_min_s": 0,
  "milestone_thresholds_sec": [60]
}`, e2eBuild, sockPath)
	if err := os.WriteFile(w.settings, []byte(body), 0o600); err != nil {
		t.Fatal(err)
	}

	log := &syncBuf{}
	r, _ := w.start(log)
	defer r.Close()

	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xA3}, 32))
	keyB := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xB4}, 32))
	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "RYUHAYABUSA", nil)
	b := signIn(t, r.TcpAddr, w.srvPub, keyB, "KOKORO", nil)

	// 1. ECONOMY_GET shows fresh migrated state.
	seq := a.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	esA, err := wire.UnmarshalEconomyState(a.until(wire.TypeEconomyState, nil).Body)
	if err != nil || esA.Req != seq || esA.Flags != wire.EconomyFlagMigrated || esA.ZackCash != 10000 || esA.Gp0f != 10000 {
		t.Fatalf("A ECONOMY_GET = (%+v, %v)", esA, err)
	}

	// 2. Room + Match attestation settles GP & 200% cash.
	sid := [8]byte{'M', 'T', 'C', '1'}
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 2, PrivateSlots: 0}.Marshal())
	if rc, _ := wire.UnmarshalRoomCreated(a.until(wire.TypeRoomCreated, nil).Body); rc.Req != seq || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED %+v", rc)
	}
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	if rj, _ := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body); rj.Req != seq || rj.Status != 0 {
		t.Fatalf("ROOM_JOINED %+v", rj)
	}
	a.until(wire.TypeMembers, func(f wire.Frame) bool { return len(mustMembers(t, f).Members) == 2 })
	ms := wire.MatchStart{Sid: sid, MatchSeq: 1, Track: 1, Mode: matches.ModeSingle, Rounds: 2, TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid}}
	seq = a.send(wire.TypeMatchStart, ms.Marshal())
	if st := ackStatus(t, a.next(), seq); st != 0 {
		t.Fatalf("A MATCH_START status %d", st)
	}
	seq = b.send(wire.TypeMatchStart, ms.Marshal())
	if st := ackStatus(t, b.next(), seq); st != 0 {
		t.Fatalf("B MATCH_START status %d", st)
	}
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sid, MatchSeq: 1, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	if st := ackStatus(t, a.next(), seq); st != 0 {
		t.Fatalf("A MATCH_RESULT status %d", st)
	}
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sid, MatchSeq: 1, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	if st := ackStatus(t, b.next(), seq); st != 0 {
		t.Fatalf("B MATCH_RESULT status %d", st)
	}
	sa, err := wire.UnmarshalMatchSettled(a.until(wire.TypeMatchSettled, nil).Body)
	if err != nil || sa.NewGp != 10100 || sa.GpDelta != 100 || sa.NewCash != 10200 || sa.CashDelta != 200 {
		t.Fatalf("A MATCH_SETTLED = (%+v, %v)", sa, err)
	}
	sb, err := wire.UnmarshalMatchSettled(b.until(wire.TypeMatchSettled, nil).Body)
	if err != nil || sb.NewGp != 9900 || sb.GpDelta != -100 || sb.NewCash != 10000 || sb.CashDelta != 0 {
		t.Fatalf("B MATCH_SETTLED = (%+v, %v)", sb, err)
	}

	// 3. Forged STATS_WRITE for prop 0x2018 on view 0x0F is stripped while non-GP prop 0x0005 persists.
	var gpRaw, charRaw [8]byte
	gpRaw[0], gpRaw[1], gpRaw[2] = 0x3F, 0x42, 0x0F // ~1,000,000 GP
	charRaw[0] = 7
	sw := wire.StatsWrite{
		WriteId: [16]byte{0x99},
		Xuid:    a.w.Xuid,
		Views: []wire.View{{ViewId: 0x0F, Props: []wire.Prop{
			{PropId: 0x2018, Op: stats.OpSet, Type: stats.Int64, Raw: gpRaw},
			{PropId: 0x0005, Op: stats.OpSet, Type: stats.Int32, Raw: charRaw},
		}}},
	}
	seq = a.send(wire.TypeStatsWrite, sw.Marshal())
	if st := ackStatus(t, a.next(), seq); st != 0 {
		t.Fatalf("STATS_WRITE status %d, want 0", st)
	}
	seq = a.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	esAfterForge, err := wire.UnmarshalEconomyState(a.until(wire.TypeEconomyState, nil).Body)
	if err != nil || esAfterForge.Req != seq || esAfterForge.Gp0f != 10100 {
		t.Fatalf("after forged STATS_WRITE: Gp0f = %d, want 10100", esAfterForge.Gp0f)
	}

	// 4. Live admin socket resets A to 10000 GP, 0 cash, wipes shop, and kicks A; B remains connected.
	gp10k := int64(10000)
	cash0 := uint64(0)
	admResp, err := admin.Call(sockPath, admin.Request{
		Cmd:      admin.CmdResetPlayer,
		Number:   a.w.Number,
		SetGP:    &gp10k,
		SetCash:  &cash0,
		WipeShop: true,
	})
	if err != nil || !admResp.Ok || !admResp.Kicked || admResp.Player.Gp0f != 10000 || admResp.Player.ZackCash != 0 {
		t.Fatalf("admin reset = (%+v, %v)", admResp, err)
	}
	select {
	case _, ok := <-a.frames:
		if ok {
			t.Fatalf("expected kicked player A connection to close")
		}
	case <-time.After(5 * time.Second):
		t.Fatalf("player A was not disconnected by admin kick within 5s")
	}

	// B stays connected and responsive.
	seq = b.send(wire.TypePing, nil)
	if p, err := wire.UnmarshalPong(b.until(wire.TypePong, nil).Body); err != nil || p.Req != seq {
		t.Fatalf("B ping after A kick = (%+v, %v)", p, err)
	}

	// A reconnects and hydrates clean reset state.
	a2 := signIn(t, r.TcpAddr, w.srvPub, keyA, "RYUHAYABUSA", nil)
	seq = a2.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	esReset, err := wire.UnmarshalEconomyState(a2.until(wire.TypeEconomyState, nil).Body)
	if err != nil || esReset.Req != seq || esReset.Gp0f != 10000 || esReset.ZackCash != 0 ||
		esReset.ResetEpoch != 1 || esReset.Flags&wire.EconomyFlagForceClearNewBadges == 0 {
		t.Fatalf("reconnected A ECONOMY_STATE = (%+v, %v)", esReset, err)
	}

	r.Close()
	checkLog(t, log.String(), r, []string{"RYUHAYABUSA", "KOKORO"}, []string{"signins=3", "matches_settled=1", "admin_resets=1"})
}

func TestE2EOptionAMigrationVsNewPlayer(t *testing.T) {
	w := newWorld(t)
	dataDir := filepath.Join(filepath.Dir(w.settings), "data")
	if err := os.MkdirAll(dataDir, 0o700); err != nil {
		t.Fatal(err)
	}
	legacyKey := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x7C}, 32))
	legacyPubHex := hex.EncodeToString(legacyKey.Public().(ed25519.PublicKey))
	var winsRaw, gpRaw [8]byte
	winsRaw[0] = 10                 // 10 wins -> MigrationCashCap(10) = 25,000 + 20,000 = 45,000
	gpRaw[0], gpRaw[1] = 0x98, 0x3A // 15,000 GP
	seedPlayers := fmt.Sprintf(`{
  "last_number": 1,
  "keys": {%q: 1},
  "players": {
    "1": {
      "number": 1,
      "xuid": %d,
      "name": "LEGACY",
      "created": "2026-11-24T12:00:00Z",
      "stats": {
        "12": {"8201": {"type": 2, "raw": %q}},
        "15": {"8216": {"type": 2, "raw": %q}}
      }
    }
  }
}`, legacyPubHex, uint64(0x0009000000000001), hex.EncodeToString(winsRaw[:]), hex.EncodeToString(gpRaw[:]))
	if err := os.WriteFile(filepath.Join(dataDir, "players.json"), []byte(seedPlayers), 0o600); err != nil {
		t.Fatal(err)
	}

	log := &syncBuf{}
	r, _ := w.start(log)
	defer r.Close()

	leg := signIn(t, r.TcpAddr, w.srvPub, legacyKey, "LEGACY", nil)
	seq := leg.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	esLeg0, err := wire.UnmarshalEconomyState(leg.until(wire.TypeEconomyState, nil).Body)
	if err != nil || esLeg0.Req != seq || esLeg0.Flags != wire.EconomyFlagMigrationEligible || esLeg0.Gp0f != 15000 {
		t.Fatalf("legacy initial ECONOMY_GET = (%+v, %v)", esLeg0, err)
	}

	defOwnedZ, err := economy.Compress(economy.DefaultOwned())
	if err != nil {
		t.Fatal(err)
	}
	defEquipZ, err := economy.Compress(economy.DefaultEquip())
	if err != nil {
		t.Fatal(err)
	}
	seq = leg.send(wire.TypeEconomyMigrate, wire.EconomyMigrate{
		ZackCash:     500000,
		PlaytimeSec:  200000,
		MilestoneSec: 3600,
		OwnedZ:       defOwnedZ,
		EquipZ:       defEquipZ,
	}.Marshal())
	esLeg1, err := wire.UnmarshalEconomyState(leg.until(wire.TypeEconomyState, nil).Body)
	if err != nil || esLeg1.Req != seq || esLeg1.Flags != wire.EconomyFlagMigrated ||
		esLeg1.ZackCash != 45000 || esLeg1.PlaytimeSec != economy.MaxMigrationPlaytimeSec || esLeg1.MilestoneSec != 3600 {
		t.Fatalf("legacy ECONOMY_MIGRATE = (%+v, %v)", esLeg1, err)
	}

	// Brand-new player starts migrated with 10,000 Zack Cash and MigrationEligible=false.
	freshKey := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x8D}, 32))
	fresh := signIn(t, r.TcpAddr, w.srvPub, freshKey, "FRESH", nil)
	seq = fresh.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	esFresh, err := wire.UnmarshalEconomyState(fresh.until(wire.TypeEconomyState, nil).Body)
	if err != nil || esFresh.Req != seq || esFresh.Flags != wire.EconomyFlagMigrated ||
		esFresh.ZackCash != 10000 || esFresh.Gp0e != 10000 || esFresh.Gp0f != 10000 {
		t.Fatalf("fresh ECONOMY_GET = (%+v, %v)", esFresh, err)
	}

	r.Close()
	checkLog(t, log.String(), r, []string{"LEGACY", "FRESH"}, []string{"signins=2", "players=2 "})
}

func TestE2EHostMigrationCleanAndCrash(t *testing.T) {
	w := newWorld(t)
	st, err := app.LoadSettings(w.settings)
	if err != nil {
		t.Fatal(err)
	}
	st.RoomCap = 4
	st.RoomExpiryS = 10
	log := &syncBuf{}
	r, err := app.Start(st, log)
	if err != nil {
		t.Fatal(err)
	}
	defer r.Close()
	udpSrv, err := net.ResolveUDPAddr("udp4", r.UdpAddr)
	if err != nil {
		t.Fatal(err)
	}

	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x1A}, 32))
	keyB := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x2B}, 32))
	keyC := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x3C}, 32))
	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "KASUMI", nil)
	b := signIn(t, r.TcpAddr, w.srvPub, keyB, "HAYATE", nil)
	c := signIn(t, r.TcpAddr, w.srvPub, keyC, "AYANE", nil)
	ua, ub, uc := newUcli(t), newUcli(t), newUcli(t)
	ua.hello(udpSrv, a.w.Number, a.w.UdpTicket)
	ub.hello(udpSrv, b.w.Number, b.w.UdpTicket)
	uc.hello(udpSrv, c.w.Number, c.w.UdpTicket)

	sid := [8]byte{'M', 'I', 'G', 'R', 1, 2, 3, 4}
	seq := a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 4, Record: []byte("recA"), Qos: []byte("qA")}.Marshal())
	rc, _ := wire.UnmarshalRoomCreated(a.until(wire.TypeRoomCreated, nil).Body)
	if rc.Req != seq || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED %+v", rc)
	}
	tok := rc.Token
	b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	b.until(wire.TypeRoomJoined, nil)
	c.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	c.until(wire.TypeRoomJoined, nil)

	relayBC := func(tag string) {
		t.Helper()
		dg := wire.Relay{Token: tok, From: b.w.Number, To: c.w.Number, Chan: 0, Payload: []byte(tag)}.Marshal()
		if _, err := ub.conn.WriteToUDP(dg, udpSrv); err != nil {
			t.Fatal(err)
		}
		if got := uc.read(); !bytes.Equal(got, dg) {
			t.Fatalf("%s: C got %x, want %x", tag, got, dg)
		}
	}
	relayBC("before-delete")

	// Clean host departure: A deletes room -> B and C keep relaying seamlessly while hostAbsent.
	delSeq := a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sid}.Marshal())
	if ak, _ := wire.UnmarshalAck(a.until(wire.TypeAck, nil).Body); ak.Req != delSeq || ak.Status != 0 {
		t.Fatalf("A delete ACK %+v", ak)
	}
	mb := mustMembers(t, b.until(wire.TypeMembers, func(f wire.Frame) bool {
		m := mustMembers(t, f)
		return len(m.Members) == 2 && m.Members[0].Flags == 0
	}))
	if mb.Token != tok {
		t.Fatalf("hostAbsent token %x != %x", mb.Token, tok)
	}
	relayBC("during-host-absent")

	// B claims host in place: same sid & token, B becomes host, UDP relay continues, A can see B's room via ROOM_SEARCH.
	clSeq := b.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sid, PublicSlots: 4, Record: []byte("recB"), Qos: []byte("qB")}.Marshal())
	mbHost := mustMembers(t, b.until(wire.TypeMembers, func(f wire.Frame) bool {
		m := mustMembers(t, f)
		return len(m.Members) == 2 && m.Members[0].Number == b.w.Number && m.Members[0].Flags == 1
	}))
	if mbHost.Token != tok {
		t.Fatalf("post-claim token %x != %x", mbHost.Token, tok)
	}
	rc2, _ := wire.UnmarshalRoomCreated(b.until(wire.TypeRoomCreated, nil).Body)
	if rc2.Req != clSeq || rc2.Status != 0 || rc2.Token != tok {
		t.Fatalf("B ROOM_CLAIM reply %+v, want status 0 tok %x", rc2, tok)
	}
	relayBC("after-claim")

	srSeq := a.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 10}.Marshal())
	rl, _ := wire.UnmarshalRoomList(a.until(wire.TypeRoomList, nil).Body)
	if rl.Req != srSeq || len(rl.Rooms) != 1 || rl.Rooms[0].Sid != sid || rl.Rooms[0].HostNumber != b.w.Number {
		t.Fatalf("A ROOM_SEARCH after B claim = %+v", rl)
	}

	// Phase 2: Unclean host crash / expiry (B stops heartbeating for RoomExpiryS=10s).
	// A rejoins sid so A and C remain together when B expires.
	a.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	a.until(wire.TypeRoomJoined, nil)
	relayAC := func(tag string) {
		t.Helper()
		dg := wire.Relay{Token: tok, From: a.w.Number, To: c.w.Number, Chan: 0, Payload: []byte(tag)}.Marshal()
		if _, err := ua.conn.WriteToUDP(dg, udpSrv); err != nil {
			t.Fatal(err)
		}
		if got := uc.read(); !bytes.Equal(got, dg) {
			t.Fatalf("%s: C got %x, want %x", tag, got, dg)
		}
	}
	relayAC("before-host-crash")

	untilWithin := func(cl *tcli, typ uint8, wait time.Duration, ok func(wire.Frame) bool) wire.Frame {
		t.Helper()
		deadline := time.After(wait)
		for {
			select {
			case f, open := <-cl.frames:
				if !open {
					t.Fatalf("%s: connection closed waiting for type %d", cl.name, typ)
				}
				if f.Type == typ && (ok == nil || ok(f)) {
					return f
				}
			case <-deadline:
				t.Fatalf("%s: no matching frame type %d within %v", cl.name, typ, wait)
			}
		}
	}

	// B never heartbeats -> Expire() evicts B after RoomExpiryS=10s:
	// B gets ROOM_GONE(ReasonExpired); A and C stay in sid (hostAbsent, same token) and keep relaying UDP.
	rgFrame := untilWithin(b, wire.TypeRoomGone, 15*time.Second, nil)
	rg, err := wire.UnmarshalRoomGone(rgFrame.Body)
	if err != nil || rg.Sid != sid || rg.Reason != rooms.ReasonExpired {
		t.Fatalf("evicted host B ROOM_GONE = (%+v, %v), want sid %x reason %d", rg, err, sid, rooms.ReasonExpired)
	}
	ma := mustMembers(t, untilWithin(a, wire.TypeMembers, 5*time.Second, func(f wire.Frame) bool {
		m := mustMembers(t, f)
		return len(m.Members) == 2 && m.Members[0].Flags == 0 && m.Members[1].Flags == 0
	}))
	if ma.Token != tok {
		t.Fatalf("crash hostAbsent token %x != %x", ma.Token, tok)
	}
	relayAC("during-crash-host-absent")

	// C claims host in place after B's crash: same sid & token, UDP relay continues.
	clSeq2 := c.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sid, PublicSlots: 4, Record: []byte("recC"), Qos: []byte("qC")}.Marshal())
	mcHost := mustMembers(t, c.until(wire.TypeMembers, func(f wire.Frame) bool {
		m := mustMembers(t, f)
		return len(m.Members) == 2 && m.Members[0].Number == c.w.Number && m.Members[0].Flags == 1
	}))
	if mcHost.Token != tok {
		t.Fatalf("post-crash-claim token %x != %x", mcHost.Token, tok)
	}
	rc3, _ := wire.UnmarshalRoomCreated(c.until(wire.TypeRoomCreated, nil).Body)
	if rc3.Req != clSeq2 || rc3.Status != 0 || rc3.Token != tok {
		t.Fatalf("C ROOM_CLAIM reply %+v, want status 0 tok %x", rc3, tok)
	}
	relayAC("after-crash-claim")
}

// Review Focus #1: Private slot enforcement end-to-end over 4 live TCP clients:
// A hosts pub=2, priv=2 (room_cap=4); B joins a public slot (2/2 public full);
// C (uninvited stranger) cannot see the room in ROOM_SEARCH, gets Full on ROOM_LOOKUP
// and ROOM_JOIN; non-host B invites friend D; D gets FRIEND_INVITE_PUSH + HasInvite,
// passes ROOM_LOOKUP, and joins into a private slot while C remains blocked.
func TestE2EPrivateSlotEnforcement(t *testing.T) {
	w := newWorld(t)
	body := fmt.Sprintf(`{"listen_tcp": "127.0.0.1:0", "listen_udp": "127.0.0.1:0", "data_dir": "data", "key_file": "server.key",
 "room_cap": 4, "builds": [{"id": %q, "refuse_text": ""}]}`, e2eBuild)
	if err := os.WriteFile(w.settings, []byte(body), 0o600); err != nil {
		t.Fatal(err)
	}
	log := &syncBuf{}
	r, _ := w.start(log)
	defer r.Close()

	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x11}, 32))
	keyB := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x22}, 32))
	keyC := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x33}, 32))
	keyD := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x44}, 32))

	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "ALPHA", nil)
	b := signIn(t, r.TcpAddr, w.srvPub, keyB, "BRAVO", nil)
	c := signIn(t, r.TcpAddr, w.srvPub, keyC, "CHARLIE", nil)
	d := signIn(t, r.TcpAddr, w.srvPub, keyD, "DELTA", nil)

	// B and D sync friends and become friends.
	for _, cl := range []*tcli{b, d} {
		seq := cl.send(wire.TypeFriendsSync, wire.FriendsSync{}.Marshal())
		st, err := wire.UnmarshalFriendsState(cl.until(wire.TypeFriendsState, nil).Body)
		if err != nil || st.Req != seq {
			t.Fatalf("%s FRIENDS_STATE = (%+v, %v)", cl.name, st, err)
		}
	}
	seq := b.send(wire.TypeFriendAction, wire.FriendAction{Op: wire.FriendActionReqByName, TargetName: "DELTA"}.Marshal())
	far, err := wire.UnmarshalFriendActionResult(b.until(wire.TypeFriendActionResult, nil).Body)
	if err != nil || far.Req != seq || far.Status != wire.FriendActionStatusOk {
		t.Fatalf("B ReqByName DELTA = (%+v, %v)", far, err)
	}
	evD, err := wire.UnmarshalFriendEventPush(d.until(wire.TypeFriendEventPush, nil).Body)
	if err != nil || evD.Event != wire.FriendEventReqReceived || evD.Number != b.w.Number {
		t.Fatalf("D ReqReceived = (%+v, %v)", evD, err)
	}
	seq = d.send(wire.TypeFriendAction, wire.FriendAction{Op: wire.FriendActionAccept, TargetNumber: b.w.Number}.Marshal())
	farD, err := wire.UnmarshalFriendActionResult(d.until(wire.TypeFriendActionResult, nil).Body)
	if err != nil || farD.Req != seq || farD.Status != wire.FriendActionStatusOk {
		t.Fatalf("D Accept BRAVO = (%+v, %v)", farD, err)
	}
	// Drain mutual presence & event pushes.
	_, _ = wire.UnmarshalFriendPresencePush(d.until(wire.TypeFriendPresencePush, nil).Body)
	_, _ = wire.UnmarshalFriendEventPush(b.until(wire.TypeFriendEventPush, nil).Body)
	_, _ = wire.UnmarshalFriendPresencePush(b.until(wire.TypeFriendPresencePush, nil).Body)

	// A hosts pub=2, priv=2.
	sid := [8]byte{'P', 'R', 'I', 'V', 0, 0, 0, 1}
	rec, err := wire.EncodeRecord(map[string]string{
		"filled_public":  "1",
		"open_public":    "1",
		"filled_private": "0",
		"open_private":   "2",
	})
	if err != nil {
		t.Fatal(err)
	}
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 2, PrivateSlots: 2, Record: rec, Qos: []byte("q")}.Marshal())
	rc, err := wire.UnmarshalRoomCreated(a.until(wire.TypeRoomCreated, nil).Body)
	if err != nil || rc.Req != seq || rc.Status != 0 {
		t.Fatalf("A ROOM_CREATED = (%+v, %v)", rc, err)
	}

	// B searches and joins a public slot (now pub 2/2, priv 0/2).
	seq = b.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 10}.Marshal())
	rl, err := wire.UnmarshalRoomList(b.until(wire.TypeRoomList, nil).Body)
	if err != nil || rl.Req != seq || len(rl.Rooms) != 1 || rl.Rooms[0].Sid != sid {
		t.Fatalf("B ROOM_SEARCH = (%+v, %v), want A's room", rl, err)
	}
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	rjB, err := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body)
	if err != nil || rjB.Req != seq || rjB.Status != rooms.StatusDone {
		t.Fatalf("B ROOM_JOIN = (%+v, %v), want StatusDone", rjB, err)
	}
	// D sees B's live room presence with pub=2/2, priv=0/2.
	peD, err := wire.UnmarshalFriendPresencePush(d.until(wire.TypeFriendPresencePush, nil).Body)
	if err != nil || peD.Entry.Number != b.w.Number || peD.Entry.Sid != sid ||
		peD.Entry.PubSlots != 2 || peD.Entry.PrivSlots != 2 || peD.Entry.FilledPub != 2 || peD.Entry.FilledPriv != 0 || peD.Entry.EffectiveCap != 4 {
		t.Fatalf("D presence push after B join = (%+v, %v)", peD, err)
	}

	// C (uninvited stranger): ROOM_SEARCH lists the room, ROOM_LOOKUP returns Full, ROOM_JOIN returns StatusFull.
	seq = c.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 10}.Marshal())
	rlC, err := wire.UnmarshalRoomList(c.until(wire.TypeRoomList, nil).Body)
	if err != nil || rlC.Req != seq || len(rlC.Rooms) != 1 || rlC.Rooms[0].Sid != sid || rlC.Rooms[0].Filled != 2 {
		t.Fatalf("C ROOM_SEARCH = (%+v, %v), want A's room (public slots taken)", rlC, err)
	}
	seq = c.send(wire.TypeRoomLookup, wire.RoomLookup{Sid: sid}.Marshal())
	lrC, err := wire.UnmarshalRoomLookupResult(c.until(wire.TypeRoomLookupResult, nil).Body)
	if err != nil || lrC.Req != seq || lrC.Status != wire.RoomLookupStatusFull || lrC.Room != nil ||
		lrC.PubSlots != 2 || lrC.PrivSlots != 2 || lrC.FilledPub != 2 || lrC.FilledPriv != 0 || lrC.EffectiveCap != 4 {
		t.Fatalf("C ROOM_LOOKUP = (%+v, %v), want Full", lrC, err)
	}
	seq = c.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	rjC, err := wire.UnmarshalRoomJoined(c.until(wire.TypeRoomJoined, nil).Body)
	if err != nil || rjC.Req != seq || rjC.Status != rooms.StatusFull {
		t.Fatalf("C ROOM_JOIN = (%+v, %v), want StatusFull (%d)", rjC, err, rooms.StatusFull)
	}

	// Non-host B invites friend D.
	seq = b.send(wire.TypeFriendInvite, wire.FriendInvite{Sid: sid, TargetNumber: d.w.Number}.Marshal())
	invRes, err := wire.UnmarshalFriendInviteResult(b.until(wire.TypeFriendInviteResult, nil).Body)
	if err != nil || invRes.Req != seq || invRes.Status != wire.FriendInviteStatusOk || invRes.SentCount != 1 {
		t.Fatalf("B->D FRIEND_INVITE = (%+v, %v)", invRes, err)
	}
	invPush, err := wire.UnmarshalFriendInvitePush(d.until(wire.TypeFriendInvitePush, nil).Body)
	if err != nil || invPush.Invite.Sid != sid || invPush.Invite.InviterNumber != b.w.Number ||
		invPush.Invite.FilledPub != 2 || invPush.Invite.FilledPriv != 0 {
		t.Fatalf("D FRIEND_INVITE_PUSH = (%+v, %v)", invPush, err)
	}
	peDInv, err := wire.UnmarshalFriendPresencePush(d.until(wire.TypeFriendPresencePush, nil).Body)
	if err != nil || peDInv.Entry.Flags&wire.FriendFlagHasInvite == 0 {
		t.Fatalf("D HasInvite presence push = (%+v, %v)", peDInv, err)
	}

	// D performs ROOM_LOOKUP -> Ok with HasInvite + Room, then ROOM_JOIN -> succeeds into private slot!
	seq = d.send(wire.TypeRoomLookup, wire.RoomLookup{Sid: sid}.Marshal())
	lrD, err := wire.UnmarshalRoomLookupResult(d.until(wire.TypeRoomLookupResult, nil).Body)
	if err != nil || lrD.Req != seq || lrD.Status != wire.RoomLookupStatusOk ||
		lrD.Flags&wire.LookupFlagHasRoom == 0 || lrD.Flags&wire.LookupFlagHasInvite == 0 || lrD.Room == nil {
		t.Fatalf("D ROOM_LOOKUP = (%+v, %v), want Ok with HasRoom+HasInvite", lrD, err)
	}
	seq = d.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	md := mustMembers(t, d.until(wire.TypeMembers, func(f wire.Frame) bool { return len(mustMembers(t, f).Members) == 3 }))
	if md.Sid != sid || md.Token != rc.Token {
		t.Fatalf("D MEMBERS = %+v", md)
	}
	rjD, err := wire.UnmarshalRoomJoined(d.until(wire.TypeRoomJoined, nil).Body)
	if err != nil || rjD.Req != seq || rjD.Status != rooms.StatusDone || rjD.Token != rc.Token {
		t.Fatalf("D ROOM_JOIN = (%+v, %v), want StatusDone", rjD, err)
	}

	// Verify B receives updated presence for D showing pub=2/2, priv=1/2.
	peBForD, err := wire.UnmarshalFriendPresencePush(b.until(wire.TypeFriendPresencePush, func(f wire.Frame) bool {
		p, err := wire.UnmarshalFriendPresencePush(f.Body)
		return err == nil && p.Entry.Number == d.w.Number && p.Entry.FilledPriv == 1
	}).Body)
	if err != nil || peBForD.Entry.FilledPub != 2 || peBForD.Entry.FilledPriv != 1 || peBForD.Entry.EffectiveCap != 4 {
		t.Fatalf("B presence push for D = (%+v, %v)", peBForD, err)
	}

	// C is STILL refused on ROOM_JOIN even with 1 private slot left.
	seq = c.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	rjC2, err := wire.UnmarshalRoomJoined(c.until(wire.TypeRoomJoined, nil).Body)
	if err != nil || rjC2.Req != seq || rjC2.Status != rooms.StatusFull {
		t.Fatalf("C second ROOM_JOIN = (%+v, %v), want StatusFull", rjC2, err)
	}

	r.Close()
	checkLog(t, log.String(), r, []string{"ALPHA", "BRAVO", "CHARLIE", "DELTA"}, []string{"signins=4", "room_join_refused_full=2"})
}

func TestE2EPreJoinProbeConnTypeAndRejoin(t *testing.T) {
	w := newWorld(t)
	log := &syncBuf{}
	r, udpSrv := w.start(log)
	defer r.Close()

	keyA := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xD1}, 32))
	keyB := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0xD2}, 32))
	a := signIn(t, r.TcpAddr, w.srvPub, keyA, "KASUMI", nil)
	b := signIn(t, r.TcpAddr, w.srvPub, keyB, "AYANE", nil)
	ua, ub := newUcli(t), newUcli(t)
	ua.hello(udpSrv, a.w.Number, a.w.UdpTicket)
	ub.hello(udpSrv, b.w.Number, b.w.UdpTicket)

	// Set connection types: A=wired, B=wifi.
	seq := a.send(wire.TypeConnTypeSet, wire.ConnTypeSet{ConnType: wire.ConnWired}.Marshal())
	if st := ackStatus(t, a.until(wire.TypeAck, nil), seq); st != 0 {
		t.Fatalf("A CONN_TYPE_SET = %d", st)
	}
	seq = b.send(wire.TypeConnTypeSet, wire.ConnTypeSet{ConnType: wire.ConnWifi}.Marshal())
	if st := ackStatus(t, b.until(wire.TypeAck, nil), seq); st != 0 {
		t.Fatalf("B CONN_TYPE_SET = %d", st)
	}

	// Host A creates a room with Max Ping = 100 ms.
	sid := [8]byte{'M', 'A', 'X', 'P', 1}
	rec, err := wire.EncodeRecord(map[string]string{"rpo_max_ping": "100"})
	if err != nil {
		t.Fatal(err)
	}
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 2, PrivateSlots: 0, Record: rec}.Marshal())
	rc, err := wire.UnmarshalRoomCreated(a.until(wire.TypeRoomCreated, nil).Body)
	if err != nil || rc.Req != seq || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED = (%+v, %v)", rc, err)
	}

	// Plain ROOM_JOIN returns StatusProbeRequired (12).
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	rj0, err := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body)
	if err != nil || rj0.Req != seq || rj0.Status != wire.StatusProbeRequired {
		t.Fatalf("plain ROOM_JOIN = (%+v, %v), want StatusProbeRequired (12)", rj0, err)
	}

	// B requests a pre-join probe permit; server returns A's UDP endpoint + token.
	seq = b.send(wire.TypeRoomProbeReq, wire.RoomProbeReq{Sid: sid}.Marshal())
	pg, err := wire.UnmarshalRoomProbeGrant(b.until(wire.TypeRoomProbeGrant, nil).Body)
	if err != nil || pg.Req != seq || pg.Status != 0 || pg.MaxPingMs != 100 ||
		pg.HostNumber != a.w.Number || pg.HostIp != [4]byte{127, 0, 0, 1} || pg.HostPort != ua.port() || pg.ProbeToken == ([16]byte{}) {
		t.Fatalf("ROOM_PROBE_GRANT = (%+v, %v)", pg, err)
	}

	// Real UDP PreProbe (with spoofed peer_ip/peer_port) is stamped by udpside and relayed to A.
	pp := wire.PreProbe{
		ProbeToken: pg.ProbeToken,
		From:       b.w.Number,
		To:         a.w.Number,
		Id:         0,
		TMs:        555,
		PeerIp:     [4]byte{8, 8, 8, 8},
		PeerPort:   12345,
	}.Marshal()
	if _, err := ub.conn.WriteToUDP(pp, udpSrv); err != nil {
		t.Fatal(err)
	}
	gotProbe, err := wire.UnmarshalPreProbe(ua.read())
	if err != nil || gotProbe.PeerIp != [4]byte{127, 0, 0, 1} || gotProbe.PeerPort != ub.port() {
		t.Fatalf("relayed PreProbe = (%+v, %v), want 127.0.0.1:%d", gotProbe, err, ub.port())
	}

	// A replies PrePong through server -> B receives it.
	pong := wire.PrePong{ProbeToken: pg.ProbeToken, From: a.w.Number, To: b.w.Number, Id: 0, TMs: 555}.Marshal()
	if _, err := ua.conn.WriteToUDP(pong, udpSrv); err != nil {
		t.Fatal(err)
	}
	gotPong, err := wire.UnmarshalPrePong(ub.read())
	if err != nil || gotPong.ProbeToken != pg.ProbeToken || gotPong.From != a.w.Number || gotPong.To != b.w.Number {
		t.Fatalf("relayed PrePong = (%+v, %v)", gotPong, err)
	}

	// B admits via direct path=2 with 0 ms RTT (Controller Ruling).
	seq = b.send(wire.TypeRoomJoinPing, wire.RoomJoinPing{Sid: sid, ProbeToken: pg.ProbeToken, MeasuredRttMs: 0, Path: 2}.Marshal())
	mb := mustMembers(t, b.until(wire.TypeMembers, func(f wire.Frame) bool { return len(mustMembers(t, f).Members) == 2 }))
	if mb.Members[0].Flags != (wire.MemberFlagHost|(wire.ConnWired<<wire.MemberFlagConnShift)) ||
		mb.Members[1].Flags != (wire.ConnWifi<<wire.MemberFlagConnShift) {
		t.Fatalf("MEMBERS conn flags = (%02x, %02x), want (0x03, 0x04)", mb.Members[0].Flags, mb.Members[1].Flags)
	}
	rj, err := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body)
	if err != nil || rj.Req != seq || rj.Status != 0 || rj.Token != rc.Token {
		t.Fatalf("ROOM_JOIN_PING = (%+v, %v)", rj, err)
	}

	// B leaves, permit replay fails with StatusProbeRequired (12), wrong ROOM_REJOIN fails, right ROOM_REJOIN succeeds.
	seq = b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sid}.Marshal())
	if st := ackStatus(t, b.until(wire.TypeAck, nil), seq); st != 0 {
		t.Fatalf("ROOM_LEAVE = %d", st)
	}
	seq = b.send(wire.TypeRoomJoinPing, wire.RoomJoinPing{Sid: sid, ProbeToken: pg.ProbeToken, MeasuredRttMs: 0, Path: 2}.Marshal())
	rjReplay, _ := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body)
	if rjReplay.Req != seq || rjReplay.Status != wire.StatusProbeRequired {
		t.Fatalf("permit replay = %+v, want StatusProbeRequired (12)", rjReplay)
	}
	wrongTok := rc.Token
	wrongTok[15] ^= 0xFF
	seq = b.send(wire.TypeRoomRejoin, wire.RoomRejoin{Sid: sid, Token: wrongTok}.Marshal())
	rjWrong, _ := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body)
	if rjWrong.Req != seq || rjWrong.Status != rooms.StatusRefused {
		t.Fatalf("wrong ROOM_REJOIN = %+v, want StatusRefused (2)", rjWrong)
	}
	seq = b.send(wire.TypeRoomRejoin, wire.RoomRejoin{Sid: sid, Token: rc.Token}.Marshal())
	_ = mustMembers(t, b.until(wire.TypeMembers, func(f wire.Frame) bool { return len(mustMembers(t, f).Members) == 2 }))
	rjRejoin, _ := wire.UnmarshalRoomJoined(b.until(wire.TypeRoomJoined, nil).Body)
	if rjRejoin.Req != seq || rjRejoin.Status != 0 || rjRejoin.Token != rc.Token {
		t.Fatalf("right ROOM_REJOIN = %+v", rjRejoin)
	}

	r.Close()
	checkLog(t, log.String(), r, []string{"KASUMI", "AYANE"}, []string{"signins=2", "room_join_refused_probe_required=2"})
}

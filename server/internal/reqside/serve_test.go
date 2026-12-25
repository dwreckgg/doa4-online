package reqside

import (
	"bytes"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/binary"
	"errors"
	"io"
	"net"
	"net/netip"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"d4ro/internal/economy"
	"d4ro/internal/limits"
	"d4ro/internal/matches"
	"d4ro/internal/promos"
	"d4ro/internal/rooms"
	"d4ro/internal/stats"
	"d4ro/internal/store"
	"d4ro/internal/wire"
)

// ---- the serve loop's test environment -------------------------------------------
//
// Connections are net.Pipe pairs handed to Serve through a listener of our own:
// a pipe write blocks until the other end reads, so "a client that never
// reads" stalls the server's write at once, and every server-side write can be
// recorded and held (recConn). The clock is the handshake tests' fakeClock:
// Advance runs due timers in the calling goroutine, so every client reads in
// its own goroutine (sclient) and a timer that queues frames never waits on
// the test.

type pipeListener struct {
	ch   chan net.Conn
	done chan struct{}
	once sync.Once
}

func (l *pipeListener) Accept() (net.Conn, error) {
	select {
	case c := <-l.ch:
		return c, nil
	case <-l.done:
		return nil, net.ErrClosed
	}
}
func (l *pipeListener) Close() error   { l.once.Do(func() { close(l.done) }); return nil }
func (l *pipeListener) Addr() net.Addr { return &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1), Port: 7400} }

// event is one server-side write, recorded when it starts and when it returns.
type event struct {
	conn string
	typ  uint8
	end  bool
}

type recorder struct {
	mu  sync.Mutex
	evs []event
}

func (r *recorder) add(e event) { r.mu.Lock(); r.evs = append(r.evs, e); r.mu.Unlock() }

func (r *recorder) mark() int { r.mu.Lock(); defer r.mu.Unlock(); return len(r.evs) }

// index of the first event at or after from matching, or -1.
func (r *recorder) index(from int, conn string, typ uint8, end bool) int {
	r.mu.Lock()
	defer r.mu.Unlock()
	for i := from; i < len(r.evs); i++ {
		if e := r.evs[i]; e.conn == conn && e.typ == typ && e.end == end {
			return i
		}
	}
	return -1
}

// recConn is the server's end of a pipe: it records each frame write, can
// hold one before it starts, and records Close.
type recConn struct {
	net.Conn
	name    string
	rec     *recorder
	remote  net.Addr
	hold    atomic.Pointer[func(typ uint8)] // called before a write starts
	closed  chan struct{}
	closeMu sync.Once
}

func (c *recConn) RemoteAddr() net.Addr { return c.remote }
func (c *recConn) Write(b []byte) (int, error) {
	typ := uint8(0)
	if len(b) > 4 {
		typ = b[4]
	}
	if h := c.hold.Load(); h != nil {
		(*h)(typ)
	}
	c.rec.add(event{c.name, typ, false})
	n, err := c.Conn.Write(b)
	c.rec.add(event{c.name, typ, true})
	return n, err
}
func (c *recConn) Close() error {
	c.closeMu.Do(func() { close(c.closed) })
	return c.Conn.Close()
}
func (c *recConn) isClosed() bool {
	select {
	case <-c.closed:
		return true
	default:
		return false
	}
}

// countLog is a Logger that keeps what it was given.
type countLog struct {
	mu     sync.Mutex
	counts map[string]int
	errs   []string
}

func (l *countLog) Count(name string, n int) { l.mu.Lock(); l.counts[name] += n; l.mu.Unlock() }
func (l *countLog) Error(where string, err error) {
	l.mu.Lock()
	l.errs = append(l.errs, where+": "+err.Error())
	l.mu.Unlock()
}
func (l *countLog) get(name string) int { l.mu.Lock(); defer l.mu.Unlock(); return l.counts[name] }

type senv struct {
	*env
	dir   string
	srv   *Server
	ln    *pipeListener
	rec   *recorder
	log   *countLog
	eps   sync.Map // number -> netip.AddrPort (the fake UDP side's endpoints)
	ended chan uint32
	port  int
}

// newServeEnv starts a Server over the pipe listener. Rooms never expire and
// the idle limits are a day unless mod changes them.
func newServeEnv(t *testing.T, mod func(*ServeConfig)) *senv {
	t.Helper()
	e := newEnv(t)
	dir := t.TempDir()
	st, err := store.Open(dir, e.clk.Now)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { st.Close() })
	e.st = st
	se := &senv{env: e, dir: dir, rec: &recorder{}, log: &countLog{counts: map[string]int{}}, ended: make(chan uint32, 64)}
	cfg := ServeConfig{
		Handshake: e.cfg,
		Store:     st,
		Rooms:     rooms.Config{Expiry: 24 * time.Hour},
		Tcp:       TcpLimits{Idle: 48 * time.Hour, PingAfter: 24 * time.Hour, WriteStall: 7 * time.Second},
		Log:       se.log,
	}
	if mod != nil {
		mod(&cfg)
	}
	srv, err := NewServer(cfg)
	if err != nil {
		t.Fatal(err)
	}
	srv.hookEnded = func(n uint32) { se.ended <- n }
	srv.SetEndpoint(func(n uint32) (netip.AddrPort, bool) {
		v, ok := se.eps.Load(n)
		if !ok {
			return netip.AddrPort{}, false
		}
		return v.(netip.AddrPort), true
	})
	se.srv = srv
	se.ln = &pipeListener{ch: make(chan net.Conn), done: make(chan struct{})}
	go srv.Serve(se.ln)
	t.Cleanup(func() { se.ln.Close(); srv.Close() })
	return se
}

// dial hands the server a new pipe and returns the client end and the server end.
func (se *senv) dial(name string) (net.Conn, *recConn) {
	se.port++
	return se.dialFrom(name, &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1), Port: 40000 + se.port})
}

func (se *senv) dialFrom(name string, remote net.Addr) (net.Conn, *recConn) {
	cEnd, sEnd := net.Pipe()
	rc := &recConn{Conn: sEnd, name: name, rec: se.rec, closed: make(chan struct{}), remote: remote}
	se.ln.ch <- rc
	se.t.Cleanup(func() { cEnd.Close() })
	return cEnd, rc
}

// sclient is a signed-in test client whose frames are read by a goroutine.
type sclient struct {
	*client
	se     *senv
	w      wire.Welcome
	srvEnd *recConn
	frames chan wire.Frame
	rerr   chan error
}

type signOpt struct {
	player  ed25519.PrivateKey // nil: the seed's own key
	hasFp   uint8
	fp      [32]byte
	noReads bool     // do not start the reader goroutine
	remote  net.Addr // nil: 127.0.0.1 with a new port (se.dial)
	build   string   // "": buildServed
}

func (se *senv) signIn(name string, seed byte, o signOpt) *sclient {
	se.t.Helper()
	var conn net.Conn
	var rc *recConn
	if o.remote != nil {
		conn, rc = se.dialFrom(name, o.remote)
	} else {
		conn, rc = se.dial(name)
	}
	c := newClient(se.t, conn, seed)
	if o.player != nil {
		c.player = o.player
	}
	build := buildServed
	if o.build != "" {
		build = o.build
	}
	c.sendHello(wire.Proto, build)
	c.readChallenge(se.srvPub)
	c.sendSignin(signinOpt{name: name, hasFp: o.hasFp, fp: o.fp})
	sc := &sclient{client: c, se: se, w: c.readWelcome(), srvEnd: rc, frames: make(chan wire.Frame, 512), rerr: make(chan error, 1)}
	// The client holds WELCOME before the server's goroutine has stopped the
	// handshake timer and registered the session: wait for the registration
	// (the ticket is set after both), or a clock move could fire that timer.
	se.waitFor("the session's registration", func() bool {
		tk, ok := se.srv.Ticket(sc.w.Number)
		return ok && tk == sc.w.UdpTicket
	})
	// run arms the idle timer after register, the signins counter and the
	// writer start: wait for it too, or a clock move in that gap arms the
	// timer from the moved clock (SL-T5g). No player, no connection or a dead
	// connection (armIdle does not arm one) is armed enough.
	se.waitFor("the session's idle timer", func() bool {
		se.srv.mu.Lock()
		p := se.srv.players[sc.w.Number]
		if p == nil || p.cur == nil {
			se.srv.mu.Unlock()
			return true
		}
		cur := p.cur
		se.srv.mu.Unlock()
		select {
		case <-cur.dead:
			return true
		default:
		}
		cur.idleMu.Lock()
		armed := cur.idleStop != nil
		cur.idleMu.Unlock()
		return armed
	})
	if !o.noReads {
		sc.startReading()
	}
	return sc
}

// waitFor polls cond (a sync point with the server's goroutines, not a clock).
func (se *senv) waitFor(what string, cond func() bool) {
	se.t.Helper()
	deadline := time.Now().Add(5 * time.Second)
	for !cond() {
		if time.Now().After(deadline) {
			se.t.Fatalf("not reached within 5 s: %s", what)
		}
		time.Sleep(time.Millisecond)
	}
}

// settle waits until exactly n frame writes are in progress: a write the
// client has read may not yet have stopped its stall timer.
func (se *senv) settle(n int64) {
	se.t.Helper()
	se.waitFor("writes settled", func() bool { return se.srv.writing.Load() == n })
}

// advance moves the clock once no write is in progress.
func (se *senv) advance(d time.Duration) {
	se.t.Helper()
	se.settle(0)
	se.clk.Advance(d)
}

func (c *sclient) startReading() {
	go func() {
		for {
			f, err := wire.ReadFrame(c.conn, c.key[:], wire.DirServer, c.recvSeq+1)
			if err != nil {
				c.rerr <- err
				close(c.frames)
				return
			}
			c.recvSeq++
			c.frames <- f
		}
	}()
}

// send writes one request and returns its seq.
func (c *sclient) send(typ uint8, body []byte) uint32 {
	c.t.Helper()
	c.sendSeq++
	if err := wire.WriteFrame(c.conn, c.key[:], wire.DirClient, wire.Frame{Type: typ, Seq: c.sendSeq, Body: body}); err != nil {
		c.t.Fatalf("write type %d: %v", typ, err)
	}
	return c.sendSeq
}

// next returns the next frame (the 5 s real-time bound only stops a hung test).
func (c *sclient) next() wire.Frame {
	c.t.Helper()
	select {
	case f, ok := <-c.frames:
		if !ok {
			c.t.Fatalf("connection closed (%v), want a frame", <-c.rerr)
		}
		return f
	case <-time.After(5 * time.Second):
		c.t.Fatalf("no frame within 5 s")
	}
	return wire.Frame{}
}

func (c *sclient) expect(typ uint8) wire.Frame {
	c.t.Helper()
	f := c.next()
	if f.Type != typ {
		c.t.Fatalf("got frame type %d, want %d", f.Type, typ)
	}
	return f
}

// sentinel sends a PING and requires the very next frame to be its PONG:
// nothing else was queued for this client before it.
func (c *sclient) sentinel(what string) {
	c.t.Helper()
	seq := c.send(wire.TypePing, nil)
	f := c.next()
	if f.Type != wire.TypePong {
		c.t.Fatalf("%s: got frame type %d before the sentinel PONG", what, f.Type)
	}
	if p, _ := wire.UnmarshalPong(f.Body); p.Req != seq {
		c.t.Fatalf("%s: PONG req %d, want %d", what, p.Req, seq)
	}
}

// wantClosedNoFrame requires the connection to end with no further frame.
func (c *sclient) wantClosedNoFrame(what string) {
	c.t.Helper()
	select {
	case f, ok := <-c.frames:
		if ok {
			c.t.Fatalf("%s: got frame type %d, want the connection closed with nothing sent", what, f.Type)
		}
	case <-time.After(5 * time.Second):
		c.t.Fatalf("%s: connection still open after 5 s", what)
	}
}

func ack(t *testing.T, f wire.Frame, req uint32) uint8 {
	t.Helper()
	if f.Type != wire.TypeAck {
		t.Fatalf("got frame type %d, want ACK", f.Type)
	}
	a, err := wire.UnmarshalAck(f.Body)
	if err != nil || a.Req != req {
		t.Fatalf("ACK %+v %v, want req %d", a, err, req)
	}
	return a.Status
}

func members(t *testing.T, f wire.Frame) wire.Members {
	t.Helper()
	if f.Type != wire.TypeMembers {
		t.Fatalf("got frame type %d, want MEMBERS", f.Type)
	}
	m, err := wire.UnmarshalMembers(f.Body)
	if err != nil {
		t.Fatal(err)
	}
	return m
}

var sidA = [8]byte{'S', 'I', 'D', 'A', 1, 2, 3, 4}

// create makes a room hosted by c and returns its token (after MEMBERS and ROOM_CREATED).
func (c *sclient) create(sid [8]byte) [16]byte {
	c.t.Helper()
	pub := uint8(c.se.srv.rooms.Settings().Cap)
	seq := c.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: pub, Record: []byte("rec"), Qos: []byte("qos")}.Marshal())
	members(c.t, c.next())
	f := c.expect(wire.TypeRoomCreated)
	rc, _ := wire.UnmarshalRoomCreated(f.Body)
	if rc.Req != seq || rc.Status != 0 {
		c.t.Fatalf("ROOM_CREATED %+v, want req %d status 0", rc, seq)
	}
	return rc.Token
}

// join joins sid and returns ROOM_JOINED (MEMBERS read first when status 0).
func (c *sclient) join(sid [8]byte) wire.RoomJoined {
	c.t.Helper()
	seq := c.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	f := c.next()
	if f.Type == wire.TypeMembers {
		f = c.next()
	}
	if f.Type != wire.TypeRoomJoined {
		c.t.Fatalf("got frame type %d, want ROOM_JOINED", f.Type)
	}
	rj, _ := wire.UnmarshalRoomJoined(f.Body)
	if rj.Req != seq {
		c.t.Fatalf("ROOM_JOINED req %d, want %d", rj.Req, seq)
	}
	return rj
}

func i32prop(id uint16, op uint8, v int32) wire.Prop {
	p := wire.Prop{PropId: id, Op: op, Type: 1}
	binary.LittleEndian.PutUint32(p.Raw[:4], uint32(v))
	return p
}

func statsWrite(id byte, xuid uint64, v int32) []byte {
	return wire.StatsWrite{WriteId: [16]byte{id}, Xuid: xuid,
		Views: []wire.View{{ViewId: 7, Props: []wire.Prop{i32prop(3, 0, v)}}}}.Marshal()
}

// ---- the tests ------------------------------------------------------------------

// Every WIRE.md W1 request through a signed-in session returns the reply type
// the table names, carrying the request's seq.
func TestServeEveryRequestType(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})

	// 40 RTT_REPORT: no reply (the next frame is the sentinel's PONG); 41 PING -> 42 PONG.
	a.send(wire.TypeRttReport, wire.RttReport{ServerRttMs: 33}.Marshal())
	a.sentinel("RTT_REPORT")

	// 10 -> 11 (after MEMBERS).
	tok := a.create(sidA)
	if tok == ([16]byte{}) {
		t.Fatalf("ROOM_CREATED token is zero")
	}
	// 12 -> 13: host_rtt_ms is A's report, filled the server's count, total public + private.
	seq := b.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 25}.Marshal())
	f := b.expect(wire.TypeRoomList)
	rl, _ := wire.UnmarshalRoomList(f.Body)
	if rl.Req != seq || len(rl.Rooms) != 1 {
		t.Fatalf("ROOM_LIST %+v, want req %d and one room", rl, seq)
	}
	if r := rl.Rooms[0]; r.Sid != sidA || r.HostNumber != a.w.Number || r.Filled != 1 || r.Total != 2 || r.HostRttMs != 33 ||
		r.Verdict != rooms.VerdictDiffer || string(r.Record) != "rec" || string(r.Qos) != "qos" {
		t.Fatalf("ROOM_LIST entry %+v", r)
	}
	// 14 -> 15 (MEMBERS first).
	if rj := b.join(sidA); rj.Status != 0 || rj.Token != tok {
		t.Fatalf("ROOM_JOINED %+v, want status 0 and the room's token", rj)
	}
	if m := members(t, a.next()); len(m.Members) != 2 {
		t.Fatalf("host MEMBERS after the join holds %d members", len(m.Members))
	}
	// 20, 18, 19 -> 9.
	seq = a.send(wire.TypeRoomHeartbeat, wire.RoomHeartbeat{Sid: sidA, Filled: 2}.Marshal())
	if st := ack(t, a.next(), seq); st != 0 {
		t.Fatalf("HEARTBEAT status %d", st)
	}
	seq = a.send(wire.TypeRoomStart, wire.RoomStart{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != 0 {
		t.Fatalf("START status %d", st)
	}
	seq = b.send(wire.TypeRoomEnd, wire.RoomEnd{Sid: sidA}.Marshal())
	if st := ack(t, b.next(), seq); st != rooms.StatusNotHost {
		t.Fatalf("END by the joiner: status %d, want 6", st)
	}
	seq = a.send(wire.TypeRoomEnd, wire.RoomEnd{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != 0 {
		t.Fatalf("END status %d", st)
	}
	// 30 -> 9, 31 -> 32, 33 -> 34.
	seq = b.send(wire.TypeStatsWrite, statsWrite(1, b.w.Xuid, 1234))
	if st := ack(t, b.next(), seq); st != 0 {
		t.Fatalf("STATS_WRITE own xuid: status %d", st)
	}
	seq = a.send(wire.TypeStatsRead, wire.StatsRead{Xuid: b.w.Xuid, ViewIds: []uint32{7}}.Marshal())
	f = a.expect(wire.TypeStats)
	sv, _ := wire.UnmarshalStats(f.Body)
	if sv.Req != seq || len(sv.Views) != 1 || len(sv.Views[0].Props) != 1 || sv.Views[0].Props[0] != i32prop(3, 0, 1234) {
		t.Fatalf("STATS %+v", sv)
	}
	seq = a.send(wire.TypeBoardRead, wire.BoardRead{ViewId: 7, RatingProp: 3, Rows: 10}.Marshal())
	f = a.expect(wire.TypeBoard)
	bd, _ := wire.UnmarshalBoard(f.Body)
	if bd.Req != seq || bd.Page.Total != 1 || len(bd.Page.Rows) != 1 || bd.Page.Rows[0].Xuid != b.w.Xuid {
		t.Fatalf("BOARD %+v", bd)
	}
	// 16 -> 9 (the joiner leaves; the host gets MEMBERS of one), 17 -> 9.
	seq = b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	if st := ack(t, b.next(), seq); st != 0 {
		t.Fatalf("LEAVE status %d", st)
	}
	if m := members(t, a.next()); len(m.Members) != 1 {
		t.Fatalf("host MEMBERS after the leave holds %d members", len(m.Members))
	}
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != 0 {
		t.Fatalf("DELETE status %d", st)
	}
	a.sentinel("after DELETE")
	b.sentinel("after DELETE")
}

// ROOM_DELETE by the host of a multi-player room keeps the room alive in
// hostAbsent state and sends updated MEMBERS (Host=false) to remaining members
// instead of ROOM_GONE.
func TestDeleteTransitionsMultiPlayerRoomToHostAbsent(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	a.create(sidA)
	b.join(sidA)
	members(t, a.next())
	seq := a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != 0 {
		t.Fatalf("DELETE status %d", st)
	}
	m := members(t, b.next())
	if m.Sid != sidA || len(m.Members) != 1 || m.Members[0].Number != b.w.Number || m.Members[0].Flags != 0 {
		t.Fatalf("B MEMBERS after host delete = %+v, want [B] with flags=0", m)
	}
	b.sentinel("no ROOM_GONE after host departure")
}

// A STATS_WRITE naming the opponent's xuid is refused whole (status 2) even
// while both are in one room; the same write with the writer's own xuid is
// applied (the two differ only in xuid, so only the xuid rule can refuse).
func TestStatsWriteOpponentXuidRefused(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	a.create(sidA)
	b.join(sidA)
	members(t, a.next())
	seq := b.send(wire.TypeStatsWrite, statsWrite(1, a.w.Xuid, 99))
	if st := ack(t, b.next(), seq); st != 2 {
		t.Fatalf("STATS_WRITE naming the opponent: status %d, want 2", st)
	}
	views, err := se.st.ReadViews(a.w.Xuid, []uint32{7})
	if err != nil || len(views) != 1 || len(views[0].Props) != 0 {
		t.Fatalf("the opponent's view after the refused write: %+v %v, want no row", views, err)
	}
	seq = b.send(wire.TypeStatsWrite, statsWrite(2, b.w.Xuid, 99))
	if st := ack(t, b.next(), seq); st != 0 {
		t.Fatalf("the same write with the own xuid: status %d, want 0", st)
	}
}

// Requests over the connection's rate (50/s, burst 100) get ACK 7 carrying
// the request's seq; a token refills at the rate.
func TestRequestRateAck7(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	for i := 1; i <= 100; i++ { // the burst: the 100th is still answered
		seq := a.send(wire.TypePing, nil)
		f := a.next()
		if f.Type != wire.TypePong {
			t.Fatalf("request %d of the burst: got type %d, want PONG", i, f.Type)
		}
		if p, _ := wire.UnmarshalPong(f.Body); p.Req != seq {
			t.Fatalf("PONG req %d, want %d", p.Req, seq)
		}
	}
	seq := a.send(wire.TypePing, nil) // the 101st within the same instant
	if st := ack(t, a.next(), seq); st != StatusRate {
		t.Fatalf("101st request: ACK status %d, want 7", st)
	}
	seq = a.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusRate {
		t.Fatalf("a ROOM_JOIN over the rate: ACK status %d, want 7 (an ACK, not ROOM_JOINED)", st)
	}
	se.advance(20 * time.Millisecond) // one token at 50 a second
	a.sentinel("after one refill")
	seq = a.send(wire.TypePing, nil)
	if st := ack(t, a.next(), seq); st != StatusRate {
		t.Fatalf("second request after one refill: ACK status %d, want 7", st)
	}
	if n := se.log.get("tcp_rate_limited"); n != 3 {
		t.Errorf("tcp_rate_limited = %d, want 3", n)
	}
}

// A successful ROOM_JOIN: on the joiner's connection MEMBERS comes before
// ROOM_JOINED, and the host's MEMBERS write has returned before the joiner's
// ROOM_JOINED write starts. The host's MEMBERS write is held until either the
// joiner's ROOM_JOINED write starts (only wrong code gets there) or 300 ms of
// real time pass (right code always waits that long, then goes on).
func TestJoinMembersBeforeJoined(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	a.create(sidA)

	release := make(chan struct{})
	var once sync.Once
	var byJoined atomic.Bool
	hostHold := func(typ uint8) {
		if typ == wire.TypeMembers {
			select {
			case <-release:
			case <-time.After(300 * time.Millisecond):
				once.Do(func() { close(release) })
			}
		}
	}
	joinerHold := func(typ uint8) {
		if typ == wire.TypeRoomJoined {
			once.Do(func() { byJoined.Store(true); close(release) })
		}
	}
	a.srvEnd.hold.Store(&hostHold)
	b.srvEnd.hold.Store(&joinerHold)
	mark := se.rec.mark()

	b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	if m := members(t, b.next()); len(m.Members) != 2 {
		t.Fatalf("joiner's MEMBERS holds %d", len(m.Members))
	}
	b.expect(wire.TypeRoomJoined)
	if m := members(t, a.next()); len(m.Members) != 2 {
		t.Fatalf("host's MEMBERS holds %d", len(m.Members))
	}
	hostEnd := se.rec.index(mark, "KASUMI", wire.TypeMembers, true)
	joinerMembers := se.rec.index(mark, "HAYATE", wire.TypeMembers, false)
	joinedStart := se.rec.index(mark, "HAYATE", wire.TypeRoomJoined, false)
	if hostEnd < 0 || joinerMembers < 0 || joinedStart < 0 {
		t.Fatalf("events missing: host MEMBERS end %d, joiner MEMBERS %d, ROOM_JOINED %d", hostEnd, joinerMembers, joinedStart)
	}
	if !(joinerMembers < joinedStart) {
		t.Errorf("joiner: ROOM_JOINED (event %d) before MEMBERS (event %d)", joinedStart, joinerMembers)
	}
	if !(hostEnd < joinedStart) || byJoined.Load() {
		t.Errorf("the joiner's ROOM_JOINED write started (event %d) before the host's MEMBERS write returned (event %d)", joinedStart, hostEnd)
	}
}

// debug_delay_ms 3000 with a data_dir under np_runs: ROOM_CREATED and ROOM_LIST
// leave no earlier than 3000 ms of the injected clock; ROOM_JOIN is not held.
func TestDebugDelay(t *testing.T) {
	dataDir := filepath.Join(t.TempDir(), "np_runs", "ro", "run1")
	se := newServeEnv(t, func(c *ServeConfig) { c.DebugDelay = 3000 * time.Millisecond; c.DataDir = dataDir })
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})

	seq := a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sidA, PublicSlots: 2}.Marshal())
	members(t, a.next()) // the room's MEMBERS is not held
	a.sentinel("create at +0 ms")
	se.advance(2999 * time.Millisecond)
	a.sentinel("create at +2999 ms")
	se.advance(time.Millisecond)
	f := a.expect(wire.TypeRoomCreated)
	if rc, _ := wire.UnmarshalRoomCreated(f.Body); rc.Req != seq || rc.Status != 0 {
		t.Fatalf("held ROOM_CREATED %+v", rc)
	}

	seq = b.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 5}.Marshal())
	b.sentinel("search at +0 ms")
	se.advance(2999 * time.Millisecond)
	b.sentinel("search at +2999 ms")
	se.advance(time.Millisecond)
	f = b.expect(wire.TypeRoomList)
	if rl, _ := wire.UnmarshalRoomList(f.Body); rl.Req != seq || len(rl.Rooms) != 1 {
		t.Fatalf("held ROOM_LIST %+v", rl)
	}

	if rj := b.join(sidA); rj.Status != 0 { // no clock moved: not held
		t.Fatalf("ROOM_JOINED %+v", rj)
	}
}

// The same delay with a data_dir elsewhere, or under np_runs_old, stops the start.
func TestDebugDelayRefusedOutsideNpRuns(t *testing.T) {
	base := t.TempDir()
	for _, dir := range []string{filepath.Join(base, "elsewhere", "data"), filepath.Join(base, "np_runs_old", "data"),
		filepath.Join(base, "xnp_runs", "data")} {
		e := newEnv(t)
		_, err := NewServer(ServeConfig{Handshake: e.cfg, Store: e.st, DebugDelay: 3 * time.Second, DataDir: dir})
		if err == nil || !errors.Is(err, ErrConfig) || !strings.Contains(err.Error(), "debug_delay_ms") || !strings.Contains(err.Error(), "np_runs") {
			t.Errorf("data_dir %s: NewServer error %v, want a debug_delay_ms refusal", dir, err)
		}
	}
	e := newEnv(t)
	if _, err := NewServer(ServeConfig{Handshake: e.cfg, Store: e.st, DebugDelay: 3 * time.Second, DataDir: filepath.Join(base, "np_runs", "d")}); err != nil {
		t.Errorf("data_dir under np_runs: %v", err)
	}
	if _, err := NewServer(ServeConfig{Handshake: e.cfg, Store: e.st, DataDir: filepath.Join(base, "elsewhere")}); err != nil {
		t.Errorf("no delay, data_dir elsewhere: %v", err)
	}
}

// A bug in a request handler (an injected panic) closes that connection and
// counts an error; the server and the other connections go on (ledger R7).
func TestHandlerPanicClosesOnlyItsConnection(t *testing.T) {
	se := newServeEnv(t, nil)
	se.srv.hookDispatch = func(typ uint8) {
		if typ == wire.TypeRoomStart {
			panic("injected handler bug")
		}
	}
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	a.send(wire.TypeRoomStart, wire.RoomStart{Sid: sidA}.Marshal())
	a.wantClosedNoFrame("after the panic")
	if n := <-se.ended; n != a.w.Number {
		t.Fatalf("ended number %d, want A's %d", n, a.w.Number)
	}
	if se.log.get("panics") != 1 {
		t.Errorf("panics counted %d, want 1", se.log.get("panics"))
	}
	se.log.mu.Lock()
	errs := strings.Join(se.log.errs, "\n")
	se.log.mu.Unlock()
	if !strings.Contains(errs, "injected handler bug") {
		t.Errorf("logged errors %q do not name the panic", errs)
	}
	b.sentinel("B after A's panic")
	c := se.signIn("HITOMI", 0x30, signOpt{})
	c.sentinel("a new sign-in after the panic")
}

// waitTimer waits until the fake clock holds a live timer due at at.
func (c *fakeClock) waitTimer(t *testing.T, at time.Time) {
	t.Helper()
	deadline := time.Now().Add(5 * time.Second)
	for time.Now().Before(deadline) {
		c.mu.Lock()
		for _, ft := range c.timers {
			if !ft.stopped && !ft.fired && ft.at.Equal(at) {
				c.mu.Unlock()
				return
			}
		}
		c.mu.Unlock()
		time.Sleep(time.Millisecond)
	}
	t.Fatalf("no timer due at %v within 5 s", at)
}

// A client that never reads: the server's write stalls and the connection is
// closed when the write has taken WriteStall (7 s here) of the server's clock,
// not before (ledger R16). An older session's REPLACED write, stuck behind the
// stalled write, ends with the same close, and the newer session works.
func TestStalledWriteClosesConnection(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{noReads: true})
	a.send(wire.TypePing, nil) // its PONG write blocks: nobody reads the pipe
	se.clk.waitTimer(t, se.clk.Now().Add(7*time.Second))

	// The same key signs in again; Handshake's REPLACED for A waits behind the stalled write.
	a2 := se.signIn("KASUMI", 0x11, signOpt{player: a.player})
	if a2.w.Number != a.w.Number {
		t.Fatalf("re-sign-in got number %d, want %d", a2.w.Number, a.w.Number)
	}
	a2.sentinel("the newer session while the older one stalls")

	se.settle(1) // only A's stalled write is in progress
	se.clk.Advance(7*time.Second - time.Nanosecond)
	if a.srvEnd.isClosed() {
		t.Fatalf("closed before the write had stalled for 7 s")
	}
	se.clk.Advance(time.Nanosecond)
	if !a.srvEnd.isClosed() {
		t.Fatalf("not closed when the write had stalled for 7 s")
	}
	if n := <-se.ended; n != a.w.Number {
		t.Fatalf("ended number %d", n)
	}
	if se.log.get("tcp_write_stalls") != 1 {
		t.Errorf("tcp_write_stalls = %d, want 1", se.log.get("tcp_write_stalls"))
	}
	a2.sentinel("the newer session after the older one closed")
}

// R25: a joiner whose connection drops and who signs in again within
// DefaultJoinerGrace (5 s) keeps its room; one who does not is dropped at 5 s;
// a REPLACED joiner is dropped at once. The host sees each drop as a MEMBERS of one.
func TestJoinerGrace(t *testing.T) {
	if DefaultJoinerGrace != 5*time.Second {
		t.Fatalf("DefaultJoinerGrace = %v, want 5s", DefaultJoinerGrace)
	}
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	a.create(sidA)
	b.join(sidA)
	members(t, a.next())

	// Lost, back within 5 s: still in the room (a ROOM_JOIN answers 5), and
	// the first loss's timer, firing after the return, drops nobody.
	b.conn.Close()
	<-se.ended
	se.advance(4 * time.Second)
	b2 := se.signIn("HAYATE", 0x21, signOpt{player: b.player})
	if rj := b2.join(sidA); rj.Status != rooms.StatusInRoom {
		t.Fatalf("back within 5 s: ROOM_JOIN status %d, want 5 (still in the room)", rj.Status)
	}
	se.advance(2 * time.Second)
	a.sentinel("host after the first loss's timer")
	if rj := b2.join(sidA); rj.Status != rooms.StatusInRoom {
		t.Fatalf("after the first timer: ROOM_JOIN status %d, want 5", rj.Status)
	}

	// Lost, back after 2 s, lost again 1 s later: the first loss's timer (at
	// 5 s) finds the player gone again but must not drop it; the grace runs
	// from the second loss, so the drop comes 5 s after it, not before.
	b2.conn.Close()
	<-se.ended
	se.advance(2 * time.Second)
	bx := se.signIn("HAYATE", 0x24, signOpt{player: b.player})
	se.advance(1 * time.Second)
	bx.conn.Close()
	<-se.ended
	se.advance(2 * time.Second)
	a.sentinel("host when the first loss's timer fires during the second loss")
	se.advance(3*time.Second - time.Millisecond)
	a.sentinel("host at 5 s minus 1 ms after the second loss")
	se.advance(time.Millisecond)
	if m := members(t, a.next()); len(m.Members) != 1 {
		t.Fatalf("host MEMBERS after the drop holds %d, want 1", len(m.Members))
	}
	b3 := se.signIn("HAYATE", 0x22, signOpt{player: b.player})
	if rj := b3.join(sidA); rj.Status != 0 {
		t.Fatalf("re-join after the drop: status %d, want 0", rj.Status)
	}
	members(t, a.next())

	// REPLACED: dropped at once, no clock moved.
	b4 := se.signIn("HAYATE", 0x23, signOpt{player: b.player})
	if f := b3.next(); f.Type != wire.TypeReplaced {
		t.Fatalf("older session got type %d, want REPLACED", f.Type)
	}
	if m := members(t, a.next()); len(m.Members) != 1 {
		t.Fatalf("host MEMBERS after the replacement holds %d, want 1", len(m.Members))
	}
	if rj := b4.join(sidA); rj.Status != 0 {
		t.Fatalf("the newer session's ROOM_JOIN: status %d, want 0", rj.Status)
	}
}

// R27, R30, R31: a STATS_WRITE whose save fails gets no ACK and the
// connection closes; a decided refusal still gets status 2 while the store
// cannot save; a closed store's STATS_READ and BOARD_READ close with no reply.
func TestStoreErrorsCloseWithoutReply(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("HITOMI", 0x30, signOpt{})
	seq := a.send(wire.TypeStatsWrite, statsWrite(1, a.w.Xuid, 5))
	if st := ack(t, a.next(), seq); st != 0 {
		t.Fatalf("control write: status %d", st)
	}
	// A directory where the save's temporary file goes: every save now fails.
	if err := os.Mkdir(filepath.Join(se.dir, "players.json.tmp"), 0o700); err != nil {
		t.Fatal(err)
	}
	seq = a.send(wire.TypeStatsWrite, statsWrite(2, b.w.Xuid, 5))
	if st := ack(t, a.next(), seq); st != 2 {
		t.Fatalf("refused write while saves fail: status %d, want 2", st)
	}
	a.send(wire.TypeStatsWrite, statsWrite(3, a.w.Xuid, 6))
	a.wantClosedNoFrame("write whose save failed")
	if se.log.get("stats_write_errors") != 1 {
		t.Errorf("stats_write_errors = %d, want 1", se.log.get("stats_write_errors"))
	}
	if v, _ := se.st.ReadViews(a.w.Xuid, []uint32{7}); len(v) != 1 || len(v[0].Props) != 1 || v[0].Props[0] != i32prop(3, 0, 5) {
		t.Errorf("after the failed save the stored view is %+v, want the control's value 5", v)
	}

	se.st.Close()
	b.send(wire.TypeStatsRead, wire.StatsRead{Xuid: a.w.Xuid, ViewIds: []uint32{7}}.Marshal())
	b.wantClosedNoFrame("STATS_READ on a closed store")
	c.send(wire.TypeBoardRead, wire.BoardRead{ViewId: 7, RatingProp: 3, Rows: 1}.Marshal())
	c.wantClosedNoFrame("BOARD_READ on a closed store")
}

// R21/R26: a snapshot not above the last Version sent for its sid is dropped;
// a removal shares its Version among the room's members; a ROOM_JOIN whose
// Version is below a removal already sent answers 3. R49: EndpointChanged
// re-sends the last snapshot with the endpoints read now, at the same Version.
func TestVersionRulesAndEndpointResend(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	sid := [8]byte{'V', 'E', 'R'}
	mk := func(v uint64, n int) rooms.Snapshot {
		s := rooms.Snapshot{Sid: sid, Token: [16]byte{9}, Verdict: 2, Version: v}
		for i, c := range []*sclient{a, b}[:n] {
			s.Members = append(s.Members, rooms.RoomMember{Member: rooms.Member{Number: c.w.Number, Xuid: c.w.Xuid, Name: "N"}, Host: i == 0})
		}
		return s
	}
	// A real room under that sid (table Versions 1 and 2), so EndpointChanged,
	// which asks the table for the number's room, finds it; the snapshots
	// below are fed with Versions above the table's.
	a.create(sid)
	b.join(sid)
	members(t, a.next())
	se.srv.onSnapshot(mk(10, 2))
	members(t, a.next())
	members(t, b.next())
	se.srv.onSnapshot(mk(9, 1))  // older
	se.srv.onSnapshot(mk(10, 1)) // not above
	a.sentinel("stale snapshots")
	b.sentinel("stale snapshots")

	// EndpointChanged: the same list again, A's endpoint read now, Version unchanged.
	se.eps.Store(a.w.Number, netip.MustParseAddrPort("10.1.2.3:4567"))
	se.srv.EndpointChanged(a.w.Number)
	for _, c := range []*sclient{a, b} {
		m := members(t, c.next())
		if len(m.Members) != 2 || m.Members[0].Ip != [4]byte{10, 1, 2, 3} || m.Members[0].Port != 4567 ||
			m.Members[1].Ip != [4]byte{} || m.Members[1].Port != 0 {
			t.Fatalf("re-sent MEMBERS %+v", m.Members)
		}
	}
	se.srv.mu.Lock()
	ver := se.srv.sent[sid].ver
	se.srv.mu.Unlock()
	if ver != 10 {
		t.Fatalf("EndpointChanged moved the sid's Version to %d", ver)
	}
	se.srv.onSnapshot(mk(10, 2)) // still not above
	a.sentinel("same Version after the re-send")

	// A removal at 12 for both members; a snapshot at 11 is then older.
	se.srv.onGone([]rooms.Gone{{Number: a.w.Number, Sid: sid, Reason: 1, Version: 12}, {Number: b.w.Number, Sid: sid, Reason: 1, Version: 12}}, false)
	a.expect(wire.TypeRoomGone)
	b.expect(wire.TypeRoomGone)
	se.srv.onSnapshot(mk(11, 2))
	a.sentinel("snapshot older than the removal")
	se.srv.EndpointChanged(a.w.Number) // the room's removal was sent: nothing to re-send
	a.sentinel("EndpointChanged after the removal")
	b.sentinel("EndpointChanged after the removal")

	// The host deletes the table's room: its snapshot/removal (table Version 3) is older
	// than the 12 already sent, so B is not told again.
	seq := a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sid}.Marshal())
	if st := ack(t, a.next(), seq); st != 0 {
		t.Fatalf("delete: status %d", st)
	}
	b.sentinel("a removal older than the one sent")
	// B also deletes its remaining hostAbsent room so B is free to join sidA below.
	seq = b.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sid}.Marshal())
	if st := ack(t, b.next(), seq); st != 0 {
		t.Fatalf("B delete: status %d", st)
	}

	// R26 through a real join: A's new room is at table Version 5; a removal at
	// Version 100 already sent for that sid makes B's Join (Version 6) a 3.
	tok := a.create(sidA)
	se.srv.onGone([]rooms.Gone{{Number: 0, Sid: sidA, Reason: 1, Version: 100}}, false)
	rj := b.join(sidA)
	if rj.Status != rooms.StatusNoRoom || rj.Token != ([16]byte{}) {
		t.Fatalf("join overtaken by a removal: %+v, want status 3 and a zero token (token was %x)", rj, tok)
	}
}

// The UDP side's Ticket is the current session's udp_ticket: a newer session
// of the key replaces it, and a session's end removes it.
func TestTicketBinding(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	if tk, ok := se.srv.Ticket(a.w.Number); !ok || tk != a.w.UdpTicket {
		t.Fatalf("Ticket = %x %v, want WELCOME's %x", tk, ok, a.w.UdpTicket)
	}
	a2 := se.signIn("KASUMI", 0x11, signOpt{player: a.player})
	if a2.w.UdpTicket == a.w.UdpTicket {
		t.Fatalf("the newer session has the same ticket")
	}
	<-se.ended // the replaced session's end
	if tk, ok := se.srv.Ticket(a.w.Number); !ok || tk != a2.w.UdpTicket {
		t.Fatalf("after REPLACED Ticket = %x %v, want the newer %x", tk, ok, a2.w.UdpTicket)
	}
	a2.conn.Close()
	<-se.ended
	if _, ok := se.srv.Ticket(a.w.Number); ok {
		t.Fatalf("Ticket answers after the session ended")
	}
}

// 20 s without a client frame: the server sends PING; 60 s: it closes, not before.
func TestIdlePingThenClose(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.Idle = 60 * time.Second; c.Tcp.PingAfter = 20 * time.Second })
	a := se.signIn("KASUMI", 0x10, signOpt{})
	se.advance(20 * time.Second)
	a.expect(wire.TypePing)
	se.advance(40*time.Second - time.Millisecond)
	if a.srvEnd.isClosed() {
		t.Fatalf("closed before 60 s of silence")
	}
	se.advance(time.Millisecond)
	a.wantClosedNoFrame("after 60 s of silence")
	if se.log.get("tcp_idle_closed") != 1 {
		t.Errorf("tcp_idle_closed = %d", se.log.get("tcp_idle_closed"))
	}
}

// A multi-player room without a host heartbeat for 15 s evicts only the host
// (sending ROOM_GONE reason 1 to the host and MEMBERS flags=0 to remaining
// members); at MigrationExpiry the unclaimed room expires with ReasonDeleted.
func TestExpirySendsRoomGone(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Expiry = 15 * time.Second
		c.Rooms.MigrationExpiry = 30 * time.Second
	})
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	a.create(sidA)
	b.join(sidA)
	members(t, a.next())
	se.advance(14 * time.Second)
	a.sentinel("at 14 s")
	se.advance(time.Second)
	g, err := wire.UnmarshalRoomGone(a.expect(wire.TypeRoomGone).Body)
	if err != nil || g.Sid != sidA || g.Reason != rooms.ReasonExpired {
		t.Fatalf("evicted host ROOM_GONE %+v %v", g, err)
	}
	m := members(t, b.next())
	if m.Sid != sidA || len(m.Members) != 1 || m.Members[0].Number != b.w.Number || m.Members[0].Flags != 0 {
		t.Fatalf("remaining member MEMBERS after host expiry = %+v", m)
	}
	b.sentinel("B stays in room before MigrationExpiry")
	se.advance(30 * time.Second)
	g2, err := wire.UnmarshalRoomGone(b.expect(wire.TypeRoomGone).Body)
	if err != nil || g2.Sid != sidA || g2.Reason != rooms.ReasonDeleted {
		t.Fatalf("unclaimed MigrationExpiry ROOM_GONE %+v %v", g2, err)
	}
}

// ROOM_LIST is cut at the last room that fits one frame (ledger R7: checked
// before Marshal): an entry with the largest record and qos is
// 8+4+1+1+2+1+2+8192+2+4096 = 12309 bytes, so 5 + 5*12309 = 61550 fits the
// 65514-byte body and a 6th (73859) does not.
func TestRoomListCutToOneFrame(t *testing.T) {
	se := newServeEnv(t, nil)
	var big, small []rooms.Listing
	for i := 0; i < 25; i++ {
		big = append(big, rooms.Listing{Sid: [8]byte{byte(i)}, HostNumber: uint32(i + 1), Record: make([]byte, 8192), Qos: make([]byte, 4096)})
		small = append(small, rooms.Listing{Sid: [8]byte{byte(i)}, HostNumber: uint32(i + 1), Record: []byte("r")})
	}
	rl := se.srv.roomList(1, big)
	b, err := marshal(rl)
	if len(rl.Rooms) != 5 || err != nil || len(b) != 61550 {
		t.Fatalf("big rooms: %d kept, body %d bytes, %v; want 5 and 61550", len(rl.Rooms), len(b), err)
	}
	if rl := se.srv.roomList(1, small); len(rl.Rooms) != 25 {
		t.Fatalf("small rooms: %d kept, want all 25", len(rl.Rooms))
	}
}

// B7: rooms too big for what is left of the frame are skipped, not the end of
// the list: a few oversized rooms, oldest first, hid every newer one.
func TestRoomListSkipsWhatDoesNotFit(t *testing.T) {
	se := newServeEnv(t, nil)
	var ls []rooms.Listing
	for i := 0; i < 25; i++ {
		l := rooms.Listing{Sid: [8]byte{byte(i)}, HostNumber: uint32(i + 1), Record: []byte("r")}
		if i < 10 {
			l.Record, l.Qos = make([]byte, 8192), make([]byte, 4096)
		}
		ls = append(ls, l)
	}
	rl := se.srv.roomList(1, ls)
	b, err := marshal(rl)
	if err != nil || len(b) > wire.MaxFrameBody {
		t.Fatalf("body %d bytes, %v; at most %d", len(b), err, wire.MaxFrameBody)
	}
	var got []int
	for _, r := range rl.Rooms {
		got = append(got, int(r.Sid[0]))
	}
	want := []int{0, 1, 2, 3, 4, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}
	if !slices.Equal(got, want) {
		t.Fatalf("rooms %v listed, want %v", got, want)
	}
}

// failRand reads crypto/rand until fail is set; then every read fails, so
// rooms draws no token.
type failRand struct{ fail atomic.Bool }

func (f *failRand) Read(b []byte) (int, error) {
	if f.fail.Load() {
		return 0, errors.New("no randomness")
	}
	return rand.Read(b)
}

const buildTwo = "m1-two" // a second served build

// Review S4 (deferred item R205 (2)): each refused ROOM_CREATE is counted as
// room_create_refused_<cause> and each refused ROOM_JOIN as
// room_join_refused_<status name>; successes count nothing. Every step
// triggers one cause (the last create row three at once: the order is total,
// per_addr, sid) and compares the whole set of room refusal counters, so a
// refusal counted under another name shows. Counters carry no address.
func TestRoomRefusalCounters(t *testing.T) {
	fr := &failRand{}
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.MaxRooms, c.Rooms.MaxPerAddr, c.Rooms.Rand = 3, 2, fr
		c.Handshake.Builds = append(append([]Build(nil), c.Handshake.Builds...), Build{Id: buildTwo})
	})
	names := []string{
		"room_create_refused_in_room", "room_create_refused_total", "room_create_refused_per_addr",
		"room_create_refused_sid", "room_create_refused_token", "room_create_refused_draw",
		"room_join_refused_in_room", "room_join_refused_build", "room_join_refused_no_room", "room_join_refused_full",
	}
	want := map[string]int{}
	check := func(step string) {
		t.Helper()
		for _, n := range names {
			if got := se.log.get(n); got != want[n] {
				t.Fatalf("%s: %s = %d, want %d", step, n, got, want[n])
			}
		}
		se.log.mu.Lock()
		defer se.log.mu.Unlock()
		for k := range se.log.counts {
			if strings.HasPrefix(k, "room_") && strings.Contains(k, "_refused_") {
				if _, known := want[k]; !known {
					t.Fatalf("%s: unexpected counter %s = %d", step, k, se.log.counts[k])
				}
			}
		}
	}
	for _, n := range names {
		want[n] = 0
	}
	from := func(ip byte) signOpt { return signOpt{remote: &net.TCPAddr{IP: net.IPv4(10, 0, 0, ip), Port: 1000}} }
	a := se.signIn("KASUMI", 0x10, signOpt{}) // a, b, c: 127.0.0.1
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("AYANE", 0x30, signOpt{})
	d := se.signIn("RYU", 0x40, from(4))
	e := se.signIn("LEI", 0x50, from(5))
	f := se.signIn("TINA", 0x60, signOpt{remote: &net.TCPAddr{IP: net.IPv4(10, 0, 0, 6), Port: 1000}, build: buildTwo})
	check("signed in")

	sidB := [8]byte{'S', 'I', 'D', 'B'}
	sidC := [8]byte{'S', 'I', 'D', 'C'}
	sidD := [8]byte{'S', 'I', 'D', 'D'}
	sidE := [8]byte{'S', 'I', 'D', 'E'}
	sidZ := [8]byte{'S', 'I', 'D', 'Z'} // never created
	refuseCreate := func(cl *sclient, sid [8]byte, given *[16]byte, wantSt uint8, cause string) {
		t.Helper()
		m := wire.RoomCreate{Sid: sid, PublicSlots: 2, Record: []byte("rec"), Qos: []byte("qos")}
		if given != nil {
			m.HasToken, m.Token = 1, *given
		}
		seq := cl.send(wire.TypeRoomCreate, m.Marshal())
		rc, err := wire.UnmarshalRoomCreated(cl.expect(wire.TypeRoomCreated).Body)
		if err != nil || rc.Req != seq || rc.Status != wantSt {
			t.Fatalf("create %s: ROOM_CREATED %+v %v, want req %d status %d", cause, rc, err, seq, wantSt)
		}
		want["room_create_refused_"+cause]++
		check("create refused: " + cause)
	}
	refuseJoin := func(cl *sclient, sid [8]byte, wantSt uint8, name string) {
		t.Helper()
		if rj := cl.join(sid); rj.Status != wantSt {
			t.Fatalf("join %s: status %d, want %d", name, rj.Status, wantSt)
		}
		want["room_join_refused_"+name]++
		check("join refused: " + name)
	}

	tokA := a.create(sidA)
	check("a creates A")
	refuseCreate(a, sidB, nil, rooms.StatusInRoom, "in_room")
	refuseCreate(b, sidA, nil, rooms.StatusRefused, "sid")
	refuseCreate(b, sidB, &tokA, rooms.StatusRefused, "token")
	fr.fail.Store(true)
	refuseCreate(b, sidB, nil, rooms.StatusRefused, "draw")
	fr.fail.Store(false)
	b.create(sidB) // 127.0.0.1 now hosts 2
	check("b creates B")
	refuseCreate(c, sidC, nil, rooms.StatusRefused, "per_addr")
	d.create(sidD) // 3 rooms
	check("d creates D")
	refuseCreate(e, sidE, nil, rooms.StatusRefused, "total")
	refuseCreate(c, sidA, nil, rooms.StatusRefused, "total") // total, per_addr and sid all hold

	refuseJoin(a, sidD, rooms.StatusInRoom, "in_room")
	refuseJoin(f, sidD, rooms.StatusRefused, "build")
	refuseJoin(c, sidZ, rooms.StatusNoRoom, "no_room")
	if rj := c.join(sidD); rj.Status != rooms.StatusDone {
		t.Fatalf("c joins D: status %d", rj.Status)
	}
	check("c joins D")
	refuseJoin(e, sidD, rooms.StatusFull, "full")
}

// Over the wire: a full room is listed behind a younger room with a free slot, so ROOM_SEARCH's max cuts the full one
// off; joining it, or asking for its ping permit first, is refused with status 4 (rooms.StatusFull).
func TestSearchOverTheWireListsAFullRoomLast(t *testing.T) {
	se := newServeEnv(t, nil) // cap 2
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("AYANE", 0x30, signOpt{})
	d := se.signIn("HITOMI", 0x40, signOpt{})
	sidB := [8]byte{'S', 'I', 'D', 'B'}
	a.create(sidA)
	if rj := b.join(sidA); rj.Status != 0 {
		t.Fatalf("b joins A: status %d", rj.Status)
	}
	c.create(sidB)

	for _, max := range []uint8{25, 1} {
		seq := d.send(wire.TypeRoomSearch, wire.RoomSearch{Max: max}.Marshal())
		rl, err := wire.UnmarshalRoomList(d.expect(wire.TypeRoomList).Body)
		var got [][8]byte
		for _, r := range rl.Rooms {
			got = append(got, r.Sid)
		}
		want := [][8]byte{sidB, sidA}[:min(int(max), 2)]
		if err != nil || rl.Req != seq || !slices.Equal(got, want) {
			t.Fatalf("ROOM_LIST for max %d = (%+v, %v), want the free room, then the full one", max, rl, err)
		}
	}
	if rj := d.join(sidA); rj.Status != 4 {
		t.Fatalf("join of the full room: status %d, want 4", rj.Status)
	}
	d.send(wire.TypeRoomProbeReq, wire.RoomProbeReq{Sid: sidA}.Marshal())
	pg, err := wire.UnmarshalRoomProbeGrant(d.expect(wire.TypeRoomProbeGrant).Body)
	if err != nil || pg.Status != 4 {
		t.Fatalf("probe grant of the full room = (%+v, %v), want status 4", pg, err)
	}
}

// Design 5.3 (Task 6): the rooms table's default is 4 rooms per address, and
// newServeEnv leaves Rooms.MaxPerAddr unset, so the default binds here. Five
// players signed in from one address each send ROOM_CREATE with their own sid:
// four get status 0, the fifth status 2, counted once as
// room_create_refused_per_addr; every other room refusal counter stays 0 (the
// set compared as TestRoomRefusalCounters does). Signups PerAddrBurst 10: five
// new keys from one address would sit exactly on the default burst of 5.
func TestFifthRoomFromOneAddress(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Signups.PerAddrBurst = 10 })
	names := []string{
		"room_create_refused_in_room", "room_create_refused_total", "room_create_refused_per_addr",
		"room_create_refused_sid", "room_create_refused_token", "room_create_refused_draw",
		"room_join_refused_in_room", "room_join_refused_build", "room_join_refused_no_room", "room_join_refused_full",
	}
	want := map[string]int{}
	for _, n := range names {
		want[n] = 0
	}
	check := func(step string) {
		t.Helper()
		for _, n := range names {
			if got := se.log.get(n); got != want[n] {
				t.Fatalf("%s: %s = %d, want %d", step, n, got, want[n])
			}
		}
		se.log.mu.Lock()
		defer se.log.mu.Unlock()
		for k := range se.log.counts {
			if strings.HasPrefix(k, "room_") && strings.Contains(k, "_refused_") {
				if _, known := want[k]; !known {
					t.Fatalf("%s: unexpected counter %s = %d", step, k, se.log.counts[k])
				}
			}
		}
	}
	var cs []*sclient
	for i, n := range []string{"KASUMI", "HAYATE", "AYANE", "RYU", "LEI"} {
		cs = append(cs, se.signIn(n, byte(0x10+0x10*i), signOpt{remote: ipFrom(9)}))
	}
	check("signed in")
	for i, c := range cs[:4] {
		c.create([8]byte{'S', 'I', 'D', byte('1' + i)}) // requires status 0
	}
	check("four rooms made")
	fifth := cs[4]
	seq := fifth.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: [8]byte{'S', 'I', 'D', '5'}, PublicSlots: 2, Record: []byte("rec"), Qos: []byte("qos")}.Marshal())
	rc, err := wire.UnmarshalRoomCreated(fifth.expect(wire.TypeRoomCreated).Body)
	if err != nil || rc.Req != seq || rc.Status != 2 {
		t.Fatalf("fifth create from one address: ROOM_CREATED %+v %v, want req %d status 2", rc, err, seq)
	}
	want["room_create_refused_per_addr"] = 1
	check("fifth refused")
}

// R25 with both orders forced (R56 M2): a REPLACED joiner leaves its room
// exactly once, whether the older session's end is handled before the newer
// session's register (ended drops it) or after (register drops it).
func TestReplacedJoinerDroppedOnceInBothOrders(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	a.create(sidA)
	b.join(sidA)
	members(t, a.next())
	bn := b.w.Number

	var endedFirst, registerFirst atomic.Bool
	oldEnded := make(chan struct{})
	registered := make(chan struct{})
	var onceEnded sync.Once
	se.srv.hookEnded = func(n uint32) {
		se.ended <- n
		if n == bn && endedFirst.Load() {
			onceEnded.Do(func() { close(oldEnded) })
		}
	}
	se.srv.hookBeforeRegister = func(n uint32) {
		if n == bn && endedFirst.Load() {
			<-oldEnded // the older session's end is handled first
		}
	}
	se.srv.hookBeforeEnded = func(n uint32) {
		if n == bn && registerFirst.Load() {
			<-registered // the newer session registers first
		}
	}
	wantOneDrop := func(order string, want int) {
		t.Helper()
		if m := members(t, a.next()); len(m.Members) != 1 {
			t.Fatalf("%s: host MEMBERS holds %d, want 1", order, len(m.Members))
		}
		a.sentinel(order + ": no second MEMBERS")
		if n := se.log.get("player_drops"); n != want {
			t.Fatalf("%s: player_drops = %d, want %d", order, n, want)
		}
	}

	// Order 1: ended before register.
	endedFirst.Store(true)
	b2 := se.signIn("HAYATE", 0x21, signOpt{player: b.player})
	endedFirst.Store(false)
	for n := <-se.ended; n != bn; n = <-se.ended { // the older session's end (already handled)
	}
	if f := b.next(); f.Type != wire.TypeReplaced {
		t.Fatalf("older session got type %d, want REPLACED", f.Type)
	}
	wantOneDrop("ended first", 1)
	if rj := b2.join(sidA); rj.Status != 0 {
		t.Fatalf("re-join after order 1: status %d", rj.Status)
	}
	members(t, a.next())

	// Order 2: register before ended.
	registerFirst.Store(true)
	b3 := se.signIn("HAYATE", 0x22, signOpt{player: b.player})
	close(registered)
	if f := b2.next(); f.Type != wire.TypeReplaced {
		t.Fatalf("older session got type %d, want REPLACED", f.Type)
	}
	for n := <-se.ended; n != bn; n = <-se.ended {
	}
	registerFirst.Store(false)
	wantOneDrop("register first", 2)
	if rj := b3.join(sidA); rj.Status != 0 {
		t.Fatalf("re-join after order 2: status %d", rj.Status)
	}
}

// R56 M3: frames are parsed before the rate check: over the rate, a malformed
// request or a type a client never sends closes the connection with nothing
// sent, while a well-formed one gets ACK 7.
func TestOverRateMalformedCloses(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.ReqRate = 1; c.Tcp.ReqBurst = 1 })
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("HITOMI", 0x30, signOpt{})
	for _, x := range []*sclient{a, b, c} {
		x.sentinel("takes the only token")
	}
	seq := c.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	if st := ack(t, c.next(), seq); st != StatusRate {
		t.Fatalf("well-formed request over the rate: status %d, want 7", st)
	}
	a.send(wire.TypeRoomJoin, []byte{1, 2, 3})
	a.wantClosedNoFrame("malformed ROOM_JOIN over the rate")
	b.send(wire.TypeMembers, nil)
	b.wantClosedNoFrame("client-sent MEMBERS over the rate")
	if n := se.log.get("tcp_bad_frames"); n != 2 {
		t.Errorf("tcp_bad_frames = %d, want 2", n)
	}
}

// R56 M4: a panic in a timer callback is counted and closes what that callback
// owns (the idle timer: its connection; the expiry tick: nothing, the next tick
// is armed); the process and the other connections go on.
func TestTimerPanicIsContained(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Tcp.Idle, c.Tcp.PingAfter = 60*time.Second, 20*time.Second
		c.Rooms.Expiry = 15 * time.Second
	})
	var idlePanic, expiryPanic atomic.Bool
	se.srv.hookTimer = func(where string) {
		if where == "idle" && idlePanic.Load() {
			panic("injected idle bug")
		}
		if where == "expiry" && expiryPanic.CompareAndSwap(true, false) {
			panic("injected expiry bug")
		}
	}
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	idlePanic.Store(true)
	se.advance(20 * time.Second)
	a.wantClosedNoFrame("A after its idle timer panicked")
	b.wantClosedNoFrame("B after its idle timer panicked")
	idlePanic.Store(false)
	if n := se.log.get("panics"); n != 2 {
		t.Fatalf("panics = %d, want 2", n)
	}

	c := se.signIn("HITOMI", 0x30, signOpt{})
	c.create(sidA)
	expiryPanic.Store(true)
	se.advance(time.Second)
	if n := se.log.get("panics"); n != 3 {
		t.Fatalf("panics after the expiry tick = %d, want 3", n)
	}
	c.sentinel("C after the expiry tick panicked")
	se.advance(14 * time.Second) // the room is 15 s without a heartbeat
	if g, err := wire.UnmarshalRoomGone(c.expect(wire.TypeRoomGone).Body); err != nil || g.Sid != sidA {
		t.Fatalf("expiry after the panicked tick: %+v %v", g, err)
	}
}

// ---- the new-player throttle (Task 4) ---------------------------------------------

// signupEnv is a serve env with the given signup limits and room for 64
// connections per address (the default is 32, DefaultConnsPerAddr, and the
// 33rd is refused at accept; a released connection races the next dial).
func signupEnv(t *testing.T, l limits.SignupLimits) *senv {
	return newServeEnv(t, func(c *ServeConfig) {
		c.Tcp.ConnsPerAddr = 64
		c.Signups = l
	})
}

// signInRefused runs a sign-in that must be refused and returns the REFUSE
// (read with seq 2, then the close). remote nil: 127.0.0.1 with a new port.
func (se *senv) signInRefused(name string, seed byte, remote net.Addr) wire.Refuse {
	se.t.Helper()
	var conn net.Conn
	if remote != nil {
		conn, _ = se.dialFrom(name, remote)
	} else {
		conn, _ = se.dial(name)
	}
	c := newClient(se.t, conn, seed)
	c.sendHello(wire.Proto, buildServed)
	c.readChallenge(se.srvPub)
	c.sendSignin(signinOpt{name: name})
	return c.readRefuse(2)
}

// wantNewPlayersRefusal asserts a REFUSE is code 3 with TextNewPlayers.
func wantNewPlayersRefusal(t *testing.T, what string, r wire.Refuse) {
	t.Helper()
	if r.Code != 3 || r.Text != TextNewPlayers {
		t.Errorf("%s: REFUSE (%d, %q), want (3, %q)", what, r.Code, r.Text, TextNewPlayers)
	}
}

// wantSignupCounts asserts the two refusal counters.
func wantSignupCounts(t *testing.T, se *senv, addr, total int) {
	t.Helper()
	if a, tt := se.log.get("signup_refused_addr"), se.log.get("signup_refused_total"); a != addr || tt != total {
		t.Errorf("signup_refused_addr %d, signup_refused_total %d; want %d, %d", a, tt, addr, total)
	}
}

func ipFrom(b byte) net.Addr { return &net.TCPAddr{IP: net.IPv4(10, 0, 0, b), Port: 40001} }

// Three new keys from one address (each from a new port: the bucket is the
// IP's, SL-T4d), the fourth refused; a returning key from that address is welcome.
func TestSignupThrottlePerAddr(t *testing.T) {
	se := signupEnv(t, limits.SignupLimits{PerAddrBurst: 3, PerAddrPerH: 6, Burst: 1000, PerH: 1000})
	first := se.signIn("KASUMI", 0x10, signOpt{})
	se.signIn("HAYATE", 0x20, signOpt{})
	se.signIn("AYANE", 0x30, signOpt{})
	wantNewPlayersRefusal(t, "fourth new key", se.signInRefused("RYU", 0x40, nil))
	wantSignupCounts(t, se, 1, 0)
	se.signIn("KASUMI", 0x11, signOpt{player: first.player})
	wantSignupCounts(t, se, 1, 0)
}

// A known key takes no token: with both buckets empty it signs in again and
// again; a new key is then refused by its address's bucket.
func TestSignupKnownKeyNeverThrottled(t *testing.T) {
	se := signupEnv(t, limits.SignupLimits{PerAddrBurst: 1, PerAddrPerH: 6, Burst: 1, PerH: 1000})
	k := se.signIn("KASUMI", 0x10, signOpt{})
	for i := 0; i < 3; i++ {
		se.signIn("KASUMI", byte(0x11+i), signOpt{player: k.player})
	}
	wantSignupCounts(t, se, 0, 0)
	wantNewPlayersRefusal(t, "new key", se.signInRefused("HAYATE", 0x20, nil))
	wantSignupCounts(t, se, 1, 0)
}

// The server-wide bucket: two new keys from two addresses, the third
// address's new key refused by the total.
func TestSignupThrottleTotal(t *testing.T) {
	se := signupEnv(t, limits.SignupLimits{PerAddrBurst: 5, PerAddrPerH: 6, Burst: 2, PerH: 1000})
	se.signIn("KASUMI", 0x10, signOpt{remote: ipFrom(1)})
	se.signIn("HAYATE", 0x20, signOpt{remote: ipFrom(2)})
	wantNewPlayersRefusal(t, "new key from c", se.signInRefused("AYANE", 0x30, ipFrom(3)))
	wantSignupCounts(t, se, 0, 1)
}

// A refusal by the total spends nothing of the address's bucket: after it, b
// still has 5 sign-ups (each step 3.7 s: 1.03 total tokens, 0.006 of b's).
func TestSignupRefusalSpendsNothing(t *testing.T) {
	se := signupEnv(t, limits.SignupLimits{PerAddrBurst: 5, PerAddrPerH: 6, Burst: 1, PerH: 1000})
	se.signIn("KASUMI", 0x10, signOpt{remote: ipFrom(1)})
	wantNewPlayersRefusal(t, "b while the total is empty", se.signInRefused("HAYATE", 0x20, ipFrom(2)))
	wantSignupCounts(t, se, 0, 1)
	names := []string{"AYANE", "RYU", "LEI", "TINA", "ZACK"}
	for i, n := range names {
		se.advance(3700 * time.Millisecond)
		se.signIn(n, byte(0x30+0x10*i), signOpt{remote: ipFrom(2)})
	}
	se.advance(3700 * time.Millisecond)
	wantNewPlayersRefusal(t, "b's 6th new key", se.signInRefused("BASS", 0xA0, ipFrom(2)))
	wantSignupCounts(t, se, 1, 1)
}

// Zero Signups take the defaults (5 per address, 6 an hour): five new keys,
// the 6th refused; 590 s later (0.983 token) refused again; at 601 s
// (1.0017) welcome.
func TestSignupDefaults(t *testing.T) {
	se := signupEnv(t, limits.SignupLimits{})
	for i, n := range []string{"KASUMI", "HAYATE", "AYANE", "RYU", "LEI"} {
		se.signIn(n, byte(0x10+0x10*i), signOpt{})
	}
	wantNewPlayersRefusal(t, "6th new key", se.signInRefused("TINA", 0x60, nil))
	wantSignupCounts(t, se, 1, 0)
	se.advance(590 * time.Second)
	wantNewPlayersRefusal(t, "7th new key at 590 s", se.signInRefused("ZACK", 0x70, nil))
	wantSignupCounts(t, se, 2, 0)
	se.advance(11 * time.Second)
	se.signIn("BASS", 0x80, signOpt{})
	wantSignupCounts(t, se, 2, 0)
}

// Server.Sweep drops an address entry unused for the refill time
// (1 / (6/3600) = 600 s): kept at 599 s, gone at 601 s.
func TestServerSweep(t *testing.T) {
	se := signupEnv(t, limits.SignupLimits{PerAddrBurst: 1, PerAddrPerH: 6, Burst: 1000, PerH: 1000})
	se.signIn("KASUMI", 0x10, signOpt{remote: &net.TCPAddr{IP: net.IPv4(10, 0, 0, 5), Port: 40001}})
	if n := se.srv.signups.Addrs(); n != 1 {
		t.Fatalf("Addrs after the sign-in = %d, want 1", n)
	}
	se.advance(599 * time.Second)
	se.srv.Sweep()
	if n := se.srv.signups.Addrs(); n != 1 {
		t.Fatalf("Addrs at 599 s = %d, want 1", n)
	}
	se.advance(2 * time.Second)
	se.srv.Sweep()
	if n := se.srv.signups.Addrs(); n != 0 {
		t.Fatalf("Addrs at 601 s = %d, want 0", n)
	}
}

// NewServer refuses signup limits that signupLimits refuses (SL-T4f).
func TestNewServerRefusesBadSignups(t *testing.T) {
	e := newEnv(t)
	srv, err := NewServer(ServeConfig{Handshake: e.cfg, Store: e.st, Signups: limits.SignupLimits{PerH: 0.5}})
	if srv != nil {
		srv.Close()
	}
	if srv != nil || !errors.Is(err, ErrConfig) {
		t.Fatalf("NewServer with PerH 0.5 = (%v, %v), want (nil, ErrConfig)", srv, err)
	}
}

// signupLimits: a zero field takes its default; a negative or fractional
// (0 < v < 1) field is a config error; 1 is the smallest value kept.
func TestSignupLimitsDefaults(t *testing.T) {
	type L = limits.SignupLimits
	for _, tc := range []struct {
		name string
		in   L
		want L
		bad  bool
	}{
		{"zero", L{}, L{PerAddrBurst: 5, PerAddrPerH: 6, Burst: 1000, PerH: 1000}, false},
		{"kept", L{PerAddrBurst: 2, PerAddrPerH: 3, Burst: 4, PerH: 7}, L{PerAddrBurst: 2, PerAddrPerH: 3, Burst: 4, PerH: 7}, false},
		{"PerAddrBurst -1", L{PerAddrBurst: -1}, L{}, true},
		{"PerAddrPerH -1", L{PerAddrPerH: -1}, L{}, true},
		{"Burst -1", L{Burst: -1}, L{}, true},
		{"PerH -1", L{PerH: -1}, L{}, true},
		{"PerAddrBurst 0.5", L{PerAddrBurst: 0.5}, L{}, true},
		{"PerAddrPerH 0.5", L{PerAddrPerH: 0.5}, L{}, true},
		{"Burst 0.5", L{Burst: 0.5}, L{}, true},
		{"PerH 0.5", L{PerH: 0.5}, L{}, true},
		{"PerAddrBurst 1", L{PerAddrBurst: 1}, L{PerAddrBurst: 1, PerAddrPerH: 6, Burst: 1000, PerH: 1000}, false},
		{"PerAddrPerH 1", L{PerAddrPerH: 1}, L{PerAddrBurst: 5, PerAddrPerH: 1, Burst: 1000, PerH: 1000}, false},
		{"Burst 1", L{Burst: 1}, L{PerAddrBurst: 5, PerAddrPerH: 6, Burst: 1, PerH: 1000}, false},
		{"PerH 1", L{PerH: 1}, L{PerAddrBurst: 5, PerAddrPerH: 6, Burst: 1000, PerH: 1}, false},
	} {
		got, err := signupLimits(tc.in)
		if tc.bad {
			if !errors.Is(err, ErrConfig) {
				t.Errorf("%s: err %v, want ErrConfig", tc.name, err)
			}
			continue
		}
		if err != nil || got != tc.want {
			t.Errorf("%s: (%+v, %v), want (%+v, nil)", tc.name, got, err, tc.want)
		}
	}
}

// ---- accept: handshakes in progress, the address cap, the answers (Task 5) -------

// The approved refusal texts, verbatim from the plan's Global Constraints
// (design 5.3, 5.4): every REFUSE below is compared with these literals, so a
// constant that drifted from them fails too.
const (
	litFull      = "The server is full right now. Try again later."
	litAddr      = "Too many players from your internet address are online. Try again later."
	litSigningIn = "Too many players are signing in right now. Try again later."
)

// idle opens a connection from remote that sends nothing. The client end gets
// a 5 s real-time deadline, which only stops a hung test.
func (se *senv) idle(name string, remote net.Addr) (net.Conn, *recConn) {
	conn, rc := se.dialFrom(name, remote)
	conn.SetDeadline(time.Now().Add(5 * time.Second))
	return conn, rc
}

// acceptRefused: a connection from remote sends a good HELLO and reads the
// serve loop's answer, REFUSE (zero mac) with seq 1, then the close.
func (se *senv) acceptRefused(name string, seed byte, remote net.Addr) wire.Refuse {
	se.t.Helper()
	conn, _ := se.idle(name, remote)
	c := newClient(se.t, conn, seed)
	c.sendHello(wire.Proto, buildServed)
	return c.readRefuse(1)
}

// acceptOpen: a connection from remote sends a good HELLO and reads CHALLENGE
// (accepted: its sign-in started). It is left in the handshake.
func (se *senv) acceptOpen(name string, seed byte, remote net.Addr) *client {
	se.t.Helper()
	conn, _ := se.idle(name, remote)
	c := newClient(se.t, conn, seed)
	c.sendHello(wire.Proto, buildServed)
	c.readChallenge(se.srvPub)
	return c
}

// want3 asserts a REFUSE is code 3 with the given text.
func want3(t *testing.T, what string, r wire.Refuse, text string) {
	t.Helper()
	if r.Code != 3 || r.Text != text {
		t.Errorf("%s: REFUSE (%d, %q), want (3, %q)", what, r.Code, r.Text, text)
	}
}

// wantAcceptCounts compares every accept refusal counter with want (absent: 0).
func wantAcceptCounts(t *testing.T, se *senv, want map[string]int) {
	t.Helper()
	for _, n := range []string{"tcp_refused", "tcp_refused_total", "tcp_refused_addr", "tcp_refused_handshakes", "tcp_refused_silent"} {
		if got := se.log.get(n); got != want[n] {
			t.Errorf("%s = %d, want %d", n, got, want[n])
		}
	}
}

// wantEOF: the client end reads no byte, only the close.
func wantEOF(t *testing.T, what string, conn net.Conn) {
	t.Helper()
	conn.SetReadDeadline(time.Now().Add(5 * time.Second))
	var b [1]byte
	if n, err := conn.Read(b[:]); n != 0 || err != io.EOF {
		t.Fatalf("%s: read %d bytes, err %v; want 0 and EOF (closed with no frame)", what, n, err)
	}
}

// waitTimers waits until the fake clock holds at least n live timers due at at.
func (c *fakeClock) waitTimers(t *testing.T, at time.Time, n int) {
	t.Helper()
	deadline := time.Now().Add(5 * time.Second)
	for time.Now().Before(deadline) {
		c.mu.Lock()
		k := 0
		for _, ft := range c.timers {
			if !ft.stopped && !ft.fired && ft.at.Equal(at) {
				k++
			}
		}
		c.mu.Unlock()
		if k >= n {
			return
		}
		time.Sleep(time.Millisecond)
	}
	t.Fatalf("fewer than %d timers due at %v within 5 s", n, at)
}

func (se *senv) nConns() int {
	se.srv.mu.Lock()
	defer se.srv.mu.Unlock()
	return se.srv.nConns
}

// Design 5.2 (a): 4 handshakes in progress per address by default. Four idle
// connections from 10.0.0.9; the 5th is answered REFUSE 3 with the
// signing-in text; another address is accepted.
func TestHandshakesPerAddr(t *testing.T) {
	se := newServeEnv(t, nil)
	var held []*recConn
	for i := 0; i < 4; i++ {
		_, rc := se.idle("idle", ipFrom(9))
		held = append(held, rc)
	}
	want3(t, "5th from 10.0.0.9", se.acceptRefused("fifth", 0x50, ipFrom(9)), litSigningIn)
	wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_handshakes": 1})
	se.acceptOpen("other", 0x60, ipFrom(8))
	for i, rc := range held {
		if rc.isClosed() {
			t.Errorf("idle connection %d of 4 closed", i+1)
		}
	}
	wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_handshakes": 1})
}

// Design 5.2 (c): the server-wide count. Handshakes 3: three idle connections
// from three addresses; a 4th address is answered with the signing-in text.
func TestHandshakesTotal(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.Handshakes = 3; c.Tcp.HandshakesPerAddr = 4 })
	for i := 1; i <= 3; i++ {
		se.idle("idle", ipFrom(byte(i)))
	}
	want3(t, "4th address", se.acceptRefused("fourth", 0x40, ipFrom(4)), litSigningIn)
	wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_handshakes": 1})
}

// The handshake count drops at WELCOME: six keys from one address sign in one
// after another (6 > 4 handshakes, under the address cap of 32) and all six
// stay open. Signups PerAddrBurst 10, so the new-player throttle does not bind.
func TestSequentialSigninsFromOneAddress(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Signups.PerAddrBurst = 10 })
	var cs []*sclient
	for i, n := range []string{"KASUMI", "HAYATE", "AYANE", "RYU", "LEI", "TINA"} {
		cs = append(cs, se.signIn(n, byte(0x10+0x10*i), signOpt{remote: ipFrom(7)}))
	}
	for _, c := range cs {
		c.sentinel("held open")
	}
	wantAcceptCounts(t, se, nil)
}

// Design 5.2 (b) and 5.3: the address cap answers REFUSE 3 with the address
// text (replaces the silent close of TestConnectionsPerAddress).
func TestAddrCapAnswers(t *testing.T) {
	t.Run("signed in", func(t *testing.T) {
		se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.ConnsPerAddr = 3 })
		for i, n := range []string{"KASUMI", "HAYATE", "AYANE"} {
			se.signIn(n, byte(0x10+0x10*i), signOpt{remote: ipFrom(3)})
		}
		want3(t, "4th from 10.0.0.3", se.acceptRefused("fourth", 0x40, ipFrom(3)), litAddr)
		wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_addr": 1})
	})
	// Both the address cap and the handshakes hold: the address cap goes first.
	t.Run("before handshakes", func(t *testing.T) {
		se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.ConnsPerAddr = 3; c.Tcp.HandshakesPerAddr = 3 })
		for i := 0; i < 3; i++ {
			se.idle("idle", ipFrom(4))
		}
		want3(t, "4th from 10.0.0.4", se.acceptRefused("fourth", 0x40, ipFrom(4)), litAddr)
		wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_addr": 1})
	})
}

// Design 5.3, goal G3: a full server answers REFUSE 3 with the full text. Conns
// 2 (and ConnsPerAddr 2): two signed in from 10.0.0.1; a new address is told
// the server is full; from 10.0.0.1 both the total and the address cap hold,
// and the total goes first.
func TestFullServerAnswers(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.Conns = 2; c.Tcp.ConnsPerAddr = 2 })
	se.signIn("KASUMI", 0x10, signOpt{remote: ipFrom(1)})
	se.signIn("HAYATE", 0x20, signOpt{remote: ipFrom(1)})
	want3(t, "3rd from a new address", se.acceptRefused("third", 0x30, ipFrom(2)), litFull)
	wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_total": 1})
	want3(t, "4th from the full address", se.acceptRefused("fourth", 0x40, ipFrom(1)), litFull)
	wantAcceptCounts(t, se, map[string]int{"tcp_refused": 2, "tcp_refused_total": 2})
}

// Design 5.3: at most RefuseSlots answers at once, each within 2 s (the
// default RefuseWait); past the slots, the old silent close. Conns 1,
// RefuseSlots 2: two held answers, the 4th closed before any byte; at 2 s
// (not 1 ns before) both held ones are closed with no frame, and their slots
// are free again.
func TestRefuseSlotsThenSilent(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.Conns = 1; c.Tcp.RefuseSlots = 2 })
	se.signIn("KASUMI", 0x10, signOpt{remote: ipFrom(1)})
	t0 := se.clk.Now()
	h1, r1 := se.idle("held1", ipFrom(2))
	h2, r2 := se.idle("held2", ipFrom(3))
	s4, r4 := se.idle("silent", ipFrom(4))
	select {
	case <-r4.closed:
	case <-time.After(5 * time.Second):
		t.Fatalf("the 4th connection (no slot left) was not closed")
	}
	wantEOF(t, "the 4th connection", s4)
	wantAcceptCounts(t, se, map[string]int{"tcp_refused": 3, "tcp_refused_total": 2, "tcp_refused_silent": 1})

	se.clk.waitTimers(t, t0.Add(2*time.Second), 2)
	se.advance(2*time.Second - time.Nanosecond)
	if r1.isClosed() || r2.isClosed() {
		t.Fatalf("a held answer closed before 2 s (%v, %v)", r1.isClosed(), r2.isClosed())
	}
	se.advance(time.Nanosecond)
	wantEOF(t, "held 1 at 2 s", h1)
	wantEOF(t, "held 2 at 2 s", h2)

	se.waitFor("both answers ended", func() bool {
		se.srv.mu.Lock()
		defer se.srv.mu.Unlock()
		return len(se.srv.refusing) == 0
	})
	want3(t, "after the slots were freed", se.acceptRefused("again", 0x50, ipFrom(5)), litFull)
	wantAcceptCounts(t, se, map[string]int{"tcp_refused": 4, "tcp_refused_total": 3, "tcp_refused_silent": 1})
}

// Design 5.3: a HELLO that fails to parse, a wrong proto or a build not served
// (unknown, or listed with a refuse text), or a first frame that is not a
// HELLO, during a refusal answer: just close, no REFUSE of any code. The
// HELLO write returning shows the answer read it (a pipe write waits for the
// reader), and tcp_refused_silent 0 shows it was not the silent close.
func TestRefuseReplyBadHello(t *testing.T) {
	hello := func(c *client, proto uint16, build string) []byte {
		h := wire.Hello{Proto: proto, BuildId: build}
		copy(h.ClientEph[:], c.eph.PublicKey().Bytes())
		return h.Marshal()
	}
	for _, tc := range []struct {
		name  string
		frame func(c *client) wire.Frame
	}{
		{"unknown build", func(c *client) wire.Frame {
			return wire.Frame{Type: wire.TypeHello, Seq: 1, Body: hello(c, wire.Proto, "m1-nobody")}
		}},
		{"build with a refuse text", func(c *client) wire.Frame {
			return wire.Frame{Type: wire.TypeHello, Seq: 1, Body: hello(c, wire.Proto, buildOld)}
		}},
		{"wrong proto", func(c *client) wire.Frame {
			return wire.Frame{Type: wire.TypeHello, Seq: 1, Body: hello(c, 1, buildServed)}
		}},
		{"body does not parse", func(c *client) wire.Frame {
			return wire.Frame{Type: wire.TypeHello, Seq: 1, Body: []byte{1, 2, 3}}
		}},
		{"not a hello", func(c *client) wire.Frame {
			return wire.Frame{Type: wire.TypePing, Seq: 1, Body: hello(c, wire.Proto, buildServed)}
		}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.Conns = 1 })
			se.signIn("KASUMI", 0x10, signOpt{remote: ipFrom(1)})
			conn, _ := se.idle("bad", ipFrom(2))
			c := newClient(t, conn, 0x20)
			if err := wire.WriteFrame(conn, nil, wire.DirClient, tc.frame(c)); err != nil {
				t.Fatalf("write the first frame: %v (the answer did not read it)", err)
			}
			wantEOF(t, "after the first frame", conn)
			wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_total": 1})
		})
	}
}

// Design 5.2 (a): the count drops when the handshake ends: WELCOME, REFUSE,
// timeout, closed by the client. Each end is followed by the wait for its
// counter, then the next connection is accepted. release is held until the
// last row, so each slot must have been freed by run's own call before the
// counter. Last row (exactness): one slot, so of two new handshakes the first
// is accepted and the second answered. Run once with the address count at 1
// and once with the server-wide count at 1.
func TestHandshakeCountDropsOnEveryEnd(t *testing.T) {
	for _, tc := range []struct {
		name string
		mod  func(l *TcpLimits)
	}{
		{"per address 1", func(l *TcpLimits) { l.HandshakesPerAddr = 1 }},
		{"total 1", func(l *TcpLimits) { l.Handshakes = 1 }},
	} {
		t.Run(tc.name, func(t *testing.T) {
			se := newServeEnv(t, func(c *ServeConfig) { tc.mod(&c.Tcp) })
			gate := make(chan struct{})
			var once sync.Once
			let := func() { once.Do(func() { close(gate) }) }
			t.Cleanup(let) // before the server's Close (cleanups run last first)
			se.srv.hookRelease = func() { <-gate }
			from := ipFrom(6)

			a := se.signIn("KASUMI", 0x10, signOpt{remote: from})
			se.waitFor("signins 1", func() bool { return se.log.get("signins") == 1 })

			b := se.acceptOpen("proof", 0x20, from)
			b.sendSignin(signinOpt{name: "HAYATE", badSig: true})
			if r := b.readRefuse(2); r.Code != RefuseProof {
				t.Fatalf("bad proof: REFUSE code %d, want %d", r.Code, RefuseProof)
			}
			se.waitFor("signin_refused 1", func() bool { return se.log.get("signin_refused") == 1 })

			c := se.acceptOpen("slow", 0x30, from)
			se.advance(HandshakeLimit)
			c.wantClosed()
			se.waitFor("signin_timeouts 1", func() bool { return se.log.get("signin_timeouts") == 1 })

			d := se.acceptOpen("quit", 0x40, from)
			d.conn.Close()
			se.waitFor("signin_failed 1", func() bool { return se.log.get("signin_failed") == 1 })

			let()
			se.waitFor("only A's connection left", func() bool { return se.nConns() == 1 })
			se.acceptOpen("first", 0x50, from)
			want3(t, "second of one slot", se.acceptRefused("second", 0x60, from), litSigningIn)
			wantAcceptCounts(t, se, map[string]int{"tcp_refused": 1, "tcp_refused_handshakes": 1})
			a.sentinel("A still signed in")
		})
	}
}

// panicRand panics once when armed, then reads crypto/rand.
type panicRand struct{ armed atomic.Bool }

func (p *panicRand) Read(b []byte) (int, error) {
	if p.armed.CompareAndSwap(true, false) {
		panic("injected sign-in bug")
	}
	return rand.Read(b)
}

// A panic inside the sign-in (ledger R7) ends only that connection, and its
// end (release) frees its handshake slot: one slot per address and in total,
// the next connection from that address is accepted.
func TestHandshakePanicFreesSlot(t *testing.T) {
	pr := &panicRand{}
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Tcp.HandshakesPerAddr, c.Tcp.Handshakes = 1, 1
		c.Handshake.Rand = pr
	})
	pr.armed.Store(true)
	conn, _ := se.idle("bug", ipFrom(6))
	c := newClient(t, conn, 0x10)
	c.sendHello(wire.Proto, buildServed)
	c.wantClosed()
	se.waitFor("the panicked connection's end", func() bool { return se.nConns() == 0 })
	if n := se.log.get("panics"); n != 1 {
		t.Fatalf("panics = %d, want 1", n)
	}
	se.acceptOpen("next", 0x20, ipFrom(6))
	wantAcceptCounts(t, se, nil)
}

// SL-T5a: Close ends a refusal answer still waiting for its HELLO (its 2 s
// timer is on the server's clock, which nobody moves here).
func TestCloseEndsRefusalReplies(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Tcp.Conns = 1 })
	se.signIn("KASUMI", 0x10, signOpt{})
	t0 := se.clk.Now()
	h, rc := se.idle("held", ipFrom(2))
	se.clk.waitTimers(t, t0.Add(2*time.Second), 1)
	if rc.isClosed() {
		t.Fatalf("the held answer closed before Close")
	}
	done := make(chan struct{})
	go func() { se.srv.Close(); close(done) }()
	select {
	case <-done:
	case <-time.After(5 * time.Second):
		t.Fatalf("Close did not return within 5 s (a refusal answer kept it waiting)")
	}
	if !rc.isClosed() {
		t.Fatalf("the held connection is open after Close")
	}
	wantEOF(t, "the held connection after Close", h)
}

// TcpLimits defaults (design 5.2-5.3, WIRE.md W4): zero takes the default;
// each new field negative is a config error; 1 is kept.
func TestTcpLimitsDefaults(t *testing.T) {
	got, err := TcpLimits{}.withDefaults()
	want := TcpLimits{ConnsPerAddr: 32, Conns: 256, ReqRate: 50, ReqBurst: 100, Idle: 60 * time.Second,
		PingAfter: 20 * time.Second, WriteStall: 10 * time.Second, JoinerGrace: 5 * time.Second, ExpireEvery: time.Second,
		HandshakesPerAddr: 4, Handshakes: 64, RefuseSlots: 16, RefuseWait: 2 * time.Second}
	if err != nil || got != want {
		t.Fatalf("defaults (%+v, %v), want (%+v, nil)", got, err, want)
	}
	for _, tc := range []struct {
		name string
		l    TcpLimits
	}{
		{"HandshakesPerAddr -1", TcpLimits{HandshakesPerAddr: -1}},
		{"Handshakes -1", TcpLimits{Handshakes: -1}},
		{"RefuseSlots -1", TcpLimits{RefuseSlots: -1}},
		{"RefuseWait -1", TcpLimits{RefuseWait: -1}},
	} {
		if _, err := tc.l.withDefaults(); !errors.Is(err, ErrConfig) {
			t.Errorf("%s: err %v, want ErrConfig", tc.name, err)
		}
	}
	kept, err := TcpLimits{HandshakesPerAddr: 1, Handshakes: 1, RefuseSlots: 1, RefuseWait: 1}.withDefaults()
	if err != nil || kept.HandshakesPerAddr != 1 || kept.Handshakes != 1 || kept.RefuseSlots != 1 || kept.RefuseWait != 1 {
		t.Errorf("ones: (%+v, %v), want each kept at 1", kept, err)
	}
}

func memberCatalog(t *testing.T, f wire.Frame) wire.MemberCatalog {
	t.Helper()
	if f.Type != wire.TypeMemberCatalog {
		t.Fatalf("got frame type %d, want MEMBER_CATALOG (%d)", f.Type, wire.TypeMemberCatalog)
	}
	mc, err := wire.UnmarshalMemberCatalog(f.Body)
	if err != nil {
		t.Fatal(err)
	}
	return mc
}

func (c *sclient) setCatalog(cat []byte) uint8 {
	c.t.Helper()
	seq := c.send(wire.TypeCatalogSet, wire.CatalogSet{Catalog: cat}.Marshal())
	return ack(c.t, c.next(), seq)
}

func (se *senv) hasCatalog(number uint32) bool {
	se.srv.mu.Lock()
	defer se.srv.mu.Unlock()
	p := se.srv.players[number]
	return p != nil && len(p.catalog) > 0
}

// Proto = 1 (old 0.3.10 client) is refused during handshake with REFUSE code 5.
func TestProto1Refused(t *testing.T) {
	se := newServeEnv(t, nil)
	conn, _ := se.dial("proto1")
	c := newClient(t, conn, 0x10)
	c.sendHello(1, buildServed)
	r := c.readRefuse(1)
	if r.Code != RefuseProto {
		t.Fatalf("proto 1 REFUSE code = %d, want %d (RefuseProto)", r.Code, RefuseProto)
	}
	c.wantClosed()
	se.waitFor("signin_refused 1", func() bool { return se.log.get("signin_refused") == 1 })
}

// CATALOG_SET stores opaque bytes per player, pushes MEMBER_CATALOG strictly
// before MEMBERS in FIFO order, skips self, deduplicates unchanged revisions on
// heartbeats / EndpointChanged / 3rd-player joins, and re-sends after a member
// leaves and rejoins the same room token.
func TestCatalogSetAndFifoBeforeMembers(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 3 })
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("AYANE", 0x30, signOpt{})

	catA := []byte{1, 1, 0, 1, 1, 5, 12, 1, 1, 0xAA, 0xBB}
	catB := []byte{1, 1, 2, 1, 1, 6, 14, 2, 3, 0xCC, 0xDD}
	catC := []byte{1, 1, 3, 1, 0, 7, 15, 1, 1, 0xEE}

	if st := a.setCatalog(catA); st != rooms.StatusDone {
		t.Fatalf("A CATALOG_SET status %d, want 0", st)
	}
	// A creates room: A must NOT receive MEMBER_CATALOG for itself before MEMBERS.
	tok := a.create(sidA)

	if st := b.setCatalog(catB); st != rooms.StatusDone {
		t.Fatalf("B CATALOG_SET status %d, want 0", st)
	}
	// B joins: B gets MEMBER_CATALOG(A) -> MEMBERS -> ROOM_JOINED;
	// A gets MEMBER_CATALOG(B) -> MEMBERS.
	seq := b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mcForB := memberCatalog(t, b.next())
	if mcForB.Sid != sidA || mcForB.Number != a.w.Number || !bytes.Equal(mcForB.Catalog, catA) {
		t.Fatalf("B got MEMBER_CATALOG %+v, want A's catalog", mcForB)
	}
	mB := members(t, b.next())
	if mB.Sid != sidA || mB.Token != tok || len(mB.Members) != 2 {
		t.Fatalf("B got MEMBERS %+v", mB)
	}
	rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body)
	if err != nil || rj.Req != seq || rj.Status != rooms.StatusDone || rj.Token != tok {
		t.Fatalf("B got ROOM_JOINED %+v %v", rj, err)
	}

	mcForA := memberCatalog(t, a.next())
	if mcForA.Sid != sidA || mcForA.Number != b.w.Number || !bytes.Equal(mcForA.Catalog, catB) {
		t.Fatalf("A got MEMBER_CATALOG %+v, want B's catalog", mcForA)
	}
	if mA := members(t, a.next()); len(mA.Members) != 2 {
		t.Fatalf("A got MEMBERS len %d, want 2", len(mA.Members))
	}

	// Heartbeat and EndpointChanged must NOT re-send MEMBER_CATALOG to A or B.
	hbSeq := a.send(wire.TypeRoomHeartbeat, wire.RoomHeartbeat{Sid: sidA, Filled: 2}.Marshal())
	if st := ack(t, a.next(), hbSeq); st != rooms.StatusDone {
		t.Fatalf("HEARTBEAT status %d", st)
	}
	se.eps.Store(a.w.Number, netip.MustParseAddrPort("10.1.2.3:4567"))
	se.srv.EndpointChanged(a.w.Number)
	members(t, a.next())
	members(t, b.next())
	a.sentinel("no duplicate MEMBER_CATALOG on EndpointChanged for A")
	b.sentinel("no duplicate MEMBER_CATALOG on EndpointChanged for B")

	// 3rd player C uploads catalog and joins:
	// - C receives MEMBER_CATALOG(A), MEMBER_CATALOG(B), MEMBERS([A,B,C]), ROOM_JOINED
	// - A and B each receive ONLY MEMBER_CATALOG(C) before MEMBERS (no re-send of A/B!)
	if st := c.setCatalog(catC); st != rooms.StatusDone {
		t.Fatalf("C CATALOG_SET status %d, want 0", st)
	}
	seq = c.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mc1 := memberCatalog(t, c.next())
	mc2 := memberCatalog(t, c.next())
	if mc1.Number != a.w.Number || !bytes.Equal(mc1.Catalog, catA) || mc2.Number != b.w.Number || !bytes.Equal(mc2.Catalog, catB) {
		t.Fatalf("C got MEMBER_CATALOG (%d, %d), want A then B", mc1.Number, mc2.Number)
	}
	if mC := members(t, c.next()); len(mC.Members) != 3 {
		t.Fatalf("C got MEMBERS len %d, want 3", len(mC.Members))
	}
	if rj, err := wire.UnmarshalRoomJoined(c.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != rooms.StatusDone {
		t.Fatalf("C got ROOM_JOINED %+v %v", rj, err)
	}
	for _, peer := range []*sclient{a, b} {
		mc := memberCatalog(t, peer.next())
		if mc.Number != c.w.Number || !bytes.Equal(mc.Catalog, catC) {
			t.Fatalf("peer %d got MEMBER_CATALOG for %d, want C (%d)", peer.w.Number, mc.Number, c.w.Number)
		}
		if m := members(t, peer.next()); len(m.Members) != 3 {
			t.Fatalf("peer %d got MEMBERS len %d, want 3", peer.w.Number, len(m.Members))
		}
	}

	// B leaves and rejoins the same room on the same connection:
	// B cleared its room map on leave, and A/C pruned B on MEMBERS([A,C]), so
	// rejoining re-delivers A & C to B and B to A & C (not A<->C).
	lvSeq := b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	if st := ack(t, b.next(), lvSeq); st != rooms.StatusDone {
		t.Fatalf("B LEAVE status %d", st)
	}
	members(t, a.next())
	members(t, c.next())

	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mcRe1 := memberCatalog(t, b.next())
	mcRe2 := memberCatalog(t, b.next())
	if mcRe1.Number != a.w.Number || mcRe2.Number != c.w.Number {
		t.Fatalf("B rejoin got MEMBER_CATALOG (%d, %d), want A then C", mcRe1.Number, mcRe2.Number)
	}
	members(t, b.next())
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != rooms.StatusDone {
		t.Fatalf("B rejoin ROOM_JOINED %+v %v", rj, err)
	}
	for _, peer := range []*sclient{a, c} {
		mc := memberCatalog(t, peer.next())
		if mc.Number != b.w.Number || !bytes.Equal(mc.Catalog, catB) {
			t.Fatalf("peer %d after B rejoin got MEMBER_CATALOG for %d, want B", peer.w.Number, mc.Number)
		}
		members(t, peer.next())
	}
}

// Empty catalog returns ACK 0 and skips pushing; malformed/oversize returns
// ACK 2 while keeping the connection alive and prior catalog intact; clearing a
// previously non-empty catalog while in a room pushes an empty MEMBER_CATALOG
// once; over-rate returns ACK 7; disconnecting outside a room clears catalog.
func TestCatalogEmptyAndMalformed(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 3 })
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("AYANE", 0x30, signOpt{})

	// Empty catalog -> ACK 0, no push when B joins.
	if st := a.setCatalog(nil); st != rooms.StatusDone {
		t.Fatalf("empty CATALOG_SET status %d, want 0", st)
	}
	a.create(sidA)
	seq := b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	members(t, b.next()) // directly MEMBERS, no MEMBER_CATALOG
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("B ROOM_JOINED %+v %v", rj, err)
	}
	members(t, a.next())

	// Valid non-empty catalog uploaded while in room -> live push to B.
	catA := []byte{1, 1, 4, 1, 1, 8, 20, 1, 1, 0x42}
	if st := a.setCatalog(catA); st != rooms.StatusDone {
		t.Fatalf("A live CATALOG_SET status %d, want 0", st)
	}
	mc := memberCatalog(t, b.next())
	if mc.Sid != sidA || mc.Number != a.w.Number || !bytes.Equal(mc.Catalog, catA) {
		t.Fatalf("B live MEMBER_CATALOG %+v, want catA", mc)
	}
	a.sentinel("A did not get its own live MEMBER_CATALOG")

	// Malformed bodies: truncated (ErrShort), trailing byte (ErrTrailing), and
	// oversize MaxCatalog+1 (ErrBound). Wire integers are little-endian.
	oversize := make([]byte, 2+wire.MaxCatalog+1)
	binary.LittleEndian.PutUint16(oversize[:2], wire.MaxCatalog+1)
	for _, bad := range []struct {
		name    string
		body    []byte
		wantErr error
	}{
		{"truncated", []byte{0x01}, wire.ErrShort},
		{"trailing", []byte{0x01, 0x00, 0xAA, 0xBB}, wire.ErrTrailing},
		{"oversize", oversize, wire.ErrBound},
	} {
		if _, err := wire.UnmarshalCatalogSet(bad.body); !errors.Is(err, bad.wantErr) {
			t.Fatalf("malformed %s vector decoded err = %v, want %v", bad.name, err, bad.wantErr)
		}
		seq := a.send(wire.TypeCatalogSet, bad.body)
		if st := ack(t, a.next(), seq); st != rooms.StatusRefused {
			t.Fatalf("malformed %s CATALOG_SET status %d, want 2 (StatusRefused)", bad.name, st)
		}
	}
	// Connection stayed alive and prior catA was kept: C joins and receives catA.
	b.sentinel("no push on malformed CATALOG_SET")
	seq = c.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mcC := memberCatalog(t, c.next())
	if mcC.Number != a.w.Number || !bytes.Equal(mcC.Catalog, catA) {
		t.Fatalf("C got MEMBER_CATALOG %+v, want preserved catA", mcC)
	}
	members(t, c.next())
	if rj, err := wire.UnmarshalRoomJoined(c.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("C ROOM_JOINED %+v %v", rj, err)
	}
	members(t, a.next())
	members(t, b.next())

	// Clearing a previously non-empty catalog while in room pushes empty
	// MEMBER_CATALOG to peers once; a second empty CATALOG_SET pushes nothing.
	if st := a.setCatalog(nil); st != rooms.StatusDone {
		t.Fatalf("A clearing CATALOG_SET status %d, want 0", st)
	}
	for _, peer := range []*sclient{b, c} {
		mc := memberCatalog(t, peer.next())
		if mc.Sid != sidA || mc.Number != a.w.Number || len(mc.Catalog) != 0 {
			t.Fatalf("peer %d clear MEMBER_CATALOG %+v, want empty catalog for A", peer.w.Number, mc)
		}
	}
	if st := a.setCatalog(nil); st != rooms.StatusDone {
		t.Fatalf("A second empty CATALOG_SET status %d, want 0", st)
	}
	b.sentinel("no push on second empty CATALOG_SET")
	c.sentinel("no push on second empty CATALOG_SET")

	// Disconnecting outside any room clears cached catalog immediately.
	d := se.signIn("HITOMI", 0x40, signOpt{})
	if st := d.setCatalog([]byte{1, 2, 3}); st != rooms.StatusDone {
		t.Fatalf("D CATALOG_SET status %d, want 0", st)
	}
	if !se.hasCatalog(d.w.Number) {
		t.Fatalf("D catalog not stored")
	}
	d.conn.Close()
	<-se.ended
	if se.hasCatalog(d.w.Number) {
		t.Fatalf("D catalog was not cleared on disconnect outside any room")
	}

	// Rate-limited CATALOG_SET returns ACK status 7 (StatusRate).
	se2 := newServeEnv(t, func(c *ServeConfig) { c.Tcp.ReqRate = 1; c.Tcp.ReqBurst = 1 })
	r := se2.signIn("RYU", 0x50, signOpt{})
	r.sentinel("consumes the single token")
	if st := r.setCatalog([]byte{1, 2, 3}); st != StatusRate {
		t.Fatalf("over-rate CATALOG_SET status %d, want 7 (StatusRate)", st)
	}
}

// Review Focus 3: a joiner's catalog is retained across brief TCP drops within
// JoinerGrace so new joiners still receive it ahead of MEMBERS; reconnecting
// and sending an updated CATALOG_SET pushes live to current room members; when
// DropPlayer removes the disconnected joiner after JoinerGrace, its catalog is
// cleared.
func TestCatalogRetainedAcrossJoinerGraceAndLiveReconnectPush(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 3
		c.Tcp.JoinerGrace = 30 * time.Second
	})
	h := se.signIn("KASUMI", 0x10, signOpt{})
	a := se.signIn("HAYATE", 0x20, signOpt{})
	b := se.signIn("AYANE", 0x30, signOpt{})

	catA1 := []byte{1, 1, 0, 1, 1, 5, 10, 1, 1, 0x11}
	catA2 := []byte{1, 1, 0, 1, 1, 5, 11, 1, 1, 0x22}
	catB := []byte{1, 1, 1, 1, 1, 6, 12, 1, 1, 0x33}

	h.create(sidA)
	if st := a.setCatalog(catA1); st != rooms.StatusDone {
		t.Fatalf("A CATALOG_SET status %d", st)
	}
	if rj := a.join(sidA); rj.Status != rooms.StatusDone {
		t.Fatalf("A join status %d", rj.Status)
	}
	mcH := memberCatalog(t, h.next())
	if mcH.Number != a.w.Number || !bytes.Equal(mcH.Catalog, catA1) {
		t.Fatalf("H got MEMBER_CATALOG %+v, want catA1", mcH)
	}
	members(t, h.next())

	// Joiner A drops TCP: stays in room during JoinerGrace, catalog MUST stay retained.
	a.conn.Close()
	<-se.ended
	se.advance(10 * time.Second)
	if !se.hasCatalog(a.w.Number) {
		t.Fatalf("A catalog cleared prematurely during JoinerGrace")
	}

	// B uploads catalog and joins while A is disconnected: B MUST still receive
	// A's retained MEMBER_CATALOG strictly before MEMBERS.
	if st := b.setCatalog(catB); st != rooms.StatusDone {
		t.Fatalf("B CATALOG_SET status %d", st)
	}
	seq := b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mcB := memberCatalog(t, b.next())
	if mcB.Sid != sidA || mcB.Number != a.w.Number || !bytes.Equal(mcB.Catalog, catA1) {
		t.Fatalf("B got MEMBER_CATALOG %+v, want A's retained catA1", mcB)
	}
	if m := members(t, b.next()); len(m.Members) != 3 {
		t.Fatalf("B got MEMBERS len %d, want 3", len(m.Members))
	}
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("B ROOM_JOINED %+v %v", rj, err)
	}
	// Host H gets B's catalog before MEMBERS, and NOT a duplicate of A.
	mcHB := memberCatalog(t, h.next())
	if mcHB.Number != b.w.Number || !bytes.Equal(mcHB.Catalog, catB) {
		t.Fatalf("H got MEMBER_CATALOG %+v, want catB", mcHB)
	}
	members(t, h.next())

	// A reconnects within JoinerGrace and sends updated CATALOG_SET(catA2):
	// both H and B receive updated MEMBER_CATALOG(A, catA2) live!
	a2 := se.signIn("HAYATE", 0x21, signOpt{player: a.player})
	if st := a2.setCatalog(catA2); st != rooms.StatusDone {
		t.Fatalf("A2 live CATALOG_SET status %d", st)
	}
	for _, peer := range []*sclient{h, b} {
		mc := memberCatalog(t, peer.next())
		if mc.Sid != sidA || mc.Number != a.w.Number || !bytes.Equal(mc.Catalog, catA2) {
			t.Fatalf("peer %d got live MEMBER_CATALOG %+v, want catA2", peer.w.Number, mc)
		}
	}
	// On the new connection a2, sentCatalogs was reset, so the next MEMBERS
	// snapshot (e.g. via EndpointChanged) delivers B's catalog ahead of MEMBERS.
	se.srv.EndpointChanged(h.w.Number)
	mcForA2 := memberCatalog(t, a2.next())
	if mcForA2.Number != b.w.Number || !bytes.Equal(mcForA2.Catalog, catB) {
		t.Fatalf("reconnected A2 got MEMBER_CATALOG %+v, want catB", mcForA2)
	}
	members(t, a2.next())
	members(t, h.next())
	members(t, b.next())

	// A disconnects again and stays gone past JoinerGrace -> DropPlayer removes A
	// from the room and clears A's cached catalog.
	a2.conn.Close()
	<-se.ended
	se.advance(30 * time.Second)
	if m := members(t, h.next()); len(m.Members) != 2 {
		t.Fatalf("H MEMBERS after A drop len %d, want 2", len(m.Members))
	}
	if m := members(t, b.next()); len(m.Members) != 2 {
		t.Fatalf("B MEMBERS after A drop len %d, want 2", len(m.Members))
	}
	if se.hasCatalog(a.w.Number) {
		t.Fatalf("A catalog was not cleared after DropPlayer removed disconnected joiner")
	}

	// Behavioral confirmation: A reconnects without sending CATALOG_SET and rejoins ->
	// H and B get MEMBERS directly with no MEMBER_CATALOG for A.
	a3 := se.signIn("HAYATE", 0x22, signOpt{player: a.player})
	seq = a3.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mcA3 := memberCatalog(t, a3.next())
	if mcA3.Number != b.w.Number || !bytes.Equal(mcA3.Catalog, catB) {
		t.Fatalf("A3 got MEMBER_CATALOG %+v, want catB", mcA3)
	}
	members(t, a3.next())
	if rj, err := wire.UnmarshalRoomJoined(a3.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("A3 ROOM_JOINED %+v %v", rj, err)
	}
	members(t, h.next())
	members(t, b.next())
}

// Host A drops TCP while its room survives until Expiry: even past JoinerGrace,
// A's catalog is retained so B receives it ahead of MEMBERS on join; once the
// room expires, A's catalog is cleared.
func TestCatalogHostRoomSurvivalAndExpiryClear(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Expiry = 15 * time.Second
		c.Tcp.JoinerGrace = 5 * time.Second
	})
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})

	catA := []byte{1, 1, 0, 1, 1, 5, 10, 1, 1, 0x77}
	if st := a.setCatalog(catA); st != rooms.StatusDone {
		t.Fatalf("A CATALOG_SET status %d", st)
	}
	a.create(sidA)

	// Host A drops TCP. Advance past JoinerGrace (5s) but before Expiry (15s).
	a.conn.Close()
	<-se.ended
	se.advance(6 * time.Second)
	if !se.hasCatalog(a.w.Number) {
		t.Fatalf("host A catalog cleared while host room is still alive")
	}

	// B joins while host A is disconnected: B receives A's retained catalog before MEMBERS.
	seq := b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mc := memberCatalog(t, b.next())
	if mc.Sid != sidA || mc.Number != a.w.Number || !bytes.Equal(mc.Catalog, catA) {
		t.Fatalf("B got MEMBER_CATALOG %+v, want host A's retained catA", mc)
	}
	members(t, b.next())
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("B ROOM_JOINED %+v %v", rj, err)
	}

	// Advance to Expiry (total 15s): silent host A is evicted (catalog cleared),
	// B gets MEMBERS([B], flags=0) and stays in hostAbsent room until B leaves.
	se.advance(9 * time.Second)
	m := members(t, b.next())
	if m.Sid != sidA || len(m.Members) != 1 || m.Members[0].Number != b.w.Number || m.Members[0].Flags != 0 {
		t.Fatalf("B MEMBERS after host A expiry %+v", m)
	}
	if se.hasCatalog(a.w.Number) {
		t.Fatalf("host A catalog was not cleared after host A was evicted while disconnected")
	}
	// B leaves the hostAbsent room so B can join A's new room sidB below.
	lvSeq := b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	if st := ack(t, b.next(), lvSeq); st != rooms.StatusDone {
		t.Fatalf("B ROOM_LEAVE status %d", st)
	}

	// Behavioral confirmation: A reconnects without CATALOG_SET, creates new room,
	// B joins -> B gets MEMBERS directly with no MEMBER_CATALOG for A.
	sidB := [8]byte{'S', 'I', 'D', 'B'}
	a2 := se.signIn("KASUMI", 0x11, signOpt{player: a.player})
	a2.create(sidB)
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidB}.Marshal())
	members(t, b.next())
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("B join sidB ROOM_JOINED %+v %v", rj, err)
	}
	members(t, a2.next())
}

// Covers boundary and edge cases:
// - exact MaxCatalog (32768 B) succeeds and is pushed intact before MEMBERS;
// - host ROOM_DELETE while a joiner is disconnected in JoinerGrace clears that joiner's catalog;
// - client-sent MEMBER_CATALOG (53) closes the connection as a bad frame;
// - REPLACED resets sentCatalogs on the new connection so re-joining receives fresh MEMBER_CATALOG.
func TestCatalogMaxSizeReplacedAndHostDeletePrunesJoiner(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 3 })
	h := se.signIn("KASUMI", 0x10, signOpt{})
	j := se.signIn("HAYATE", 0x20, signOpt{})

	maxCat := bytes.Repeat([]byte{0x5A}, wire.MaxCatalog)
	if st := h.setCatalog(maxCat); st != rooms.StatusDone {
		t.Fatalf("host MaxCatalog CATALOG_SET status %d, want 0", st)
	}
	if st := j.setCatalog([]byte{1, 2, 3, 4}); st != rooms.StatusDone {
		t.Fatalf("joiner CATALOG_SET status %d, want 0", st)
	}
	h.create(sidA)

	seq := j.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mc := memberCatalog(t, j.next())
	if mc.Sid != sidA || mc.Number != h.w.Number || !bytes.Equal(mc.Catalog, maxCat) {
		t.Fatalf("joiner MaxCatalog MEMBER_CATALOG len %d, want %d", len(mc.Catalog), wire.MaxCatalog)
	}
	members(t, j.next())
	if rj, err := wire.UnmarshalRoomJoined(j.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("joiner ROOM_JOINED %+v %v", rj, err)
	}
	mcH := memberCatalog(t, h.next())
	if mcH.Number != j.w.Number || !bytes.Equal(mcH.Catalog, []byte{1, 2, 3, 4}) {
		t.Fatalf("host MEMBER_CATALOG %+v", mcH)
	}
	members(t, h.next())

	// REPLACED: j2 replaces j while in sidA -> j is dropped from sidA, j2 has fresh sentCatalogs.
	j2 := se.signIn("HAYATE", 0x21, signOpt{player: j.player})
	if f := j.next(); f.Type != wire.TypeReplaced {
		t.Fatalf("replaced session got type %d, want REPLACED", f.Type)
	}
	<-se.ended
	if m := members(t, h.next()); len(m.Members) != 1 {
		t.Fatalf("host MEMBERS after REPLACED len %d, want 1", len(m.Members))
	}
	// j2 joins sidA: receives fresh MEMBER_CATALOG(h, maxCat) before MEMBERS.
	seq = j2.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mc2 := memberCatalog(t, j2.next())
	if mc2.Number != h.w.Number || len(mc2.Catalog) != wire.MaxCatalog {
		t.Fatalf("j2 after REPLACED got MEMBER_CATALOG len %d, want %d", len(mc2.Catalog), wire.MaxCatalog)
	}
	members(t, j2.next())
	if rj, err := wire.UnmarshalRoomJoined(j2.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("j2 ROOM_JOINED %+v %v", rj, err)
	}
	// Host also receives j2's retained catalog (j2 was still connected after REPLACED).
	if se.hasCatalog(j.w.Number) {
		memberCatalog(t, h.next())
	}
	members(t, h.next())

	// j2 disconnects (within JoinerGrace), then host deletes sidA -> j2's catalog MUST be cleared.
	if st := j2.setCatalog([]byte{9, 8, 7}); st != rooms.StatusDone {
		t.Fatalf("j2 CATALOG_SET status %d", st)
	}
	memberCatalog(t, h.next())
	j2.conn.Close()
	<-se.ended
	if !se.hasCatalog(j.w.Number) {
		t.Fatalf("j2 catalog cleared prematurely during JoinerGrace")
	}
	delSeq := h.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	if st := ack(t, h.next(), delSeq); st != rooms.StatusDone {
		t.Fatalf("host ROOM_DELETE status %d", st)
	}
	// sidA is now hostAbsent with j2 still in JoinerGrace; once JoinerGrace expires, j2 is dropped and its catalog clears.
	se.advance(DefaultJoinerGrace)
	if se.hasCatalog(j.w.Number) {
		t.Fatalf("disconnected joiner catalog was not cleared after JoinerGrace dropped last hostAbsent member")
	}

	// Client-sent MEMBER_CATALOG (53) is rejected as a bad frame and closes the connection.
	bad := se.signIn("HITOMI", 0x30, signOpt{})
	bad.send(wire.TypeMemberCatalog, wire.MemberCatalog{Sid: sidA, Number: 1}.Marshal())
	bad.wantClosedNoFrame("client-sent MEMBER_CATALOG")
}

// Regression tests for:
// 1. Stale Gone in onGone (sid re-created by another host before onGone runs)
//    still prunes the disconnected former host's cached catalog.
// 2. pushLiveCatalog iterates s.sent[sid].snap.Members under s.mu, so a peer
//    who left the room does not receive a spurious MEMBER_CATALOG or poisoned
//    sentCatalogs and still gets the updated catalog upon rejoining.
func TestCatalogStaleGoneAndLivePushLeaveRace(t *testing.T) {
	// Use a very long ExpireEvery so the background tick does not race with
	// our manual rooms.Expire() + re-create + onGone() sequence.
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 3
		c.Rooms.Expiry = 15 * time.Second
		c.Tcp.ExpireEvery = 24 * time.Hour
		c.Tcp.JoinerGrace = 5 * time.Second
	})
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("AYANE", 0x30, signOpt{})

	// 1. Disconnected host A's room expires; C re-creates sidA before onGone(gone)
	// runs -> onGone drops stale Gone but MUST still clear A's cached catalog.
	if st := a.setCatalog([]byte{1, 1, 0, 1, 1, 5, 10, 1, 1, 0x55}); st != rooms.StatusDone {
		t.Fatalf("A CATALOG_SET status %d", st)
	}
	a.create(sidA)
	a.conn.Close()
	<-se.ended
	se.advance(15 * time.Second) // past both JoinerGrace (5s) and Expiry (15s)
	if !se.hasCatalog(a.w.Number) {
		t.Fatalf("A catalog cleared before rooms.Expire ran")
	}
	expRes := se.srv.rooms.Expire()
	if len(expRes.Gone) != 1 || expRes.Gone[0].Number != a.w.Number {
		t.Fatalf("Expire() = %+v, want single Gone for host A", expRes)
	}
	// C immediately re-creates sidA at a higher table Version before onGone(gone).
	c.create(sidA)
	se.srv.onGone(expRes.Gone, true)
	if n := se.log.get("gone_stale_dropped"); n != 1 {
		t.Fatalf("gone_stale_dropped = %d, want 1", n)
	}
	if se.hasCatalog(a.w.Number) {
		t.Fatalf("disconnected host A catalog leaked when stale Gone was dropped")
	}
	c.sentinel("C's re-created room stays unaffected")

	// 2. pushLiveCatalog uses s.sent[sid].snap.Members under s.mu: B joins C's
	// room, leaves, then C updates catalog -> B gets no spurious MEMBER_CATALOG
	// and B's rejoin still receives C's updated catalog ahead of MEMBERS.
	catC1 := []byte{1, 1, 2, 1, 1, 6, 12, 1, 1, 0x11}
	catC2 := []byte{1, 1, 2, 1, 1, 6, 13, 1, 1, 0x22}
	if st := c.setCatalog(catC1); st != rooms.StatusDone {
		t.Fatalf("C CATALOG_SET catC1 status %d", st)
	}
	seq := b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mc1 := memberCatalog(t, b.next())
	if mc1.Number != c.w.Number || !bytes.Equal(mc1.Catalog, catC1) {
		t.Fatalf("B initial MEMBER_CATALOG %+v, want catC1", mc1)
	}
	members(t, b.next())
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("B ROOM_JOINED %+v %v", rj, err)
	}
	members(t, c.next())

	lvSeq := b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	if st := ack(t, b.next(), lvSeq); st != rooms.StatusDone {
		t.Fatalf("B LEAVE status %d", st)
	}
	members(t, c.next())

	if st := c.setCatalog(catC2); st != rooms.StatusDone {
		t.Fatalf("C CATALOG_SET catC2 status %d", st)
	}
	b.sentinel("B receives no spurious MEMBER_CATALOG after leaving")

	// Rejoining the same (sidA, token) on the same connection must still receive catC2.
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	mc2 := memberCatalog(t, b.next())
	if mc2.Number != c.w.Number || !bytes.Equal(mc2.Catalog, catC2) {
		t.Fatalf("B rejoin MEMBER_CATALOG %+v, want catC2", mc2)
	}
	members(t, b.next())
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != 0 {
		t.Fatalf("B rejoin ROOM_JOINED %+v %v", rj, err)
	}
	members(t, c.next())
}

// Regression test: a superseded (REPLACED) connection with a pipelined CATALOG_SET
// must NOT overwrite the newer session's p.catalog, bump p.catalogRev, or push a
// stale MEMBER_CATALOG to room peers.
func TestCatalogSetIgnoredOnSupersededConnection(t *testing.T) {
	se := newServeEnv(t, nil)
	h := se.signIn("KASUMI", 0x10, signOpt{})
	j1 := se.signIn("HAYATE", 0x20, signOpt{})
	h.create(sidA)
	j1.join(sidA)
	members(t, h.next())

	// Capture j1's *conn before j2 supersedes it.
	se.srv.mu.Lock()
	oldConn := se.srv.players[j1.w.Number].cur
	se.srv.mu.Unlock()
	if oldConn == nil {
		t.Fatalf("expected non-nil initial conn for joiner")
	}

	// j2 connects as the same player, replacing j1, re-joins sidA, and publishes catNew.
	j2 := se.signIn("HAYATE", 0x21, signOpt{player: j1.player})
	if f := j1.next(); f.Type != wire.TypeReplaced {
		t.Fatalf("j1 got type %d, want REPLACED", f.Type)
	}
	for n := <-se.ended; n != j1.w.Number; n = <-se.ended {
	}
	members(t, h.next()) // j1 left on replace

	catNew := []byte{1, 1, 5, 1, 1, 6, 12, 1, 1, 0xAA}
	if st := j2.setCatalog(catNew); st != rooms.StatusDone {
		t.Fatalf("j2 CATALOG_SET status %d", st)
	}
	j2.join(sidA)
	mc := memberCatalog(t, h.next())
	if mc.Number != j2.w.Number || !bytes.Equal(mc.Catalog, catNew) {
		t.Fatalf("host got %+v, want catNew", mc)
	}
	members(t, h.next())

	se.srv.mu.Lock()
	revBefore := se.srv.players[j2.w.Number].catalogRev
	se.srv.mu.Unlock()

	// Simulate a pipelined CATALOG_SET arriving on the superseded connection oldConn.
	catStale := []byte{1, 1, 5, 1, 1, 6, 15, 1, 1, 0xBB}
	staleFrame := wire.Frame{
		Type: wire.TypeCatalogSet,
		Seq:  99,
		Body: wire.CatalogSet{Catalog: catStale}.Marshal(),
	}
	if ok := se.srv.dispatch(oldConn, staleFrame); ok {
		t.Fatalf("dispatch(oldConn, CATALOG_SET) = true, want false")
	}

	se.srv.mu.Lock()
	gotCat := append([]byte(nil), se.srv.players[j2.w.Number].catalog...)
	revAfter := se.srv.players[j2.w.Number].catalogRev
	se.srv.mu.Unlock()

	if !bytes.Equal(gotCat, catNew) {
		t.Fatalf("p.catalog overwritten by superseded conn: got %x, want %x", gotCat, catNew)
	}
	if revAfter != revBefore {
		t.Fatalf("p.catalogRev bumped by superseded conn: got %d, want %d", revAfter, revBefore)
	}
	h.sentinel("host receives no stale MEMBER_CATALOG from superseded conn")
}

func (c *sclient) promoList() wire.Promos {
	c.t.Helper()
	c.send(wire.TypePromoList, wire.PromoList{}.Marshal())
	f := c.expect(wire.TypePromos)
	p, err := wire.UnmarshalPromos(f.Body)
	if err != nil {
		c.t.Fatalf("UnmarshalPromos: %v", err)
	}
	return p
}

func (c *sclient) promoClaim(id string, stage uint8) uint8 {
	c.t.Helper()
	return c.promoClaimLobby(id, stage, 0)
}

func (c *sclient) promoClaimLobby(id string, stage, lobbyId uint8) uint8 {
	c.t.Helper()
	seq := c.send(wire.TypePromoClaim, wire.PromoClaim{Id: id, Stage: stage, LobbyId: lobbyId}.Marshal())
	st := ack(c.t, c.next(), seq)
	if st == StatusOk {
		f := c.expect(wire.TypeEconomyState)
		es, err := wire.UnmarshalEconomyState(f.Body)
		if err != nil || es.Req != 0 {
			c.t.Fatalf("after PROMO_CLAIM StatusOk: ECONOMY_STATE (%+v, %v), want Req=0", es, err)
		}
	}
	return st
}

func TestPromoListNilEngine(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})

	got := a.promoList()
	if got.ZackCashPct != wire.MinZackCashPct || len(got.Items) != 0 {
		t.Fatalf("nil engine PROMO_LIST = %+v, want zack_cash_pct=%d and 0 items", got, wire.MinZackCashPct)
	}
	if st := a.promoClaim("holiday-2026", wire.PromoStagePopup); st != StatusInvalid {
		t.Fatalf("nil engine PROMO_CLAIM status = %d, want %d (StatusInvalid)", st, StatusInvalid)
	}
}

func TestPromoListAndClaimFlow(t *testing.T) {
	// fakeClock starts at 2026-11-24T12:00:00Z.
	eng, err := promos.New(
		150,
		[]promos.CashEvent{
			{
				Id:          "weekend-2x",
				StartsAt:    "2026-11-24T11:00:00Z",
				EndsAt:      "2026-11-24T12:30:00Z",
				ZackCashPct: 200,
			},
		},
		[]promos.Promo{
			{
				Id:                "holiday-2026",
				StartsAt:          "2026-11-24T00:00:00Z",
				EndsAt:            "2026-11-24T13:00:00Z",
				ZackCash:          10000,
				LobbyId:           7,
				LobbyFallbackPick: true,
				PopupText:         "Happy Holidays!",
				NikkiGrantText:    "Here is your lobby!",
				NikkiPickText:     "Pick another lobby!",
			},
			{
				Id:        "cash-only",
				StartsAt:  "2026-11-24T00:00:00Z",
				EndsAt:    "2026-11-24T13:00:00Z",
				ZackCash:  5000,
				PopupText: "Bonus cash!",
			},
		},
	)
	if err != nil {
		t.Fatalf("promos.New: %v", err)
	}

	se := newServeEnv(t, func(c *ServeConfig) { c.Promos = eng })
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})

	// Active cash event (200%) + both promos active.
	got := a.promoList()
	if got.ZackCashPct != 200 || len(got.Items) != 2 {
		t.Fatalf("initial PROMO_LIST = %+v, want pct=200 and 2 items", got)
	}
	wantFlags := uint8(wire.PromoFlagPopupPending | wire.PromoFlagLobbyPending | wire.PromoFlagLobbyFallbackPick)
	if got.Items[0].Id != "holiday-2026" || got.Items[0].Flags != wantFlags || got.Items[0].ZackCash != 10000 || got.Items[0].LobbyId != 7 {
		t.Fatalf("item[0] = %+v, want holiday-2026 flags=%#02x", got.Items[0], wantFlags)
	}

	// Claim stage 1 (popup) -> ACK(StatusOk); subsequent PROMO_LIST clears popup_pending.
	if st := a.promoClaim("holiday-2026", wire.PromoStagePopup); st != StatusOk {
		t.Fatalf("claim stage 1 status = %d, want %d", st, StatusOk)
	}
	got = a.promoList()
	wantAfterPopup := uint8(wire.PromoFlagLobbyPending | wire.PromoFlagLobbyFallbackPick)
	if len(got.Items) != 2 || got.Items[0].Id != "holiday-2026" || got.Items[0].Flags != wantAfterPopup {
		t.Fatalf("after stage 1 PROMO_LIST = %+v, want holiday-2026 flags=%#02x", got, wantAfterPopup)
	}

	// Duplicate claim of stage 1 is idempotent -> ACK(StatusOk).
	if st := a.promoClaim("holiday-2026", wire.PromoStagePopup); st != StatusOk {
		t.Fatalf("duplicate claim stage 1 status = %d, want %d", st, StatusOk)
	}

	// Unknown promo ID and unclaimable stage (lobby stage on popup-only promo) -> ACK(StatusInvalid).
	if st := a.promoClaim("no-such-promo", wire.PromoStagePopup); st != StatusInvalid {
		t.Fatalf("unknown promo claim status = %d, want %d", st, StatusInvalid)
	}
	if st := a.promoClaim("cash-only", wire.PromoStageLobby); st != StatusInvalid {
		t.Fatalf("unclaimable lobby stage status = %d, want %d", st, StatusInvalid)
	}

	// Advance clock past ends_at (12:00 -> 14:00, past both cash event 12:30 and promos 13:00).
	se.advance(2 * time.Hour)

	// Player A already claimed stage 1 of holiday-2026, so lobby_pending still shows and can be claimed.
	// Cash event expired so ZackCashPct falls back to base 150.
	got = a.promoList()
	if got.ZackCashPct != 150 || len(got.Items) != 1 || got.Items[0].Id != "holiday-2026" || got.Items[0].Flags != wantAfterPopup {
		t.Fatalf("expired PROMO_LIST for A = %+v, want pct=150 and holiday-2026 lobby_pending", got)
	}
	if st := a.promoClaim("holiday-2026", wire.PromoStageLobby); st != StatusOk {
		t.Fatalf("expired stage 2 claim for A status = %d, want %d", st, StatusOk)
	}
	got = a.promoList()
	if got.ZackCashPct != 150 || len(got.Items) != 0 {
		t.Fatalf("after stage 2 PROMO_LIST for A = %+v, want pct=150 and 0 items", got)
	}

	// Player B never claimed stage 1, so after expiry sees 0 promos and cannot claim.
	gotB := b.promoList()
	if gotB.ZackCashPct != 150 || len(gotB.Items) != 0 {
		t.Fatalf("expired PROMO_LIST for B = %+v, want pct=150 and 0 items", gotB)
	}
	if st := b.promoClaim("holiday-2026", wire.PromoStagePopup); st != StatusInvalid {
		t.Fatalf("expired stage 1 claim for B status = %d, want %d", st, StatusInvalid)
	}
}

func TestMatchAttestationAndForfeitEndToEnd(t *testing.T) {
	eng, err := promos.New(200, nil, nil)
	if err != nil {
		t.Fatal(err)
	}
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Promos = eng
		c.Rooms.Cap = 4
	})
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})

	// 1. Normal 1v1 Tournament match settlement: both earn/lose GP and winner earns 200% cash.
	a.create(sidA)
	if rj := b.join(sidA); rj.Status != 0 {
		t.Fatalf("B join: %+v", rj)
	}
	members(t, a.next())

	ms := wire.MatchStart{
		Sid:      sidA,
		MatchSeq: 1,
		Track:    1,
		Mode:     matches.ModeTournament,
		Rounds:   2,
		TeamA:    []uint64{a.w.Xuid},
		TeamB:    []uint64{b.w.Xuid},
	}
	seq := a.send(wire.TypeMatchStart, ms.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A MATCH_START status %d, want 0", st)
	}
	msB := ms
	msB.MatchSeq = 77
	seq = b.send(wire.TypeMatchStart, msB.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_START status %d, want 0", st)
	}

	// Unilateral forfeit_by_other while B is still connected must NOT settle or penalize B (Review Focus #2).
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 1, Outcome: wire.MatchOutcomeForfeitByOther}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A premature forfeit_by_other ACK status %d, want 0", st)
	}
	se.advance(20 * time.Second)
	a.sentinel("no settlement on unilateral forfeit while B connected")
	b.sentinel("no settlement on unilateral forfeit while B connected")
	// B reports a normal outcome -> conflict closes match 1 cleanly with 0 GP delta.
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 77, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B conflict close MATCH_RESULT status %d", st)
	}
	if confA, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body); err != nil || confA.Status != wire.MatchStatusConflict || confA.GpDelta != 0 {
		t.Fatalf("A conflict MATCH_SETTLED = (%+v, %v)", confA, err)
	}
	if confB, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body); err != nil || confB.Status != wire.MatchStatusConflict || confB.GpDelta != 0 {
		t.Fatalf("B conflict MATCH_SETTLED = (%+v, %v)", confB, err)
	}

	// Start a fresh singles match on MatchSeq=2 (TeamAWin agreed by both).
	ms2 := wire.MatchStart{
		Sid:      sidA,
		MatchSeq: 2,
		Track:    1,
		Mode:     matches.ModeSingle,
		Rounds:   2,
		TeamA:    []uint64{a.w.Xuid},
		TeamB:    []uint64{b.w.Xuid},
	}
	seq = a.send(wire.TypeMatchStart, ms2.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A MATCH_START 2 failed")
	}
	ms2B := ms2
	ms2B.MatchSeq = 200
	seq = b.send(wire.TypeMatchStart, ms2B.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_START 2 failed")
	}
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 2, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A MATCH_RESULT failed")
	}
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 200, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_RESULT failed")
	}

	settledA, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body)
	if err != nil || settledA.MatchSeq != 2 || settledA.Status != wire.MatchStatusSettled ||
		settledA.NewGp != 10100 || settledA.GpDelta != 100 || settledA.NewCash != 10200 || settledA.CashDelta != 200 {
		t.Fatalf("A MATCH_SETTLED = (%+v, %v)", settledA, err)
	}
	settledB, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body)
	if err != nil || settledB.MatchSeq != 200 || settledB.Status != wire.MatchStatusSettled ||
		settledB.NewGp != 9900 || settledB.GpDelta != -100 || settledB.NewCash != 10000 || settledB.CashDelta != 0 {
		t.Fatalf("B MATCH_SETTLED = (%+v, %v)", settledB, err)
	}

	// Host ROOM_LEAVE is a no-op in DOA4 and must NOT mark host A as departed.
	msHostLeave := wire.MatchStart{
		Sid: sidA, MatchSeq: 3, Track: 1, Mode: matches.ModeSingle, Rounds: 2,
		TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid},
	}
	seq = a.send(wire.TypeMatchStart, msHostLeave.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A MATCH_START 3 failed")
	}
	seq = b.send(wire.TypeMatchStart, msHostLeave.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_START 3 failed")
	}
	seq = a.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("host ROOM_LEAVE failed")
	}
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 3, Outcome: wire.MatchOutcomeForfeitByOther}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_RESULT 3 failed")
	}
	a.sentinel("host ROOM_LEAVE did not trigger forfeit")
	b.sentinel("host ROOM_LEAVE did not trigger forfeit")
	// Close match 3 cleanly via conflict before leaving sidA.
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 3, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A close match 3 failed")
	}
	if _, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body); err != nil {
		t.Fatal(err)
	}
	if _, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body); err != nil {
		t.Fatal(err)
	}

	// 2. Review Focus #3: Host deletes room via ROOM_DELETE before joiner's MATCH_RESULT(forfeit_by_other).
	// Use a fresh sidB so MatchKey is distinct from MatchSeq 3 (already in sidA).
	sidB := [8]byte{'S', 'I', 'D', 'B', 1, 2, 3, 4}
	seq = b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B leave sidA failed")
	}
	members(t, a.next())
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A delete sidA failed")
	}

	a.create(sidB)
	if rj := b.join(sidB); rj.Status != 0 {
		t.Fatalf("B join sidB: %+v", rj)
	}
	members(t, a.next())

	ms3 := wire.MatchStart{
		Sid: sidB, MatchSeq: 10, Track: 1, Mode: matches.ModeTournament, Rounds: 2,
		TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid},
	}
	seq = a.send(wire.TypeMatchStart, ms3.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A MATCH_START sidB failed")
	}
	seq = b.send(wire.TypeMatchStart, ms3.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_START sidB failed")
	}
	// Host A rage-quits with ROOM_DELETE -> sidB stays alive in hostAbsent for B while A's departure arms forfeit.
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidB}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A ROOM_DELETE sidB failed")
	}
	if m := members(t, b.next()); m.Sid != sidB || len(m.Members) != 1 || m.Members[0].Number != b.w.Number || m.Members[0].Flags != 0 {
		t.Fatalf("B MEMBERS after host rage-quit = %+v", m)
	}
	se.advance(2 * time.Second)
	// Joiner B reports forfeit_by_other -> settles immediately against departed host A!
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidB, MatchSeq: 10, Outcome: wire.MatchOutcomeForfeitByOther}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_RESULT forfeit_by_other failed")
	}
	forfB, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body)
	if err != nil || forfB.Status != wire.MatchStatusForfeit || forfB.NewGp != 9900 || forfB.GpDelta != 0 {
		t.Fatalf("B forfeit MATCH_SETTLED = (%+v, %v)", forfB, err)
	}
	// Host A also receives MATCH_SETTLED (still connected) and store drops A by dcGP (-100 - 8 upset - 300 = -408).
	forfA, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body)
	if err != nil || forfA.Status != wire.MatchStatusForfeit || forfA.NewGp != 9692 || forfA.GpDelta != -408 {
		t.Fatalf("A forfeit MATCH_SETTLED = (%+v, %v)", forfA, err)
	}
	inspA, err := se.st.InspectPlayer(a.w.Number)
	if err != nil || inspA.Gp0f != 9692 || inspA.WinStreak0f != 0 {
		t.Fatalf("store A after forfeit = (%+v, %v)", inspA, err)
	}
	// B leaves hostAbsent sidB before joining sidC below.
	seq = b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidB}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B ROOM_LEAVE sidB failed")
	}

	// 3. Tournament ROOM_BONUS_CLAIM + a host TCP disconnect nobody claims, which costs nothing.
	sidC := [8]byte{'S', 'I', 'D', 'C', 1, 2, 3, 4}
	a.create(sidC)
	if rj := b.join(sidC); rj.Status != 0 {
		t.Fatalf("B join sidC: %+v", rj)
	}
	members(t, a.next())
	// First settle a tournament win for B so B is eligible for ROOM_BONUS_CLAIM.
	ms4 := wire.MatchStart{Sid: sidC, MatchSeq: 11, Track: 1, Mode: matches.ModeTournament, Rounds: 2, TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid}}
	seq = a.send(wire.TypeMatchStart, ms4.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatal("start 4A")
	}
	seq = b.send(wire.TypeMatchStart, ms4.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatal("start 4B")
	}
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidC, MatchSeq: 11, Outcome: wire.MatchOutcomeTeamBWin}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatal("result 4A")
	}
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidC, MatchSeq: 11, Outcome: wire.MatchOutcomeTeamBWin}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatal("result 4B")
	}
	if _, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body); err != nil {
		t.Fatal(err)
	}
	if _, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body); err != nil {
		t.Fatal(err)
	}
	// B claims tournament room bonus (rounds=2, peak=2 -> +40 GP, MatchSeq=0).
	seq = b.send(wire.TypeRoomBonusClaim, wire.RoomBonusClaim{Sid: sidC, Track: 1, Mode: matches.ModeTournament, Rounds: 2}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("ROOM_BONUS_CLAIM status %d, want 0", st)
	}
	bonusB, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body)
	if err != nil || bonusB.MatchSeq != 0 || bonusB.Status != wire.MatchStatusSettled || bonusB.GpDelta != 40 {
		t.Fatalf("B ROOM_BONUS_CLAIM MATCH_SETTLED = (%+v, %v)", bonusB, err)
	}

	// Now start another match in sidC, then Host A closes TCP and B reports nothing -> nobody pays.
	ms5 := wire.MatchStart{Sid: sidC, MatchSeq: 12, Track: 1, Mode: matches.ModeSingle, Rounds: 2, TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid}}
	seq = a.send(wire.TypeMatchStart, ms5.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatal("start 5A")
	}
	seq = b.send(wire.TypeMatchStart, ms5.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatal("start 5B")
	}
	inspA, err = se.st.InspectPlayer(a.w.Number)
	if err != nil {
		t.Fatal(err)
	}
	a.conn.Close()
	<-se.ended
	for i := 0; i < 15; i++ {
		se.advance(time.Second)
	}
	inspA2, err := se.st.InspectPlayer(a.w.Number)
	if err != nil || inspA2.Gp0f != inspA.Gp0f {
		t.Fatalf("A paid for a TCP disconnect nobody claimed: before=%d after=(%+v, %v)", inspA.Gp0f, inspA2, err)
	}

	// Client-sent server-only frame types (TypeMatchSettled, TypeEconomyState) are rejected.
	b.send(wire.TypeMatchSettled, wire.MatchSettled{}.Marshal())
	b.wantClosedNoFrame("client-sent MATCH_SETTLED")
}

func TestEconomyMigrateBuyMilestoneEquipAndPromo(t *testing.T) {
	eng, err := promos.New(100, nil, []promos.Promo{
		{
			Id:                "holiday-2026",
			StartsAt:          "2026-11-24T00:00:00Z",
			EndsAt:            "2026-12-01T00:00:00Z",
			ZackCash:          10000,
			LobbyId:           8,
			LobbyFallbackPick: true,
		},
		{
			Id:                "fallback-lobby",
			StartsAt:          "2026-11-24T00:00:00Z",
			EndsAt:            "2026-12-01T00:00:00Z",
			LobbyId:           8,
			LobbyFallbackPick: true,
		},
	})
	if err != nil {
		t.Fatal(err)
	}

	// Pre-seed a legacy pre-rollout player record (no "economy" field, 10 wins in view 0x0C, 15000 GP in 0x0F).
	priv := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x5A}, 32))
	srvPub := priv.Public().(ed25519.PublicKey)
	legacySeed := bytes.Repeat([]byte{0x77}, 32)
	legacyKey := ed25519.NewKeyFromSeed(legacySeed)
	var legacyPub [32]byte
	copy(legacyPub[:], legacyKey.Public().(ed25519.PublicKey))

	clk := newFakeClock()
	dir := t.TempDir()
	preSt, err := store.Open(dir, clk.Now)
	if err != nil {
		t.Fatal(err)
	}
	// Create record then write legacy players.json without economy.
	pl, err := preSt.SignIn(legacyPub, "LEGACY")
	if err != nil {
		t.Fatal(err)
	}
	preSt.Close()

	// Write legacy players.json directly via store test-compatible JSON shape.
	legacyJSON := `{
 "last_number": 1,
 "keys": {
  "` + strings.ToLower(hexEncode(legacyPub[:])) + `": 1
 },
 "players": {
  "1": {
   "number": 1,
   "xuid": ` + formatUint64(pl.Xuid) + `,
   "name": "LEGACY",
   "stats": {
    "12": {"8201": {"type": 1, "raw": "0a00000000000000"}},
    "15": {"8216": {"type": 2, "raw": "983a000000000000"}}
   }
  }
 }
}`
	if err := os.WriteFile(filepath.Join(dir, "players.json"), []byte(legacyJSON), 0o600); err != nil {
		t.Fatal(err)
	}

	st, err := store.Open(dir, clk.Now)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { st.Close() })

	e := &env{
		t:   t,
		clk: clk,
		st:  st,
		cfg: Config{
			ServerKey:  priv,
			Builds:     []Build{{Id: buildServed}},
			UdpPort:    7400,
			HeartbeatS: 5,
			Sessions:   NewSessions(),
			Now:        clk.Now,
			AfterFunc:  clk.AfterFunc,
		},
		srvPub: srvPub,
	}
	se := &senv{env: e, dir: dir, rec: &recorder{}, log: &countLog{counts: map[string]int{}}, ended: make(chan uint32, 64)}
	srv, err := NewServer(ServeConfig{
		Handshake:              e.cfg,
		Store:                  st,
		Rooms:                  rooms.Config{Expiry: 24 * time.Hour},
		Promos:                 eng,
		MilestoneThresholdsSec: []uint64{60, 180},
		Tcp:                    TcpLimits{Idle: 48 * time.Hour, PingAfter: 24 * time.Hour, WriteStall: 7 * time.Second},
		Log:                    se.log,
	})
	if err != nil {
		t.Fatal(err)
	}
	srv.hookEnded = func(n uint32) { se.ended <- n }
	se.srv = srv
	se.ln = &pipeListener{ch: make(chan net.Conn), done: make(chan struct{})}
	go srv.Serve(se.ln)
	t.Cleanup(func() { se.ln.Close(); srv.Close() })

	c := se.signIn("LEGACY", 0x77, signOpt{player: legacyKey})

	// 1. ECONOMY_GET shows migration_eligible=true and Gp0f=15000.
	seq := c.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	es, err := wire.UnmarshalEconomyState(c.expect(wire.TypeEconomyState).Body)
	if err != nil || es.Req != seq || es.Flags != wire.EconomyFlagMigrationEligible || es.Gp0f != 15000 {
		t.Fatalf("initial ECONOMY_GET = (%+v, %v)", es, err)
	}

	// 2. PROMO_CLAIM before ECONOMY_MIGRATE returns ACK(StatusInvalid) (ErrEconomyNotReady).
	if stCode := c.promoClaim("holiday-2026", wire.PromoStagePopup); stCode != StatusInvalid {
		t.Fatalf("pre-migration PROMO_CLAIM status = %d, want %d", stCode, StatusInvalid)
	}

	// 3. ECONOMY_MIGRATE caps cash to 25_000 + 10*2_000 = 45_000.
	defOwnedZ, err := economy.Compress(economy.DefaultOwned())
	if err != nil {
		t.Fatal(err)
	}
	defEquipZ, err := economy.Compress(economy.DefaultEquip())
	if err != nil {
		t.Fatal(err)
	}
	seq = c.send(wire.TypeEconomyMigrate, wire.EconomyMigrate{
		ZackCash:    999_999,
		PlaytimeSec: 50,
		OwnedZ:      defOwnedZ,
		EquipZ:      defEquipZ,
	}.Marshal())
	esMig, err := wire.UnmarshalEconomyState(c.expect(wire.TypeEconomyState).Body)
	if err != nil || esMig.Req != seq || esMig.Flags&wire.EconomyFlagMigrated == 0 ||
		esMig.ZackCash != 45_000 || esMig.PlaytimeSec != 50 {
		t.Fatalf("ECONOMY_MIGRATE = (%+v, %v)", esMig, err)
	}

	// Duplicate ECONOMY_MIGRATE returns ACK(StatusAlready).
	seq = c.send(wire.TypeEconomyMigrate, wire.EconomyMigrate{ZackCash: 100, OwnedZ: defOwnedZ, EquipZ: defEquipZ}.Marshal())
	if stCode := ack(t, c.next(), seq); stCode != stats.StatusAlready {
		t.Fatalf("duplicate ECONOMY_MIGRATE status = %d, want %d", stCode, stats.StatusAlready)
	}

	// 4. PROMO_CLAIM popup + Winter Wonderland direct lobby grant push ECONOMY_STATE(Req=0).
	seq = c.send(wire.TypePromoClaim, wire.PromoClaim{Id: "holiday-2026", Stage: wire.PromoStagePopup}.Marshal())
	if stCode := ack(t, c.next(), seq); stCode != StatusOk {
		t.Fatalf("PROMO_CLAIM popup status = %d", stCode)
	}
	esPush1, err := wire.UnmarshalEconomyState(c.expect(wire.TypeEconomyState).Body)
	if err != nil || esPush1.Req != 0 || esPush1.ZackCash != 55_000 {
		t.Fatalf("popup push ECONOMY_STATE = (%+v, %v)", esPush1, err)
	}

	seq = c.send(wire.TypePromoClaim, wire.PromoClaim{Id: "holiday-2026", Stage: wire.PromoStageLobby}.Marshal())
	if stCode := ack(t, c.next(), seq); stCode != StatusOk {
		t.Fatalf("PROMO_CLAIM lobby status = %d", stCode)
	}
	esPush2, err := wire.UnmarshalEconomyState(c.expect(wire.TypeEconomyState).Body)
	if err != nil || esPush2.Req != 0 {
		t.Fatalf("lobby push ECONOMY_STATE = (%+v, %v)", esPush2, err)
	}
	rawOwned, err := economy.DecompressExact(esPush2.OwnedZ, economy.OwnedSize)
	if err != nil {
		t.Fatal(err)
	}
	if mask, err := economy.LobbyMask(rawOwned); err != nil || mask != (1<<8) {
		t.Fatalf("after holiday lobby grant: mask = %#x (%v), want %#x", mask, err, 1<<8)
	}

	// Fallback lobby pick when lobby 8 is already owned: picking 0 or 8 fails; picking 3 grants bit 3.
	if stCode := c.promoClaimLobby("fallback-lobby", wire.PromoStageLobby, 0); stCode != StatusInvalid {
		t.Fatalf("fallback lobby_id=0 status = %d, want %d", stCode, StatusInvalid)
	}
	if stCode := c.promoClaimLobby("fallback-lobby", wire.PromoStageLobby, 8); stCode != StatusInvalid {
		t.Fatalf("fallback already-owned lobby_id=8 status = %d, want %d", stCode, StatusInvalid)
	}
	if stCode := c.promoClaimLobby("fallback-lobby", wire.PromoStageLobby, 3); stCode != StatusOk {
		t.Fatalf("fallback lobby_id=3 status = %d, want 0", stCode)
	}

	// 5. ECONOMY_BUY: spend 5000 on one new bit.
	inspMid, err := st.InspectPlayer(pl.Number)
	if err != nil || inspMid.OwnedLobbiesMask != ((1<<8)|(1<<3)) {
		t.Fatalf("inspect after fallback pick = (%+v, %v)", inspMid, err)
	}
	esCur, err := st.GetEconomy(pl.Number)
	if err != nil {
		t.Fatal(err)
	}
	ownedAfterFallback, err := economy.DecompressExact(esCur.OwnedZ, economy.OwnedSize)
	if err != nil {
		t.Fatal(err)
	}
	ownedBuy := append([]byte(nil), ownedAfterFallback...)
	ownedBuy[0x0100] |= 0x01
	ownedBuyZ, err := economy.Compress(ownedBuy)
	if err != nil {
		t.Fatal(err)
	}
	seq = c.send(wire.TypeEconomyBuy, wire.EconomyBuy{Cost: 5000, OwnedZ: ownedBuyZ}.Marshal())
	esBuy, err := wire.UnmarshalEconomyState(c.expect(wire.TypeEconomyState).Body)
	if err != nil || esBuy.Req != seq || esBuy.ZackCash != 50_000 {
		t.Fatalf("ECONOMY_BUY = (%+v, %v)", esBuy, err)
	}

	// Insufficient balance buy returns ACK(StatusRefused).
	ownedBadBuy := append([]byte(nil), ownedBuy...)
	ownedBadBuy[0x0101] |= 0x01
	ownedBadBuyZ, _ := economy.Compress(ownedBadBuy)
	seq = c.send(wire.TypeEconomyBuy, wire.EconomyBuy{Cost: 500_000, OwnedZ: ownedBadBuyZ}.Marshal())
	if stCode := ack(t, c.next(), seq); stCode != stats.StatusRefused {
		t.Fatalf("overspend ECONOMY_BUY status = %d, want %d", stCode, stats.StatusRefused)
	}

	// 6. ECONOMY_MILESTONE: advance 15s (50 + 15 = 65s >= threshold 60s), flushes playtime and claims 60s milestone.
	se.advance(15 * time.Second)
	ownedMs := append([]byte(nil), ownedBuy...)
	ownedMs[0x0200] |= 0x01
	ownedMsZ, err := economy.Compress(ownedMs)
	if err != nil {
		t.Fatal(err)
	}
	seq = c.send(wire.TypeEconomyMilestone, wire.EconomyMilestone{OwnedZ: ownedMsZ}.Marshal())
	esMs, err := wire.UnmarshalEconomyState(c.expect(wire.TypeEconomyState).Body)
	if err != nil || esMs.Req != seq || esMs.PlaytimeSec != 65 || esMs.MilestoneSec != 60 {
		t.Fatalf("ECONOMY_MILESTONE = (%+v, %v)", esMs, err)
	}

	// 7. ECONOMY_EQUIP updates equip_z and ACKs StatusOk; invalid equip returns StatusRefused.
	newEquip := economy.DefaultEquip()
	newEquip[0x0001] = 0x1B
	newEquipZ, err := economy.Compress(newEquip)
	if err != nil {
		t.Fatal(err)
	}
	seq = c.send(wire.TypeEconomyEquip, wire.EconomyEquip{EquipZ: newEquipZ}.Marshal())
	if stCode := ack(t, c.next(), seq); stCode != stats.StatusDone {
		t.Fatalf("ECONOMY_EQUIP status = %d, want 0", stCode)
	}
	seq = c.send(wire.TypeEconomyEquip, wire.EconomyEquip{EquipZ: []byte("not-zlib")}.Marshal())
	if stCode := ack(t, c.next(), seq); stCode != stats.StatusRefused {
		t.Fatalf("bad ECONOMY_EQUIP status = %d, want %d", stCode, stats.StatusRefused)
	}
}

func TestPlaytimeAccumulatedByServerClock(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})

	// Advance 60.4s -> ECONOMY_GET flushes 60s and retains 400ms remainder.
	se.advance(60*time.Second + 400*time.Millisecond)
	seq := a.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	es, err := wire.UnmarshalEconomyState(a.expect(wire.TypeEconomyState).Body)
	if err != nil || es.Req != seq || es.PlaytimeSec != 60 {
		t.Fatalf("ECONOMY_GET at 60.4s = (%+v, %v), want PlaytimeSec=60", es, err)
	}

	// Advance 59.6s (total 120.0s) and disconnect -> ended(c) flushes the remaining 60s!
	se.advance(59*time.Second + 600*time.Millisecond)
	a.conn.Close()
	if n := <-se.ended; n != a.w.Number {
		t.Fatalf("ended = %d, want %d", n, a.w.Number)
	}

	insp, err := se.st.InspectPlayer(a.w.Number)
	if err != nil || insp.PlaytimeSec != 120 {
		t.Fatalf("InspectPlayer after disconnect = (%+v, %v), want PlaytimeSec=120", insp, err)
	}
}

func TestPromoClaimAndEconomyBuyFlushPlaytime(t *testing.T) {
	eng, err := promos.New(
		100,
		nil,
		[]promos.Promo{
			{
				Id:        "mid-session-bonus",
				StartsAt:  "2026-11-24T00:00:00Z",
				EndsAt:    "2026-11-25T00:00:00Z",
				ZackCash:  10000,
				PopupText: "Mid-session bonus!",
			},
		},
	)
	if err != nil {
		t.Fatalf("promos.New: %v", err)
	}
	se := newServeEnv(t, func(c *ServeConfig) { c.Promos = eng })
	a := se.signIn("KASUMI", 0x10, signOpt{})

	seq := a.send(wire.TypeEconomyGet, wire.EconomyGet{}.Marshal())
	es0, err := wire.UnmarshalEconomyState(a.expect(wire.TypeEconomyState).Body)
	if err != nil || es0.Req != seq || es0.PlaytimeSec != 0 {
		t.Fatalf("initial ECONOMY_GET = (%+v, %v), want PlaytimeSec=0", es0, err)
	}

	// Advance clock mid-session, then claim promo: pushed ECONOMY_STATE{Req: 0} must include flushed playtime.
	se.advance(25 * time.Second)
	seq = a.send(wire.TypePromoClaim, wire.PromoClaim{Id: "mid-session-bonus", Stage: wire.PromoStagePopup}.Marshal())
	if stCode := ack(t, a.next(), seq); stCode != StatusOk {
		t.Fatalf("PROMO_CLAIM status = %d, want %d", stCode, StatusOk)
	}
	esPromo, err := wire.UnmarshalEconomyState(a.expect(wire.TypeEconomyState).Body)
	if err != nil || esPromo.Req != 0 || esPromo.PlaytimeSec != 25 || esPromo.ZackCash != es0.ZackCash+10000 {
		t.Fatalf("PROMO_CLAIM push ECONOMY_STATE = (%+v, %v), want Req=0 PlaytimeSec=25 ZackCash=%d", esPromo, err, es0.ZackCash+10000)
	}

	// Advance clock again, then buy: replied ECONOMY_STATE{Req: seq} must include flushed playtime.
	se.advance(17 * time.Second)
	owned, err := economy.DecompressExact(esPromo.OwnedZ, economy.OwnedSize)
	if err != nil {
		t.Fatal(err)
	}
	owned[0x0100] |= 0x01
	ownedZ, err := economy.Compress(owned)
	if err != nil {
		t.Fatal(err)
	}
	seq = a.send(wire.TypeEconomyBuy, wire.EconomyBuy{Cost: 5000, OwnedZ: ownedZ}.Marshal())
	esBuy, err := wire.UnmarshalEconomyState(a.expect(wire.TypeEconomyState).Body)
	if err != nil || esBuy.Req != seq || esBuy.PlaytimeSec != 42 || esBuy.ZackCash != esPromo.ZackCash-5000 {
		t.Fatalf("ECONOMY_BUY ECONOMY_STATE = (%+v, %v), want Req=%d PlaytimeSec=42 ZackCash=%d", esBuy, err, seq, esPromo.ZackCash-5000)
	}
}

func TestPromoListClampsCashPctForExcludedPlayer(t *testing.T) {
	eng, err := promos.New(200, nil, nil)
	if err != nil {
		t.Fatalf("promos.New: %v", err)
	}
	se := newServeEnv(t, func(c *ServeConfig) { c.Promos = eng })
	a := se.signIn("Tears", 0x10, signOpt{})
	b := se.signIn("KASUMI", 0x20, signOpt{})
	se.st.SetCashBonusExclusions([]uint32{a.w.Number})

	a.send(wire.TypePromoList, nil)
	pa, err := wire.UnmarshalPromos(a.expect(wire.TypePromos).Body)
	if err != nil || pa.ZackCashPct != wire.MinZackCashPct {
		t.Fatalf("excluded player PROMO_LIST = (%+v, %v), want ZackCashPct=%d", pa, err, wire.MinZackCashPct)
	}

	b.send(wire.TypePromoList, nil)
	pb, err := wire.UnmarshalPromos(b.expect(wire.TypePromos).Body)
	if err != nil || pb.ZackCashPct != 200 {
		t.Fatalf("normal player PROMO_LIST = (%+v, %v), want ZackCashPct=200", pb, err)
	}
}

func TestRoomClaimCleanHostDepartureAndRefusalCounters(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 4
		c.Rooms.MaxPerAddr = 1
	})
	a := se.signIn("KASUMI", 0x10, signOpt{remote: ipFrom(1)})
	b := se.signIn("HAYATE", 0x20, signOpt{remote: ipFrom(2)})
	c := se.signIn("AYANE", 0x30, signOpt{remote: ipFrom(3)})
	d := se.signIn("HITOMI", 0x40, signOpt{remote: ipFrom(4)})
	e := se.signIn("TINA", 0x50, signOpt{remote: ipFrom(3)}) // shares ipFrom(3) with C

	sidB := [8]byte{'R', 'O', 'O', 'M', 2, 2, 2, 2}
	tok := a.create(sidA)
	e.create(sidB) // occupies ipFrom(3)'s MaxPerAddr=1 room slot
	b.join(sidA)
	members(t, a.next())
	c.join(sidA)
	members(t, a.next())
	members(t, b.next())

	// Claim while host A is still live -> StatusRefused + room_claim_refused_has_host.
	seq := b.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sidA, PublicSlots: 4, Record: []byte("recB")}.Marshal())
	if rc, err := wire.UnmarshalRoomCreated(b.expect(wire.TypeRoomCreated).Body); err != nil || rc.Req != seq || rc.Status != rooms.StatusRefused || rc.Token != ([16]byte{}) {
		t.Fatalf("claim while hosted = (%+v, %v)", rc, err)
	}
	if se.log.get("room_claim_refused_has_host") != 1 {
		t.Fatalf("room_claim_refused_has_host = %d, want 1", se.log.get("room_claim_refused_has_host"))
	}
	// Claim by non-member D -> StatusNoRoom + room_claim_refused_no_room.
	seq = d.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sidA, PublicSlots: 4}.Marshal())
	if rc, err := wire.UnmarshalRoomCreated(d.expect(wire.TypeRoomCreated).Body); err != nil || rc.Req != seq || rc.Status != rooms.StatusNoRoom {
		t.Fatalf("claim non-member = (%+v, %v)", rc, err)
	}
	if se.log.get("room_claim_refused_no_room") != 1 {
		t.Fatalf("room_claim_refused_no_room = %d, want 1", se.log.get("room_claim_refused_no_room"))
	}

	// Host A deletes room -> B and C stay in sidA (hostAbsent), receive MEMBERS flags=0, no ROOM_GONE.
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A delete status %d", st)
	}
	mb := members(t, b.next())
	mc := members(t, c.next())
	if len(mb.Members) != 2 || mb.Members[0].Flags != 0 || mb.Members[1].Flags != 0 || len(mc.Members) != 2 {
		t.Fatalf("hostAbsent MEMBERS B=%+v C=%+v", mb, mc)
	}

	// Claim by C from ipFrom(3) while E already hosts sidB from ipFrom(3) -> StatusRefused + room_claim_refused_per_addr.
	seq = c.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sidA, PublicSlots: 4, Record: []byte("recC")}.Marshal())
	if rc, err := wire.UnmarshalRoomCreated(c.expect(wire.TypeRoomCreated).Body); err != nil || rc.Req != seq || rc.Status != rooms.StatusRefused || rc.Token != ([16]byte{}) {
		t.Fatalf("claim over MaxPerAddr = (%+v, %v)", rc, err)
	}
	if se.log.get("room_claim_refused_per_addr") != 1 {
		t.Fatalf("room_claim_refused_per_addr = %d, want 1", se.log.get("room_claim_refused_per_addr"))
	}

	// B claims sidA: B MUST receive MEMBERS (B host=1) strictly before ROOM_CREATED(0, same tok).
	seq = b.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sidA, PublicSlots: 4, PrivateSlots: 0, Record: []byte("recB"), Qos: []byte("qosB")}.Marshal())
	f1 := b.next()
	if f1.Type != wire.TypeMembers {
		t.Fatalf("B first frame after ROOM_CLAIM = type %d, want MEMBERS", f1.Type)
	}
	mb2 := members(t, f1)
	if mb2.Sid != sidA || mb2.Token != tok || len(mb2.Members) != 2 || mb2.Members[0].Number != b.w.Number || mb2.Members[0].Flags != 1 || mb2.Members[1].Number != c.w.Number || mb2.Members[1].Flags != 0 {
		t.Fatalf("B post-claim MEMBERS = %+v", mb2)
	}
	f2 := b.next()
	rc, err := wire.UnmarshalRoomCreated(f2.Body)
	if f2.Type != wire.TypeRoomCreated || err != nil || rc.Req != seq || rc.Status != rooms.StatusDone || rc.Token != tok {
		t.Fatalf("B ROOM_CREATED = (type=%d %+v %v)", f2.Type, rc, err)
	}
	mc2 := members(t, c.next())
	if mc2.Members[0].Number != b.w.Number || mc2.Members[0].Flags != 1 {
		t.Fatalf("C post-claim MEMBERS = %+v", mc2)
	}
	if se.log.get("room_claims") != 1 {
		t.Fatalf("room_claims = %d, want 1", se.log.get("room_claims"))
	}

	// D searches -> sees sidA hosted by B with recB/qosB (alongside E's sidB).
	seq = d.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 10}.Marshal())
	rl, err := wire.UnmarshalRoomList(d.expect(wire.TypeRoomList).Body)
	if err != nil || rl.Req != seq {
		t.Fatalf("D ROOM_LIST after claim = (%+v, %v)", rl, err)
	}
	var foundA *wire.RoomEntry
	for i := range rl.Rooms {
		if rl.Rooms[i].Sid == sidA {
			foundA = &rl.Rooms[i]
			break
		}
	}
	if foundA == nil || foundA.HostNumber != b.w.Number || string(foundA.Record) != "recB" || string(foundA.Qos) != "qosB" {
		t.Fatalf("D ROOM_LIST missing claimed sidA = %+v", rl.Rooms)
	}
}

func TestHostLeaveMidMatchPreservesSpectatedFightAndSettles(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 4 })
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("AYANE", 0x30, signOpt{})

	a.create(sidA)
	b.join(sidA)
	members(t, a.next())
	c.join(sidA)
	members(t, a.next())
	members(t, b.next())

	// B and C start a ranked match while host A spectates.
	ms := wire.MatchStart{Sid: sidA, MatchSeq: 1, Track: 1, Mode: matches.ModeSingle, Rounds: 2, TeamA: []uint64{b.w.Xuid}, TeamB: []uint64{c.w.Xuid}}
	seq := b.send(wire.TypeMatchStart, ms.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_START %d", st)
	}
	seq = c.send(wire.TypeMatchStart, ms.Marshal())
	if st := ack(t, c.next(), seq); st != StatusOk {
		t.Fatalf("C MATCH_START %d", st)
	}

	// Host A leaves mid-fight; advance 45s (> 30s roomDeletedRetention) to prove match is NOT aborted!
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A delete %d", st)
	}
	members(t, b.next())
	members(t, c.next())
	se.advance(45 * time.Second)

	// B and C finish the fight and settle GP normally.
	mr := wire.MatchResult{Sid: sidA, MatchSeq: 1, Outcome: wire.MatchOutcomeTeamAWin}
	seq = b.send(wire.TypeMatchResult, mr.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_RESULT %d", st)
	}
	seq = c.send(wire.TypeMatchResult, mr.Marshal())
	if st := ack(t, c.next(), seq); st != StatusOk {
		t.Fatalf("C MATCH_RESULT %d", st)
	}
	sb, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body)
	if err != nil || sb.Status != wire.MatchStatusSettled || sb.GpDelta <= 0 {
		t.Fatalf("B MATCH_SETTLED = (%+v, %v)", sb, err)
	}
	sc, err := wire.UnmarshalMatchSettled(c.expect(wire.TypeMatchSettled).Body)
	if err != nil || sc.Status != wire.MatchStatusSettled || sc.GpDelta >= 0 {
		t.Fatalf("C MATCH_SETTLED = (%+v, %v)", sc, err)
	}

	// Back in lobby, B claims host and stays together with C.
	seq = b.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sidA, PublicSlots: 4, Record: []byte("recB")}.Marshal())
	members(t, b.next())
	if rc, err := wire.UnmarshalRoomCreated(b.expect(wire.TypeRoomCreated).Body); err != nil || rc.Req != seq || rc.Status != rooms.StatusDone {
		t.Fatalf("B ROOM_CLAIM after fight = (%+v, %v)", rc, err)
	}
	members(t, c.next())
}

// Review Focus #1: if an evicted host rejoins sid before onEvictedHosts runs,
// onEvictedHosts must NOT send a stale ROOM_GONE or clear its sentCatalogs;
// on a normal (non-rejoined) eviction, it sends ROOM_GONE(ReasonExpired) and
// clears ONLY the evicted room token's sentCatalogs entries.
func TestExpireEvictedHostStaleRejoinGuard(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 4
		c.Rooms.Expiry = 15 * time.Second
		c.Tcp.ExpireEvery = 24 * time.Hour
	})
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	catA := []byte{1, 1, 0, 1, 1, 5, 12, 1, 1, 0xAA, 0xBB}
	catB := []byte{1, 1, 2, 1, 1, 6, 14, 2, 3, 0xCC, 0xDD}
	if st := a.setCatalog(catA); st != rooms.StatusDone {
		t.Fatalf("A CATALOG_SET %d", st)
	}
	if st := b.setCatalog(catB); st != rooms.StatusDone {
		t.Fatalf("B CATALOG_SET %d", st)
	}
	tokA := a.create(sidA)
	seq := b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	memberCatalog(t, b.next()) // B gets A's catalog
	members(t, b.next())
	if rj, err := wire.UnmarshalRoomJoined(b.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != rooms.StatusDone {
		t.Fatalf("B join = (%+v, %v)", rj, err)
	}
	memberCatalog(t, a.next()) // A gets B's catalog
	members(t, a.next())

	se.advance(15 * time.Second)
	res := se.srv.rooms.Expire()
	if len(res.EvictedHosts) != 1 || res.EvictedHosts[0].Number != a.w.Number {
		t.Fatalf("Expire() = %+v, want evicted host A", res)
	}
	members(t, b.next()) // hostAbsent snapshot

	// 1. Before onEvictedHosts runs, B claims sidA and A rejoins sidA!
	seq = b.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sidA, PublicSlots: 4, Record: []byte("recB")}.Marshal())
	members(t, b.next())
	if rc, err := wire.UnmarshalRoomCreated(b.expect(wire.TypeRoomCreated).Body); err != nil || rc.Req != seq || rc.Status != rooms.StatusDone {
		t.Fatalf("B claim = (%+v, %v)", rc, err)
	}
	seq = a.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	members(t, a.next()) // A still has sentCatalogs[{B, tokA}] -> no duplicate MEMBER_CATALOG(B)
	if rj, err := wire.UnmarshalRoomJoined(a.expect(wire.TypeRoomJoined).Body); err != nil || rj.Req != seq || rj.Status != rooms.StatusDone {
		t.Fatalf("A rejoin = (%+v, %v)", rj, err)
	}
	memberCatalog(t, b.next()) // B's sentCatalogs pruned A on hostAbsent snapshot, so B gets A's catalog again
	members(t, b.next())

	// Run onEvictedHosts with the stale eviction -> A must NOT get ROOM_GONE and must KEEP sentCatalogs[{B, tokA}].
	se.srv.onEvictedHosts(res.EvictedHosts)
	a.sentinel("rejoined former host must not receive stale ROOM_GONE")
	se.eps.Store(b.w.Number, netip.MustParseAddrPort("10.1.2.3:4567"))
	se.srv.EndpointChanged(b.w.Number)
	members(t, a.next()) // must be MEMBERS directly, NOT a re-sent MEMBER_CATALOG(B)!
	members(t, b.next())

	// 2. Normal (non-rejoined) eviction: B expires without rejoining.
	// Seed a synthetic sentCatalogs entry for another token on B to verify only tokA is cleared.
	otherTok := [16]byte{0x99}
	otherKey := sentCatalogKey{sender: a.w.Number, token: otherTok}
	se.srv.mu.Lock()
	se.srv.players[b.w.Number].cur.sentCatalogs[otherKey] = 42
	se.srv.mu.Unlock()

	se.advance(15 * time.Second)
	res2 := se.srv.rooms.Expire()
	if len(res2.EvictedHosts) != 1 || res2.EvictedHosts[0].Number != b.w.Number {
		t.Fatalf("second Expire() = %+v, want evicted host B", res2)
	}
	members(t, a.next()) // A gets hostAbsent snapshot
	se.srv.onEvictedHosts(res2.EvictedHosts)
	rg, err := wire.UnmarshalRoomGone(b.expect(wire.TypeRoomGone).Body)
	if err != nil || rg.Sid != sidA || rg.Reason != rooms.ReasonExpired {
		t.Fatalf("B ROOM_GONE = (%+v, %v), want ReasonExpired", rg, err)
	}
	se.srv.mu.Lock()
	bSent := se.srv.players[b.w.Number].cur.sentCatalogs
	_, hasOldTok := bSent[sentCatalogKey{sender: a.w.Number, token: tokA}]
	otherRev := bSent[otherKey]
	se.srv.mu.Unlock()
	if hasOldTok || otherRev != 42 {
		t.Fatalf("after normal eviction: hasOldTok=%v (want false), otherRev=%d (want 42)", hasOldTok, otherRev)
	}
}

// Review Focus #5: stale Gone in onGone must NOT call matches.OnRoomRemoved on
// a recreated room, while genuine Expire() ReasonDeleted removal of an unclaimed
// hostAbsent room MUST call matches.OnRoomRemoved.
func TestOnGoneStaleRemovalAndUnclaimedMigrationExpiryMatches(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 4
		c.Rooms.Expiry = 15 * time.Second
		c.Rooms.MigrationExpiry = 20 * time.Second
		c.Tcp.ExpireEvery = 24 * time.Hour
	})
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})
	c := se.signIn("AYANE", 0x30, signOpt{})

	// 1. Stale Gone overtaken by recreated room must not abort C+B's active match.
	a.create(sidA)
	se.advance(15 * time.Second)
	staleExp := se.srv.rooms.Expire()
	c.create(sidA)
	b.join(sidA)
	members(t, c.next())
	ms := wire.MatchStart{Sid: sidA, MatchSeq: 1, Track: 1, Mode: matches.ModeSingle, Rounds: 2, TeamA: []uint64{c.w.Xuid}, TeamB: []uint64{b.w.Xuid}}
	seq := c.send(wire.TypeMatchStart, ms.Marshal())
	ack(t, c.next(), seq)
	seq = b.send(wire.TypeMatchStart, ms.Marshal())
	ack(t, b.next(), seq)
	se.srv.onGone(staleExp.Gone, true)
	se.advance(35 * time.Second)
	// Match still alive (not aborted by stale Gone):
	mr := wire.MatchResult{Sid: sidA, MatchSeq: 1, Outcome: wire.MatchOutcomeTeamAWin}
	seq = c.send(wire.TypeMatchResult, mr.Marshal())
	ack(t, c.next(), seq)
	seq = b.send(wire.TypeMatchResult, mr.Marshal())
	ack(t, b.next(), seq)
	if sb, err := wire.UnmarshalMatchSettled(c.expect(wire.TypeMatchSettled).Body); err != nil || sb.Status != wire.MatchStatusSettled {
		t.Fatalf("match aborted by stale Gone: (%+v, %v)", sb, err)
	}
	b.expect(wire.TypeMatchSettled)

	// 2. Genuine MigrationExpiry (ReasonDeleted from Expire) DOES call matches.OnRoomRemoved.
	ms2 := wire.MatchStart{Sid: sidA, MatchSeq: 2, Track: 1, Mode: matches.ModeSingle, Rounds: 2, TeamA: []uint64{c.w.Xuid}, TeamB: []uint64{b.w.Xuid}}
	seq = c.send(wire.TypeMatchStart, ms2.Marshal())
	ack(t, c.next(), seq)
	seq = b.send(wire.TypeMatchStart, ms2.Marshal())
	ack(t, b.next(), seq)
	seq = c.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	ack(t, c.next(), seq)
	members(t, b.next())
	se.advance(20 * time.Second) // reaches MigrationExpiry
	fin := se.srv.rooms.Expire()
	if len(fin.Gone) != 1 || fin.Gone[0].Reason != rooms.ReasonDeleted {
		t.Fatalf("MigrationExpiry Expire = %+v", fin)
	}
	se.srv.onGone(fin.Gone, true)
	b.expect(wire.TypeRoomGone)
	// Advance 31s past roomDeletedRetention and run Tick: match must be aborted/settled (removed from table).
	se.advance(31 * time.Second)
	_ = se.srv.matches.Tick(se.srv.now())
	// Submitting a result now must be refused (ErrMatchNotFound -> StatusInvalid).
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 2, Outcome: wire.MatchOutcomeTeamBWin}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusInvalid {
		t.Fatalf("MATCH_RESULT after MigrationExpiry retention = %d, want StatusInvalid (%d)", st, StatusInvalid)
	}
}

// When the last remaining member of a hostAbsent room leaves via ROOM_LEAVE or
// disconnects and expires JoinerGrace, s.matches.OnRoomRemoved and s.onRemoved
// must both fire so active matches are retired after roomDeletedRetention and
// s.sent[sid] is marked removed.
func TestHostAbsentLastMemberCleanupFiresMatchAndRemoved(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 4
		c.Rooms.Expiry = 120 * time.Second
		c.Rooms.MigrationExpiry = 120 * time.Second
		c.Tcp.JoinerGrace = 10 * time.Second
		c.Tcp.ExpireEvery = 24 * time.Hour
	})
	a := se.signIn("KASUMI", 0x10, signOpt{})
	b := se.signIn("HAYATE", 0x20, signOpt{})

	// 1. Last hostAbsent member leaves via ROOM_LEAVE.
	a.create(sidA)
	b.join(sidA)
	members(t, a.next())
	ms1 := wire.MatchStart{Sid: sidA, MatchSeq: 1, Track: 1, Mode: matches.ModeSingle, Rounds: 2, TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid}}
	seq := a.send(wire.TypeMatchStart, ms1.Marshal())
	ack(t, a.next(), seq)
	seq = b.send(wire.TypeMatchStart, ms1.Marshal())
	ack(t, b.next(), seq)

	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	ack(t, a.next(), seq)
	members(t, b.next())

	seq = b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B ROOM_LEAVE status %d", st)
	}
	se.srv.mu.Lock()
	sentA := se.srv.sent[sidA]
	removedA := sentA != nil && sentA.removed
	se.srv.mu.Unlock()
	if !removedA {
		t.Fatalf("s.sent[sidA].removed = false after last hostAbsent member ROOM_LEAVE")
	}
	se.advance(31 * time.Second)
	_ = se.srv.matches.Tick(se.srv.now())
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: 1, Outcome: wire.MatchOutcomeTeamBWin}.Marshal())
	if st := ack(t, b.next(), seq); st != StatusInvalid {
		t.Fatalf("MATCH_RESULT after last hostAbsent ROOM_LEAVE = %d, want StatusInvalid (%d)", st, StatusInvalid)
	}

	// 2. Last hostAbsent member disconnects and expires JoinerGrace.
	sidB := [8]byte{'R', 'O', 'O', 'M', 2, 2, 2, 2}
	a.create(sidB)
	b.join(sidB)
	members(t, a.next())
	ms2 := wire.MatchStart{Sid: sidB, MatchSeq: 2, Track: 1, Mode: matches.ModeSingle, Rounds: 2, TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid}}
	seq = a.send(wire.TypeMatchStart, ms2.Marshal())
	ack(t, a.next(), seq)
	seq = b.send(wire.TypeMatchStart, ms2.Marshal())
	ack(t, b.next(), seq)

	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidB}.Marshal())
	ack(t, a.next(), seq)
	members(t, b.next())

	b.conn.Close()
	se.waitFor("B disconnected", func() bool {
		se.srv.mu.Lock()
		defer se.srv.mu.Unlock()
		p := se.srv.players[b.w.Number]
		return p != nil && p.cur == nil
	})
	se.advance(10 * time.Second) // fires JoinerGrace timer
	se.waitFor("sidB removed after JoinerGrace", func() bool {
		se.srv.mu.Lock()
		defer se.srv.mu.Unlock()
		ss := se.srv.sent[sidB]
		return ss != nil && ss.removed
	})
	se.advance(31 * time.Second)
	_ = se.srv.matches.Tick(se.srv.now())
	b2 := se.signIn("HAYATE", 0x20, signOpt{})
	seq = b2.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidB, MatchSeq: 2, Outcome: wire.MatchOutcomeTeamBWin}.Marshal())
	if st := ack(t, b2.next(), seq); st != StatusInvalid {
		t.Fatalf("MATCH_RESULT after last hostAbsent JoinerGrace drop = %d, want StatusInvalid (%d)", st, StatusInvalid)
	}
}

type fakeProbeStore struct {
	mu      sync.Mutex
	next    byte
	permits map[[16]byte]fakePermit
	issued  int
}

type fakePermit struct {
	sid       [8]byte
	joiner    uint32
	host      uint32
	maxPingMs uint16
	relayRtts []uint32
}

func newFakeProbeStore() *fakeProbeStore {
	return &fakeProbeStore{permits: map[[16]byte]fakePermit{}}
}

func (f *fakeProbeStore) IssuePreProbePermit(sid [8]byte, joiner, host uint32, maxPingMs uint16) ([16]byte, bool) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.next++
	var tok [16]byte
	tok[0] = f.next
	tok[15] = 0xCC
	f.permits[tok] = fakePermit{sid: sid, joiner: joiner, host: host, maxPingMs: maxPingMs}
	f.issued++
	return tok, true
}

func (f *fakeProbeStore) setRelayRtts(tok [16]byte, rtts []uint32) {
	f.mu.Lock()
	defer f.mu.Unlock()
	p := f.permits[tok]
	p.relayRtts = append([]uint32(nil), rtts...)
	f.permits[tok] = p
}

func (f *fakeProbeStore) ConsumePreProbePermit(token [16]byte, sid [8]byte, joiner, host uint32) ([]uint32, bool) {
	f.mu.Lock()
	defer f.mu.Unlock()
	p, ok := f.permits[token]
	if !ok || p.sid != sid || p.joiner != joiner || p.host != host {
		return nil, false
	}
	delete(f.permits, token)
	return append([]uint32(nil), p.relayRtts...), true
}

func encodeTestRecord(t *testing.T, kv map[string]string) []byte {
	t.Helper()
	b, err := wire.EncodeRecord(kv)
	if err != nil {
		t.Fatalf("EncodeRecord: %v", err)
	}
	return b
}

func TestConnTypeSetUpdatesMemberFlags(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 4 })
	a := se.signIn("KASUMI", 0x11, signOpt{})
	b := se.signIn("HAYATE", 0x22, signOpt{})
	sid := [8]byte{'C', 'T', 1}

	// Host sets Wired before creating.
	seq := a.send(wire.TypeConnTypeSet, wire.ConnTypeSet{ConnType: wire.ConnWired}.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A CONN_TYPE_SET status %d", st)
	}
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 4}.Marshal())
	_ = members(t, a.next())
	f := a.next()
	if f.Type != wire.TypeRoomCreated {
		t.Fatalf("want ROOM_CREATED, got %d", f.Type)
	}
	b.join(sid)
	ma := members(t, a.next())
	if ma.Members[0].Flags != (wire.MemberFlagHost | (wire.ConnWired << wire.MemberFlagConnShift)) ||
		ma.Members[1].Flags != (wire.ConnUnknown << wire.MemberFlagConnShift) {
		t.Fatalf("initial MEMBERS flags = %02x, %02x", ma.Members[0].Flags, ma.Members[1].Flags)
	}

	// Joiner updates to Wifi while in room -> both receive MEMBERS with bit 0 preserved and bits 1..2 updated.
	seq = b.send(wire.TypeConnTypeSet, wire.ConnTypeSet{ConnType: wire.ConnWifi}.Marshal())
	mb := members(t, b.next())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B CONN_TYPE_SET ack = %d", st)
	}
	ma2 := members(t, a.next())
	for _, m := range []wire.Members{ma2, mb} {
		if m.Members[0].Flags != 0x03 || m.Members[1].Flags != 0x04 {
			t.Fatalf("updated MEMBERS flags = (%02x, %02x), want (0x03, 0x04)", m.Members[0].Flags, m.Members[1].Flags)
		}
	}

	// Invalid conn_type > 2 closes connection.
	b.send(wire.TypeConnTypeSet, []byte{3})
	se.waitFor("bad conn_type closes conn", func() bool { return b.srvEnd.isClosed() })
}

func TestConnTypeSetIgnoredOnSupersededConnection(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 4 })
	h := se.signIn("KASUMI", 0x11, signOpt{})
	j1 := se.signIn("HAYATE", 0x22, signOpt{})
	sid := [8]byte{'C', 'T', 2}
	h.create(sid)
	j1.join(sid)
	members(t, h.next())

	se.srv.mu.Lock()
	oldConn := se.srv.players[j1.w.Number].cur
	se.srv.mu.Unlock()
	if oldConn == nil {
		t.Fatalf("expected non-nil initial conn for joiner")
	}

	j2 := se.signIn("HAYATE", 0x23, signOpt{player: j1.player})
	if f := j1.next(); f.Type != wire.TypeReplaced {
		t.Fatalf("j1 got type %d, want REPLACED", f.Type)
	}
	for n := <-se.ended; n != j1.w.Number; n = <-se.ended {
	}
	members(t, h.next()) // j1 left on replace

	seq := j2.send(wire.TypeConnTypeSet, wire.ConnTypeSet{ConnType: wire.ConnWired}.Marshal())
	if st := ack(t, j2.next(), seq); st != StatusOk {
		t.Fatalf("j2 CONN_TYPE_SET status %d", st)
	}
	j2.join(sid)
	members(t, h.next())

	staleFrame := wire.Frame{
		Type: wire.TypeConnTypeSet,
		Seq:  99,
		Body: wire.ConnTypeSet{ConnType: wire.ConnWifi}.Marshal(),
	}
	if ok := se.srv.dispatch(oldConn, staleFrame); ok {
		t.Fatalf("dispatch(oldConn, CONN_TYPE_SET) = true, want false")
	}

	se.srv.mu.Lock()
	gotConnType := se.srv.players[j2.w.Number].cur.connType
	se.srv.mu.Unlock()
	if gotConnType != wire.ConnWired {
		t.Fatalf("active connType overwritten by superseded conn: got %d, want %d", gotConnType, wire.ConnWired)
	}
	h.sentinel("host receives no stale MEMBERS from superseded conn")

	c := se.signIn("AYANE", 0x33, signOpt{})
	c.join(sid)
	mc := members(t, h.next())
	found := false
	for _, m := range mc.Members {
		if m.Number == j2.w.Number {
			found = true
			if want := uint8(wire.ConnWired << wire.MemberFlagConnShift); m.Flags != want {
				t.Fatalf("j2 MEMBERS flags = %02x, want %02x", m.Flags, want)
			}
		}
	}
	if !found {
		t.Fatalf("j2 (%d) missing from MEMBERS %+v", j2.w.Number, mc.Members)
	}
}

func TestPingCappedJoinProbeEnforcementAndAdmissionRules(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 4 })
	ps := newFakeProbeStore()
	se.srv.SetPreProbeStore(ps)
	a := se.signIn("KASUMI", 0x31, signOpt{})
	b := se.signIn("HAYATE", 0x32, signOpt{})
	c := se.signIn("AYANE", 0x33, signOpt{})
	d := se.signIn("HITOMI", 0x34, signOpt{})
	hostEp := netip.MustParseAddrPort("203.0.113.10:40123")
	se.eps.Store(a.w.Number, hostEp)
	se.eps.Store(b.w.Number, netip.MustParseAddrPort("203.0.113.20:40222"))

	// Make A and D friends so A can invite D.
	nextType := func(cli *sclient, want uint8) wire.Frame {
		t.Helper()
		for {
			f := cli.next()
			if f.Type == want {
				return f
			}
		}
	}
	seq := a.send(wire.TypeFriendAction, wire.FriendAction{Op: wire.FriendActionReqByNum, TargetNumber: d.w.Number}.Marshal())
	_ = nextType(a, wire.TypeFriendActionResult)
	seq = d.send(wire.TypeFriendsSync, nil)
	_ = nextType(d, wire.TypeFriendsState)
	seq = d.send(wire.TypeFriendAction, wire.FriendAction{Op: wire.FriendActionAccept, TargetNumber: a.w.Number}.Marshal())
	_ = nextType(d, wire.TypeFriendActionResult)
	seq = d.send(wire.TypePresenceSet, wire.PresenceSet{Activity: 0, PrivacyFlags: 0}.Marshal())
	_ = nextType(d, wire.TypeAck)

	sid := [8]byte{'P', 'I', 'N', 'G', 1}
	rec := encodeTestRecord(t, map[string]string{"rpo_max_ping": "100"})
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 3, PrivateSlots: 1, Record: rec}.Marshal())
	rc, err := wire.UnmarshalRoomCreated(nextType(a, wire.TypeRoomCreated).Body)
	if err != nil || rc.Status != StatusOk {
		t.Fatalf("ROOM_CREATED = (%+v, %v)", rc, err)
	}

	// Plain ROOM_JOIN by uninvited B returns StatusProbeRequired (12).
	seq = b.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	rj, err := wire.UnmarshalRoomJoined(nextType(b, wire.TypeRoomJoined).Body)
	if err != nil || rj.Req != seq || rj.Status != wire.StatusProbeRequired {
		t.Fatalf("uninvited ROOM_JOIN = (%+v, %v), want StatusProbeRequired (12)", rj, err)
	}

	// Invited friend D bypasses probe on ROOM_PROBE_REQ and joins immediately on ROOM_JOIN.
	seq = a.send(wire.TypeFriendInvite, wire.FriendInvite{Sid: sid, TargetNumber: d.w.Number}.Marshal())
	_ = nextType(a, wire.TypeFriendInviteResult)
	_ = nextType(d, wire.TypeFriendInvitePush)
	seq = d.send(wire.TypeRoomProbeReq, wire.RoomProbeReq{Sid: sid}.Marshal())
	pgD, err := wire.UnmarshalRoomProbeGrant(nextType(d, wire.TypeRoomProbeGrant).Body)
	if err != nil || pgD.Req != seq || pgD.Status != StatusOk || pgD.MaxPingMs != 0 || pgD.ProbeToken != ([16]byte{}) {
		t.Fatalf("invited ROOM_PROBE_GRANT = (%+v, %v), want bypass", pgD, err)
	}
	seq = d.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sid}.Marshal())
	_ = members(t, nextType(d, wire.TypeMembers))
	rjD, _ := wire.UnmarshalRoomJoined(nextType(d, wire.TypeRoomJoined).Body)
	if rjD.Req != seq || rjD.Status != StatusOk {
		t.Fatalf("invited ROOM_JOIN = %+v, want StatusOk", rjD)
	}
	_ = members(t, nextType(a, wire.TypeMembers))

	probeGrant := func(cli *sclient) wire.RoomProbeGrant {
		t.Helper()
		seq := cli.send(wire.TypeRoomProbeReq, wire.RoomProbeReq{Sid: sid}.Marshal())
		f := cli.next()
		pg, err := wire.UnmarshalRoomProbeGrant(f.Body)
		if f.Type != wire.TypeRoomProbeGrant || err != nil || pg.Req != seq || pg.Status != StatusOk {
			t.Fatalf("ROOM_PROBE_GRANT = (type %d, %+v, %v)", f.Type, pg, err)
		}
		if pg.MaxPingMs != 100 || pg.HostNumber != a.w.Number || pg.HostIp != [4]byte{203, 0, 113, 10} || pg.HostPort != 40123 || pg.ProbeToken == ([16]byte{}) {
			t.Fatalf("unexpected ROOM_PROBE_GRANT = %+v", pg)
		}
		return pg
	}
	joinPing := func(cli *sclient, tok [16]byte, rtt uint16, path uint8) wire.RoomJoined {
		t.Helper()
		seq := cli.send(wire.TypeRoomJoinPing, wire.RoomJoinPing{Sid: sid, ProbeToken: tok, MeasuredRttMs: rtt, Path: path}.Marshal())
		f := cli.next()
		if f.Type == wire.TypeMembers {
			f = cli.next()
		}
		rj, err := wire.UnmarshalRoomJoined(f.Body)
		if f.Type != wire.TypeRoomJoined || err != nil || rj.Req != seq {
			t.Fatalf("ROOM_JOIN_PING reply = (type %d, %+v, %v)", f.Type, rj, err)
		}
		return rj
	}

	// 1. Spoofed low relay RTT rejected when server-observed relay median (>=2 samples) exceeds cap.
	pg1 := probeGrant(b)
	ps.setRelayRtts(pg1.ProbeToken, []uint32{140, 150, 160})
	if rj := joinPing(b, pg1.ProbeToken, 20, 1); rj.Status != wire.StatusPingTooHigh {
		t.Fatalf("spoofed relay join = %+v, want StatusPingTooHigh (11)", rj)
	}
	// Replay of consumed permit is rejected with StatusProbeRequired (12).
	if rj := joinPing(b, pg1.ProbeToken, 20, 2); rj.Status != wire.StatusProbeRequired {
		t.Fatalf("replayed permit = %+v, want StatusProbeRequired (12)", rj)
	}
	// Honest high-ping joiner with host close to server (server<->host median 10 ms, client end-to-end 200 ms) is rejected.
	pg1b := probeGrant(b)
	ps.setRelayRtts(pg1b.ProbeToken, []uint32{10, 10})
	if rj := joinPing(b, pg1b.ProbeToken, 200, 1); rj.Status != wire.StatusPingTooHigh {
		t.Fatalf("honest high-ping relay join (low 2H) = %+v, want StatusPingTooHigh (11)", rj)
	}

	// 2. Direct path=2 with > maxPingMs rejected; timeout 0xFFFF rejected; path=0 rejected.
	pg2 := probeGrant(b)
	if rj := joinPing(b, pg2.ProbeToken, 101, 2); rj.Status != wire.StatusPingTooHigh {
		t.Fatalf("direct > cap = %+v, want StatusPingTooHigh (11)", rj)
	}
	pg3 := probeGrant(b)
	if rj := joinPing(b, pg3.ProbeToken, 0xFFFF, 2); rj.Status != wire.StatusPingTooHigh {
		t.Fatalf("direct 0xFFFF = %+v, want StatusPingTooHigh (11)", rj)
	}
	pg4 := probeGrant(b)
	if rj := joinPing(b, pg4.ProbeToken, 10, 0); rj.Status != wire.StatusPingTooHigh {
		t.Fatalf("path=0 = %+v, want StatusPingTooHigh (11)", rj)
	}

	// 3. Direct path=2 with 0 ms RTT accepted (Controller Ruling).
	pg5 := probeGrant(b)
	seq = b.send(wire.TypeRoomJoinPing, wire.RoomJoinPing{Sid: sid, ProbeToken: pg5.ProbeToken, MeasuredRttMs: 0, Path: 2}.Marshal())
	f := b.next()
	if f.Type != wire.TypeMembers {
		t.Fatalf("direct 0ms first frame type = %d, want MEMBERS", f.Type)
	}
	f = b.next()
	rj5, _ := wire.UnmarshalRoomJoined(f.Body)
	if f.Type != wire.TypeRoomJoined || rj5.Req != seq || rj5.Status != StatusOk || rj5.Token != rc.Token {
		t.Fatalf("direct 0ms ROOM_JOINED = %+v", rj5)
	}
	_ = members(t, nextType(a, wire.TypeMembers))
	_ = members(t, nextType(d, wire.TypeMembers))

	// 4. Relay path=1 with server-observed relay median <= cap admitted.
	pg6 := probeGrant(c)
	ps.setRelayRtts(pg6.ProbeToken, []uint32{80, 120}) // lower-middle median = 80 <= 100
	if rj := joinPing(c, pg6.ProbeToken, 95, 1); rj.Status != StatusOk || rj.Token != rc.Token {
		t.Fatalf("relay median 80 <= 100 = %+v, want StatusOk", rj)
	}
	_ = members(t, nextType(a, wire.TypeMembers))
	_ = members(t, b.next())
	_ = members(t, nextType(d, wire.TypeMembers))

	// 5. After C leaves, ROOM_REJOIN succeeds with matching token without probing, and refuses wrong token.
	seq = c.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sid}.Marshal())
	ack(t, c.next(), seq)
	_ = members(t, nextType(a, wire.TypeMembers))
	_ = members(t, b.next())
	_ = members(t, nextType(d, wire.TypeMembers))

	badTok := rc.Token
	badTok[0] ^= 1
	seq = c.send(wire.TypeRoomRejoin, wire.RoomRejoin{Sid: sid, Token: badTok}.Marshal())
	rjBad, _ := wire.UnmarshalRoomJoined(c.next().Body)
	if rjBad.Req != seq || rjBad.Status != rooms.StatusRefused {
		t.Fatalf("ROOM_REJOIN wrong token = %+v, want StatusRefused (2)", rjBad)
	}
	seq = c.send(wire.TypeRoomRejoin, wire.RoomRejoin{Sid: sid, Token: rc.Token}.Marshal())
	if f := c.next(); f.Type != wire.TypeMembers {
		t.Fatalf("ROOM_REJOIN first frame = %d, want MEMBERS", f.Type)
	}
	rjRejoin, _ := wire.UnmarshalRoomJoined(c.next().Body)
	if rjRejoin.Req != seq || rjRejoin.Status != StatusOk || rjRejoin.Token != rc.Token {
		t.Fatalf("ROOM_REJOIN right token = %+v, want StatusOk", rjRejoin)
	}
	_ = members(t, nextType(a, wire.TypeMembers))
	_ = members(t, b.next())
	_ = members(t, nextType(d, wire.TypeMembers))

	// 6. Host migration via ROOM_CLAIM invalidates old-host permit and advertises original cap.
	seq = c.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sid}.Marshal())
	ack(t, c.next(), seq)
	_ = members(t, nextType(a, wire.TypeMembers))
	_ = members(t, b.next())
	_ = members(t, nextType(d, wire.TypeMembers))

	// Get a permit for old host A before A leaves.
	pgOld := probeGrant(c)
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sid}.Marshal())
	ack(t, nextType(a, wire.TypeAck), seq)
	_ = members(t, b.next())
	_ = members(t, nextType(d, wire.TypeMembers))

	seq = b.send(wire.TypeRoomClaim, wire.RoomClaim{Sid: sid, PublicSlots: 3, PrivateSlots: 1, Record: encodeTestRecord(t, map[string]string{"rpo_max_ping": "200"})}.Marshal())
	_ = members(t, b.next())
	fClaim := b.next()
	clm, _ := wire.UnmarshalRoomCreated(fClaim.Body)
	if fClaim.Type != wire.TypeRoomCreated || clm.Status != StatusOk || clm.Token != rc.Token {
		t.Fatalf("ROOM_CLAIM = (type %d, %+v)", fClaim.Type, clm)
	}
	_ = members(t, nextType(d, wire.TypeMembers))

	// Old-host permit is rejected.
	if rj := joinPing(c, pgOld.ProbeToken, 10, 2); rj.Status != wire.StatusProbeRequired {
		t.Fatalf("old-host permit after migration = %+v, want StatusProbeRequired (12)", rj)
	}
	// ROOM_LIST advertises inherited 100 and ROOM_PROBE_REQ targets new host B.
	seq = c.send(wire.TypeRoomSearch, wire.RoomSearch{Max: 10}.Marshal())
	rl, _ := wire.UnmarshalRoomList(c.next().Body)
	if len(rl.Rooms) != 1 {
		t.Fatalf("ROOM_LIST after migration = %+v", rl)
	}
	recAfter, _ := wire.DecodeRecord(rl.Rooms[0].Record)
	if recAfter["rpo_max_ping"] != "100" {
		t.Fatalf("ROOM_LIST rpo_max_ping after migration = %q, want 100", recAfter["rpo_max_ping"])
	}
	seq = c.send(wire.TypeRoomProbeReq, wire.RoomProbeReq{Sid: sid}.Marshal())
	pgNew, _ := wire.UnmarshalRoomProbeGrant(c.next().Body)
	if pgNew.Status != StatusOk || pgNew.MaxPingMs != 100 || pgNew.HostNumber != b.w.Number || pgNew.HostIp != [4]byte{203, 0, 113, 20} || pgNew.HostPort != 40222 {
		t.Fatalf("ROOM_PROBE_GRANT after migration = %+v", pgNew)
	}

	// Invalid path > 2 closes connection.
	c.send(wire.TypeRoomJoinPing, []byte{
		0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0,
		3,
	})
	se.waitFor("bad path closes conn", func() bool { return c.srvEnd.isClosed() })
}

func TestRoomJoinPingBypassTOCTOURace(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 4 })
	se.srv.SetPreProbeStore(newFakeProbeStore())
	a := se.signIn("KASUMI", 0x41, signOpt{})
	b := se.signIn("HAYATE", 0x42, signOpt{})
	c := se.signIn("AYANE", 0x43, signOpt{})

	sid := [8]byte{'T', 'O', 'C', 'T', 'O', 'U', 1}
	rec := encodeTestRecord(t, map[string]string{"rpo_max_ping": "100"})
	seq := a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sid, PublicSlots: 3, PrivateSlots: 1, Record: rec}.Marshal())
	_ = members(t, a.next())
	if rc, err := wire.UnmarshalRoomCreated(a.next().Body); err != nil || rc.Status != StatusOk {
		t.Fatalf("ROOM_CREATED = (%+v, %v)", rc, err)
	}

	// Subcase 1: Invite valid during ProbeTarget expires before JoinBypass -> StatusProbeRequired (12).
	if _, st := se.srv.rooms.Invite(a.w.Number, "KASUMI", c.w.Number, sid); st != StatusOk {
		t.Fatalf("Invite = %d", st)
	}
	fired := false
	se.srv.hookAfterProbeTarget = func(gotSid [8]byte, joiner uint32) {
		if gotSid == sid && joiner == c.w.Number && !fired {
			fired = true
			se.settle(0) // a write whose stall timer is still armed would close its connection
			se.clk.Advance(rooms.InviteTTL)
		}
	}
	seq = c.send(wire.TypeRoomJoinPing, wire.RoomJoinPing{Sid: sid, MeasuredRttMs: 10, Path: 2}.Marshal())
	f := c.next()
	rj, err := wire.UnmarshalRoomJoined(f.Body)
	if !fired || f.Type != wire.TypeRoomJoined || err != nil || rj.Req != seq || rj.Status != wire.StatusProbeRequired {
		t.Fatalf("invite-expiry TOCTOU = (fired=%v, type=%d, %+v, %v), want StatusProbeRequired (12)", fired, f.Type, rj, err)
	}

	// Subcase 2: Room hostAbsent during ProbeTarget is claimed by B before JoinBypass -> StatusProbeRequired (12).
	se.srv.hookAfterProbeTarget = nil
	memB := rooms.Member{Number: b.w.Number, Xuid: b.w.Xuid, Name: "HAYATE", Build: buildServed}
	if _, st, _ := se.srv.rooms.Join(memB, sid); st != StatusOk {
		t.Fatalf("seed Join B = %d", st)
	}
	_ = members(t, a.next())
	_ = members(t, b.next())
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sid}.Marshal())
	_ = ack(t, a.next(), seq)
	_ = members(t, b.next())

	fired = false
	se.srv.hookAfterProbeTarget = func(gotSid [8]byte, joiner uint32) {
		if gotSid == sid && joiner == c.w.Number && !fired {
			fired = true
			if _, st, why := se.srv.rooms.ClaimWhy(memB, "addr-b", sid, 3, 1, nil, nil); st != StatusOk {
				t.Errorf("ClaimWhy in hook = (%d, %q)", st, why)
			}
		}
	}
	seq = c.send(wire.TypeRoomJoinPing, wire.RoomJoinPing{Sid: sid, MeasuredRttMs: 10, Path: 2}.Marshal())
	f = c.next()
	rj2, err := wire.UnmarshalRoomJoined(f.Body)
	if !fired || f.Type != wire.TypeRoomJoined || err != nil || rj2.Req != seq || rj2.Status != wire.StatusProbeRequired {
		t.Fatalf("hostAbsent-claim TOCTOU = (fired=%v, type=%d, %+v, %v), want StatusProbeRequired (12)", fired, f.Type, rj2, err)
	}
}

func TestHolidayPresentPromoAndPre0447Filter(t *testing.T) {
	// Direct unit check on pre0447 build parsing.
	for _, tc := range []struct {
		build string
		want  bool
	}{
		{"0.4.45", true},
		{"0.4.46", true},
		{"0.4.47", false},
		{"0.5.0", false},
		{"1.0.0", false},
		{"m1-test", false},
		{"dev", false},
		{"0.4", false},
		{"0.4.46.1", false},
		{"", false},
	} {
		if got := pre0447(tc.build); got != tc.want {
			t.Errorf("pre0447(%q) = %v, want %v", tc.build, got, tc.want)
		}
	}

	eng, err := promos.New(200, nil, []promos.Promo{
		{
			Id:                "holiday-2026",
			StartsAt:          "2026-11-24T00:00:00Z",
			EndsAt:            "2026-11-26T00:00:00Z",
			ZackCash:          10000,
			LobbyId:           8,
			LobbyFallbackPick: true,
			PopupText:         "Holiday 10k",
			NikkiGrantText:    "Grant WW",
			NikkiPickText:     "Pick lobby",
		},
		{
			Id:               "holiday-gift-2026",
			StartsAt:         "2026-11-24T00:00:00Z",
			EndsAt:           "2026-11-26T00:00:00Z",
			ZackCash:         30000,
			AvatarPresent:    true,
			PopupText:        "Holiday 30k + present!",
			NikkiPresentText: "Pick a present to open!",
		},
	})
	if err != nil {
		t.Fatalf("promos.New: %v", err)
	}

	se := newServeEnv(t, func(c *ServeConfig) {
		c.Promos = eng
		c.Handshake.Builds = []Build{
			{Id: buildServed},
			{Id: "0.4.46"},
			{Id: "0.4.47"},
		}
	})

	// 1. PROMO_LIST for 0.4.46 omits holiday-gift-2026 completely.
	c46 := se.signIn("OLD46", 0x31, signOpt{build: "0.4.46"})
	c46.send(wire.TypePromoList, nil)
	p46, err := wire.UnmarshalPromos(c46.expect(wire.TypePromos).Body)
	if err != nil || len(p46.Items) != 1 || p46.Items[0].Id != "holiday-2026" {
		t.Fatalf("0.4.46 PROMO_LIST = (%+v, %v), want only holiday-2026", p46, err)
	}

	// 2. PROMO_LIST for dev build (m1-test) returns both promos.
	cDev := se.signIn("DEVBLD", 0x32, signOpt{build: buildServed})
	cDev.send(wire.TypePromoList, nil)
	pDev, err := wire.UnmarshalPromos(cDev.expect(wire.TypePromos).Body)
	if err != nil || len(pDev.Items) != 2 || pDev.Items[1].Id != "holiday-gift-2026" {
		t.Fatalf("dev PROMO_LIST = (%+v, %v), want 2 promos", pDev, err)
	}

	// 3. PROMO_LIST for 0.4.47 returns both promos with PromoFlagPresentPending and NikkiPresentText.
	c47 := se.signIn("NEW47", 0x33, signOpt{build: "0.4.47"})
	c47.send(wire.TypePromoList, nil)
	p47, err := wire.UnmarshalPromos(c47.expect(wire.TypePromos).Body)
	if err != nil || len(p47.Items) != 2 {
		t.Fatalf("0.4.47 PROMO_LIST = (%+v, %v), want 2 promos", p47, err)
	}
	gift := p47.Items[1]
	wantFlags := wire.PromoFlagPopupPending | wire.PromoFlagPresentPending
	if gift.Id != "holiday-gift-2026" || gift.Flags != wantFlags || gift.ZackCash != 30000 ||
		gift.NikkiGrantText != "Pick a present to open!" {
		t.Fatalf("0.4.47 holiday-gift-2026 item = %+v", gift)
	}

	// 4. PROMO_CLAIM(popup) credits +30,000 Zack Cash (10,000 default -> 40,000) and pushes ECONOMY_STATE{Req: 0}.
	seq := c47.send(wire.TypePromoClaim, wire.PromoClaim{Id: "holiday-gift-2026", Stage: wire.PromoStagePopup}.Marshal())
	if stCode := ack(t, c47.next(), seq); stCode != StatusOk {
		t.Fatalf("PROMO_CLAIM popup status = %d, want %d", stCode, StatusOk)
	}
	esPopup, err := wire.UnmarshalEconomyState(c47.expect(wire.TypeEconomyState).Body)
	if err != nil || esPopup.Req != 0 || esPopup.ZackCash != economy.DefaultNewCash+30000 {
		t.Fatalf("popup push ECONOMY_STATE = (%+v, %v), want Req=0 ZackCash=%d", esPopup, err, economy.DefaultNewCash+30000)
	}

	// 5. PROMO_PRESENT_CLAIM with non-avatar diff (lobby bit) is refused with StatusInvalid.
	ownedBase, err := economy.DecompressExact(esPopup.OwnedZ, economy.OwnedSize)
	if err != nil {
		t.Fatal(err)
	}
	badLobby, err := economy.GrantLobbyBit(ownedBase, 8)
	if err != nil {
		t.Fatal(err)
	}
	badLobby[0x0050] |= 0x01
	badLobbyZ, err := economy.Compress(badLobby)
	if err != nil {
		t.Fatal(err)
	}
	seq = c47.send(wire.TypePromoPresentClaim, wire.PromoPresentClaim{Id: "holiday-gift-2026", OwnedZ: badLobbyZ}.Marshal())
	if stCode := ack(t, c47.next(), seq); stCode != StatusInvalid {
		t.Fatalf("invalid PROMO_PRESENT_CLAIM status = %d, want %d", stCode, StatusInvalid)
	}

	// 6. PROMO_PRESENT_CLAIM with valid avatar diff commits OwnedZ, flushes playtime, ACKs StatusOk, pushes ECONOMY_STATE{Req: 0}.
	se.advance(20 * time.Second)
	goodOwned := append([]byte(nil), ownedBase...)
	goodOwned[0x0003] |= 1 << 2 // human avatar bit
	goodOwned[0x0060] |= 0x01   // variant bit
	goodOwned[0x1022] |= 0x03   // starter clothing bits
	goodZ, err := economy.Compress(goodOwned)
	if err != nil {
		t.Fatal(err)
	}
	seq = c47.send(wire.TypePromoPresentClaim, wire.PromoPresentClaim{Id: "holiday-gift-2026", OwnedZ: goodZ}.Marshal())
	if stCode := ack(t, c47.next(), seq); stCode != StatusOk {
		t.Fatalf("valid PROMO_PRESENT_CLAIM status = %d, want %d", stCode, StatusOk)
	}
	esPresent, err := wire.UnmarshalEconomyState(c47.expect(wire.TypeEconomyState).Body)
	if err != nil || esPresent.Req != 0 || esPresent.PlaytimeSec != 20 {
		t.Fatalf("present push ECONOMY_STATE = (%+v, %v), want Req=0 PlaytimeSec=20", esPresent, err)
	}
	gotOwned, err := economy.DecompressExact(esPresent.OwnedZ, economy.OwnedSize)
	if err != nil || !bytes.Equal(gotOwned, goodOwned) {
		t.Fatalf("committed OwnedZ mismatch (err=%v)", err)
	}

	// Subsequent PROMO_LIST omits holiday-gift-2026 (both stages claimed).
	c47.send(wire.TypePromoList, nil)
	p47After, err := wire.UnmarshalPromos(c47.expect(wire.TypePromos).Body)
	if err != nil || len(p47After.Items) != 1 || p47After.Items[0].Id != "holiday-2026" {
		t.Fatalf("0.4.47 PROMO_LIST after claims = (%+v, %v), want only holiday-2026", p47After, err)
	}

	// 7. Silent claim (empty OwnedZ) succeeds without changing OwnedZ.
	seq = cDev.send(wire.TypePromoPresentClaim, wire.PromoPresentClaim{Id: "holiday-gift-2026", OwnedZ: nil}.Marshal())
	if stCode := ack(t, cDev.next(), seq); stCode != StatusOk {
		t.Fatalf("silent PROMO_PRESENT_CLAIM status = %d, want %d", stCode, StatusOk)
	}
	esSilent, err := wire.UnmarshalEconomyState(cDev.expect(wire.TypeEconomyState).Body)
	if err != nil || esSilent.Req != 0 {
		t.Fatalf("silent present push ECONOMY_STATE = (%+v, %v)", esSilent, err)
	}
	silentOwned, err := economy.DecompressExact(esSilent.OwnedZ, economy.OwnedSize)
	if err != nil || !bytes.Equal(silentOwned, economy.DefaultOwned()) {
		t.Fatalf("silent present altered OwnedZ (err=%v)", err)
	}

	// 8. Non-present promo ID (holiday-2026) and unknown promo ID refused with StatusInvalid.
	seq = cDev.send(wire.TypePromoPresentClaim, wire.PromoPresentClaim{Id: "holiday-2026", OwnedZ: nil}.Marshal())
	if stCode := ack(t, cDev.next(), seq); stCode != StatusInvalid {
		t.Fatalf("non-present promo PROMO_PRESENT_CLAIM status = %d, want %d", stCode, StatusInvalid)
	}
	seq = cDev.send(wire.TypePromoPresentClaim, wire.PromoPresentClaim{Id: "unknown-promo", OwnedZ: nil}.Marshal())
	if stCode := ack(t, cDev.next(), seq); stCode != StatusInvalid {
		t.Fatalf("unknown promo PROMO_PRESENT_CLAIM status = %d, want %d", stCode, StatusInvalid)
	}
}

func TestMatchStartExAlpha152RoomAndRefusal(t *testing.T) {
	eng, err := promos.New(200, nil, nil)
	if err != nil {
		t.Fatal(err)
	}
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Promos = eng
		c.Rooms.Cap = 4
	})
	a := se.signIn("KASUMI", 0x51, signOpt{})
	b := se.signIn("HAYATE", 0x52, signOpt{})

	// 1. Invalid rpo_alpha152 value on ROOM_CREATE is refused and counted under room_create_refused_alpha152.
	sidBad := [8]byte{'B', 'A', 'D', 'A', 'L', 'P', 'H', 'A'}
	seq := a.send(wire.TypeRoomCreate, wire.RoomCreate{
		Sid: sidBad, PublicSlots: 2, PrivateSlots: 0,
		Record: encodeTestRecord(t, map[string]string{"rpo_alpha152": "2"}),
	}.Marshal())
	if rc, err := wire.UnmarshalRoomCreated(a.expect(wire.TypeRoomCreated).Body); err != nil || rc.Req != seq || rc.Status != rooms.StatusRefused {
		t.Fatalf("bad rpo_alpha152 ROOM_CREATED = (%+v, %v), want StatusRefused", rc, err)
	}
	if got := se.log.get("room_create_refused_alpha152"); got != 1 {
		t.Fatalf("room_create_refused_alpha152 = %d, want 1", got)
	}

	// 2. Non-Alpha room refuses TypeMatchStartEx with MatchStartFlagUnrankedAlpha (StatusInvalid).
	sidNorm := [8]byte{'N', 'O', 'R', 'M', 1, 2, 3, 4}
	a.create(sidNorm)
	if rj := b.join(sidNorm); rj.Status != 0 {
		t.Fatalf("B join sidNorm: %+v", rj)
	}
	members(t, a.next())

	msExAlpha := wire.MatchStartEx{
		Sid:      sidNorm,
		MatchSeq: 1,
		Track:    1,
		Mode:     matches.ModeSingle,
		Rounds:   2,
		TeamA:    []uint64{a.w.Xuid},
		TeamB:    []uint64{b.w.Xuid},
		Flags:    wire.MatchStartFlagUnrankedAlpha,
	}
	seq = a.send(wire.TypeMatchStartEx, msExAlpha.Marshal())
	if st := ack(t, a.next(), seq); st != StatusInvalid {
		t.Fatalf("MATCH_START_EX(unrankedAlpha) in non-Alpha room status = %d, want %d", st, StatusInvalid)
	}
	if got := se.log.get("match_start_refused"); got != 1 {
		t.Fatalf("match_start_refused = %d, want 1", got)
	}

	// Non-Alpha room DOES accept TypeMatchStartEx with Flags==0 (ranked match).
	msExRanked := msExAlpha
	msExRanked.MatchSeq = 2
	msExRanked.Flags = 0
	seq = a.send(wire.TypeMatchStartEx, msExRanked.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A MATCH_START_EX(Flags=0) in non-Alpha room status = %d, want 0", st)
	}
	seq = b.send(wire.TypeMatchStartEx, msExRanked.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_START_EX(Flags=0) in non-Alpha room status = %d, want 0", st)
	}
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidNorm, MatchSeq: 2, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	ack(t, a.next(), seq)
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidNorm, MatchSeq: 2, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	ack(t, b.next(), seq)
	if rA, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body); err != nil || rA.GpDelta != 100 || rA.CashDelta != 200 {
		t.Fatalf("A ranked MATCH_START_EX(Flags=0) = (%+v, %v), want GpDelta=100 CashDelta=200", rA, err)
	}
	if rB, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body); err != nil || rB.GpDelta != -100 || rB.CashDelta != 0 {
		t.Fatalf("B ranked MATCH_START_EX(Flags=0) = (%+v, %v), want GpDelta=-100 CashDelta=0", rB, err)
	}

	// Clean up sidNorm.
	seq = b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidNorm}.Marshal())
	ack(t, b.next(), seq)
	members(t, a.next())
	seq = a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidNorm}.Marshal())
	ack(t, a.next(), seq)

	// 3. Alpha-152 room accepts TypeMatchStartEx(MatchStartFlagUnrankedAlpha) and settles GpDelta=0, CashDelta>0.
	// Note: A currently has 10100 GP, streak 1, cash 10200; B has 9900 GP, streak 0, cash 10000.
	// Win delta for A vs B (10100 vs 9900, 2 rounds, streak 1) = 100 base + 0 upset + 10 streak = 110 -> 200% cash = 220.
	sidAlpha := [8]byte{'A', 'L', 'P', 'H', 'A', 1, 5, 2}
	seq = a.send(wire.TypeRoomCreate, wire.RoomCreate{
		Sid: sidAlpha, PublicSlots: 4, PrivateSlots: 0,
		Record: encodeTestRecord(t, map[string]string{"rpo_alpha152": "1"}),
	}.Marshal())
	members(t, a.next())
	if rc, err := wire.UnmarshalRoomCreated(a.expect(wire.TypeRoomCreated).Body); err != nil || rc.Req != seq || rc.Status != StatusOk {
		t.Fatalf("alpha ROOM_CREATED = (%+v, %v)", rc, err)
	}
	if rj := b.join(sidAlpha); rj.Status != 0 {
		t.Fatalf("B join sidAlpha: %+v", rj)
	}
	members(t, a.next())

	msExAlpha.Sid = sidAlpha
	msExAlpha.MatchSeq = 10
	seq = a.send(wire.TypeMatchStartEx, msExAlpha.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A MATCH_START_EX status = %d, want 0", st)
	}
	msExAlphaB := msExAlpha
	msExAlphaB.MatchSeq = 20
	seq = b.send(wire.TypeMatchStartEx, msExAlphaB.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B MATCH_START_EX status = %d, want 0", st)
	}
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidAlpha, MatchSeq: 10, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	ack(t, a.next(), seq)
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidAlpha, MatchSeq: 20, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	ack(t, b.next(), seq)

	settledA, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body)
	if err != nil || settledA.Status != wire.MatchStatusSettled || settledA.NewGp != 10100 || settledA.GpDelta != 0 || settledA.CashDelta != 220 || settledA.NewCash != 10420 {
		t.Fatalf("A alpha MATCH_SETTLED = (%+v, %v), want GP=10100 GpDelta=0 CashDelta=220 NewCash=10420", settledA, err)
	}
	settledB, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body)
	if err != nil || settledB.Status != wire.MatchStatusSettled || settledB.NewGp != 9900 || settledB.GpDelta != 0 || settledB.CashDelta != 0 || settledB.NewCash != 10000 {
		t.Fatalf("B alpha MATCH_SETTLED = (%+v, %v), want GP=9900 GpDelta=0 CashDelta=0 NewCash=10000", settledB, err)
	}
	inspA, err := se.st.InspectPlayer(a.w.Number)
	if err != nil || inspA.Gp0f != 10100 || inspA.WinStreak0f != 1 || inspA.ZackCash != 10420 {
		t.Fatalf("store A after alpha = (%+v, %v)", inspA, err)
	}

	// 4. Sticky-OR end-to-end: A sends legacy MATCH_START (70), B sends MATCH_START_EX (100) with unrankedAlpha -> unranked.
	msLegacy := wire.MatchStart{
		Sid: sidAlpha, MatchSeq: 11, Track: 1, Mode: matches.ModeSingle, Rounds: 2,
		TeamA: []uint64{a.w.Xuid}, TeamB: []uint64{b.w.Xuid},
	}
	seq = a.send(wire.TypeMatchStart, msLegacy.Marshal())
	if st := ack(t, a.next(), seq); st != StatusOk {
		t.Fatalf("A legacy MATCH_START status = %d", st)
	}
	msExAlphaB.MatchSeq = 21
	seq = b.send(wire.TypeMatchStartEx, msExAlphaB.Marshal())
	if st := ack(t, b.next(), seq); st != StatusOk {
		t.Fatalf("B sticky-OR MATCH_START_EX status = %d", st)
	}
	seq = a.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidAlpha, MatchSeq: 11, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	ack(t, a.next(), seq)
	seq = b.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidAlpha, MatchSeq: 21, Outcome: wire.MatchOutcomeTeamAWin}.Marshal())
	ack(t, b.next(), seq)

	settledA2, err := wire.UnmarshalMatchSettled(a.expect(wire.TypeMatchSettled).Body)
	if err != nil || settledA2.GpDelta != 0 || settledA2.CashDelta != 220 || settledA2.NewCash != 10640 {
		t.Fatalf("A sticky-OR MATCH_SETTLED = (%+v, %v)", settledA2, err)
	}
	settledB2, err := wire.UnmarshalMatchSettled(b.expect(wire.TypeMatchSettled).Body)
	if err != nil || settledB2.GpDelta != 0 || settledB2.CashDelta != 0 {
		t.Fatalf("B sticky-OR MATCH_SETTLED = (%+v, %v)", settledB2, err)
	}
}

func hexEncode(b []byte) string {
	const hexDigits = "0123456789abcdef"
	out := make([]byte, len(b)*2)
	for i, v := range b {
		out[i*2] = hexDigits[v>>4]
		out[i*2+1] = hexDigits[v&0x0F]
	}
	return string(out)
}

func formatUint64(v uint64) string {
	if v == 0 {
		return "0"
	}
	var buf [20]byte
	i := len(buf)
	for v > 0 {
		i--
		buf[i] = byte('0' + v%10)
		v /= 10
	}
	return string(buf[i:])
}

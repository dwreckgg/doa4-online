package reqside

// The serve loop: accepts TCP connections, runs the sign-in, then dispatches
// WIRE.md W1's requests (types 10 to 41) onto the room table (package rooms)
// and the player store (package store, stats rules), and sends MEMBERS,
// ROOM_GONE and the server's own PING. It also binds the UDP side's Deps
// (package udpside; ledger R49).
//
// Concurrency. Each connection has one reader goroutine (the sign-in, then the
// requests in order) and one writer goroutine that writes the frames queued for
// it (replies, MEMBERS, ROOM_GONE, PING) in queue order. Frames are queued with
// no write in progress under any lock, so a client that stops reading never
// holds up anyone else; every write on the connection, the sign-in's and
// REPLACED's included, is watched by a stall timer on the server's clock that
// closes the connection when one write takes longer than TcpLimits.WriteStall
// (ledger R16). MEMBERS for one sid are queued under s.mu after the Version
// check (ledger R21, R26), so each member's queue holds them in Version order.
//
// Locks: s.mu (players, versions, RTT, connection counts) is never held while
// waiting for a write. s.tmu guards only the number -> udp_ticket map that the
// UDP side reads for every datagram (Ticket; ledger R49), and is never held
// while another lock is taken. The UDP side's Endpoint (which calls Ticket on
// its caller's goroutine) is called with s.mu held, never with s.tmu held.
//
// Logging: counters and errors only (Logger); a player is never named, and no
// address is passed to the log.

import (
	"errors"
	"fmt"
	"net"
	"net/netip"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"d4ro/internal/limits"
	"d4ro/internal/matches"
	"d4ro/internal/promos"
	"d4ro/internal/rooms"
	"d4ro/internal/stats"
	"d4ro/internal/store"
	"d4ro/internal/udpside"
	"d4ro/internal/wire"
)

// ACK status codes (WIRE.md W1, W4).
const (
	StatusOk      uint8 = rooms.StatusDone
	StatusInvalid uint8 = rooms.StatusRefused
	StatusRate    uint8 = 7
)

// Defaults: WIRE.md W4, and the rulings named.
const (
	DefaultConnsPerAddr = 32 // design 5.2 (b): raised from W4's 4
	DefaultConns        = 256
	DefaultReqRate      = 50.0
	DefaultReqBurst     = 100.0
	DefaultIdle         = 60 * time.Second
	DefaultPingAfter    = 20 * time.Second
	pingLate            = 2 * time.Second  // a released client sends a frame at least every 20 s (in a room 10 s)
	DefaultWriteStall   = 10 * time.Second // ledger R16: one frame write may take this long
	DefaultJoinerGrace  = 5 * time.Second  // ledger R25: covers 1s+2s reconnects without blocking rage-quit eviction
	DefaultExpireEvery  = time.Second      // how often the room table's Expire runs

	// Handshakes in progress and the answer to a refused connection (design
	// 5.2-5.3).
	DefaultHandshakesPerAddr = 4
	DefaultHandshakes        = 64
	DefaultRefuseSlots       = 16
	DefaultRefuseWait        = 2 * time.Second

	// The new-player throttle (design 5.1): a bucket per address and one for
	// the server, each with a burst and a refill an hour.
	DefaultNewPlayersPerAddrBurst = 5.0
	DefaultNewPlayersPerAddrPerH  = 6.0
	DefaultNewPlayersBurst        = 1000.0
	DefaultNewPlayersPerH         = 1000.0

	unratedLogEvery = time.Minute // logUnrated

	// MembersWait bounds how long a change of a room's members waits for the
	// MEMBERS it caused to be written, all members together (onSnapshot).
	MembersWait = 2 * time.Second

	// outQueue bounds the frames waiting for one connection's writer; a
	// connection whose queue is full is not reading and is closed.
	outQueue = 256
	// gonePrune is how long the Version of a removed room is kept (ledger R26:
	// a Join that a removal overtook must still see it).
	gonePrune = time.Minute
)

// Logger is the log the request side writes to (package logx).
type Logger interface {
	Count(name string, n int)
	Error(where string, err error)
}

type nopLog struct{}

func (nopLog) Count(string, int)   {}
func (nopLog) Error(string, error) {}

// TcpLimits are the request side's limits; a zero field takes its default.
type TcpLimits struct {
	ConnsPerAddr int           // TCP connections per source address (32)
	Conns        int           // TCP connections in total (256)
	ReqRate      float64       // requests per connection a second (50)
	ReqBurst     float64       // (100); over it: ACK status 7
	Idle         time.Duration // no frame from the client this long: closed (60 s)
	PingAfter    time.Duration // no frame from the client this long: the server sends PING (20 s)
	WriteStall   time.Duration // one frame write longer than this: closed (10 s)
	JoinerGrace  time.Duration // a lost joiner leaves its room after this without a re-sign-in (5 s)
	ExpireEvery  time.Duration // room expiry check interval (1 s)

	// Design 5.2-5.3.
	HandshakesPerAddr int           // connections from one address still in the sign-in handshake (4)
	Handshakes        int           // connections in total still in the sign-in handshake (64)
	RefuseSlots       int           // refused connections answered at once (16); past it: closed silently
	RefuseWait        time.Duration // one refused connection's answer must be done within this (2 s)
}

func (l TcpLimits) withDefaults() (TcpLimits, error) {
	if l.ConnsPerAddr < 0 || l.Conns < 0 || l.ReqRate < 0 || l.ReqBurst < 0 || l.Idle < 0 || l.PingAfter < 0 ||
		l.WriteStall < 0 || l.JoinerGrace < 0 || l.ExpireEvery < 0 ||
		l.HandshakesPerAddr < 0 || l.Handshakes < 0 || l.RefuseSlots < 0 || l.RefuseWait < 0 {
		return l, fmt.Errorf("%w: a negative TCP limit", ErrConfig)
	}
	def := func(v *time.Duration, d time.Duration) {
		if *v == 0 {
			*v = d
		}
	}
	if l.ConnsPerAddr == 0 {
		l.ConnsPerAddr = DefaultConnsPerAddr
	}
	if l.Conns == 0 {
		l.Conns = DefaultConns
	}
	if l.ReqRate == 0 {
		l.ReqRate = DefaultReqRate
	}
	if l.ReqBurst == 0 {
		l.ReqBurst = DefaultReqBurst
	}
	def(&l.Idle, DefaultIdle)
	def(&l.PingAfter, DefaultPingAfter)
	def(&l.WriteStall, DefaultWriteStall)
	def(&l.JoinerGrace, DefaultJoinerGrace)
	def(&l.ExpireEvery, DefaultExpireEvery)
	if l.HandshakesPerAddr == 0 {
		l.HandshakesPerAddr = DefaultHandshakesPerAddr
	}
	if l.Handshakes == 0 {
		l.Handshakes = DefaultHandshakes
	}
	if l.RefuseSlots == 0 {
		l.RefuseSlots = DefaultRefuseSlots
	}
	def(&l.RefuseWait, DefaultRefuseWait)
	return l, nil
}

// ServeConfig is what the serve loop needs.
type ServeConfig struct {
	// Handshake is the sign-in's config. Now and AfterFunc must both be set
	// (production passes time.Now and a time.AfterFunc wrapper; ledger R16).
	// A nil Sessions gets a new registry.
	Handshake              Config
	Store                  *store.Store
	Rooms                  rooms.Config // Notify must be nil: the server sets it
	Promos                 *promos.Engine
	Matches                *matches.Table // nil = auto-created
	MatchLimits            limits.MatchLimits // on rated wins; a zero field is off
	MilestoneThresholdsSec []uint64
	Tcp                    TcpLimits
	// Signups is the new-player throttle; a zero field takes its default
	// (5 per address, 6 an hour; 1000 server-wide, 1000 an hour).
	Signups limits.SignupLimits
	// DebugDelay holds every ROOM_LIST and ROOM_CREATED reply this long
	// (setting debug_delay_ms; plan Task 18). Above 0 it needs a DataDir with
	// a path element named np_runs (CheckDebugDelay).
	DebugDelay time.Duration
	DataDir    string
	Log        Logger // nil = nothing logged
}

// CheckDebugDelay refuses a debug delay above 0 unless dataDir, made
// absolute, has a path element named exactly np_runs (a test run's folder).
func CheckDebugDelay(delay time.Duration, dataDir string) error {
	if delay < 0 {
		return fmt.Errorf("%w: debug_delay_ms is negative", ErrConfig)
	}
	if delay == 0 {
		return nil
	}
	abs, err := filepath.Abs(dataDir)
	if err != nil {
		return fmt.Errorf("%w: debug_delay_ms: data_dir: %v", ErrConfig, err)
	}
	for _, e := range strings.FieldsFunc(abs, func(r rune) bool { return r == '/' || r == '\\' }) {
		if e == "np_runs" {
			return nil
		}
	}
	return fmt.Errorf("%w: debug_delay_ms is %d but data_dir %q has no path element named np_runs (the delay is for test runs only)",
		ErrConfig, delay.Milliseconds(), abs)
}

// PreProbeStore issues and consumes single-use pre-join UDP probe permits (udpside.Side).
type PreProbeStore interface {
	IssuePreProbePermit(sid [8]byte, joiner, host uint32, maxPingMs uint16) ([16]byte, bool)
	ConsumePreProbePermit(token [16]byte, sid [8]byte, joiner, host uint32) (relayRtts []uint32, ok bool)
}

// Server is the request side.
type Server struct {
	cfg                 ServeConfig
	lim                 TcpLimits
	now                 func() time.Time
	after               func(d time.Duration, f func()) (stop func() bool)
	log                 Logger
	st                  *store.Store
	rooms               *rooms.Table
	promos              *promos.Engine
	matches             *matches.Table
	unratedLogged       time.Time // s.mu: the last line of logUnrated
	roomCounts          []roomCount // s.mu: accepted, not yet told to matches (recordRoomCounts)
	countMu             sync.Mutex  // taken before s.mu, never with it held
	milestoneThresholds []uint64
	signups             *limits.Signups     // the new-player throttle (in memory: a restart refills it)
	sl                  limits.SignupLimits // the throttle's limits, defaults applied (set once in NewServer)
	ep                  atomic.Pointer[func(uint32) (netip.AddrPort, bool)]
	probes              atomic.Pointer[PreProbeStore]

	tmu     sync.RWMutex
	tickets map[uint32][16]byte // number -> the current session's udp_ticket

	mu         sync.Mutex
	closed     bool
	nConns     int
	perAddr    map[string]int
	perAddrHs  map[string]int // connections per address still in the handshake (conn.hsOpen)
	nHs        int            // connections in total still in the handshake
	conns      map[*conn]struct{}
	refusing   map[net.Conn]struct{} // refused connections being answered (refuseReply)
	players    map[uint32]*player
	rtt        map[uint32]uint16 // number -> its latest RTT_REPORT
	sent       map[[8]byte]*sidState
	stopExpire func() bool
	wg         sync.WaitGroup
	writing    atomic.Int64 // frame writes in progress (tests settle on it before moving the clock)

	// Test hooks (nil in production).
	hookDispatch       func(typ uint8)     // called before each request is dispatched
	hookEnded          func(number uint32) // called when a signed-in session's end is handled
	hookBeforeRegister func(number uint32) // called before a new session's register
	hookBeforeEnded    func(number uint32) // called before a session's end is handled
	hookLost           func(number uint32) // called in ended before the match table is told of the loss
	hookTimer            func(where string)                // called at the start of each timer callback
	hookRelease          func()                            // called at the start of release (a connection's end)
	hookAfterProbeTarget func(sid [8]byte, joiner uint32)  // called in ROOM_JOIN_PING after ProbeTarget
}

// player is a number's current connection and cached opaque costume catalog;
// gen rises at every sign-in and loss, so a grace timer sees whether the player
// came back, and catalogRev rises at every accepted CATALOG_SET.
type player struct {
	cur        *conn
	gen        uint64
	catalog    []byte
	catalogRev uint64
}

// sidState is what was last sent for a sid: its Version (removals included),
// whether that was a removal, and the snapshot (nil after a removal).
type sidState struct {
	ver     uint64
	removed bool
	snap    *rooms.Snapshot
	at      time.Time // when the removal was sent (pruning)
}

// NewServer checks cfg and makes the server and its room table. Serve runs it.
func NewServer(cfg ServeConfig) (*Server, error) {
	if cfg.Handshake.Now == nil || cfg.Handshake.AfterFunc == nil {
		return nil, fmt.Errorf("%w: the serve loop needs both Now and AfterFunc set", ErrConfig)
	}
	if cfg.Handshake.Sessions == nil {
		cfg.Handshake.Sessions = NewSessions()
	}
	if err := cfg.Handshake.Check(); err != nil {
		return nil, err
	}
	if cfg.Store == nil {
		return nil, fmt.Errorf("%w: no store", ErrConfig)
	}
	if cfg.Rooms.Notify != nil {
		return nil, fmt.Errorf("%w: Rooms.Notify is the server's", ErrConfig)
	}
	if err := CheckDebugDelay(cfg.DebugDelay, cfg.DataDir); err != nil {
		return nil, err
	}
	lim, err := cfg.Tcp.withDefaults()
	if err != nil {
		return nil, err
	}
	sl, err := signupLimits(cfg.Signups)
	if err != nil {
		return nil, err
	}
	mt := cfg.Matches
	if mt == nil {
		mt = matches.New(cfg.Handshake.Now)
	}
	mt.SetLimits(cfg.MatchLimits)
	s := &Server{
		cfg:                 cfg,
		lim:                 lim,
		now:                 cfg.Handshake.Now,
		after:               cfg.Handshake.AfterFunc,
		log:                 cfg.Log,
		st:                  cfg.Store,
		promos:              cfg.Promos,
		matches:             mt,
		milestoneThresholds: slices.Clone(cfg.MilestoneThresholdsSec),
		sl:                  sl,
		tickets:             map[uint32][16]byte{},
		perAddr:             map[string]int{},
		conns:               map[*conn]struct{}{},
		players:             map[uint32]*player{},
		rtt:                 map[uint32]uint16{},
		sent:                map[[8]byte]*sidState{},
	}
	s.perAddrHs, s.refusing = map[string]int{}, map[net.Conn]struct{}{}
	if s.log == nil {
		s.log = nopLog{}
	}
	// The sign-in's timers (and the write stall watch) also run guarded.
	s.cfg.Handshake.AfterFunc = func(d time.Duration, f func()) func() bool { return s.afterSafe(d, "timer", f, nil) }
	s.signups = limits.NewSignups(sl, s.now)
	rc := cfg.Rooms
	rc.Notify = s.onSnapshot
	s.rooms = rooms.New(rc, s.now)
	s.rearmExpire()
	return s, nil
}

// afterSafe runs f after d on the server's clock under a panic guard (ledger
// R7, R56): a panic is counted and logged, then cleanup (closing what the
// callback owns; nil for none) runs. It never reaches the process.
func (s *Server) afterSafe(d time.Duration, where string, f func(), cleanup func()) func() bool {
	return s.after(d, func() {
		defer func() {
			if r := recover(); r != nil {
				s.log.Count("panics", 1)
				s.log.Error(where, fmt.Errorf("panic: %v", r))
				if cleanup != nil {
					cleanup()
				}
			}
		}()
		if s.hookTimer != nil {
			s.hookTimer(where)
		}
		f()
	})
}

// rearmExpire schedules the next expiry tick unless the server is closed.
func (s *Server) rearmExpire() {
	s.mu.Lock()
	defer s.mu.Unlock()
	if !s.closed {
		s.stopExpire = s.afterSafe(s.lim.ExpireEvery, "expiry", s.expireTick, s.rearmExpire)
	}
}

// dropPlayer takes a joiner out of its room for good (R25); counted, so a
// test can pin that it happens once per ended session.
func (s *Server) dropPlayer(n uint32) {
	s.log.Count("player_drops", 1)
	sid, _, prevMembers, inRoom := s.rooms.MemberRoom(n)
	if inRoom {
		s.matches.OnMemberLost(sid, store.XuidBase+uint64(n))
	}
	droppedSid, removed := s.rooms.DropPlayer(n)
	if removed != 0 {
		s.matches.OnRoomRemoved(droppedSid, []uint64{store.XuidBase + uint64(n)})
		s.onRemoved(droppedSid, removed)
	}
	if droppedSid != ([8]byte{}) && droppedSid == sid {
		for _, m := range prevMembers {
			if m != n {
				s.pushPresenceIfVisible(m)
			}
		}
	}
	s.pruneCatalogIfDisconnected(n)
}

// pruneCatalogIfDisconnected clears a player's cached catalog once they are
// both disconnected (p.cur == nil) and not in any live room. It queries
// s.rooms outside s.mu to preserve lock order, then re-checks p.gen and
// p.catalogRev under s.mu so a concurrent reconnect cannot lose a new catalog.
func (s *Server) pruneCatalogIfDisconnected(n uint32) {
	s.mu.Lock()
	p := s.players[n]
	if p == nil || p.cur != nil || len(p.catalog) == 0 {
		s.mu.Unlock()
		return
	}
	gen, rev := p.gen, p.catalogRev
	s.mu.Unlock()
	if s.rooms.InAnyRoom(n) {
		return
	}
	s.mu.Lock()
	if p := s.players[n]; p != nil && p.cur == nil && p.gen == gen && p.catalogRev == rev {
		p.catalog = nil
	}
	s.mu.Unlock()
}

func (s *Server) clearSentCatalogs(c *conn) {
	s.mu.Lock()
	clear(c.sentCatalogs)
	s.mu.Unlock()
}

// signupLimits gives each zero field of l its default and refuses a field
// below 1 otherwise (limits.NewSignups needs every field >= 1; ruling SL-T4f).
func signupLimits(l limits.SignupLimits) (limits.SignupLimits, error) {
	for _, f := range []struct {
		v    *float64
		def  float64
		name string
	}{
		{&l.PerAddrBurst, DefaultNewPlayersPerAddrBurst, "new players per address burst"},
		{&l.PerAddrPerH, DefaultNewPlayersPerAddrPerH, "new players per address an hour"},
		{&l.Burst, DefaultNewPlayersBurst, "new players burst"},
		{&l.PerH, DefaultNewPlayersPerH, "new players an hour"},
	} {
		if *f.v == 0 {
			*f.v = f.def
		}
		if !(*f.v >= 1) {
			return l, fmt.Errorf("%w: %s is %v, must be 0 (the default) or at least 1", ErrConfig, f.name, *f.v)
		}
	}
	return l, nil
}

// Sweep drops the new-player throttle's address entries that have refilled
// (the app's counter tick calls it).
func (s *Server) Sweep() { s.signups.Sweep() }

// Signups returns the new-player limits in use, defaults applied.
func (s *Server) Signups() limits.SignupLimits { return s.sl }

// Rooms returns the room table (the UDP side's SameRoom).
func (s *Server) Rooms() *rooms.Table { return s.rooms }

// Promos returns the promo engine in use, or nil if none was configured.
func (s *Server) Promos() *promos.Engine { return s.promos }

// Matches returns the match settlement table in use.
func (s *Server) Matches() *matches.Table { return s.matches }

// MilestoneThresholds returns a copy of the configured playtime milestone thresholds.
func (s *Server) MilestoneThresholds() []uint64 { return slices.Clone(s.milestoneThresholds) }

// KickPlayer closes the active TCP session for player number, if connected.
func (s *Server) KickPlayer(number uint32) bool {
	s.mu.Lock()
	p := s.players[number]
	var cur *conn
	if p != nil {
		cur = p.cur
	}
	s.mu.Unlock()
	if cur == nil {
		return false
	}
	cur.kill()
	return true
}

// Limits returns the TCP limits in use, defaults applied.
func (s *Server) Limits() TcpLimits { return s.lim }

// SignInConfig returns the sign-in's config in use.
func (s *Server) SignInConfig() Config { return s.cfg.Handshake }

// SetEndpoint sets the lookup MEMBERS takes endpoints from (udpside's
// Side.Endpoint). Until it is set, every member is sent with ip 0.0.0.0 port 0.
func (s *Server) SetEndpoint(f func(number uint32) (netip.AddrPort, bool)) { s.ep.Store(&f) }

// SetPreProbeStore wires the single-use pre-join UDP probe permit store
// (udpside.Side).
func (s *Server) SetPreProbeStore(p PreProbeStore) {
	if p == nil {
		s.probes.Store(nil)
		return
	}
	s.probes.Store(&p)
}

func (s *Server) preProbeStore() PreProbeStore {
	if p := s.probes.Load(); p != nil {
		return *p
	}
	return nil
}

// Ticket is udpside's Deps.Ticket: the current signed-in session's udp_ticket.
// It takes only s.tmu (read), so it is cheap and never waits on request work.
func (s *Server) Ticket(number uint32) ([16]byte, bool) {
	s.tmu.RLock()
	t, ok := s.tickets[number]
	s.tmu.RUnlock()
	return t, ok
}

// UdpDeps binds udpside's Deps to this server (ledger R49).
func (s *Server) UdpDeps(lim udpside.Limits) udpside.Deps {
	return udpside.Deps{
		Ticket:          s.Ticket,
		SameRoom:        s.rooms.SameRoom,
		EndpointChanged: s.EndpointChanged,
		Limits:          lim,
	}
}

// Serve accepts connections until ln is closed (then it returns nil).
func (s *Server) Serve(ln net.Listener) error {
	for {
		nc, err := ln.Accept()
		if err != nil {
			if errors.Is(err, net.ErrClosed) {
				return nil
			}
			s.log.Count("tcp_accept_errors", 1)
			// Not the server's clock: only a pause so a failing accept (no
			// file handles left) does not spin.
			time.Sleep(50 * time.Millisecond)
			continue
		}
		s.accept(nc)
	}
}

// Close closes every connection, the refused ones being answered included
// (their timer is on the server's clock, which may never move), and stops the
// expiry timer; it returns once every connection's reader and writer
// goroutines and every refusal answer have ended (all are in s.wg). Not
// waited for: the REPLACED goroutine Handshake starts for an older
// session (it ends as soon as its write fails on the closed connection; the
// write is under the stall watch) and timer callbacks already running (each
// checks s.closed or a dead connection and returns). The listener is the
// caller's to close.
func (s *Server) Close() {
	s.mu.Lock()
	if s.closed {
		s.mu.Unlock()
		return
	}
	s.closed = true
	cs := make([]*conn, 0, len(s.conns))
	for c := range s.conns {
		cs = append(cs, c)
	}
	rs := make([]net.Conn, 0, len(s.refusing))
	for r := range s.refusing {
		rs = append(rs, r)
	}
	stop := s.stopExpire
	s.mu.Unlock()
	stop()
	for _, c := range cs {
		c.kill()
	}
	for _, r := range rs { // SL-T5a: a reply mid-read or mid-write ends on the close
		r.Close()
	}
	s.wg.Wait()
}

// joinRefusal names a refused ROOM_JOIN's status for its counter
// room_join_refused_<name> (review S4); rooms.Join's statuses.
func joinRefusal(st uint8) string {
	switch st {
	case rooms.StatusRefused:
		return "build" // the room is another build's
	case rooms.StatusNoRoom:
		return "no_room"
	case rooms.StatusFull:
		return "full"
	case rooms.StatusInRoom:
		return "in_room"
	case rooms.StatusPingTooHigh:
		return "ping_too_high"
	case rooms.StatusProbeRequired:
		return "probe_required"
	}
	return "status_" + strconv.Itoa(int(st))
}

func addrKey(a net.Addr) string {
	if t, ok := a.(*net.TCPAddr); ok {
		return t.IP.String()
	}
	if a == nil {
		return ""
	}
	return a.String()
}

// accept admits raw or refuses it (design 5.2-5.3). The cause, in this order:
// the server's connections ("total"), the address's connections ("addr"), the
// handshakes in progress from the address or in total ("handshakes"). A
// refused connection is answered (refuseReply) while fewer than RefuseSlots
// answers run; past that it is closed at once (counted "silent"). Counters
// carry the cause, never the address.
func (s *Server) accept(raw net.Conn) {
	if tc, ok := raw.(*net.TCPConn); ok {
		_ = tc.SetNoDelay(true)
	}
	key := addrKey(raw.RemoteAddr())
	s.mu.Lock()
	if s.closed {
		s.mu.Unlock()
		s.log.Count("tcp_refused", 1)
		raw.Close()
		return
	}
	cause, text := "", ""
	switch {
	case s.nConns >= s.lim.Conns:
		cause, text = "total", TextFull
	case s.perAddr[key] >= s.lim.ConnsPerAddr:
		cause, text = "addr", TextAddr
	case s.perAddrHs[key] >= s.lim.HandshakesPerAddr || s.nHs >= s.lim.Handshakes:
		cause, text = "handshakes", TextSigningIn
	}
	if cause != "" {
		answer := len(s.refusing) < s.lim.RefuseSlots
		if answer {
			s.refusing[raw] = struct{}{}
			s.wg.Add(1)
		}
		s.mu.Unlock()
		s.log.Count("tcp_refused", 1)
		if !answer {
			s.log.Count("tcp_refused_silent", 1)
			raw.Close()
			return
		}
		s.log.Count("tcp_refused_"+cause, 1)
		go s.refuseReply(raw, text)
		return
	}
	c := &conn{srv: s, addr: key, out: make(chan outItem, outQueue), dead: make(chan struct{}), hsOpen: true, sentCatalogs: map[sentCatalogKey]uint64{}}
	c.nc = &guardConn{Conn: raw, after: s.cfg.Handshake.AfterFunc, limit: s.lim.WriteStall, active: &s.writing,
		onStall: func() { s.log.Count("tcp_write_stalls", 1) }}
	s.nConns++
	s.perAddr[key]++
	s.perAddrHs[key]++
	s.nHs++
	s.conns[c] = struct{}{}
	s.wg.Add(1)
	s.mu.Unlock()
	go s.run(c)
}

// handshakeDone takes c out of the handshakes in progress, once (c.hsOpen):
// run calls it when Handshake returns, release again for a connection that
// ended without that call (a panic).
func (s *Server) handshakeDone(c *conn) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if !c.hsOpen {
		return
	}
	c.hsOpen = false
	if s.perAddrHs[c.addr]--; s.perAddrHs[c.addr] <= 0 {
		delete(s.perAddrHs, c.addr)
	}
	s.nHs--
}

// refuseReply answers a connection accept refused (design 5.3): it reads the
// HELLO (unencrypted) and, for a HELLO of this proto and a served build, writes
// REFUSE code 3 seq 1 with text; anything else gets no frame. Then it closes
// the connection. The whole answer has RefuseWait on the server's clock; Close
// also ends it (SL-T5a). A panic is counted and ends only this answer (R7).
func (s *Server) refuseReply(raw net.Conn, text string) {
	defer s.wg.Done()
	stop := s.after(s.lim.RefuseWait, func() { raw.Close() })
	defer func() {
		if r := recover(); r != nil {
			s.log.Count("panics", 1)
			s.log.Error("refusal", fmt.Errorf("panic: %v", r))
		}
		raw.Close()
		stop()
		s.mu.Lock()
		delete(s.refusing, raw)
		s.mu.Unlock()
	}()
	f, err := wire.ReadFrame(raw, nil, wire.DirClient, 1)
	if err != nil || f.Type != wire.TypeHello {
		return
	}
	h, err := wire.UnmarshalHello(f.Body)
	if err != nil || h.Proto != wire.Proto || !served(s.cfg.Handshake, h.BuildId) {
		return
	}
	refuse(raw, 1, RefuseFull, text)
}

func (s *Server) release(c *conn) {
	if s.hookRelease != nil {
		s.hookRelease()
	}
	s.handshakeDone(c)
	s.mu.Lock()
	s.nConns--
	if s.perAddr[c.addr]--; s.perAddr[c.addr] <= 0 {
		delete(s.perAddr, c.addr)
	}
	delete(s.conns, c)
	s.mu.Unlock()
}

// run is a connection's reader goroutine.
func (s *Server) run(c *conn) {
	defer s.wg.Done()
	defer s.release(c)
	defer func() {
		if r := recover(); r != nil { // ledger R7: a bug ends this connection, never the process
			c.kill()
			s.log.Count("panics", 1)
			s.log.Error("connection", fmt.Errorf("panic: %v", r))
		}
	}()
	// A new player takes a signup token of its address (c.addr: the IP, the
	// key the connection cap uses; never IP:port, ruling SL-T4d) and of the
	// server. The counter names the cause, never the address.
	hc := s.cfg.Handshake
	hc.AdmitNew = func() bool {
		cause := s.signups.Take(c.addr)
		if cause != "" {
			s.log.Count("signup_refused_"+cause, 1)
		}
		return cause == ""
	}
	sess, err := Handshake(c.nc, hc, s.st)
	// Before the outcome's counter: a test that waits for it finds the slot free.
	s.handshakeDone(c)
	if err != nil {
		switch {
		case errors.Is(err, ErrRefused):
			s.log.Count("signin_refused", 1)
		case errors.Is(err, ErrTimeout):
			s.log.Count("signin_timeouts", 1)
		default:
			s.log.Count("signin_failed", 1)
		}
		c.kill()
		return
	}
	c.sess = sess
	c.bucket = limits.NewBucket(s.lim.ReqRate, s.lim.ReqBurst, s.now)
	c.lastRecv.Store(s.now().UnixNano())
	if s.hookBeforeRegister != nil {
		s.hookBeforeRegister(sess.Player.Number)
	}
	if !s.register(c) { // the server is closing
		s.cfg.Handshake.Sessions.Drop(sess)
		c.kill()
		return
	}
	defer s.ended(c)
	s.log.Count("signins", 1)
	s.wg.Add(1)
	go func() {
		defer s.wg.Done()
		c.writer()
	}()
	s.armIdle(c, s.lim.PingAfter)
	s.readLoop(c)
}

func (s *Server) readLoop(c *conn) {
	defer func() {
		if r := recover(); r != nil { // ledger R7
			s.log.Count("panics", 1)
			s.log.Error("request", fmt.Errorf("panic: %v", r))
		}
		c.kill()
	}()
	for {
		f, err := c.sess.Read()
		if err != nil {
			return
		}
		c.lastRecv.Store(s.now().UnixNano())
		if !s.dispatch(c, f) {
			return
		}
	}
}

// register makes c its number's current connection and the holder of the UDP
// ticket. A current connection that is still open was REPLACED by this sign-in
// (Handshake has sent it REPLACED): its session ended for good, so a joiner
// leaves its room now (ledger R25), before this session's first request.
func (s *Server) register(c *conn) bool {
	n := c.sess.Player.Number
	priv, _ := s.st.Privacy(n)
	c.playtimeMu.Lock()
	c.lastPlaytimeFlush = s.now()
	c.playtimeMu.Unlock()
	s.mu.Lock()
	if s.closed {
		s.mu.Unlock()
		return false
	}
	c.appearOffline = priv.AppearOffline
	c.roomJoinPolicy = priv.RoomJoinPolicy
	p := s.players[n]
	if p == nil {
		p = &player{}
		s.players[n] = p
	}
	old := p.cur
	p.cur = c
	p.gen++
	s.mu.Unlock()
	s.tmu.Lock()
	s.tickets[n] = c.sess.UdpTicket
	s.tmu.Unlock()
	if old != nil {
		if sid, ok := s.rooms.RoomOf(n); ok {
			s.lostInRoom(sid, old)
		}
		s.dropPlayer(n)
	}
	s.backInRoom(n)
	if !priv.AppearOffline || c.sess.Renamed {
		s.pushPresenceToFriends(n)
	}
	return true
}

// lostInRoom tells the match table that c, the connection of a player in room
// sid, is over. One silent for longer than a healthy client ever is was dead
// since its last frame.
func (s *Server) lostInRoom(sid [8]byte, c *conn) {
	last := time.Unix(0, c.lastRecv.Load())
	if s.now().Sub(last) > s.lim.PingAfter+pingLate {
		s.matches.OnMemberSilent(sid, c.sess.Player.Xuid, last)
	} else {
		s.matches.OnMemberLost(sid, c.sess.Player.Xuid)
	}
}

// backInRoom tells the match table that a connected player n still has, or has
// again, his seat, so a match he dropped out of does not charge him for it.
func (s *Server) backInRoom(n uint32) {
	if sid, ok := s.rooms.RoomOf(n); ok {
		s.matches.OnMemberReturned(sid, store.XuidBase+uint64(n))
	}
}

// ended handles a signed-in session's end. When it was still its number's
// current connection, either a newer session of its key is registered (it was
// REPLACED and its close got here before the newer session's register): a
// joiner leaves its room now (R25); or it was lost: a grace timer drops a
// joiner from its room unless the player signs in again within JoinerGrace. A
// host is never dropped (DropPlayer leaves hosts alone; the room expires). When
// it was no longer current, the newer session's register has handled it.
func (s *Server) ended(c *conn) {
	n := c.sess.Player.Number
	if s.hookBeforeEnded != nil {
		s.hookBeforeEnded(n)
	}
	if err := s.flushPlaytime(c); err != nil && !errors.Is(err, store.ErrClosed) {
		s.log.Error("playtime flush", err)
	}
	reg := s.cfg.Handshake.Sessions.Get(c.sess.Pubkey)
	replaced := reg != nil && reg != c.sess
	s.cfg.Handshake.Sessions.Drop(c.sess)
	s.tmu.Lock()
	if t, ok := s.tickets[n]; ok && t == c.sess.UdpTicket {
		delete(s.tickets, n)
	}
	s.tmu.Unlock()
	s.mu.Lock()
	p := s.players[n]
	cur := p != nil && p.cur == c
	wasAppearOffline := c.appearOffline
	var gen uint64
	if cur {
		p.cur = nil
		p.gen++
		gen = p.gen
	}
	closed := s.closed
	s.mu.Unlock()
	if cur {
		if s.hookLost != nil {
			s.hookLost(n)
		}
		if sid, ok := s.rooms.RoomOf(n); ok {
			s.lostInRoom(sid, c)
			// A newer session may have registered since s.mu was released: its
			// backInRoom ran before this loss was recorded.
			s.mu.Lock()
			back := p.cur != nil
			s.mu.Unlock()
			if back {
				s.backInRoom(n)
			}
		}
		if !closed && !wasAppearOffline {
			s.pushPresenceToFriends(n)
		}
	}
	if cur && replaced {
		s.dropPlayer(n)
	} else if cur && !closed {
		s.pruneCatalogIfDisconnected(n)
		s.afterSafe(s.lim.JoinerGrace, "grace", func() {
			s.mu.Lock()
			gone := p.cur == nil && p.gen == gen && !s.closed
			s.mu.Unlock()
			if gone {
				s.dropPlayer(n)
			}
		}, nil)
	} else if cur {
		s.pruneCatalogIfDisconnected(n)
	}
	if s.hookEnded != nil {
		s.hookEnded(n)
	}
}

// ---- the connection ----------------------------------------------------------------

type outItem struct {
	typ  uint8
	body []byte
	done chan struct{} // closed once the write returned (nil: nobody waits)
}

type sentCatalogKey struct {
	sender uint32
	token  [16]byte
}

type conn struct {
	srv            *Server
	nc             net.Conn // the guarded connection
	addr           string   // source address key (connection and room limits; never logged)
	hsOpen         bool     // counted in the handshakes in progress (under srv.mu)
	sess           *Session // set by the reader before the writer starts
	bucket         *limits.Bucket
	out            chan outItem
	dead           chan struct{}
	once           sync.Once
	lastRecv       atomic.Int64              // UnixNano on the server's clock of the last client frame
	pingFor        atomic.Int64              // the lastRecv the server's PING was sent for
	sentCatalogs   map[sentCatalogKey]uint64 // guarded by srv.mu
	friendsSynced  bool                      // guarded by srv.mu; true after FRIENDS_SYNC (80)
	activity       uint8                     // guarded by srv.mu
	appearOffline  bool                      // guarded by srv.mu; initialized from store.Privacy on register
	roomJoinPolicy uint8                     // guarded by srv.mu; 0=Open, 1=InviteOnly
	connType       uint8                     // guarded by srv.mu; 0=unknown, 1=wired, 2=wifi

	idleMu   sync.Mutex
	idleStop func() bool

	playtimeMu        sync.Mutex
	lastPlaytimeFlush time.Time
}

// kill closes the connection once; the reader and writer end on it.
func (c *conn) kill() {
	c.once.Do(func() {
		close(c.dead)
		c.nc.Close()
		c.idleMu.Lock()
		if c.idleStop != nil {
			c.idleStop()
		}
		c.idleMu.Unlock()
	})
}

func (c *conn) writer() {
	for {
		select {
		case <-c.dead:
			return
		case it := <-c.out:
			err := c.sess.Send(it.typ, it.body)
			if it.done != nil {
				close(it.done)
			}
			if err != nil {
				c.kill()
				return
			}
		}
	}
}

// enqueue queues a frame for the writer; a full queue closes the connection.
func (c *conn) enqueue(it outItem) bool {
	select {
	case <-c.dead:
		return false
	default:
	}
	select {
	case c.out <- it:
		return true
	default:
		c.srv.log.Count("tcp_backlog_closed", 1)
		c.kill()
		return false
	}
}

func (c *conn) member() rooms.Member {
	c.srv.mu.Lock()
	ct := c.connType
	c.srv.mu.Unlock()
	return rooms.Member{Number: c.sess.Player.Number, Xuid: c.sess.Player.Xuid, Name: c.sess.Player.Name,
		Build: c.sess.BuildId, Fp: c.sess.Fp, HasFp: c.sess.HasFp, ConnType: ct}
}

// guardConn closes the connection when one Write takes longer than limit on
// the server's clock (ledger R16): a client that stops reading cannot hold a
// writer, the sign-in, or an older session's REPLACED write.
type guardConn struct {
	net.Conn
	after   func(d time.Duration, f func()) (stop func() bool)
	limit   time.Duration
	active  *atomic.Int64
	onStall func()
}

func (g *guardConn) Write(b []byte) (int, error) {
	g.active.Add(1)
	defer g.active.Add(-1)
	stop := g.after(g.limit, func() {
		g.onStall()
		g.Conn.Close()
	})
	n, err := g.Conn.Write(b)
	stop()
	return n, err
}

// ---- idle and the server's PING --------------------------------------------------

func (s *Server) armIdle(c *conn, d time.Duration) {
	c.idleMu.Lock()
	defer c.idleMu.Unlock()
	select {
	case <-c.dead:
		return
	default:
	}
	c.idleStop = s.afterSafe(d, "idle", func() { s.idleCheck(c) }, c.kill)
}

// idleCheck closes a connection silent for Idle and sends one PING per silence
// once it is silent for PingAfter (WIRE.md W4), then re-arms for the next.
func (s *Server) idleCheck(c *conn) {
	last := c.lastRecv.Load()
	silent := s.now().Sub(time.Unix(0, last))
	if silent >= s.lim.Idle {
		s.log.Count("tcp_idle_closed", 1)
		c.kill()
		return
	}
	next := s.lim.PingAfter - silent
	if silent >= s.lim.PingAfter {
		if c.pingFor.Swap(last) != last {
			c.enqueue(outItem{typ: wire.TypePing})
		}
		next = s.lim.Idle - silent
	}
	s.armIdle(c, next)
}

// ---- requests ------------------------------------------------------------------

type marshaler interface{ Marshal() []byte }

// marshal returns m's bytes, or an error for a value Marshal would panic on or
// a body over one frame (ledger R7: checked before any write).
func marshal(m marshaler) (b []byte, err error) {
	defer func() {
		if r := recover(); r != nil {
			b, err = nil, fmt.Errorf("marshal: %v", r)
		}
	}()
	b = m.Marshal()
	if len(b) > wire.MaxFrameBody {
		return nil, fmt.Errorf("marshal: body of %d bytes", len(b))
	}
	return b, nil
}

// reply queues a reply; false (close the connection) when it cannot be built.
func (s *Server) reply(c *conn, typ uint8, m marshaler) bool {
	b, err := marshal(m)
	if err != nil {
		s.log.Error("reply", err)
		return false
	}
	c.enqueue(outItem{typ: typ, body: b})
	return true
}

// replyHeld is reply, held for DebugDelay when it is set (ROOM_LIST and
// ROOM_CREATED only). The connection goes on reading meanwhile.
func (s *Server) replyHeld(c *conn, typ uint8, m marshaler) bool {
	if s.cfg.DebugDelay <= 0 {
		return s.reply(c, typ, m)
	}
	b, err := marshal(m)
	if err != nil {
		s.log.Error("reply", err)
		return false
	}
	s.afterSafe(s.cfg.DebugDelay, "held reply", func() { c.enqueue(outItem{typ: typ, body: b}) }, c.kill)
	return true
}

func (s *Server) ack(c *conn, req uint32, status uint8) bool {
	return s.reply(c, wire.TypeAck, wire.Ack{Req: req, Status: status})
}

var errNotRequest = errors.New("reqside: a frame type a client never sends")

// parseRequest decodes a client frame's body by its type; any other type is an error.
func parseRequest(f wire.Frame) error {
	var err error
	switch f.Type {
	case wire.TypeRoomCreate:
		_, err = wire.UnmarshalRoomCreate(f.Body)
	case wire.TypeRoomSearch:
		_, err = wire.UnmarshalRoomSearch(f.Body)
	case wire.TypeRoomJoin:
		_, err = wire.UnmarshalRoomJoin(f.Body)
	case wire.TypeRoomLeave:
		_, err = wire.UnmarshalRoomLeave(f.Body)
	case wire.TypeRoomDelete:
		_, err = wire.UnmarshalRoomDelete(f.Body)
	case wire.TypeRoomStart:
		_, err = wire.UnmarshalRoomStart(f.Body)
	case wire.TypeRoomEnd:
		_, err = wire.UnmarshalRoomEnd(f.Body)
	case wire.TypeRoomHeartbeat:
		_, err = wire.UnmarshalRoomHeartbeat(f.Body)
	case wire.TypeCatalogSet:
		// Decoded in dispatch so malformed/oversize bodies answer ACK status 2
		// instead of closing the connection (WIRE.md W1, design 5.1).
		return nil
	case wire.TypeRoomClaim:
		_, err = wire.UnmarshalRoomClaim(f.Body)
	case wire.TypeStatsWrite:
		_, err = wire.UnmarshalStatsWrite(f.Body)
	case wire.TypeStatsRead:
		_, err = wire.UnmarshalStatsRead(f.Body)
	case wire.TypeBoardRead:
		_, err = wire.UnmarshalBoardRead(f.Body)
	case wire.TypeRttReport:
		_, err = wire.UnmarshalRttReport(f.Body)
	case wire.TypePing:
		_, err = wire.UnmarshalPing(f.Body)
	case wire.TypePong:
		_, err = wire.UnmarshalPong(f.Body)
	case wire.TypePromoList:
		_, err = wire.UnmarshalPromoList(f.Body)
	case wire.TypePromoClaim:
		_, err = wire.UnmarshalPromoClaim(f.Body)
	case wire.TypePromoPresentClaim:
		_, err = wire.UnmarshalPromoPresentClaim(f.Body)
	case wire.TypeMatchStart:
		_, err = wire.UnmarshalMatchStart(f.Body)
	case wire.TypeMatchStartEx:
		_, err = wire.UnmarshalMatchStartEx(f.Body)
	case wire.TypeMatchResult:
		_, err = wire.UnmarshalMatchResult(f.Body)
	case wire.TypeRoomBonusClaim:
		_, err = wire.UnmarshalRoomBonusClaim(f.Body)
	case wire.TypeEconomyGet:
		_, err = wire.UnmarshalEconomyGet(f.Body)
	case wire.TypeEconomyMigrate:
		_, err = wire.UnmarshalEconomyMigrate(f.Body)
	case wire.TypeEconomyBuy:
		_, err = wire.UnmarshalEconomyBuy(f.Body)
	case wire.TypeEconomyMilestone:
		_, err = wire.UnmarshalEconomyMilestone(f.Body)
	case wire.TypeEconomyEquip:
		_, err = wire.UnmarshalEconomyEquip(f.Body)
	case wire.TypeFriendsSync:
		_, err = wire.UnmarshalFriendsSync(f.Body)
	case wire.TypeFriendSearch:
		_, err = wire.UnmarshalFriendSearch(f.Body)
	case wire.TypeFriendAction:
		_, err = wire.UnmarshalFriendAction(f.Body)
	case wire.TypePresenceSet:
		_, err = wire.UnmarshalPresenceSet(f.Body)
	case wire.TypeFriendInvite:
		_, err = wire.UnmarshalFriendInvite(f.Body)
	case wire.TypeRoomLookup:
		_, err = wire.UnmarshalRoomLookup(f.Body)
	case wire.TypeConnTypeSet:
		_, err = wire.UnmarshalConnTypeSet(f.Body)
	case wire.TypeRoomProbeReq:
		_, err = wire.UnmarshalRoomProbeReq(f.Body)
	case wire.TypeRoomJoinPing:
		_, err = wire.UnmarshalRoomJoinPing(f.Body)
	case wire.TypeRoomRejoin:
		_, err = wire.UnmarshalRoomRejoin(f.Body)
	default:
		err = errNotRequest
	}
	return err
}

// dispatch handles one request; false closes the connection (a malformed or
// unknown frame, or a store that could not decide: ledger R27, R30, R31).
func (s *Server) dispatch(c *conn, f wire.Frame) bool {
	if s.hookDispatch != nil {
		s.hookDispatch(f.Type)
	}
	// Parsed before the rate check (R56): a malformed frame, or a type a client
	// never sends, closes the connection whether or not it is over the rate.
	if !s.okBody(parseRequest(f)) {
		return false
	}
	if f.Type == wire.TypePong { // the answer to the server's PING
		return true
	}
	if !c.bucket.Take() {
		s.log.Count("tcp_rate_limited", 1)
		if f.Type == wire.TypeRttReport { // no reply to give
			return true
		}
		return s.ack(c, f.Seq, StatusRate)
	}
	n := c.sess.Player.Number
	switch f.Type {
	case wire.TypeRoomCreate:
		m, err := wire.UnmarshalRoomCreate(f.Body)
		if !s.okBody(err) {
			return false
		}
		var given *[16]byte
		if m.HasToken == 1 {
			t := m.Token
			given = &t
		}
		tok, st, why := s.rooms.CreateWhy(c.member(), c.addr, m.Sid, m.PublicSlots, m.PrivateSlots, given, m.Record, m.Qos)
		if st != rooms.StatusDone {
			tok = [16]byte{}
			s.log.Count("room_create_refused_"+why, 1) // R205 (2), review S4: a count, no address
		} else {
			s.backInRoom(n) // the host's own recovery makes its lost room again under the same sid
			s.pushPresenceIfVisible(n)
		}
		return s.replyHeld(c, wire.TypeRoomCreated, wire.RoomCreated{Req: f.Seq, Status: st, Token: tok})

	case wire.TypeRoomSearch:
		m, err := wire.UnmarshalRoomSearch(f.Body)
		if !s.okBody(err) {
			return false
		}
		return s.replyHeld(c, wire.TypeRoomList, s.roomList(f.Seq, s.rooms.Search(n, c.sess.BuildId, int(m.Max))))

	case wire.TypeRoomJoin:
		m, err := wire.UnmarshalRoomJoin(f.Body)
		if !s.okBody(err) {
			return false
		}
		// Join's Notify has queued MEMBERS for every member and waited for
		// their writes before Join returns (onSnapshot), so ROOM_JOINED,
		// queued after it, follows them (WIRE.md W1).
		tok, st, v := s.rooms.JoinBypass(c.member(), m.Sid)
		return s.finishJoin(c, f.Seq, m.Sid, tok, st, v)

	case wire.TypeConnTypeSet:
		m, err := wire.UnmarshalConnTypeSet(f.Body)
		if !s.okBody(err) {
			return false
		}
		s.mu.Lock()
		p := s.players[n]
		cur := p != nil && p.cur == c
		if cur {
			c.connType = m.ConnType
		}
		s.mu.Unlock()
		if !cur {
			return false
		}
		s.rooms.SetConnType(n, m.ConnType)
		return s.ack(c, f.Seq, StatusOk)

	case wire.TypeRoomProbeReq:
		m, err := wire.UnmarshalRoomProbeReq(f.Body)
		if !s.okBody(err) {
			return false
		}
		// A player inside another room may ask: the Friends menu measures first
		// and leaves its lobby only when the ping is good. The join itself still
		// needs him to have left (rooms.StatusInRoom).
		if sid, _, _, in := s.rooms.MemberRoom(n); in && sid == m.Sid {
			return s.reply(c, wire.TypeRoomProbeGrant, wire.RoomProbeGrant{Req: f.Seq, Status: rooms.StatusInRoom})
		}
		lr := s.rooms.Lookup(n, c.sess.BuildId, m.Sid, false)
		if lr.Status != rooms.StatusDone {
			return s.reply(c, wire.TypeRoomProbeGrant, wire.RoomProbeGrant{Req: f.Seq, Status: lr.Status})
		}
		maxPingMs, hostNum, bypass, st := s.rooms.ProbeTarget(m.Sid, n)
		if st != rooms.StatusDone {
			return s.reply(c, wire.TypeRoomProbeGrant, wire.RoomProbeGrant{Req: f.Seq, Status: st})
		}
		if bypass {
			// No probe is needed, so the host's address stays private: the game
			// joins at max_ping_ms 0 and reads no other field.
			return s.reply(c, wire.TypeRoomProbeGrant, wire.RoomProbeGrant{
				Req:        f.Seq,
				Status:     rooms.StatusDone,
				HostNumber: hostNum,
			})
		}
		ps := s.preProbeStore()
		if ps == nil {
			return s.reply(c, wire.TypeRoomProbeGrant, wire.RoomProbeGrant{Req: f.Seq, Status: rooms.StatusRefused})
		}
		tok, ok := ps.IssuePreProbePermit(m.Sid, n, hostNum, maxPingMs)
		if !ok {
			return s.reply(c, wire.TypeRoomProbeGrant, wire.RoomProbeGrant{Req: f.Seq, Status: rooms.StatusRefused})
		}
		var hostIp [4]byte
		var hostPort uint16
		if p := s.ep.Load(); p != nil {
			if ap, ok := (*p)(hostNum); ok && ap.Addr().Unmap().Is4() {
				hostIp, hostPort = ap.Addr().Unmap().As4(), ap.Port()
			}
		}
		return s.reply(c, wire.TypeRoomProbeGrant, wire.RoomProbeGrant{
			Req:        f.Seq,
			Status:     rooms.StatusDone,
			MaxPingMs:  maxPingMs,
			HostNumber: hostNum,
			HostIp:     hostIp,
			HostPort:   hostPort,
			ProbeToken: tok,
		})

	case wire.TypeRoomJoinPing:
		m, err := wire.UnmarshalRoomJoinPing(f.Body)
		if !s.okBody(err) {
			return false
		}
		maxPingMs, hostNum, bypass, st := s.rooms.ProbeTarget(m.Sid, n)
		if st != rooms.StatusDone {
			return s.finishJoin(c, f.Seq, m.Sid, [16]byte{}, st, 0)
		}
		if s.hookAfterProbeTarget != nil {
			s.hookAfterProbeTarget(m.Sid, n)
		}
		if bypass {
			tok, jst, v := s.rooms.JoinBypass(c.member(), m.Sid)
			return s.finishJoin(c, f.Seq, m.Sid, tok, jst, v)
		}
		ps := s.preProbeStore()
		if ps == nil {
			return s.finishJoin(c, f.Seq, m.Sid, [16]byte{}, rooms.StatusProbeRequired, 0)
		}
		relayRtts, ok := ps.ConsumePreProbePermit(m.ProbeToken, m.Sid, n, hostNum)
		if !ok {
			return s.finishJoin(c, f.Seq, m.Sid, [16]byte{}, rooms.StatusProbeRequired, 0)
		}
		admitted := false
		switch m.Path {
		case 1: // relay: enforce max(client end-to-end RTT, server-observed server<->host median)
			effective := uint32(m.MeasuredRttMs)
			if len(relayRtts) >= 2 {
				if med := lowerMiddleMedian(relayRtts); med > effective {
					effective = med
				}
			}
			if m.MeasuredRttMs != 0xFFFF && effective != 0xFFFF && effective <= uint32(maxPingMs) {
				admitted = true
			}
		case 2: // direct: accept 0 ms loopback/LAN RTT; 0xFFFF is the explicit failure sentinel
			if m.MeasuredRttMs != 0xFFFF && m.MeasuredRttMs <= maxPingMs {
				admitted = true
			}
		}
		if !admitted {
			return s.finishJoin(c, f.Seq, m.Sid, [16]byte{}, rooms.StatusPingTooHigh, 0)
		}
		tok, jst, v := s.rooms.Join(c.member(), m.Sid)
		return s.finishJoin(c, f.Seq, m.Sid, tok, jst, v)

	case wire.TypeRoomRejoin:
		m, err := wire.UnmarshalRoomRejoin(f.Body)
		if !s.okBody(err) {
			return false
		}
		tok, st, v := s.rooms.JoinWithToken(c.member(), m.Sid, m.Token)
		return s.finishJoin(c, f.Seq, m.Sid, tok, st, v)

	case wire.TypeRoomLeave:
		m, err := wire.UnmarshalRoomLeave(f.Body)
		if !s.okBody(err) {
			return false
		}
		_, _, prevMembers, _ := s.rooms.MemberRoom(n)
		st, left, removed := s.rooms.LeaveMember(n, m.Sid)
		if left {
			s.matches.OnMemberLeft(m.Sid, c.sess.Player.Xuid)
		}
		if removed != 0 {
			s.matches.OnRoomRemoved(m.Sid, []uint64{c.sess.Player.Xuid})
			s.onRemoved(m.Sid, removed)
		}
		if st == rooms.StatusDone && !s.rooms.InAnyRoom(n) {
			s.clearSentCatalogs(c)
		}
		if left {
			s.pushPresenceForRoomMembersExcept(prevMembers, n)
		}
		if !s.ack(c, f.Seq, st) {
			return false
		}
		if left {
			s.pushRoomMembersPresenceToViewer(prevMembers, n)
		}
		return true

	case wire.TypeRoomDelete:
		m, err := wire.UnmarshalRoomDelete(f.Body)
		if !s.okBody(err) {
			return false
		}
		_, _, prevMembers, _ := s.rooms.MemberRoom(n)
		st, gone, removed := s.rooms.Delete(n, m.Sid)
		if st == rooms.StatusDone {
			s.matches.OnMemberLeft(m.Sid, c.sess.Player.Xuid)
			s.clearSentCatalogs(c)
		}
		if removed != 0 { // recorded even when nobody else is told (a solo room; R55)
			memberXuids := make([]uint64, 0, 1+len(gone))
			memberXuids = append(memberXuids, c.sess.Player.Xuid)
			for _, g := range gone {
				memberXuids = append(memberXuids, store.XuidBase+uint64(g.Number))
			}
			s.matches.OnRoomRemoved(m.Sid, memberXuids)
			s.onRemoved(m.Sid, removed)
		}
		s.onGone(gone, false)
		if st == rooms.StatusDone {
			s.pushPresenceForRoomMembersExcept(prevMembers, n)
		}
		if !s.ack(c, f.Seq, st) {
			return false
		}
		if st == rooms.StatusDone {
			s.pushRoomMembersPresenceToViewer(prevMembers, n)
		}
		return true

	case wire.TypeRoomStart:
		m, err := wire.UnmarshalRoomStart(f.Body)
		if !s.okBody(err) {
			return false
		}
		st := s.rooms.Start(n, m.Sid)
		var members []uint32
		if st == rooms.StatusDone {
			_, _, members, _ = s.rooms.MemberRoom(n)
			s.pushPresenceForRoomMembersExcept(members, n)
		}
		if !s.ack(c, f.Seq, st) {
			return false
		}
		if len(members) > 0 {
			s.pushRoomMembersPresenceToViewer(members, n)
		}
		return true

	case wire.TypeRoomEnd:
		m, err := wire.UnmarshalRoomEnd(f.Body)
		if !s.okBody(err) {
			return false
		}
		st := s.rooms.End(n, m.Sid)
		var members []uint32
		if st == rooms.StatusDone {
			_, _, members, _ = s.rooms.MemberRoom(n)
			s.pushPresenceForRoomMembersExcept(members, n)
		}
		if !s.ack(c, f.Seq, st) {
			return false
		}
		if len(members) > 0 {
			s.pushRoomMembersPresenceToViewer(members, n)
		}
		return true

	case wire.TypeRoomHeartbeat:
		m, err := wire.UnmarshalRoomHeartbeat(f.Body)
		if !s.okBody(err) {
			return false
		}
		return s.ack(c, f.Seq, s.rooms.Heartbeat(n, m.Sid, m.Filled, m.Qos))

	case wire.TypeCatalogSet:
		m, err := wire.UnmarshalCatalogSet(f.Body)
		if err != nil {
			return s.ack(c, f.Seq, rooms.StatusRefused)
		}
		var cat []byte
		if len(m.Catalog) > 0 {
			cat = append([]byte(nil), m.Catalog...)
		}
		s.mu.Lock()
		p := s.players[n]
		if p == nil || p.cur != c {
			s.mu.Unlock()
			return false
		}
		prevNonEmpty := len(p.catalog) > 0
		p.catalog = cat
		p.catalogRev++
		rev := p.catalogRev
		s.mu.Unlock()
		if len(cat) > 0 || prevNonEmpty {
			s.pushLiveCatalog(n, cat, rev)
		}
		return s.ack(c, f.Seq, rooms.StatusDone)

	case wire.TypeRoomClaim:
		m, err := wire.UnmarshalRoomClaim(f.Body)
		if !s.okBody(err) {
			return false
		}
		tok, st, why := s.rooms.ClaimWhy(c.member(), c.addr, m.Sid, m.PublicSlots, m.PrivateSlots, m.Record, m.Qos)
		var members []uint32
		if st != rooms.StatusDone {
			tok = [16]byte{}
			s.log.Count("room_claim_refused_"+why, 1)
		} else {
			s.log.Count("room_claims", 1)
			_, _, members, _ = s.rooms.MemberRoom(n)
			s.pushPresenceForRoomMembersExcept(members, n)
		}
		if !s.replyHeld(c, wire.TypeRoomCreated, wire.RoomCreated{Req: f.Seq, Status: st, Token: tok}) {
			return false
		}
		if len(members) > 0 {
			s.pushRoomMembersPresenceToViewer(members, n)
		}
		return true

	case wire.TypeStatsWrite:
		m, err := wire.UnmarshalStatsWrite(f.Body)
		if !s.okBody(err) {
			return false
		}
		st, err := s.st.ApplyWrite(n, m)
		if err != nil { // nothing decided (R27, R30): no ACK; the game resends after its re-sign-in
			s.log.Count("stats_write_errors", 1)
			s.log.Error("stats write", err)
			return false
		}
		return s.ack(c, f.Seq, st)

	case wire.TypeStatsRead:
		m, err := wire.UnmarshalStatsRead(f.Body)
		if !s.okBody(err) {
			return false
		}
		views, err := s.st.ReadViews(m.Xuid, m.ViewIds)
		if err != nil { // R31: never an empty answer the game would take for data
			s.log.Count("stats_read_errors", 1)
			return false
		}
		return s.reply(c, wire.TypeStats, wire.Stats{Req: f.Seq, Views: views})

	case wire.TypeBoardRead:
		m, err := wire.UnmarshalBoardRead(f.Body)
		if !s.okBody(err) {
			return false
		}
		page, err := s.st.Board(m.ViewId, m.RatingProp, m.Mode, m.StartRank, m.Xuid, int(m.Rows))
		if err != nil {
			s.log.Count("stats_read_errors", 1)
			return false
		}
		return s.reply(c, wire.TypeBoard, wire.Board{Req: f.Seq, Page: page})

	case wire.TypeRttReport:
		m, err := wire.UnmarshalRttReport(f.Body)
		if !s.okBody(err) {
			return false
		}
		s.mu.Lock()
		s.rtt[n] = m.ServerRttMs
		s.mu.Unlock()
		return true

	case wire.TypePing:
		_, err := wire.UnmarshalPing(f.Body)
		if !s.okBody(err) {
			return false
		}
		return s.reply(c, wire.TypePong, wire.Pong{Req: f.Seq})

	case wire.TypePromoList:
		if s.promos == nil {
			return s.reply(c, wire.TypePromos, wire.Promos{ZackCashPct: wire.MinZackCashPct})
		}
		claimed, err := s.st.ClaimedPromos(n)
		if err != nil {
			s.log.Count("promo_read_errors", 1)
			s.log.Error("promo list", err)
			return false
		}
		resp := s.promos.ActiveForPlayerForBuild(s.now(), claimed, pre0447(c.sess.BuildId))
		if s.st.CashBonusExcluded(n) {
			resp.ZackCashPct = wire.MinZackCashPct
		}
		return s.reply(c, wire.TypePromos, resp)

	case wire.TypePromoClaim:
		m, err := wire.UnmarshalPromoClaim(f.Body)
		if !s.okBody(err) {
			return false
		}
		if s.promos == nil {
			return s.ack(c, f.Seq, StatusInvalid)
		}
		claimed, err := s.st.ClaimedPromos(n)
		if err != nil {
			s.log.Count("promo_read_errors", 1)
			s.log.Error("promo claim read", err)
			return false
		}
		ownedMask, err := s.st.OwnedLobbiesMask(n)
		if err != nil {
			s.log.Count("promo_read_errors", 1)
			s.log.Error("promo claim owned mask", err)
			return false
		}
		key, grantCash, grantLobby, ok := s.promos.ResolveClaimGrant(s.now(), m.Id, m.Stage, m.LobbyId, claimed, ownedMask)
		if !ok {
			return s.ack(c, f.Seq, StatusInvalid)
		}
		if err := s.flushPlaytime(c); err != nil {
			s.log.Count("promo_write_errors", 1)
			s.log.Error("promo claim playtime", err)
			return false
		}
		econState, _, err := s.st.ClaimPromoWithEconomy(n, key, grantCash, grantLobby)
		if errors.Is(err, store.ErrEconomyNotReady) {
			return s.ack(c, f.Seq, StatusInvalid)
		}
		if err != nil {
			s.log.Count("promo_write_errors", 1)
			s.log.Error("promo claim write", err)
			return false
		}
		if !s.ack(c, f.Seq, StatusOk) {
			return false
		}
		econState.Req = 0
		return s.reply(c, wire.TypeEconomyState, econState)

	case wire.TypePromoPresentClaim:
		m, err := wire.UnmarshalPromoPresentClaim(f.Body)
		if !s.okBody(err) {
			return false
		}
		if s.promos == nil {
			return s.ack(c, f.Seq, StatusInvalid)
		}
		claimed, err := s.st.ClaimedPromos(n)
		if err != nil {
			s.log.Count("promo_read_errors", 1)
			s.log.Error("promo present claim read", err)
			return false
		}
		key, ok := s.promos.ValidatePresentClaim(s.now(), m.Id, claimed)
		if !ok {
			return s.ack(c, f.Seq, StatusInvalid)
		}
		if err := s.flushPlaytime(c); err != nil {
			s.log.Count("promo_write_errors", 1)
			s.log.Error("promo present claim playtime", err)
			return false
		}
		econState, _, err := s.st.ClaimPromoPresent(n, key, m.OwnedZ)
		if errors.Is(err, store.ErrEconomyNotReady) || errors.Is(err, store.ErrInvalidEconomy) {
			s.log.Count("promo_present_refused", 1)
			return s.ack(c, f.Seq, StatusInvalid)
		}
		if err != nil {
			s.log.Count("promo_write_errors", 1)
			s.log.Error("promo present claim write", err)
			return false
		}
		if !s.ack(c, f.Seq, StatusOk) {
			return false
		}
		econState.Req = 0
		return s.reply(c, wire.TypeEconomyState, econState)

	case wire.TypeMatchStart:
		m, err := wire.UnmarshalMatchStart(f.Body)
		if !s.okBody(err) {
			return false
		}
		xuids, _ := s.rooms.MemberXuids(m.Sid)
		roomMembers := make(map[uint64]bool, len(xuids))
		for _, x := range xuids {
			roomMembers[x] = true
		}
		if _, err := s.matches.Start(m.Sid, m.MatchSeq, c.sess.Player.Xuid, m.Track, m.Mode, m.Rounds, m.TeamA, m.TeamB, roomMembers, s.st.MatchSnapshot); err != nil {
			s.log.Count("match_start_refused", 1)
			return s.ack(c, f.Seq, StatusInvalid)
		}
		return s.ack(c, f.Seq, StatusOk)

	case wire.TypeMatchStartEx:
		m, err := wire.UnmarshalMatchStartEx(f.Body)
		if !s.okBody(err) {
			return false
		}
		unrankedAlpha := (m.Flags & wire.MatchStartFlagUnrankedAlpha) != 0
		if unrankedAlpha && !s.rooms.IsAlpha152(m.Sid) {
			s.log.Count("match_start_refused", 1)
			return s.ack(c, f.Seq, StatusInvalid)
		}
		xuids, _ := s.rooms.MemberXuids(m.Sid)
		roomMembers := make(map[uint64]bool, len(xuids))
		for _, x := range xuids {
			roomMembers[x] = true
		}
		if _, err := s.matches.StartWithFlags(m.Sid, m.MatchSeq, c.sess.Player.Xuid, m.Track, m.Mode, m.Rounds, m.TeamA, m.TeamB, unrankedAlpha, roomMembers, s.st.MatchSnapshot); err != nil {
			s.log.Count("match_start_refused", 1)
			return s.ack(c, f.Seq, StatusInvalid)
		}
		return s.ack(c, f.Seq, StatusOk)

	case wire.TypeMatchResult:
		m, err := wire.UnmarshalMatchResult(f.Body)
		if !s.okBody(err) {
			return false
		}
		set, _, err := s.matches.Report(m.Sid, m.MatchSeq, c.sess.Player.Xuid, m.Outcome)
		if err != nil {
			s.log.Count("match_result_refused", 1)
			return s.ack(c, f.Seq, StatusInvalid)
		}
		if !s.ack(c, f.Seq, StatusOk) {
			return false
		}
		if set != nil {
			s.applyAndPushSettlement(*set)
		}
		return true

	case wire.TypeRoomBonusClaim:
		m, err := wire.UnmarshalRoomBonusClaim(f.Body)
		if !s.okBody(err) {
			return false
		}
		set, err := s.matches.ClaimRoomBonus(m.Sid, c.sess.Player.Xuid, m.Track, m.Mode, m.Rounds, s.st.MatchSnapshot)
		if err != nil {
			s.log.Count("room_bonus_refused", 1)
			return s.ack(c, f.Seq, StatusInvalid)
		}
		if !s.ack(c, f.Seq, StatusOk) {
			return false
		}
		s.applyAndPushSettlement(*set)
		return true

	case wire.TypeEconomyGet:
		if err := s.flushPlaytime(c); err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy get playtime", err)
			return false
		}
		st, err := s.st.GetEconomy(n)
		if err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy get", err)
			return false
		}
		st.Req = f.Seq
		return s.reply(c, wire.TypeEconomyState, st)

	case wire.TypeEconomyMigrate:
		m, err := wire.UnmarshalEconomyMigrate(f.Body)
		if !s.okBody(err) {
			return false
		}
		st, status, err := s.st.MigrateEconomy(n, m)
		if err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy migrate", err)
			return false
		}
		if status == stats.StatusDone {
			st.Req = f.Seq
			return s.reply(c, wire.TypeEconomyState, st)
		}
		return s.ack(c, f.Seq, status)

	case wire.TypeEconomyBuy:
		m, err := wire.UnmarshalEconomyBuy(f.Body)
		if !s.okBody(err) {
			return false
		}
		if err := s.flushPlaytime(c); err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy buy playtime", err)
			return false
		}
		st, status, err := s.st.ApplyBuy(n, m)
		if err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy buy", err)
			return false
		}
		if status == stats.StatusDone {
			st.Req = f.Seq
			return s.reply(c, wire.TypeEconomyState, st)
		}
		s.log.Count("economy_buy_refused", 1)
		return s.ack(c, f.Seq, status)

	case wire.TypeEconomyMilestone:
		m, err := wire.UnmarshalEconomyMilestone(f.Body)
		if !s.okBody(err) {
			return false
		}
		if err := s.flushPlaytime(c); err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy milestone playtime", err)
			return false
		}
		st, status, err := s.st.ApplyMilestone(n, m, s.milestoneThresholds)
		if err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy milestone", err)
			return false
		}
		if status == stats.StatusDone {
			st.Req = f.Seq
			return s.reply(c, wire.TypeEconomyState, st)
		}
		s.log.Count("economy_milestone_refused", 1)
		return s.ack(c, f.Seq, status)

	case wire.TypeEconomyEquip:
		m, err := wire.UnmarshalEconomyEquip(f.Body)
		if !s.okBody(err) {
			return false
		}
		status, err := s.st.UpdateEquip(n, m.EquipZ)
		if err != nil {
			s.log.Count("economy_errors", 1)
			s.log.Error("economy equip", err)
			return false
		}
		return s.ack(c, f.Seq, status)

	case wire.TypeFriendsSync:
		return s.handleFriendsSync(c, f)

	case wire.TypeFriendSearch:
		return s.handleFriendSearch(c, f)

	case wire.TypeFriendAction:
		return s.handleFriendAction(c, f)

	case wire.TypePresenceSet:
		return s.handlePresenceSet(c, f)

	case wire.TypeFriendInvite:
		return s.handleFriendInvite(c, f)

	case wire.TypeRoomLookup:
		return s.handleRoomLookup(c, f)
	}
	s.log.Count("tcp_bad_frames", 1) // a type a client never sends
	return false
}

func (s *Server) finishJoin(c *conn, req uint32, sid [8]byte, tok [16]byte, st uint8, v uint64) bool {
	n := c.sess.Player.Number
	if st == rooms.StatusDone {
		s.mu.Lock()
		if ss := s.sent[sid]; ss != nil && ss.removed && ss.ver > v { // ledger R26
			st, tok = rooms.StatusNoRoom, [16]byte{}
		}
		s.mu.Unlock()
	}
	var members []uint32
	if st != rooms.StatusDone {
		tok = [16]byte{}
		s.log.Count("room_join_refused_"+joinRefusal(st), 1) // review S4: by the status sent
	} else {
		s.backInRoom(n)
		_, _, members, _ = s.rooms.MemberRoom(n)
		s.pushPresenceForRoomMembersExcept(members, n)
	}
	if !s.reply(c, wire.TypeRoomJoined, wire.RoomJoined{Req: req, Status: st, Token: tok}) {
		return false
	}
	if len(members) > 0 {
		s.pushRoomMembersPresenceToViewer(members, n)
	}
	return true
}

func lowerMiddleMedian(samples []uint32) uint32 {
	cp := slices.Clone(samples)
	slices.Sort(cp)
	return cp[(len(cp)-1)/2]
}

// pre0447 reports a released client up to 0.4.46: it does not understand
// PromoFlagPresentPending (0x08) or multi-page holiday prompts, so
// AvatarPresent promos are withheld from it. Non-release dev builds count as
// newer and return false.
func pre0447(build string) bool {
	parts := strings.Split(build, ".")
	v := make([]uint64, len(parts))
	for i, p := range parts {
		n, err := strconv.ParseUint(p, 10, 32)
		if err != nil {
			return false
		}
		v[i] = n
	}
	return len(v) == 3 && slices.Compare(v, []uint64{0, 4, 46}) <= 0
}

func (s *Server) okBody(err error) bool {
	if err != nil {
		s.log.Count("tcp_bad_frames", 1)
		return false
	}
	return true
}

// roomEntrySize is a ROOM_LIST entry's size on the wire.
func roomEntrySize(l rooms.Listing) int {
	return 8 + 4 + 1 + 1 + 2 + 1 + 2 + len(l.Record) + 2 + len(l.Qos)
}

// roomList builds ROOM_LIST: host_rtt_ms is the host's latest RTT_REPORT (0
// when none; ledger R21). A room that does not fit what is left of the one
// frame is skipped (25 rooms with the largest record and qos do not fit), and
// the list goes on with the next.
func (s *Server) roomList(req uint32, ls []rooms.Listing) wire.RoomList {
	out := wire.RoomList{Req: req}
	size := 4 + 1
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, l := range ls {
		n := roomEntrySize(l)
		if size+n > wire.MaxFrameBody {
			continue
		}
		size += n
		out.Rooms = append(out.Rooms, wire.RoomEntry{Sid: l.Sid, HostNumber: l.HostNumber, Filled: l.Filled, Total: l.Total,
			HostRttMs: s.rtt[l.HostNumber], Verdict: l.Verdict, Record: l.Record, Qos: l.Qos})
	}
	return out
}

// ---- MEMBERS and ROOM_GONE ---------------------------------------------------------

type waiter struct{ done, dead chan struct{} }

// onSnapshot is the room table's Notify. A snapshot not newer than the last
// thing sent for its sid is dropped (R21, R26). The MEMBERS frames are queued
// under s.mu, then waited for (written, or their connection gone) with no
// lock held, so the change's caller (a ROOM_JOIN) answers after them.
//
// What depends on the wait, and what does not:
//   - On one connection the order is the queue's: MEMBERS is queued before the
//     caller queues its reply, waited for or not.
//   - Between connections the wait makes the other members know a new player
//     before he is told that he is in. That is a courtesy (written is not yet
//     received, and the game repeats its greeting), so a client that does not
//     read may hold it up for MembersWait at most, all members together.
//   - The expiry tick answers nobody and serves every room and every match, so
//     it does not wait at all.
func (s *Server) onSnapshot(snap rooms.Snapshot) {
	ws := s.acceptSnapshot(snap)
	s.recordRoomCounts()
	if snap.Expiry || len(ws) == 0 {
		return
	}
	over := make(chan struct{})
	stop := s.afterSafe(MembersWait, "members wait", func() { close(over) }, nil)
	defer stop()
	for _, w := range ws {
		select {
		case <-w.done:
		case <-w.dead:
		case <-over:
			s.log.Count("members_wait_capped", 1)
			return
		}
	}
}

// acceptSnapshot records snap and queues its MEMBERS under s.mu (released by
// defer, so a panic below never leaves it held).
func (s *Server) acceptSnapshot(snap rooms.Snapshot) []waiter {
	s.mu.Lock()
	defer s.mu.Unlock()
	ss := s.sent[snap.Sid]
	if ss != nil && snap.Version <= ss.ver {
		s.log.Count("members_stale_dropped", 1)
		return nil
	}
	if ss == nil {
		ss = &sidState{}
		s.sent[snap.Sid] = ss
	}
	ss.ver, ss.removed, ss.snap = snap.Version, false, &snap
	s.roomCounts = append(s.roomCounts, roomCount{snap.Sid, len(snap.Members)})
	return s.queueMembersLocked(&snap)
}

type roomCount struct {
	sid [8]byte
	n   int
}

// recordRoomCounts tells the match table the member counts acceptSnapshot
// queued, with s.mu free: a match start keeps that table while the store saves,
// and the relay's goroutine needs s.mu (EndpointChanged). countMu keeps the
// order the snapshots were accepted in, and the caller's own is recorded when
// this returns, by him or by whoever took it along.
func (s *Server) recordRoomCounts() {
	s.countMu.Lock()
	defer s.countMu.Unlock()
	s.mu.Lock()
	cs := s.roomCounts
	s.roomCounts = nil
	s.mu.Unlock()
	for _, c := range cs {
		s.matches.RecordRoomPeak(c.sid, c.n)
	}
}

// EndpointChanged is udpside's Deps.EndpointChanged: MEMBERS is sent again to
// every member of the room the number is in NOW (the table's RoomOf, asked
// with no lock of ours held), with the endpoints read now. It re-sends the
// last snapshot sent for that sid at its own Version (the one cause that may
// repeat a Version: the member list is the same, only an endpoint moved), and
// only when that snapshot holds the number (a join whose MEMBERS is still on
// its way reads the endpoint itself). It neither moves the sid's last Version
// nor waits for the writes (it runs on the UDP side's goroutine). Being queued
// under s.mu, it cannot overtake a newer snapshot's MEMBERS on any member's queue.
func (s *Server) EndpointChanged(number uint32) {
	sid, ok := s.rooms.RoomOf(number)
	if !ok {
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	ss := s.sent[sid]
	if ss == nil || ss.snap == nil {
		return
	}
	for _, m := range ss.snap.Members {
		if m.Number == number {
			s.queueMembersLocked(ss.snap)
			return
		}
	}
}

// pushLiveCatalog pushes MEMBER_CATALOG to every other currently connected
// member of sender's live room after a mid-room CATALOG_SET. It queries
// s.rooms outside s.mu to preserve lock order, then under s.mu iterates
// s.sent[sid].snap.Members (matching the live room's token) so a peer who
// concurrently left never receives a stale push or poisoned sentCatalogs.
func (s *Server) pushLiveCatalog(sender uint32, cat []byte, rev uint64) {
	sid, token, _, ok := s.rooms.MemberRoom(sender)
	if !ok {
		return
	}
	cb, err := marshal(wire.MemberCatalog{Sid: sid, Number: sender, Catalog: cat})
	if err != nil {
		s.log.Error("member catalog", err)
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	sp := s.players[sender]
	if sp == nil || sp.catalogRev != rev {
		return
	}
	ss := s.sent[sid]
	if ss == nil || ss.removed || ss.snap == nil || ss.snap.Token != token {
		return
	}
	senderPresent := false
	for _, rm := range ss.snap.Members {
		if rm.Number == sender {
			senderPresent = true
			break
		}
	}
	if !senderPresent {
		return
	}
	key := sentCatalogKey{sender: sender, token: token}
	for _, rm := range ss.snap.Members {
		if rm.Number == sender {
			continue
		}
		op := s.players[rm.Number]
		if op == nil || op.cur == nil {
			continue
		}
		if op.cur.sentCatalogs[key] == rev {
			continue
		}
		if op.cur.enqueue(outItem{typ: wire.TypeMemberCatalog, body: cb}) {
			op.cur.sentCatalogs[key] = rev
		}
	}
}

// queueMembersLocked builds MEMBERS from snap and queues it for every member
// with a connection, enqueuing any unsent non-empty MEMBER_CATALOG frames
// strictly before MEMBERS on each recipient's FIFO outQueue. s.mu is held;
// the endpoint lookup takes the UDP side's lock and s.tmu (Ticket), never s.mu.
func (s *Server) queueMembersLocked(snap *rooms.Snapshot) []waiter {
	if len(snap.Members) < 1 || len(snap.Members) > wire.MaxMembers {
		s.log.Count("members_bad_count", 1)
		return nil
	}
	m := wire.Members{Sid: snap.Sid, Token: snap.Token, Verdict: snap.Verdict}
	var ep func(uint32) (netip.AddrPort, bool)
	if p := s.ep.Load(); p != nil {
		ep = *p
	}
	present := make(map[uint32]struct{}, len(snap.Members))
	for _, rm := range snap.Members {
		present[rm.Number] = struct{}{}
		var flags uint8
		if rm.Host {
			flags |= wire.MemberFlagHost
		}
		flags |= (rm.ConnType << wire.MemberFlagConnShift) & wire.MemberFlagConnMask
		e := wire.Member{Number: rm.Number, Xuid: rm.Xuid, Name: rm.Name, Flags: flags}
		if ep != nil {
			if ap, ok := ep(rm.Number); ok && ap.Addr().Unmap().Is4() {
				e.Ip, e.Port = ap.Addr().Unmap().As4(), ap.Port()
			}
		}
		m.Members = append(m.Members, e)
	}
	b, err := marshal(m)
	if err != nil {
		s.log.Error("members", err)
		return nil
	}
	var catBodies map[uint32][]byte
	var ws []waiter
	for _, rm := range snap.Members {
		p := s.players[rm.Number]
		if p == nil || p.cur == nil {
			continue
		}
		cur := p.cur
		for k := range cur.sentCatalogs {
			if k.token != snap.Token {
				delete(cur.sentCatalogs, k)
				continue
			}
			if _, ok := present[k.sender]; !ok {
				delete(cur.sentCatalogs, k)
			}
		}
		ok := true
		for _, other := range snap.Members {
			if other.Number == rm.Number {
				continue
			}
			op := s.players[other.Number]
			if op == nil || len(op.catalog) == 0 {
				continue
			}
			key := sentCatalogKey{sender: other.Number, token: snap.Token}
			if cur.sentCatalogs[key] == op.catalogRev {
				continue
			}
			cb, cached := catBodies[other.Number]
			if !cached {
				cb, err = marshal(wire.MemberCatalog{Sid: snap.Sid, Number: other.Number, Catalog: op.catalog})
				if err != nil {
					s.log.Error("member catalog", err)
					continue
				}
				if catBodies == nil {
					catBodies = make(map[uint32][]byte, len(snap.Members))
				}
				catBodies[other.Number] = cb
			}
			if !cur.enqueue(outItem{typ: wire.TypeMemberCatalog, body: cb}) {
				ok = false
				break
			}
			cur.sentCatalogs[key] = op.catalogRev
		}
		if !ok {
			continue
		}
		done := make(chan struct{})
		if cur.enqueue(outItem{typ: wire.TypeMembers, body: b, done: done}) {
			ws = append(ws, waiter{done, cur.dead})
		}
	}
	return ws
}

// removedLocked records the removal of sid at Version v (the table's own
// counter, so a snapshot of the old room still in flight is older and is
// dropped, and a Join it overtook answers 3: R26). It returns false when
// something newer was already sent for the sid. Members of one removal share
// its Version, so the same Version is accepted again after a removal.
func (s *Server) removedLocked(sid [8]byte, v uint64, now time.Time) bool {
	ss := s.sent[sid]
	if ss != nil && (v < ss.ver || (v == ss.ver && !ss.removed)) {
		return false
	}
	if ss == nil {
		ss = &sidState{}
		s.sent[sid] = ss
	}
	ss.ver, ss.removed, ss.snap, ss.at = v, true, nil, now
	return true
}

// onRemoved records a room's removal that told nobody (a host's delete of a
// room nobody else is in; ledger R55), so its snapshot is never re-sent and
// its entry is pruned like any removal.
func (s *Server) onRemoved(sid [8]byte, v uint64) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.removedLocked(sid, v, s.now())
}

// onEvictedHosts handles silent hosts evicted from multi-player rooms that
// transitioned to hostAbsent on Expire(). It marks the host departed in
// matches, clears only the old token's sentCatalogs and sends ROOM_GONE
// (ReasonExpired) to that evicted host ONLY (without marking s.sent[sid]
// removed, because the room is still live for remaining members), skipping the
// push/clear if the player has already rejoined sid at a newer snapshot Version.
func (s *Server) onEvictedHosts(evicted []rooms.EvictedHost) {
	if len(evicted) == 0 {
		return
	}
	for _, eh := range evicted {
		s.matches.OnMemberLost(eh.Sid, eh.Xuid)
		func() {
			s.mu.Lock()
			defer s.mu.Unlock()
			if ss := s.sent[eh.Sid]; ss != nil && !ss.removed && ss.ver > eh.Version && ss.snap != nil {
				for _, rm := range ss.snap.Members {
					if rm.Number == eh.Number {
						return
					}
				}
			}
			p := s.players[eh.Number]
			if p == nil || p.cur == nil {
				return
			}
			for k := range p.cur.sentCatalogs {
				if k.token == eh.Token {
					delete(p.cur.sentCatalogs, k)
				}
			}
			b, err := marshal(wire.RoomGone{Sid: eh.Sid, Reason: rooms.ReasonExpired})
			if err != nil {
				s.log.Error("room gone", err)
				return
			}
			p.cur.enqueue(outItem{typ: wire.TypeRoomGone, body: b})
		}()
		s.pruneCatalogIfDisconnected(eh.Number)
	}
}

// onGone sends ROOM_GONE for each removal not older than the last thing sent
// for its sid; the removal's Version becomes the sid's last (R26). When
// notifyMatches is true, s.matches.OnRoomRemoved is called for every sid whose
// removedLocked returned true. For any affected player who is disconnected and
// no longer in a room, their cached catalog is pruned after releasing s.mu.
func (s *Server) onGone(gs []rooms.Gone, notifyMatches bool) {
	if len(gs) == 0 {
		return
	}
	var maybePrune []uint32
	removedBySid := make(map[[8]byte][]uint64)
	var removedSids [][8]byte
	func() {
		s.mu.Lock()
		defer s.mu.Unlock()
		now := s.now()
		for _, g := range gs {
			p := s.players[g.Number]
			if p != nil && p.cur == nil && len(p.catalog) > 0 {
				maybePrune = append(maybePrune, g.Number)
			}
			if !s.removedLocked(g.Sid, g.Version, now) {
				s.log.Count("gone_stale_dropped", 1)
				continue
			}
			if notifyMatches {
				if _, seen := removedBySid[g.Sid]; !seen {
					removedSids = append(removedSids, g.Sid)
				}
				removedBySid[g.Sid] = append(removedBySid[g.Sid], store.XuidBase+uint64(g.Number))
			}
			if p == nil || p.cur == nil {
				continue
			}
			clear(p.cur.sentCatalogs)
			b, err := marshal(wire.RoomGone{Sid: g.Sid, Reason: g.Reason})
			if err != nil {
				s.log.Error("room gone", err)
				continue
			}
			p.cur.enqueue(outItem{typ: wire.TypeRoomGone, body: b})
		}
	}()
	for _, sid := range removedSids {
		s.matches.OnRoomRemoved(sid, removedBySid[sid])
	}
	for _, num := range maybePrune {
		s.pruneCatalogIfDisconnected(num)
	}
}

func (s *Server) flushPlaytime(c *conn) error {
	if c == nil || c.sess == nil {
		return nil
	}
	now := s.now()
	c.playtimeMu.Lock()
	if c.lastPlaytimeFlush.IsZero() {
		c.lastPlaytimeFlush = now
		c.playtimeMu.Unlock()
		return nil
	}
	delta := int64(now.Sub(c.lastPlaytimeFlush) / time.Second)
	if delta <= 0 {
		c.playtimeMu.Unlock()
		return nil
	}
	c.lastPlaytimeFlush = c.lastPlaytimeFlush.Add(time.Duration(delta) * time.Second)
	c.playtimeMu.Unlock()
	return s.st.AddPlaytime(c.sess.Player.Number, uint64(delta))
}

// logUnrated counts a win a limit left unrated (match_too_fast,
// match_pair_limit) and names its players, one line a minute at most.
func (s *Server) logUnrated(set matches.Settlement) {
	s.log.Count("match_"+set.Unrated, 1)
	now := s.now()
	s.mu.Lock()
	quiet := !s.unratedLogged.IsZero() && now.Sub(s.unratedLogged) < unratedLogEvery
	if !quiet {
		s.unratedLogged = now
	}
	s.mu.Unlock()
	if quiet {
		return
	}
	nums := make([]uint32, 0, len(set.Changes))
	for _, ch := range set.Changes {
		nums = append(nums, uint32(ch.Xuid-store.XuidBase))
	}
	s.log.Error("match unrated", fmt.Errorf("%s: players %v", set.Unrated, nums))
}

func (s *Server) applyAndPushSettlement(set matches.Settlement) {
	switch set.Status {
	case wire.MatchStatusSettled:
		s.log.Count("matches_settled", 1)
	case wire.MatchStatusConflict:
		s.log.Count("match_disagreements", 1)
	case wire.MatchStatusTimeout:
		s.log.Count("match_timeouts", 1)
	case wire.MatchStatusForfeit:
		s.log.Count("match_forfeits", 1)
	}
	if set.Unrated != "" {
		s.logUnrated(set)
	}
	pct := wire.MinZackCashPct
	if s.promos != nil {
		pct = s.promos.EffectiveCashPct(s.now())
	}
	pushes, err := s.st.ApplyMatchSettlement(set, pct)
	if err != nil {
		s.log.Count("match_settle_errors", 1)
		s.log.Error("match settle", err)
		return
	}
	type queuedPush struct {
		c    *conn
		body []byte
	}
	var toSend []queuedPush
	s.mu.Lock()
	for _, push := range pushes {
		p := s.players[push.Number]
		if p == nil || p.cur == nil {
			continue
		}
		b, err := marshal(push.Msg)
		if err != nil {
			s.log.Error("match settled", err)
			continue
		}
		toSend = append(toSend, queuedPush{c: p.cur, body: b})
	}
	for _, item := range toSend {
		item.c.enqueue(outItem{typ: wire.TypeMatchSettled, body: item.body})
	}
	s.mu.Unlock()
}

// expireTick removes rooms without a heartbeat, sends their ROOM_GONE, settles
// elapsed match timers, forgets removals older than gonePrune, and re-arms.
// A solo room's expiry returns its host as a Gone, so it is recorded too. A
// panic in a tick is the guard's: its cleanup arms the next tick instead.
func (s *Server) expireTick() {
	res := s.rooms.Expire()
	s.onEvictedHosts(res.EvictedHosts)
	s.onGone(res.Gone, true)
	if len(res.EvictedHosts) > 0 || len(res.Gone) > 0 {
		seen := make(map[uint32]struct{}, len(res.EvictedHosts)+len(res.Gone))
		pushOnce := func(num uint32) {
			if _, ok := seen[num]; ok {
				return
			}
			seen[num] = struct{}{}
			s.pushPresenceIfVisible(num)
		}
		for _, eh := range res.EvictedHosts {
			pushOnce(eh.Number)
			if xuids, ok := s.rooms.MemberXuids(eh.Sid); ok {
				for _, x := range xuids {
					if x > store.XuidBase {
						pushOnce(uint32(x - store.XuidBase))
					}
				}
			}
		}
		for _, g := range res.Gone {
			pushOnce(g.Number)
		}
	}
	for _, set := range s.matches.Tick(s.now()) {
		s.applyAndPushSettlement(set)
	}
	s.prune()
	s.rearmExpire()
}

func (s *Server) prune() {
	s.mu.Lock()
	defer s.mu.Unlock()
	now := s.now()
	for sid, ss := range s.sent {
		if ss.removed && now.Sub(ss.at) >= gonePrune {
			delete(s.sent, sid)
		}
	}
}

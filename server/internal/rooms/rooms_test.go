package rooms

import (
	"bytes"
	"d4ro/internal/wire"
	"errors"
	"sync"
	"testing"
	"time"
)

// Expected statuses are WIRE.md W1's list, written here as literals (not the
// package's constants), so a wrong constant cannot move the expectation with it:
// 0 done, 2 refused, 3 no such room, 4 room full, 5 already in a room, 6 not the host.
// Gone reasons are WIRE.md's ROOM_GONE: 1 expired, 2 deleted by host.

type clock struct{ t time.Time }

func newClock() *clock                   { return &clock{t: time.Date(2026, 11, 24, 12, 0, 0, 0, time.UTC)} }
func (c *clock) now() time.Time          { return c.t }
func (c *clock) advance(d time.Duration) { c.t = c.t.Add(d) }
func ms(n int) time.Duration             { return time.Duration(n) * time.Millisecond }
func sidOf(n byte) (s [8]byte)           { s[0] = n; s[7] = 0xA0 | n; return }
func tokOf(n byte) (k [16]byte) {
	for i := range k {
		k[i] = n + byte(i)
	}
	return
}
func mem(n uint32, build string) Member {
	return Member{Number: n, Xuid: 0x0009000000000000 + uint64(n), Name: "p" + string(rune('0'+n%10)), Build: build}
}

// recorder keeps every Notify the table makes.
type recorder struct {
	mu   sync.Mutex
	snap []Snapshot
}

func (r *recorder) notify(s Snapshot) { r.mu.Lock(); r.snap = append(r.snap, s); r.mu.Unlock() }
func (r *recorder) count() int        { r.mu.Lock(); defer r.mu.Unlock(); return len(r.snap) }
func (r *recorder) last(t *testing.T) Snapshot {
	t.Helper()
	r.mu.Lock()
	defer r.mu.Unlock()
	if len(r.snap) == 0 {
		t.Fatalf("Notify never fired")
	}
	return r.snap[len(r.snap)-1]
}

// seqReader hands out the given blocks in order, then fails.
type seqReader struct{ blocks [][]byte }

func (s *seqReader) Read(p []byte) (int, error) {
	if len(s.blocks) == 0 {
		return 0, errors.New("seqReader: empty")
	}
	n := copy(p, s.blocks[0])
	s.blocks = s.blocks[1:]
	return n, nil
}

type fixture struct {
	t   *testing.T
	clk *clock
	rec *recorder
	tab *Table
}

func newFixture(t *testing.T, cfg Config) *fixture {
	f := &fixture{t: t, clk: newClock(), rec: &recorder{}}
	if cfg.Notify == nil {
		cfg.Notify = f.rec.notify
	}
	f.tab = New(cfg, f.clk.now)
	return f
}

// create makes a room from its own address key and requires status 0.
func (f *fixture) create(host Member, sid [8]byte, pub, priv uint8) [16]byte {
	f.t.Helper()
	tok, st := f.tab.Create(host, "addr-"+string(rune('a'+host.Number)), sid, pub, priv, nil, []byte("rec"), []byte("qos"))
	if st != 0 {
		f.t.Fatalf("Create by %d: status %d, want 0", host.Number, st)
	}
	return tok
}

func (f *fixture) join(m Member, sid [8]byte, want uint8) [16]byte {
	f.t.Helper()
	tok, st, _ := f.tab.Join(m, sid)
	if st != want {
		f.t.Fatalf("Join by %d: status %d, want %d", m.Number, st, want)
	}
	return tok
}

func (f *fixture) listed(asker uint32, build string) []Listing {
	return f.tab.Search(asker, build, 25)
}

func TestSearchListsOnlyForAnotherPlayerOfTheSameBuild(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	// pub 7 + priv 0 = 7: neither the cap (2) nor the member count, so Total cannot
	// be either of those by accident.
	tok, st := f.tab.Create(mem(1, "b1"), "a1", s, 7, 0, nil, []byte("record-1"), []byte("qos-1"))
	if st != 0 {
		t.Fatalf("Create: status %d, want 0", st)
	}
	got := f.listed(2, "b1")
	if len(got) != 1 {
		t.Fatalf("Search by 2, same build: %d rooms, want 1", len(got))
	}
	l := got[0]
	if l.Sid != s || l.HostNumber != 1 || l.Filled != 1 || l.Total != 7 || l.Verdict != 2 {
		t.Fatalf("listing = %+v, want sid %x host 1 filled 1 total 7 verdict 2", l, s)
	}
	if !bytes.Equal(l.Record, []byte("record-1")) || !bytes.Equal(l.Qos, []byte("qos-1")) {
		t.Fatalf("listing record %q qos %q", l.Record, l.Qos)
	}
	// The listing is a copy: changing it does not change the room.
	l.Record[0] = 'X'
	if again := f.listed(2, "b1"); again[0].Record[0] != 'r' {
		t.Fatalf("Search returned the room's own record slice")
	}
	if n := len(f.listed(1, "b1")); n != 0 {
		t.Fatalf("Search by the host: %d rooms, want 0", n)
	}
	if n := len(f.listed(2, "b2")); n != 0 {
		t.Fatalf("Search by another build: %d rooms, want 0", n)
	}
	if tok == ([16]byte{}) {
		t.Fatalf("Create returned the zero token")
	}
}

func TestSearchMaxAndOrder(t *testing.T) {
	f := newFixture(t, Config{})
	f.create(mem(1, "b"), sidOf(1), 2, 0)
	f.create(mem(2, "b"), sidOf(2), 2, 0)
	f.create(mem(3, "b"), sidOf(3), 2, 0)
	got := f.tab.Search(9, "b", 2)
	if len(got) != 2 || got[0].Sid != sidOf(1) || got[1].Sid != sidOf(2) {
		t.Fatalf("Search max 2: %+v, want the first two rooms created, in that order", got)
	}
	if n := len(f.tab.Search(9, "b", 0)); n != 0 {
		t.Fatalf("Search max 0: %d rooms, want 0", n)
	}
}

// wantOrder requires a Search by asker (build "b", at most max rooms) to list exactly these rooms in this order.
func (f *fixture) wantOrder(what string, asker uint32, max int, want ...byte) {
	f.t.Helper()
	var got []byte
	for _, l := range f.tab.Search(asker, "b", max) {
		got = append(got, l.Sid[0])
	}
	if !bytes.Equal(got, want) {
		f.t.Fatalf("%s: Search lists rooms %v, want %v", what, got, want)
	}
}

// A room with a public slot stays in the list when the slot is taken, also when the whole room is full; one without a
// public slot is never listed, whatever room it has left.
func TestSearchListsFullRoomsButNoneWithoutAPublicSlot(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	rec := mustEncodeRecord(t, map[string]string{"open_public": "2", "open_private": "0"})
	if _, st := f.tab.Create(mem(1, "b"), "a1", sidOf(1), 2, 0, nil, rec, nil); st != StatusDone {
		t.Fatalf("Create: status %d", st)
	}
	f.join(mem(2, "b"), sidOf(1), StatusDone)  // 2/2 public: full
	f.create(mem(10, "b"), sidOf(2), 0, 4)     // private slots only, three of them free
	f.create(mem(20, "b"), sidOf(3), 0, 1)     // private slots only, full
	f.create(mem(30, "b"), sidOf(4), 1, 3)     // its one public slot is the host's own
	f.create(mem(40, "other"), sidOf(5), 2, 0) // another version
	f.create(mem(50, "b"), sidOf(6), 1, 0)     // full from the start
	f.wantOrder("a player outside", 9, 25, 1, 4, 6)
	f.wantOrder("a member of room 1", 2, 25, 4, 6)
	f.wantOrder("the host of room 4", 30, 25, 1, 6)

	l := f.listed(9, "b")[0]
	got, err := wire.DecodeRecord(l.Record)
	if err != nil || l.Filled != 2 || l.Total != 2 || got["open_public"] != "0" || got["filled_public"] != "2" {
		t.Fatalf("full room's entry: filled %d total %d record %v (%v), want 2 of 2 and no open public slot", l.Filled, l.Total, got, err)
	}
	f.join(mem(9, "b"), sidOf(1), StatusFull)

	// Its host gone, a full room is as hidden as any other.
	if st, _, _ := f.tab.Delete(1, sidOf(1)); st != StatusDone {
		t.Fatalf("Delete by the host: status %d", st)
	}
	f.wantOrder("the host of room 1 gone", 9, 25, 4, 6)
}

// Rooms the asker can enter now come first, oldest first; the others follow, oldest first. The cut to max comes after,
// so an old full room never takes the place of a free one.
func TestSearchListsRoomsWithAFreeSlotFirst(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	f.create(mem(10, "b"), sidOf(1), 1, 3) // oldest; public slot taken, private ones free
	f.create(mem(20, "b"), sidOf(2), 3, 0)
	f.create(mem(30, "b"), sidOf(3), 2, 0)
	if _, st := f.tab.Invite(30, "p30", 9, sidOf(3)); st != StatusDone { // before it fills
		t.Fatalf("Invite to room 3: status %d", st)
	}
	f.join(mem(31, "b"), sidOf(3), StatusDone) // full
	f.create(mem(40, "b"), sidOf(4), 2, 0)

	f.wantOrder("max 25", 8, 25, 2, 4, 1, 3)
	f.wantOrder("max 3", 8, 3, 2, 4, 1)
	f.wantOrder("max 2", 8, 2, 2, 4)
	f.wantOrder("max 1", 8, 1, 2)
	// An invite to a room with no slot left opens nothing.
	f.wantOrder("invited to the full room 3", 9, 25, 2, 4, 1, 3)
	// An invite to room 1, which has private slots free, does, for the invited player and while it lasts.
	if _, st := f.tab.Invite(10, "p10", 9, sidOf(1)); st != StatusDone {
		t.Fatalf("Invite to room 1: status %d", st)
	}
	f.wantOrder("invited to room 1", 9, 25, 1, 2, 4, 3)
	f.wantOrder("not invited", 8, 25, 2, 4, 1, 3)
	f.clk.advance(InviteTTL)
	f.wantOrder("the invite has run out", 9, 25, 2, 4, 1, 3)

	// A player leaves the full room: it is enterable again and takes its place by age.
	f.tab.DropPlayer(31)
	f.wantOrder("room 3 has a slot again", 8, 25, 2, 3, 4, 1)
}

// A released client up to 0.4.45 offers a full lobby in Quick Match before a free one, so it keeps the list it was made
// for: free public slots only, an invite changes nothing. Its build id is the release's three numbers; any other id,
// a developer's or an unreadable one, is a newer client.
func TestSearchListsNoFullRoomsForClientsUpTo0445(t *testing.T) {
	full, free := byte(1), byte(3)
	for _, c := range []struct {
		build string
		want  []byte
	}{
		{"0.3.9", []byte{free}},
		{"0.4.9", []byte{free}}, // 9 is below 45: numbers, not text
		{"0.4.45", []byte{free}},
		{"0.4.46", []byte{2, free, full}},
		{"0.5.0", []byte{2, free, full}},
		{"0.10.0", []byte{2, free, full}},
		{"1.0.0", []byte{2, free, full}},
		{"m1-dev5", []byte{2, free, full}},
		{"", []byte{2, free, full}},
		{"0.4", []byte{2, free, full}},
		{"0.4.x", []byte{2, free, full}},
		{"0.4.45.1", []byte{2, free, full}},
		{"0.4.45-test", []byte{2, free, full}},
	} {
		f := newFixture(t, Config{Cap: 6})
		f.create(mem(10, c.build), sidOf(full), 1, 0)
		f.create(mem(20, c.build), sidOf(2), 1, 3) // its private slots are free, and player 9 is invited
		f.create(mem(30, c.build), sidOf(free), 2, 0)
		if _, st := f.tab.Invite(20, "p20", 9, sidOf(2)); st != StatusDone {
			t.Fatalf("Invite: status %d", st)
		}
		var got []byte
		for _, l := range f.tab.Search(9, c.build, 25) {
			got = append(got, l.Sid[0])
		}
		if !bytes.Equal(got, c.want) {
			t.Errorf("build %q: Search lists rooms %v, want %v", c.build, got, c.want)
		}
	}
}

// The slots of the room as it is now decide: a new host's claim can take the last public slot away or bring one back.
func TestSearchFollowsTheSlotsOfTheNewHost(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 4, 0)
	f.join(mem(2, "b"), s, StatusDone)
	f.join(mem(3, "b"), s, StatusDone)
	f.wantOrder("4 public slots", 9, 25, 1)
	f.tab.Delete(1, s)
	f.wantOrder("no host", 9, 25)
	if _, st := f.tab.Claim(mem(2, "b"), "a2", s, 0, 4, nil, nil); st != StatusDone {
		t.Fatalf("Claim with no public slot: status %d", st)
	}
	f.wantOrder("claimed with no public slot", 9, 25)
	f.tab.Delete(2, s)
	if _, st := f.tab.Claim(mem(3, "b"), "a3", s, 1, 3, nil, nil); st != StatusDone {
		t.Fatalf("Claim with one public slot: status %d", st)
	}
	f.wantOrder("claimed with one public slot", 9, 25, 1)
}

func TestJoinNotifiesBothMembersWithTheHostFlagged(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	tok := f.create(mem(1, "b"), s, 2, 0)
	before := f.rec.count()
	got := f.join(mem(2, "b"), s, 0)
	if got != tok {
		t.Fatalf("Join token %x, want the room's %x", got, tok)
	}
	if f.rec.count() != before+1 {
		t.Fatalf("Join fired Notify %d times, want 1", f.rec.count()-before)
	}
	sn := f.rec.last(t)
	if sn.Sid != s || sn.Token != tok || sn.Verdict != 2 || len(sn.Members) != 2 {
		t.Fatalf("snapshot = %+v, want sid, token, verdict 2, 2 members", sn)
	}
	if sn.Members[0].Number != 1 || !sn.Members[0].Host || sn.Members[1].Number != 2 || sn.Members[1].Host {
		t.Fatalf("members = %+v, want 1 (host) then 2 (not host)", sn.Members)
	}
	if sn.Members[1].Xuid != 0x0009000000000002 || sn.Members[1].Name != "p2" {
		t.Fatalf("member 2 = %+v, want its xuid and name carried", sn.Members[1])
	}
}

func TestCapIsTheSetting(t *testing.T) {
	// Cap 2 (the default): the third player is refused with 4 and the room is listed as full.
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 16, 0)
	if n := len(f.listed(3, "b")); n != 1 {
		t.Fatalf("precondition: room with 1 of 2 not listed for 3 (%d)", n)
	}
	f.join(mem(2, "b"), s, 0)
	f.join(mem(3, "b"), s, 4)
	if ls := f.listed(3, "b"); len(ls) != 1 || ls[0].Filled != 2 {
		t.Fatalf("Cap 2, 2 members: listed %+v for 3, want the room with 2 in it", ls)
	}
	if sn := f.rec.last(t); len(sn.Members) != 2 {
		t.Fatalf("refused join changed the members: %d", len(sn.Members))
	}

	// Cap 3: the same sequence lets the third in; the fourth is refused.
	g := newFixture(t, Config{Cap: 3})
	g.create(mem(1, "b"), s, 16, 0)
	g.join(mem(2, "b"), s, 0)
	if n := len(g.listed(4, "b")); n != 1 {
		t.Fatalf("Cap 3, 2 members: listed %d rooms for 4, want 1", n)
	}
	g.join(mem(3, "b"), s, 0)
	if ls := g.listed(4, "b"); len(ls) != 1 || ls[0].Filled != 3 {
		t.Fatalf("Cap 3, 3 members: listed %+v for 4, want the room with 3 in it", ls)
	}
	g.join(mem(4, "b"), s, 4)
}

func TestAlreadyInARoom(t *testing.T) {
	f := newFixture(t, Config{})
	s1, s2 := sidOf(1), sidOf(2)
	f.create(mem(1, "b"), s1, 2, 0)
	f.create(mem(3, "b"), s2, 2, 0)
	f.join(mem(2, "b"), s1, 0)
	if _, st := f.tab.Create(mem(1, "b"), "z1", sidOf(9), 1, 1, nil, nil, nil); st != 5 {
		t.Fatalf("host creating a second room: status %d, want 5", st)
	}
	if _, st := f.tab.Create(mem(2, "b"), "z2", sidOf(9), 1, 1, nil, nil, nil); st != 5 {
		t.Fatalf("joiner creating a room: status %d, want 5", st)
	}
	f.join(mem(2, "b"), s2, 5) // joiner joining another room
	f.join(mem(1, "b"), s2, 5) // host joining another room
	f.join(mem(1, "b"), s1, 5) // host joining its own room
}

func TestJoinRefusals(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 0)
	f.join(mem(2, "b"), sidOf(7), 3) // no such room
	f.join(mem(2, "other"), s, 2)    // another build: refused
	f.join(mem(2, "b"), s, 0)        // the same player is still free to join
	if _, st := f.tab.Create(mem(5, "b"), "a5", s, 1, 1, nil, nil, nil); st != 2 {
		t.Fatalf("Create with a live room's sid: status %d, want 2", st)
	}
}

func TestDeleteByTheJoinerOnlyTakesTheJoinerOut(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 0)
	f.join(mem(2, "b"), s, 0)
	st, gone, _ := f.tab.Delete(2, s)
	if st != 0 || len(gone) != 0 {
		t.Fatalf("Delete by the joiner: status %d gone %+v, want 0 and none", st, gone)
	}
	sn := f.rec.last(t)
	if len(sn.Members) != 1 || sn.Members[0].Number != 1 || !sn.Members[0].Host {
		t.Fatalf("after the joiner's delete members = %+v, want the host alone", sn.Members)
	}
	got := f.listed(3, "b")
	if len(got) != 1 || got[0].Filled != 1 {
		t.Fatalf("after the joiner's delete Search = %+v, want the room with 1 member", got)
	}
	if st := f.tab.Heartbeat(1, s, 1, nil); st != 0 {
		t.Fatalf("host heartbeat after the joiner's delete: %d, want 0", st)
	}
	f.join(mem(2, "b"), s, 0) // the joiner is out, so it may join again
}

func TestDeleteByTheHostMultiPlayerTransitionsToHostAbsent(t *testing.T) {
	f := newFixture(t, Config{Cap: 4, MaxPerAddr: 1})
	s := sidOf(1)
	tok := f.create(mem(1, "b"), s, 3, 1)
	f.join(mem(2, "b"), s, 0)
	f.join(mem(3, "b"), s, 0)
	before := f.rec.count()
	st, gone, removed := f.tab.Delete(1, s)
	if st != StatusDone || len(gone) != 0 || removed != 0 {
		t.Fatalf("Delete by host of multi-player room: status %d gone %+v removed %d, want 0, none, 0", st, gone, removed)
	}
	if f.rec.count() != before+1 {
		t.Fatalf("host departure in multi-player room did not fire Notify: count %d want %d", f.rec.count(), before+1)
	}
	sn := f.rec.last(t)
	if len(sn.Members) != 2 || sn.Members[0].Number != 2 || sn.Members[1].Number != 3 || sn.Members[0].Host || sn.Members[1].Host {
		t.Fatalf("hostAbsent snapshot = %+v, want [2, 3] with Host=false", sn.Members)
	}
	if n := len(f.listed(4, "b")); n != 0 {
		t.Fatalf("Search while hostAbsent: %d rooms, want 0", n)
	}
	// Existing members stay in room and UDP relay works; outsiders cannot join.
	if !f.tab.SameRoom(tok, 2, 3) || f.tab.SameRoom(tok, 1, 2) {
		t.Fatalf("SameRoom while hostAbsent wrong")
	}
	f.join(mem(4, "b"), s, StatusNoRoom)
	f.join(mem(2, "b"), s, StatusInRoom)
	if st := f.tab.Heartbeat(1, s, 1, nil); st != StatusNotHost {
		t.Fatalf("old host heartbeat while hostAbsent: %d, want %d", st, StatusNotHost)
	}
	if st := f.tab.Start(2, s); st != StatusNotHost {
		t.Fatalf("member Start while hostAbsent: %d, want %d", st, StatusNotHost)
	}
	// Departing host's perAddr slot was released immediately, so old host can create a new room (MaxPerAddr=1).
	f.create(mem(1, "b"), sidOf(2), 1, 1)
	if st, _, _ := f.tab.Delete(1, sidOf(9)); st != StatusNoRoom {
		t.Fatalf("Delete of an unknown sid: %d, want 3", st)
	}
	if st, _, _ := f.tab.Delete(4, sidOf(2)); st != StatusNoRoom {
		t.Fatalf("Delete by a non-member: %d, want 3", st)
	}
}

// Delete's third result (ledger R55): a host's delete of a solo room returns no
// Gone but the removal's Version, above the room's last snapshot; a joiner's
// delete (a leave) and a refusal return 0. RoomOf names the live room only.
func TestDeleteReturnsTheRemovalVersion(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 1, 1)
	if sid, ok := f.tab.RoomOf(1); !ok || sid != s {
		t.Fatalf("RoomOf(host) = %x %v", sid, ok)
	}
	created := f.rec.last(t).Version
	st, gone, v := f.tab.Delete(1, s)
	if st != 0 || len(gone) != 0 || v <= created {
		t.Fatalf("solo delete: status %d gone %+v removed %d, want 0, none, above %d", st, gone, v, created)
	}
	if _, ok := f.tab.RoomOf(1); ok {
		t.Fatalf("RoomOf answers after the room was removed")
	}
	f.create(mem(1, "b"), sidOf(2), 2, 0)
	f.join(mem(2, "b"), sidOf(2), 0)
	if sid, ok := f.tab.RoomOf(2); !ok || sid != sidOf(2) {
		t.Fatalf("RoomOf(joiner) = %x %v", sid, ok)
	}
	if st, _, v := f.tab.Delete(2, sidOf(2)); st != 0 || v != 0 {
		t.Fatalf("joiner's delete: status %d removed %d, want 0 and 0", st, v)
	}
	if st, _, v := f.tab.Delete(1, sidOf(9)); st != 3 || v != 0 {
		t.Fatalf("unknown sid: status %d removed %d, want 3 and 0", st, v)
	}
	if _, _, v := f.tab.Delete(1, sidOf(2)); v <= created {
		t.Fatalf("host delete of the second room: removed %d", v)
	}
}

func TestExpiryWithoutHeartbeatAtExactly15s(t *testing.T) {
	f := newFixture(t, Config{Cap: 3})
	s := sidOf(1)
	tok := f.create(mem(1, "b"), s, 3, 0)
	f.join(mem(2, "b"), s, 0)
	f.join(mem(3, "b"), s, 0)
	f.clk.advance(ms(14999))
	if res := f.tab.Expire(); len(res.Gone) != 0 || len(res.EvictedHosts) != 0 {
		t.Fatalf("Expire at 14.999 s: %+v, want none", res)
	}
	before := f.rec.count()
	f.clk.advance(ms(1)) // now - last == 15.0 s
	res := f.tab.Expire()
	if len(res.Gone) != 0 || len(res.EvictedHosts) != 1 {
		t.Fatalf("Expire at 15.0 s: %+v, want 0 gone and 1 evicted host", res)
	}
	eh := res.EvictedHosts[0]
	if eh.Number != 1 || eh.Sid != s || eh.Token != tok || eh.Version == 0 {
		t.Fatalf("EvictedHost = %+v", eh)
	}
	if f.rec.count() != before+1 {
		t.Fatalf("Expire eviction did not fire Notify")
	}
	sn := f.rec.last(t)
	if sn.Version != eh.Version || len(sn.Members) != 2 || sn.Members[0].Number != 2 || sn.Members[0].Host || sn.Members[1].Host {
		t.Fatalf("post-eviction snapshot = %+v", sn)
	}
	if n := len(f.listed(4, "b")); n != 0 {
		t.Fatalf("hostAbsent room still listed")
	}
	// Evicted host heartbeat returns StatusNotHost (6), not StatusNoRoom (3), so it cannot recreate.
	if st := f.tab.Heartbeat(1, s, 1, nil); st != StatusNotHost {
		t.Fatalf("heartbeat from evicted host: %d, want %d", st, StatusNotHost)
	}
	if !f.tab.SameRoom(tok, 2, 3) {
		t.Fatalf("remaining members lost SameRoom after host expiry")
	}
	// Survives past another 15s Expiry (mid-fight grace), expires at DefaultMigrationExpiry (5m).
	f.clk.advance(60 * time.Second)
	if res := f.tab.Expire(); len(res.Gone) != 0 || len(res.EvictedHosts) != 0 {
		t.Fatalf("Expire during MigrationExpiry window: %+v, want none", res)
	}
	f.clk.advance(DefaultMigrationExpiry - 60*time.Second)
	res2 := f.tab.Expire()
	want := []Gone{{Number: 2, Sid: s, Reason: ReasonDeleted}, {Number: 3, Sid: s, Reason: ReasonDeleted}}
	if len(res2.Gone) != 2 || noVer(res2.Gone[0]) != want[0] || noVer(res2.Gone[1]) != want[1] {
		t.Fatalf("Expire at MigrationExpiry: %+v, want %+v", res2.Gone, want)
	}
	if res3 := f.tab.Expire(); len(res3.Gone) != 0 || len(res3.EvictedHosts) != 0 {
		t.Fatalf("second Expire reported again: %+v", res3)
	}
}

func TestHeartbeatAt14_9sKeepsTheRoom(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 1, 1)
	f.clk.advance(ms(14900))
	if st := f.tab.Heartbeat(1, s, 1, nil); st != 0 {
		t.Fatalf("heartbeat at 14.9 s: %d, want 0", st)
	}
	f.clk.advance(ms(100)) // 15.0 s after create, 0.1 s after the heartbeat
	if res := f.tab.Expire(); len(res.Gone) != 0 {
		t.Fatalf("Expire 15.0 s after create but 0.1 s after a heartbeat: %+v", res)
	}
	f.clk.advance(ms(14800)) // 14.9 s after the heartbeat
	if res := f.tab.Expire(); len(res.Gone) != 0 {
		t.Fatalf("Expire 14.9 s after the heartbeat: %+v", res)
	}
	f.clk.advance(ms(100)) // 15.0 s after the heartbeat
	if res := f.tab.Expire(); len(res.Gone) != 1 || noVer(res.Gone[0]) != (Gone{Number: 1, Sid: s, Reason: 1}) {
		t.Fatalf("Expire 15.0 s after the heartbeat: %+v, want the host with reason 1", res)
	}
}

func TestExpirySetting(t *testing.T) {
	f := newFixture(t, Config{Expiry: 3 * time.Second})
	f.create(mem(1, "b"), sidOf(1), 1, 1)
	f.clk.advance(ms(3000))
	if res := f.tab.Expire(); len(res.Gone) != 1 {
		t.Fatalf("Expiry 3 s: %d gone at 3 s, want 1", len(res.Gone))
	}
}

func TestHeartbeatStatusesAndQos(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 0)
	f.join(mem(2, "b"), s, 0)
	if st := f.tab.Heartbeat(1, sidOf(9), 1, nil); st != 3 {
		t.Fatalf("heartbeat for an unknown sid: %d, want 3", st)
	}
	if st := f.tab.Heartbeat(2, s, 2, nil); st != 6 {
		t.Fatalf("heartbeat by the joiner: %d, want 6", st)
	}
	if st := f.tab.Heartbeat(1, s, 2, []byte{}); st != 0 {
		t.Fatalf("heartbeat by the host: %d, want 0", st)
	}
	g := newFixture(t, Config{})
	g.create(mem(1, "b"), s, 2, 0)
	g.tab.Heartbeat(1, s, 1, nil)
	if q := g.listed(2, "b")[0].Qos; !bytes.Equal(q, []byte("qos")) {
		t.Fatalf("empty qos changed the room's qos to %q", q)
	}
	g.tab.Heartbeat(1, s, 1, []byte("new-qos"))
	if q := g.listed(2, "b")[0].Qos; !bytes.Equal(q, []byte("new-qos")) {
		t.Fatalf("qos after a heartbeat carrying one: %q, want new-qos", q)
	}
}

func TestVerdict(t *testing.T) {
	fpA, fpB := [32]byte{1, 2, 3}, [32]byte{1, 2, 4}
	cases := []struct {
		name string
		h, j Member
		want uint8
	}{
		{"equal fingerprints", Member{HasFp: true, Fp: fpA}, Member{HasFp: true, Fp: fpA}, 1},
		{"different fingerprints", Member{HasFp: true, Fp: fpA}, Member{HasFp: true, Fp: fpB}, 2},
		// The joiner's Fp bytes equal the host's but HasFp is false: still 2.
		{"one missing", Member{HasFp: true, Fp: fpA}, Member{HasFp: false, Fp: fpA}, 2},
		{"host missing", Member{HasFp: false, Fp: fpA}, Member{HasFp: true, Fp: fpA}, 2},
	}
	for _, c := range cases {
		f := newFixture(t, Config{})
		h, j := mem(1, "b"), mem(2, "b")
		h.HasFp, h.Fp = c.h.HasFp, c.h.Fp
		j.HasFp, j.Fp = c.j.HasFp, c.j.Fp
		f.create(h, sidOf(1), 2, 0)
		f.join(j, sidOf(1), 0)
		if v := f.rec.last(t).Verdict; v != c.want {
			t.Errorf("%s: snapshot verdict %d, want %d", c.name, v, c.want)
		}
		if l := f.tab.Search(3, "b", 25); len(l) != 1 || l[0].Verdict != c.want {
			t.Errorf("%s: full room's entry %+v, want one with verdict %d", c.name, l, c.want)
		}
	}
}

func TestLimitPerAddress(t *testing.T) {
	f := newFixture(t, Config{MaxPerAddr: 2}) // the mechanism; the default is TestDefaultMaxPerAddrIsFour's
	for n := uint32(1); n <= 2; n++ {
		if _, st := f.tab.Create(mem(n, "b"), "same", sidOf(byte(n)), 1, 1, nil, nil, nil); st != 0 {
			t.Fatalf("Create %d from one address: status %d, want 0", n, st)
		}
	}
	if _, st := f.tab.Create(mem(3, "b"), "same", sidOf(3), 1, 1, nil, nil, nil); st != 2 {
		t.Fatalf("third Create from one address: status %d, want 2", st)
	}
	if _, st := f.tab.Create(mem(3, "b"), "other", sidOf(3), 1, 1, nil, nil, nil); st != 0 {
		t.Fatalf("Create from another address: status %d, want 0", st)
	}
	if st, _, _ := f.tab.Delete(1, sidOf(1)); st != 0 {
		t.Fatalf("Delete: %d", st)
	}
	if _, st := f.tab.Create(mem(4, "b"), "same", sidOf(4), 1, 1, nil, nil, nil); st != 0 {
		t.Fatalf("Create from the address after one of its rooms went: status %d, want 0", st)
	}
	// The setting, not a constant.
	g := newFixture(t, Config{MaxPerAddr: 3})
	for n := uint32(1); n <= 3; n++ {
		if _, st := g.tab.Create(mem(n, "b"), "same", sidOf(byte(n)), 1, 1, nil, nil, nil); st != 0 {
			t.Fatalf("MaxPerAddr 3: Create %d: status %d, want 0", n, st)
		}
	}
	if _, st := g.tab.Create(mem(4, "b"), "same", sidOf(4), 1, 1, nil, nil, nil); st != 2 {
		t.Fatalf("MaxPerAddr 3: fourth Create: status %d, want 2", st)
	}
}

// Design 5.3: max_rooms_per_addr defaults to 4. A zero Config (the default,
// as production gets it when the setting is unset): rooms 1-4 from one
// address are made, the 5th is refused with status 2 and cause "per_addr"
// (literals, not the constants), and the same table still takes a room from
// another address (the refusal is per address, not a total).
func TestDefaultMaxPerAddrIsFour(t *testing.T) {
	f := newFixture(t, Config{})
	for n := uint32(1); n <= 4; n++ {
		if _, st, why := f.tab.CreateWhy(mem(n, "b"), "same", sidOf(byte(n)), 1, 1, nil, nil, nil); st != 0 || why != "" {
			t.Fatalf("default: Create %d from one address: status %d cause %q, want 0 and no cause", n, st, why)
		}
	}
	if _, st, why := f.tab.CreateWhy(mem(5, "b"), "same", sidOf(5), 1, 1, nil, nil, nil); st != 2 || why != "per_addr" {
		t.Fatalf("default: fifth Create from one address: status %d cause %q, want 2 and \"per_addr\"", st, why)
	}
	if _, st, why := f.tab.CreateWhy(mem(5, "b"), "other", sidOf(5), 1, 1, nil, nil, nil); st != 0 || why != "" {
		t.Fatalf("default: Create from another address after the refusal: status %d cause %q, want 0", st, why)
	}
}

func TestLimitInTotal(t *testing.T) {
	f := newFixture(t, Config{})
	for n := uint32(1); n <= 64; n++ {
		addr := "a" + string(rune(0x100+n))
		if _, st := f.tab.Create(mem(n, "b"), addr, sidOf(byte(n)), 1, 1, nil, nil, nil); st != 0 {
			t.Fatalf("room %d: status %d, want 0", n, st)
		}
	}
	if _, st := f.tab.Create(mem(65, "b"), "a-65", sidOf(65), 1, 1, nil, nil, nil); st != 2 {
		t.Fatalf("65th room: status %d, want 2", st)
	}
	f.tab.Delete(1, sidOf(1))
	if _, st := f.tab.Create(mem(65, "b"), "a-65", sidOf(65), 1, 1, nil, nil, nil); st != 0 {
		t.Fatalf("a room after one of 64 went: status %d, want 0", st)
	}
	g := newFixture(t, Config{MaxRooms: 1})
	g.create(mem(1, "b"), sidOf(1), 1, 1)
	if _, st := g.tab.Create(mem(2, "b"), "x", sidOf(2), 1, 1, nil, nil, nil); st != 2 {
		t.Fatalf("MaxRooms 1: second room status %d, want 2", st)
	}
}

func TestDropPlayer(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 0)
	f.join(mem(2, "b"), s, 0)
	f.tab.DropPlayer(2)
	sn := f.rec.last(t)
	if len(sn.Members) != 1 || sn.Members[0].Number != 1 {
		t.Fatalf("after dropping the joiner members = %+v, want the host alone", sn.Members)
	}
	if got := f.listed(3, "b"); len(got) != 1 || got[0].Filled != 1 {
		t.Fatalf("after dropping the joiner Search = %+v", got)
	}
	f.join(mem(2, "b"), s, 0)
	before := f.rec.count()
	f.tab.DropPlayer(1)
	if f.rec.count() != before {
		t.Fatalf("dropping the host changed the member list")
	}
	f.tab.DropPlayer(2)
	if got := f.listed(3, "b"); len(got) != 1 || got[0].HostNumber != 1 {
		t.Fatalf("after dropping the host Search = %+v, want the room still listed", got)
	}
	f.clk.advance(ms(15000))
	if res := f.tab.Expire(); len(res.Gone) != 1 || noVer(res.Gone[0]) != (Gone{Number: 1, Sid: s, Reason: 1}) {
		t.Fatalf("Expire after the host dropped: %+v", res)
	}
	f.tab.DropPlayer(42) // nobody: no panic, nothing changes
}

func TestTokens(t *testing.T) {
	T := tokOf(0x40)
	f := newFixture(t, Config{})
	got, st := f.tab.Create(mem(1, "b"), "a1", sidOf(1), 2, 0, &T, nil, nil)
	if st != 0 || got != T {
		t.Fatalf("Create with a given token: %x status %d, want %x 0", got, st, T)
	}
	if j := f.join(mem(2, "b"), sidOf(1), 0); j != T {
		t.Fatalf("Join token %x, want %x", j, T)
	}
	if _, st := f.tab.Create(mem(3, "b"), "a3", sidOf(3), 1, 1, &T, nil, nil); st != 2 {
		t.Fatalf("second room with a live room's token: status %d, want 2", st)
	}
	// Host leaves, joiner remains: token stays reserved for the hostAbsent room until the last member leaves.
	f.tab.Delete(1, sidOf(1))
	if _, st := f.tab.Create(mem(3, "b"), "a3", sidOf(3), 1, 1, &T, nil, nil); st != 2 {
		t.Fatalf("token while hostAbsent room still live: status %d, want 2", st)
	}
	f.tab.Delete(2, sidOf(1))
	if got, st := f.tab.Create(mem(3, "b"), "a3", sidOf(3), 1, 1, &T, nil, nil); st != 0 || got != T {
		t.Fatalf("token after its room went: %x status %d, want %x 0", got, st, T)
	}

	// Given nil: the default source (crypto/rand) makes two different tokens.
	g := newFixture(t, Config{})
	a := g.create(mem(1, "b"), sidOf(1), 1, 1)
	b := g.create(mem(2, "b"), sidOf(2), 1, 1)
	if a == b || a == ([16]byte{}) {
		t.Fatalf("two random tokens %x %x", a, b)
	}
}

func TestTokenSource(t *testing.T) {
	U, V := tokOf(0x10), tokOf(0x20)
	// A source that repeats a live room's token: the table draws again.
	f := newFixture(t, Config{Rand: &seqReader{blocks: [][]byte{U[:], U[:], V[:]}}})
	if a := f.create(mem(1, "b"), sidOf(1), 2, 0); a != U {
		t.Fatalf("token %x, want the source's %x", a, U)
	}
	if b := f.create(mem(2, "b"), sidOf(2), 2, 0); b != V {
		t.Fatalf("token after a repeat %x, want %x", b, V)
	}
	// A source that fails: refused, and nothing is left behind.
	if _, st := f.tab.Create(mem(3, "b"), "a3", sidOf(3), 1, 1, nil, nil, nil); st != 2 {
		t.Fatalf("Create with a failing source: status %d, want 2", st)
	}
	if n := len(f.listed(9, "b")); n != 2 {
		t.Fatalf("after the refused Create %d rooms listed, want 2", n)
	}
	f.join(mem(3, "b"), sidOf(1), 0) // player 3 is not in a room
}

func TestLeaveStartEnd(t *testing.T) {
	f := newFixture(t, Config{})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 0)
	f.join(mem(2, "b"), s, 0)
	before := f.rec.count()
	// The game's leave call is made only by the host when a member leaves
	// (proof_code_seams.md:150); without a number it cannot say which: no change.
	if st := f.tab.Leave(1, s); st != 0 {
		t.Fatalf("Leave by the host: %d, want 0", st)
	}
	if ls := f.listed(3, "b"); f.rec.count() != before || len(ls) != 1 || ls[0].Filled != 2 {
		t.Fatalf("Leave by the host changed the room")
	}
	if st := f.tab.Start(1, s); st != 0 {
		t.Fatalf("Start by the host: %d, want 0", st)
	}
	if st := f.tab.End(1, s); st != 0 {
		t.Fatalf("End by the host: %d, want 0", st)
	}
	if st := f.tab.Start(2, s); st != 6 {
		t.Fatalf("Start by the joiner: %d, want 6", st)
	}
	if st := f.tab.End(2, s); st != 6 {
		t.Fatalf("End by the joiner: %d, want 6", st)
	}
	if st := f.tab.Start(1, sidOf(9)); st != 3 {
		t.Fatalf("Start of an unknown sid: %d, want 3", st)
	}
	if st := f.tab.Leave(3, s); st != 3 {
		t.Fatalf("Leave by a non-member: %d, want 3", st)
	}
	if st := f.tab.Leave(2, sidOf(9)); st != 3 {
		t.Fatalf("Leave of an unknown sid: %d, want 3", st)
	}
	if st := f.tab.Leave(2, s); st != 0 {
		t.Fatalf("Leave by the joiner: %d, want 0", st)
	}
	if sn := f.rec.last(t); len(sn.Members) != 1 || sn.Members[0].Number != 1 {
		t.Fatalf("after the joiner's leave members = %+v", sn.Members)
	}
	if st := f.tab.Leave(2, s); st != 3 {
		t.Fatalf("second Leave by the former joiner: %d, want 3", st)
	}
}

func TestSnapshotVersionRises(t *testing.T) {
	f := newFixture(t, Config{Cap: 3})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 3, 0)
	f.join(mem(2, "b"), s, 0)
	f.join(mem(3, "b"), s, 0)
	f.tab.Leave(2, s)
	var last uint64
	for i, sn := range f.rec.snap {
		if sn.Version <= last {
			t.Fatalf("snapshot %d version %d not above %d", i, sn.Version, last)
		}
		last = sn.Version
	}
	if n := len(f.rec.snap); n != 4 {
		t.Fatalf("%d snapshots for create, 2 joins, 1 leave; want 4", n)
	}
	if first := f.rec.snap[0]; len(first.Members) != 1 || !first.Members[0].Host {
		t.Fatalf("Create's snapshot = %+v, want the host alone", first)
	}
}

func TestSameRoom(t *testing.T) {
	f := newFixture(t, Config{})
	T := tokOf(0x50)
	f.tab.Create(mem(1, "b"), "a1", sidOf(1), 2, 0, &T, nil, nil)
	f.join(mem(2, "b"), sidOf(1), 0)
	f.create(mem(3, "b"), sidOf(3), 1, 1)
	if !f.tab.SameRoom(T, 1, 2) || !f.tab.SameRoom(T, 2, 1) {
		t.Fatalf("members 1 and 2 not in the room of their token")
	}
	if f.tab.SameRoom(T, 1, 3) || f.tab.SameRoom(T, 3, 1) {
		t.Fatalf("a player of another room counted as a member")
	}
	if f.tab.SameRoom(T, 1, 1) {
		t.Fatalf("a player to itself counted")
	}
	if f.tab.SameRoom(tokOf(0x60), 1, 2) {
		t.Fatalf("an unknown token matched")
	}
}

// A Notify callback that calls back into the table (a read and a change that
// itself notifies) must not deadlock: Notify runs after the lock is released.
func TestNotifyMayCallBackIntoTheTable(t *testing.T) {
	var tab *Table
	var mu sync.Mutex
	seen := 0
	cb := func(s Snapshot) {
		mu.Lock()
		seen++
		n := seen
		mu.Unlock()
		tab.Search(99, "b", 25)
		tab.SameRoom(s.Token, 1, 2)
		if n == 2 { // the join: the joiner leaves from inside the callback
			tab.Leave(2, s.Sid)
		}
	}
	clk := newClock()
	tab = New(Config{Notify: cb}, clk.now)
	done := make(chan struct{})
	go func() {
		defer close(done)
		tab.Create(mem(1, "b"), "a1", sidOf(1), 2, 0, nil, nil, nil)
		tab.Join(mem(2, "b"), sidOf(1))
	}()
	select {
	case <-done:
	case <-time.After(5 * time.Second):
		t.Fatalf("a Notify callback calling the table deadlocked")
	}
	mu.Lock()
	defer mu.Unlock()
	if seen != 3 {
		t.Fatalf("Notify fired %d times, want 3 (create, join, the callback's leave)", seen)
	}
}

func TestDefaults(t *testing.T) {
	tab := New(Config{}, newClock().now)
	c := tab.Settings()
	if c.Cap != 2 || c.MaxRooms != 64 || c.MaxPerAddr != 4 || c.Expiry != 15*time.Second {
		t.Fatalf("defaults %+v, want cap 2, 64 rooms, 4 per address, 15 s", c)
	}
	if c := New(Config{Cap: 40}, newClock().now).Settings(); c.Cap != 16 {
		t.Fatalf("Cap 40 became %d, want 16 (the wire carries 16 members)", c.Cap)
	}
}

// noVer drops Gone.Version, for checks of the other fields.
func noVer(g Gone) Gone { g.Version = 0; return g }

// heldJoin starts a Join of player 2 into sidOf(1) whose Notify is held inside
// the callback (after the table's unlock, as a request side writing MEMBERS
// would be), and returns the held snapshot, a release, and the Join's result.
type joinResult struct {
	tok [16]byte
	st  uint8
	ver uint64
}

func heldJoin(t *testing.T, clk *clock) (*Table, Snapshot, func(), <-chan joinResult) {
	t.Helper()
	entered := make(chan Snapshot, 1)
	release := make(chan struct{})
	cb := func(s Snapshot) {
		if len(s.Members) == 2 {
			entered <- s
			<-release
		}
	}
	tab := New(Config{Notify: cb}, clk.now)
	if _, st := tab.Create(mem(1, "b"), "a1", sidOf(1), 2, 0, nil, nil, nil); st != 0 {
		t.Fatalf("Create: %d", st)
	}
	res := make(chan joinResult, 1)
	go func() {
		tok, st, v := tab.Join(mem(2, "b"), sidOf(1))
		res <- joinResult{tok, st, v}
	}()
	var held Snapshot
	select {
	case held = <-entered:
	case <-time.After(5 * time.Second):
		t.Fatalf("the join's Notify never ran")
	}
	return tab, held, func() { close(release) }, res
}

func waitJoin(t *testing.T, res <-chan joinResult) joinResult {
	t.Helper()
	select {
	case r := <-res:
		return r
	case <-time.After(5 * time.Second):
		t.Fatalf("Join never returned")
	}
	return joinResult{}
}

// I1: a host Delete + final member Delete that overtakes a Join's MEMBERS still
// in flight carries a Version above that MEMBERS' snapshot, and Join reports the snapshot's Version.
func TestRemovalByDeleteIsNewerThanAHeldJoin(t *testing.T) {
	tab, held, release, res := heldJoin(t, newClock())
	st, gone, removed := tab.Delete(1, sidOf(1))
	if st != 0 || len(gone) != 0 || removed != 0 {
		t.Fatalf("host Delete during held join: %d %+v %d", st, gone, removed)
	}
	st2, gone2, removed2 := tab.Delete(2, sidOf(1))
	if st2 != 0 || len(gone2) != 0 || removed2 <= held.Version {
		t.Fatalf("final member Delete during held join: %d %+v %d (held=%d)", st2, gone2, removed2, held.Version)
	}
	release()
	j := waitJoin(t, res)
	if j.st != 0 || j.ver != held.Version || j.tok != held.Token {
		t.Fatalf("Join = %+v, want status 0, version %d, the snapshot's token", j, held.Version)
	}
	if j.ver >= removed2 {
		t.Fatalf("Join version %d not below the removal's %d", j.ver, removed2)
	}
}

// I1 for Expire: host eviction and subsequent MigrationExpiry both carry versions above the held Join.
func TestRemovalByExpireIsNewerThanAHeldJoin(t *testing.T) {
	clk := newClock()
	tab, held, release, res := heldJoin(t, clk)
	clk.advance(15 * time.Second)
	ev := tab.Expire()
	if len(ev.Gone) != 0 || len(ev.EvictedHosts) != 1 || ev.EvictedHosts[0].Version <= held.Version {
		t.Fatalf("host eviction Expire during held join: %+v (held=%d)", ev, held.Version)
	}
	clk.advance(DefaultMigrationExpiry)
	fin := tab.Expire()
	if len(fin.Gone) != 1 || fin.Gone[0].Number != 2 || fin.Gone[0].Reason != ReasonDeleted || fin.Gone[0].Version <= ev.EvictedHosts[0].Version {
		t.Fatalf("migration expiry during held join: %+v", fin)
	}
	release()
	if j := waitJoin(t, res); j.st != 0 || j.ver != held.Version {
		t.Fatalf("Join = %+v, want status 0 and version %d", j, held.Version)
	}
}

// M2: the counter is table-wide: a re-created sid's snapshots rise above the
// old room's removal; every Gone of one removal shares its Version.
func TestVersionAcrossARecreatedSid(t *testing.T) {
	f := newFixture(t, Config{Cap: 3})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 3, 0)
	f.join(mem(2, "b"), s, 0)
	f.join(mem(3, "b"), s, 0)
	old := f.rec.last(t).Version
	f.tab.Delete(1, s)
	f.clk.advance(DefaultMigrationExpiry)
	res := f.tab.Expire()
	if len(res.Gone) != 2 || res.Gone[0].Version != res.Gone[1].Version || res.Gone[0].Version <= old {
		t.Fatalf("gone %+v: want two entries sharing one version above %d", res.Gone, old)
	}
	f.create(mem(1, "b"), s, 1, 1)
	if v := f.rec.last(t).Version; v <= res.Gone[0].Version {
		t.Fatalf("re-created sid's snapshot version %d not above the removal's %d", v, res.Gone[0].Version)
	}
}

// M2: Expire removes only the rooms past the expiry.
func TestExpireTakesOnlyTheOldRoom(t *testing.T) {
	f := newFixture(t, Config{})
	f.create(mem(1, "b"), sidOf(1), 2, 0)
	f.clk.advance(10 * time.Second)
	f.create(mem(2, "b"), sidOf(2), 2, 0)
	f.clk.advance(5 * time.Second) // room 1 at 15 s, room 2 at 5 s
	res := f.tab.Expire()
	if len(res.Gone) != 1 || noVer(res.Gone[0]) != (Gone{Number: 1, Sid: sidOf(1), Reason: 1}) {
		t.Fatalf("Expire: %+v, want only room 1's host", res)
	}
	if got := f.listed(9, "b"); len(got) != 1 || got[0].Sid != sidOf(2) {
		t.Fatalf("after Expire Search = %+v, want room 2 only", got)
	}
}

// M2: the heartbeat's filled does not move Listing.Filled off the server's count.
func TestHeartbeatFilledDoesNotSetListingFilled(t *testing.T) {
	f := newFixture(t, Config{Cap: 3})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 3, 0)
	f.join(mem(2, "b"), s, 0)
	if st := f.tab.Heartbeat(1, s, 7, nil); st != 0 {
		t.Fatalf("heartbeat: %d", st)
	}
	if got := f.listed(9, "b"); len(got) != 1 || got[0].Filled != 2 {
		t.Fatalf("Search after a heartbeat with filled 7: %+v, want Filled 2", got)
	}
	f.tab.Heartbeat(1, s, 0, nil)
	if got := f.listed(9, "b"); len(got) != 1 || got[0].Filled != 2 {
		t.Fatalf("Search after a heartbeat with filled 0: %+v, want Filled 2", got)
	}
}

// m2: Search's verdict is computed, not a constant.
func TestSearchVerdictSame(t *testing.T) {
	fp := [32]byte{9, 8, 7}
	f := newFixture(t, Config{Cap: 3})
	h, j := mem(1, "b"), mem(2, "b")
	h.HasFp, h.Fp, j.HasFp, j.Fp = true, fp, true, fp
	f.create(h, sidOf(1), 3, 0)
	if got := f.listed(9, "b"); len(got) != 1 || got[0].Verdict != 1 {
		t.Fatalf("host alone with a fingerprint: %+v, want verdict 1", got)
	}
	f.join(j, sidOf(1), 0)
	if got := f.listed(9, "b"); len(got) != 1 || got[0].Verdict != 1 {
		t.Fatalf("two equal fingerprints: %+v, want verdict 1", got)
	}
}

// m3: the own-room filter covers every member, not only the host.
func TestSearchSkipsTheJoinersOwnRoom(t *testing.T) {
	f := newFixture(t, Config{Cap: 3})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 3, 0)
	f.join(mem(2, "b"), s, 0)
	if n := len(f.listed(3, "b")); n != 1 {
		t.Fatalf("control: a non-member sees %d rooms, want 1", n)
	}
	if n := len(f.listed(2, "b")); n != 0 {
		t.Fatalf("the joiner sees %d rooms, want 0 (its own)", n)
	}
}

// m5: the token source is drawn at most 4 times: 4 repeats of a live token are
// refused, 3 repeats then a free token give the free one.
func TestTokenDrawBound(t *testing.T) {
	U, V := tokOf(0x10), tokOf(0x20)
	newWith := func(blocks ...[16]byte) *fixture {
		r := &seqReader{}
		for _, b := range blocks {
			b := b
			r.blocks = append(r.blocks, b[:])
		}
		f := newFixture(t, Config{Rand: r})
		if _, st := f.tab.Create(mem(1, "b"), "a1", sidOf(1), 1, 1, &U, nil, nil); st != 0 {
			t.Fatalf("Create with given U: %d", st)
		}
		return f
	}
	f := newWith(U, U, U, U, V)
	if _, st := f.tab.Create(mem(2, "b"), "a2", sidOf(2), 1, 1, nil, nil, nil); st != 2 {
		t.Fatalf("U x4 then V: status %d, want 2", st)
	}
	g := newWith(U, U, U, V)
	if tok, st := g.tab.Create(mem(2, "b"), "a2", sidOf(2), 1, 1, nil, nil, nil); st != 0 || tok != V {
		t.Fatalf("U x3 then V: %x status %d, want %x 0", tok, st, V)
	}
}

// m1: Search returns rooms in creation order, whatever the sid bytes.
func TestSearchOrderOfManyRooms(t *testing.T) {
	f := newFixture(t, Config{})
	order := []byte{7, 3, 11, 1, 9, 12, 2, 5, 10, 4, 8, 6}
	for i, b := range order {
		f.create(mem(uint32(i+1), "b"), sidOf(b), 2, 0)
	}
	got := f.listed(99, "b")
	if len(got) != len(order) {
		t.Fatalf("%d rooms listed, want %d", len(got), len(order))
	}
	for i, b := range order {
		if got[i].Sid != sidOf(b) {
			t.Fatalf("position %d: sid %x, want %x (creation order)", i, got[i].Sid, sidOf(b))
		}
	}
}

func TestInAnyRoomAndMemberRoom(t *testing.T) {
	f := newFixture(t, Config{Cap: 3})
	if f.tab.InAnyRoom(1) {
		t.Fatalf("InAnyRoom(1) = true before creating a room")
	}
	if _, _, _, ok := f.tab.MemberRoom(1); ok {
		t.Fatalf("MemberRoom(1) ok = true before creating a room")
	}

	s := sidOf(1)
	tok := f.create(mem(1, "b"), s, 3, 0)
	if !f.tab.InAnyRoom(1) {
		t.Fatalf("InAnyRoom(1) = false after Create")
	}
	gotSid, gotTok, gotMembers, ok := f.tab.MemberRoom(1)
	if !ok || gotSid != s || gotTok != tok || len(gotMembers) != 1 || gotMembers[0] != 1 {
		t.Fatalf("MemberRoom(1) = (%x, %x, %v, %v), want (%x, %x, [1], true)", gotSid, gotTok, gotMembers, ok, s, tok)
	}

	f.join(mem(2, "b"), s, 0)
	if !f.tab.InAnyRoom(2) {
		t.Fatalf("InAnyRoom(2) = false after Join")
	}
	gotSid, gotTok, gotMembers, ok = f.tab.MemberRoom(2)
	if !ok || gotSid != s || gotTok != tok || len(gotMembers) != 2 || gotMembers[0] != 1 || gotMembers[1] != 2 {
		t.Fatalf("MemberRoom(2) = (%x, %x, %v, %v), want (%x, %x, [1 2], true)", gotSid, gotTok, gotMembers, ok, s, tok)
	}
	// Returned member slice must be a copy.
	gotMembers[0] = 999
	if _, _, again, _ := f.tab.MemberRoom(1); again[0] != 1 {
		t.Fatalf("mutating MemberRoom slice mutated table state: %v", again)
	}

	f.tab.Leave(2, s)
	if f.tab.InAnyRoom(2) {
		t.Fatalf("InAnyRoom(2) = true after Leave")
	}
	if _, _, _, ok := f.tab.MemberRoom(2); ok {
		t.Fatalf("MemberRoom(2) ok = true after Leave")
	}
	if _, _, ms, ok := f.tab.MemberRoom(1); !ok || len(ms) != 1 || ms[0] != 1 {
		t.Fatalf("MemberRoom(1) after joiner leave = (%v, %v), want ([1], true)", ms, ok)
	}

	f.clk.advance(15 * time.Second)
	f.tab.Expire()
	if f.tab.InAnyRoom(1) {
		t.Fatalf("InAnyRoom(1) = true after Expire")
	}
	if _, _, _, ok := f.tab.MemberRoom(1); ok {
		t.Fatalf("MemberRoom(1) ok = true after Expire")
	}
}

func TestMemberXuidsAndLeaveMember(t *testing.T) {
	f := newFixture(t, Config{Cap: 3})
	s := sidOf(9)
	if xuids, ok := f.tab.MemberXuids(s); ok || xuids != nil {
		t.Fatalf("MemberXuids missing room = (%v, %v), want (nil, false)", xuids, ok)
	}

	m1 := Member{Number: 1, Xuid: 0x0009000000000001, Name: "H", Build: "b"}
	m2 := Member{Number: 2, Xuid: 0x0009000000000002, Name: "J", Build: "b"}
	f.create(m1, s, 2, 0)
	f.join(m2, s, 0)

	xuids, ok := f.tab.MemberXuids(s)
	if !ok || len(xuids) != 2 || xuids[0] != m1.Xuid || xuids[1] != m2.Xuid {
		t.Fatalf("MemberXuids = (%v, %v)", xuids, ok)
	}
	xuids[0] = 0
	if again, _ := f.tab.MemberXuids(s); again[0] != m1.Xuid {
		t.Fatalf("mutating MemberXuids mutated table: %v", again)
	}

	// Host ROOM_LEAVE is a no-op -> left=false, removed=0.
	if st, left, rem := f.tab.LeaveMember(1, s); st != StatusDone || left || rem != 0 {
		t.Fatalf("host LeaveMember = (%d, %v, %d), want (0, false, 0)", st, left, rem)
	}
	// Joiner ROOM_LEAVE removes joiner -> left=true, removed=0.
	if st, left, rem := f.tab.LeaveMember(2, s); st != StatusDone || !left || rem != 0 {
		t.Fatalf("joiner LeaveMember = (%d, %v, %d), want (0, true, 0)", st, left, rem)
	}
	// Non-member ROOM_LEAVE -> StatusNoRoom, left=false, removed=0.
	if st, left, rem := f.tab.LeaveMember(2, s); st != StatusNoRoom || left || rem != 0 {
		t.Fatalf("absent LeaveMember = (%d, %v, %d), want (3, false, 0)", st, left, rem)
	}
}

func TestClaimWhySuccessAndRefusals(t *testing.T) {
	f := newFixture(t, Config{Cap: 4, MaxPerAddr: 1})
	s := sidOf(1)
	tok, st := f.tab.Create(mem(1, "b"), "same-ip", s, 3, 1, nil, []byte("rec1"), []byte("qos1"))
	if st != StatusDone {
		t.Fatalf("Create: %d", st)
	}
	f.join(mem(2, "b"), s, StatusDone)
	f.join(mem(3, "b"), s, StatusDone)

	// Refused while host is still alive.
	if _, st, why := f.tab.ClaimWhy(mem(2, "b"), "ip2", s, 3, 1, []byte("rec2"), nil); st != StatusRefused || why != CauseHasHost {
		t.Fatalf("Claim while hosted = (%d, %q), want (2, %q)", st, why, CauseHasHost)
	}
	// Unknown sid / non-member refused.
	if _, st, why := f.tab.ClaimWhy(mem(9, "b"), "ip9", s, 3, 1, nil, nil); st != StatusNoRoom || why != CauseNoRoom {
		t.Fatalf("Claim non-member = (%d, %q), want (3, %q)", st, why, CauseNoRoom)
	}
	if _, st, why := f.tab.ClaimWhy(mem(2, "b"), "ip2", sidOf(99), 3, 1, nil, nil); st != StatusNoRoom || why != CauseNoRoom {
		t.Fatalf("Claim unknown sid = (%d, %q), want (3, %q)", st, why, CauseNoRoom)
	}

	// Host departs -> room transitions to hostAbsent and releases "same-ip" perAddr slot.
	f.tab.Delete(1, s)

	// Another address at MaxPerAddr is refused.
	f.tab.Create(mem(9, "b"), "busy-ip", sidOf(9), 2, 0, nil, nil, nil)
	if _, st, why := f.tab.ClaimWhy(mem(3, "b"), "busy-ip", s, 3, 1, []byte("rec3"), nil); st != StatusRefused || why != CausePerAddr {
		t.Fatalf("Claim over perAddr = (%d, %q), want (2, %q)", st, why, CausePerAddr)
	}

	// Same-IP household member 3 claims host: succeeds because old host released "same-ip".
	gotTok, st, why := f.tab.ClaimWhy(mem(3, "b"), "same-ip", s, 3, 0, []byte("rec3"), []byte("qos3"))
	if st != StatusDone || why != "" || gotTok != tok {
		t.Fatalf("Claim = (%x, %d, %q), want (%x, 0, \"\")", gotTok, st, why, tok)
	}
	sn := f.rec.last(t)
	if len(sn.Members) != 2 || sn.Members[0].Number != 3 || !sn.Members[0].Host || sn.Members[1].Number != 2 || sn.Members[1].Host {
		t.Fatalf("post-claim snapshot = %+v, want [3(host), 2]", sn.Members)
	}
	// Second concurrent claimant sees CauseHasHost.
	if _, st, why := f.tab.ClaimWhy(mem(2, "b"), "ip2", s, 2, 1, []byte("rec2"), nil); st != StatusRefused || why != CauseHasHost {
		t.Fatalf("second Claim = (%d, %q), want (2, %q)", st, why, CauseHasHost)
	}
	// Reappears in Search with new host, record, qos, total (first room in seq order).
	ls := f.listed(4, "b")
	if len(ls) != 2 || ls[0].Sid != s || ls[0].HostNumber != 3 || ls[0].Total != 3 || string(ls[0].Record) != "rec3" || string(ls[0].Qos) != "qos3" {
		t.Fatalf("Search after claim = %+v", ls)
	}
	if st := f.tab.Heartbeat(3, s, 2, nil); st != StatusDone {
		t.Fatalf("new host heartbeat = %d, want 0", st)
	}
	if st := f.tab.Heartbeat(1, s, 2, nil); st != StatusNotHost {
		t.Fatalf("old host heartbeat = %d, want 6", st)
	}
	if st := f.tab.Start(3, s); st != StatusDone {
		t.Fatalf("new host Start = %d, want 0", st)
	}
	if st := f.tab.End(3, s); st != StatusDone {
		t.Fatalf("new host End = %d, want 0", st)
	}
}

func TestHostAbsentLastMemberCleanup(t *testing.T) {
	// 1. LeaveMember on last remaining member of a hostAbsent room removes it cleanly.
	{
		f := newFixture(t, Config{Cap: 3})
		s := sidOf(1)
		f.create(mem(1, "b"), s, 2, 0)
		f.join(mem(2, "b"), s, StatusDone)
		f.tab.Delete(1, s)
		before := f.rec.count()
		st, left, rem := f.tab.LeaveMember(2, s)
		if st != StatusDone || !left || rem == 0 {
			t.Fatalf("LeaveMember last hostAbsent = (%d, %v, %d), want (0, true, >0)", st, left, rem)
		}
		if f.rec.count() != before || f.tab.InAnyRoom(2) {
			t.Fatalf("LeaveMember last hostAbsent fired Notify or left member in room")
		}
	}
	// 2. Delete on last remaining member of a hostAbsent room removes it cleanly.
	{
		f := newFixture(t, Config{Cap: 3})
		s := sidOf(2)
		f.create(mem(1, "b"), s, 2, 0)
		f.join(mem(2, "b"), s, StatusDone)
		f.tab.Delete(1, s)
		before := f.rec.count()
		st, gone, rem := f.tab.Delete(2, s)
		if st != StatusDone || len(gone) != 0 || rem == 0 {
			t.Fatalf("Delete last hostAbsent = (%d, %+v, %d), want (0, nil, >0)", st, gone, rem)
		}
		if f.rec.count() != before || f.tab.InAnyRoom(2) {
			t.Fatalf("Delete last hostAbsent fired Notify or left member in room")
		}
	}
	// 3. DropPlayer drops members[0] of a hostAbsent room and removes the room when the last member drops.
	{
		f := newFixture(t, Config{Cap: 3})
		s := sidOf(3)
		f.create(mem(1, "b"), s, 3, 0)
		f.join(mem(2, "b"), s, StatusDone)
		f.join(mem(3, "b"), s, StatusDone)
		f.tab.Delete(1, s) // members = [2, 3], hostAbsent = true
		sid1, rem1 := f.tab.DropPlayer(2)
		if sid1 != s || rem1 != 0 || f.tab.InAnyRoom(2) {
			t.Fatalf("DropPlayer(members[0]) in 2-member hostAbsent = (%x, %d)", sid1, rem1)
		}
		before := f.rec.count()
		sid2, rem2 := f.tab.DropPlayer(3)
		if sid2 != s || rem2 == 0 || f.tab.InAnyRoom(3) || f.rec.count() != before {
			t.Fatalf("DropPlayer(last) in hostAbsent = (%x, %d)", sid2, rem2)
		}
	}
}

func TestPrivateSlotsNeverConsumedByUninvited(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 2)

	info, ok := f.tab.PlayerRoom(1)
	if !ok || info.Sid != s || info.HostNumber != 1 || info.Build != "b" ||
		info.PubSlots != 2 || info.PrivSlots != 2 || info.FilledPub != 1 || info.FilledPriv != 0 ||
		info.EffectiveCap != 4 || info.Started || info.HostAbsent {
		t.Fatalf("PlayerRoom(1) = (%+v, %v), want pub 1/2 priv 0/2 cap 4", info, ok)
	}

	// P2 joins uninvited -> takes remaining public slot (2/2 pub, 0/2 priv).
	f.join(mem(2, "b"), s, StatusDone)
	if info, ok := f.tab.PlayerRoom(2); !ok || info.FilledPub != 2 || info.FilledPriv != 0 {
		t.Fatalf("PlayerRoom(2) = (%+v, %v), want filled 2 pub / 0 priv", info, ok)
	}

	// Search still lists the room (it has public slots, all taken) and uninvited Join must return StatusFull.
	if got := f.listed(3, "b"); len(got) != 1 {
		t.Fatalf("Search(P3) = %d rooms, want 1 when public slots full", len(got))
	}
	f.join(mem(3, "b"), s, StatusFull)

	// Non-member cannot invite; inviting an existing member returns StatusAlreadyInRoom.
	if _, st := f.tab.Invite(4, "p4", 3, s); st != StatusNoRoom {
		t.Fatalf("Invite by non-member: status %d, want %d", st, StatusNoRoom)
	}
	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusAlreadyInRoom {
		t.Fatalf("Invite existing member: status %d, want %d", st, StatusAlreadyInRoom)
	}

	// Non-host member P2 invites P3 -> P3 joins into SlotPrivate.
	slots, st := f.tab.Invite(2, "p2", 3, s)
	if st != StatusDone || slots.FilledPub != 2 || slots.FilledPriv != 0 {
		t.Fatalf("Invite(P2->P3) = (%+v, %d), want StatusDone", slots, st)
	}
	if !f.tab.HasValidInvite(s, 3) {
		t.Fatalf("HasValidInvite(s, 3) = false after Invite")
	}
	invs := f.tab.ActiveInvitesFor(3)
	if len(invs) != 1 || invs[0].Sid != s || invs[0].InviterNumber != 2 || invs[0].InviterName != "p2" || invs[0].ExpiresS != 300 {
		t.Fatalf("ActiveInvitesFor(3) = %+v, want 1 invite from P2 expiring in 300s", invs)
	}

	f.join(mem(3, "b"), s, StatusDone)
	if info, ok := f.tab.PlayerRoom(3); !ok || info.FilledPub != 2 || info.FilledPriv != 1 {
		t.Fatalf("PlayerRoom(3) = (%+v, %v), want filled 2 pub / 1 priv", info, ok)
	}
	if f.tab.HasValidInvite(s, 3) || len(f.tab.ActiveInvitesFor(3)) != 0 {
		t.Fatalf("invite was not consumed when P3 joined")
	}

	// Uninvited P4 still cannot consume the remaining private slot.
	f.join(mem(4, "b"), s, StatusFull)

	// Fill last private slot via invite; once completely full, further invites return StatusFull.
	if _, st := f.tab.Invite(1, "p1", 4, s); st != StatusDone {
		t.Fatalf("Invite(P1->P4): %d, want StatusDone", st)
	}
	f.join(mem(4, "b"), s, StatusDone)
	if _, st := f.tab.Invite(1, "p1", 5, s); st != StatusFull {
		t.Fatalf("Invite when room completely full: %d, want StatusFull", st)
	}
}

func TestInvitedFallbackToPublicSlot(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 3, 1) // host takes SlotPublic (1/3 pub, 0/1 priv)

	// P2 invited -> takes the 1 private slot first.
	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusDone {
		t.Fatalf("Invite P2: %d", st)
	}
	f.join(mem(2, "b"), s, StatusDone)
	if info, _ := f.tab.PlayerRoom(2); info.FilledPub != 1 || info.FilledPriv != 1 {
		t.Fatalf("after P2 join: %+v, want 1 pub / 1 priv", info)
	}

	// P3 invited while private slot is full -> falls back to SlotPublic.
	if _, st := f.tab.Invite(1, "p1", 3, s); st != StatusDone {
		t.Fatalf("Invite P3: %d", st)
	}
	f.join(mem(3, "b"), s, StatusDone)
	if info, _ := f.tab.PlayerRoom(3); info.FilledPub != 2 || info.FilledPriv != 1 {
		t.Fatalf("after P3 fallback join: %+v, want 2 pub / 1 priv", info)
	}

	// P4 invited -> takes last public slot.
	if _, st := f.tab.Invite(1, "p1", 4, s); st != StatusDone {
		t.Fatalf("Invite P4: %d", st)
	}
	f.join(mem(4, "b"), s, StatusDone)
	if info, _ := f.tab.PlayerRoom(4); info.FilledPub != 3 || info.FilledPriv != 1 {
		t.Fatalf("after P4 join: %+v, want 3 pub / 1 priv", info)
	}
	if _, st := f.tab.Invite(1, "p1", 5, s); st != StatusFull {
		t.Fatalf("Invite P5 at cap: %d, want StatusFull", st)
	}
}

func TestLeaveFreesMatchingSlotKind(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 2)
	f.join(mem(2, "b"), s, StatusDone) // public 2/2
	if _, st := f.tab.Invite(1, "p1", 3, s); st != StatusDone {
		t.Fatalf("Invite P3: %d", st)
	}
	f.join(mem(3, "b"), s, StatusDone) // private 1/2

	// P3 leaves SlotPrivate -> filledPriv drops to 0, filledPub stays 2.
	if st := f.tab.Leave(3, s); st != StatusDone {
		t.Fatalf("Leave(3): %d", st)
	}
	if info, _ := f.tab.PlayerRoom(1); info.FilledPub != 2 || info.FilledPriv != 0 {
		t.Fatalf("after P3 leave: %+v, want 2 pub / 0 priv", info)
	}
	// Uninvited P4 still cannot join because public slots remain full.
	if got := f.listed(4, "b"); len(got) != 1 {
		t.Fatalf("Search(P4) after private leave = %d, want 1", len(got))
	}
	f.join(mem(4, "b"), s, StatusFull)

	// Dropping public member P2 frees SlotPublic -> now P4 can search and join uninvited.
	f.tab.DropPlayer(2)
	if info, _ := f.tab.PlayerRoom(1); info.FilledPub != 1 || info.FilledPriv != 0 {
		t.Fatalf("after P2 drop: %+v, want 1 pub / 0 priv", info)
	}
	if got := f.listed(4, "b"); len(got) != 1 {
		t.Fatalf("Search(P4) after public drop = %d, want 1", len(got))
	}
	f.join(mem(4, "b"), s, StatusDone)
}

func TestAllPrivateRoomHostSlot(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 0, 4)

	info, ok := f.tab.PlayerRoom(1)
	if !ok || info.PubSlots != 0 || info.PrivSlots != 4 || info.FilledPub != 0 || info.FilledPriv != 1 || info.EffectiveCap != 4 {
		t.Fatalf("all-private host PlayerRoom = (%+v, %v), want 0/0 pub, 1/4 priv, cap 4", info, ok)
	}
	if got := f.listed(2, "b"); len(got) != 0 {
		t.Fatalf("Search on all-private room = %d, want 0", len(got))
	}
	f.join(mem(2, "b"), s, StatusFull)
	if lr := f.tab.Lookup(2, "b", s, false); lr.Status != StatusFull || lr.HasInvite || lr.Slots.FilledPriv != 1 {
		t.Fatalf("uninvited Lookup on all-private room = %+v, want StatusFull", lr)
	}

	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusDone {
		t.Fatalf("Invite P2: %d", st)
	}
	if lr := f.tab.Lookup(2, "b", s, false); lr.Status != StatusDone || !lr.HasInvite || lr.Listing.Sid != s {
		t.Fatalf("invited Lookup on all-private room = %+v, want StatusDone + HasInvite", lr)
	}
	f.join(mem(2, "b"), s, StatusDone)
	if info, _ := f.tab.PlayerRoom(2); info.FilledPub != 0 || info.FilledPriv != 2 {
		t.Fatalf("after invited P2 join: %+v, want 0 pub / 2 priv", info)
	}
}

func TestInviteExpiresAfterTTL(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 0, 4)

	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusDone {
		t.Fatalf("initial Invite: %d", st)
	}
	// Cooldown blocks same inviter -> invitee -> sid before 15s.
	f.clk.advance(InviteCooldown - time.Millisecond)
	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusCooldown {
		t.Fatalf("resend at 14.999s: %d, want StatusCooldown (%d)", st, StatusCooldown)
	}
	// At exactly 15s, resend succeeds and refreshes TTL.
	f.clk.advance(time.Millisecond)
	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusDone {
		t.Fatalf("resend at 15s: %d, want StatusDone", st)
	}

	// Verify ceil remaining seconds calculation.
	f.clk.advance(100 * time.Millisecond)
	if invs := f.tab.ActiveInvitesFor(2); len(invs) != 1 || invs[0].ExpiresS != 300 {
		t.Fatalf("ActiveInvitesFor at +0.1s = %+v, want ExpiresS=300", invs)
	}
	f.clk.advance(900 * time.Millisecond)
	if invs := f.tab.ActiveInvitesFor(2); len(invs) != 1 || invs[0].ExpiresS != 299 {
		t.Fatalf("ActiveInvitesFor at +1.0s = %+v, want ExpiresS=299", invs)
	}

	// 1ms before InviteTTL: still valid.
	f.clk.advance(InviteTTL - time.Second - time.Millisecond)
	if !f.tab.HasValidInvite(s, 2) {
		t.Fatalf("HasValidInvite 1ms before TTL = false, want true")
	}
	if invs := f.tab.ActiveInvitesFor(2); len(invs) != 1 || invs[0].ExpiresS != 1 {
		t.Fatalf("ActiveInvitesFor 1ms before TTL = %+v, want ExpiresS=1", invs)
	}
	if lr := f.tab.Lookup(2, "b", s, false); lr.Status != StatusDone || !lr.HasInvite {
		t.Fatalf("Lookup 1ms before TTL = %+v, want StatusDone + HasInvite", lr)
	}

	// At exact InviteTTL: expired and pruned.
	f.clk.advance(time.Millisecond)
	if f.tab.HasValidInvite(s, 2) {
		t.Fatalf("HasValidInvite at TTL = true, want false")
	}
	if invs := f.tab.ActiveInvitesFor(2); len(invs) != 0 {
		t.Fatalf("ActiveInvitesFor after TTL = %+v, want empty", invs)
	}
	if lr := f.tab.Lookup(2, "b", s, false); lr.Status != StatusFull || lr.HasInvite {
		t.Fatalf("Lookup after TTL = %+v, want StatusFull + HasInvite=false", lr)
	}
	f.join(mem(2, "b"), s, StatusFull)

	// Cooldown is per (inviter, invitee, sid): another member can invite P4 immediately after P1.
	if _, st := f.tab.Invite(1, "p1", 3, s); st != StatusDone {
		t.Fatalf("Invite P3: %d", st)
	}
	f.join(mem(3, "b"), s, StatusDone)
	if _, st := f.tab.Invite(1, "p1", 4, s); st != StatusDone {
		t.Fatalf("P1 Invite P4: %d", st)
	}
	if _, st := f.tab.Invite(3, "p3", 4, s); st != StatusDone {
		t.Fatalf("P3 Invite P4 immediately after P1: %d, want StatusDone", st)
	}
}

func TestInviteSurvivesHostMigration(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 2)
	f.join(mem(2, "b"), s, StatusDone) // P2 in SlotPublic

	if _, st := f.tab.Invite(1, "p1", 3, s); st != StatusDone {
		t.Fatalf("Invite P3: %d", st)
	}

	// Host departs -> hostAbsent.
	f.tab.Delete(1, s)
	if info, ok := f.tab.PlayerRoom(2); !ok || !info.HostAbsent || info.HostNumber != 0 || info.FilledPub != 1 {
		t.Fatalf("PlayerRoom(2) while hostAbsent = (%+v, %v)", info, ok)
	}
	if lr := f.tab.Lookup(3, "b", s, false); lr.Status != StatusNoRoom {
		t.Fatalf("Lookup while hostAbsent = %+v, want StatusNoRoom", lr)
	}
	if f.tab.HasValidInvite(s, 3) || len(f.tab.ActiveInvitesFor(3)) != 0 {
		t.Fatalf("invite reported active while room hostAbsent")
	}

	// P2 claims host.
	if _, st := f.tab.Claim(mem(2, "b"), "ip2", s, 2, 2, []byte("rec2"), []byte("qos2")); st != StatusDone {
		t.Fatalf("Claim by P2: %d", st)
	}
	if info, ok := f.tab.PlayerRoom(2); !ok || info.HostAbsent || info.HostNumber != 2 || info.FilledPub != 1 || info.FilledPriv != 0 {
		t.Fatalf("PlayerRoom(2) after Claim = (%+v, %v)", info, ok)
	}

	// P3's pre-migration invite still passes HasValidInvite, ActiveInvitesFor, Lookup, and Join.
	if !f.tab.HasValidInvite(s, 3) {
		t.Fatalf("HasValidInvite(s, 3) = false after Claim")
	}
	if invs := f.tab.ActiveInvitesFor(3); len(invs) != 1 || invs[0].Sid != s {
		t.Fatalf("ActiveInvitesFor(3) after Claim = %+v", invs)
	}
	if lr := f.tab.Lookup(3, "b", s, true); lr.Status != StatusDone || !lr.HasInvite || lr.Listing.HostNumber != 2 {
		t.Fatalf("Lookup(3) after Claim = %+v", lr)
	}
	f.join(mem(3, "b"), s, StatusDone)
	if info, _ := f.tab.PlayerRoom(3); info.FilledPub != 1 || info.FilledPriv != 1 {
		t.Fatalf("PlayerRoom(3) after post-migration Join = %+v, want 1 pub / 1 priv", info)
	}
}

func TestLookupEnforcesHostInviteOnly(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 4, 0)

	// Unknown sid and build mismatch.
	if lr := f.tab.Lookup(2, "b", sidOf(9), false); lr.Status != StatusNoRoom {
		t.Fatalf("Lookup unknown sid = %+v, want StatusNoRoom", lr)
	}
	if lr := f.tab.Lookup(2, "other", s, false); lr.Status != StatusRefused || lr.Slots.Build != "b" {
		t.Fatalf("Lookup wrong build = %+v, want StatusRefused with Slots", lr)
	}

	// hostInviteOnly=true blocks uninvited Lookup with StatusInviteOnly, while Search still lists it.
	if lr := f.tab.Lookup(2, "b", s, true); lr.Status != StatusInviteOnly || lr.HasInvite || lr.Slots.PubSlots != 4 || lr.Slots.FilledPub != 1 {
		t.Fatalf("uninvited Lookup on invite-only = %+v, want StatusInviteOnly", lr)
	}
	if got := f.listed(2, "b"); len(got) != 1 || got[0].Sid != s {
		t.Fatalf("Search on invite-only room = %+v, want 1 listing", got)
	}
	// hostInviteOnly=false succeeds uninvited.
	if lr := f.tab.Lookup(2, "b", s, false); lr.Status != StatusDone || lr.HasInvite || lr.Listing.Sid != s {
		t.Fatalf("uninvited Lookup on open room = %+v, want StatusDone", lr)
	}

	// Invited Lookup bypasses hostInviteOnly.
	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusDone {
		t.Fatalf("Invite P2: %d", st)
	}
	if lr := f.tab.Lookup(2, "b", s, true); lr.Status != StatusDone || !lr.HasInvite || lr.Listing.Sid != s {
		t.Fatalf("invited Lookup on invite-only = %+v, want StatusDone + HasInvite", lr)
	}

	// Invite P5 before room fills, then fill all 4 slots -> invited Lookup returns StatusFull.
	if _, st := f.tab.Invite(1, "p1", 5, s); st != StatusDone {
		t.Fatalf("Invite P5: %d", st)
	}
	f.join(mem(2, "b"), s, StatusDone)
	f.join(mem(3, "b"), s, StatusDone)
	f.join(mem(4, "b"), s, StatusDone)
	if lr := f.tab.Lookup(5, "b", s, true); lr.Status != StatusFull || !lr.HasInvite || lr.Slots.FilledPub != 4 {
		t.Fatalf("invited Lookup on full room = %+v, want StatusFull + HasInvite", lr)
	}
}

func TestSearchRewritesLiveRecordSlotCounts(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})
	s1 := sidOf(1)
	rawRec, err := wire.EncodeRecord(map[string]string{
		"open_public":    "3",
		"open_private":   "2",
		"filled_public":  "0",
		"filled_private": "0",
		"mode":           "ranked",
	})
	if err != nil {
		t.Fatalf("EncodeRecord: %v", err)
	}
	if _, st := f.tab.Create(mem(1, "b"), "a1", s1, 3, 2, nil, rawRec, []byte("qos1")); st != StatusDone {
		t.Fatalf("Create s1: %d", st)
	}

	checkRec := func(b []byte, wantOpenPub, wantOpenPriv, wantFilledPub, wantFilledPriv string) {
		t.Helper()
		rec, err := wire.DecodeRecord(b)
		if err != nil {
			t.Fatalf("DecodeRecord: %v", err)
		}
		if rec["open_public"] != wantOpenPub || rec["open_private"] != wantOpenPriv ||
			rec["filled_public"] != wantFilledPub || rec["filled_private"] != wantFilledPriv ||
			rec["mode"] != "ranked" {
			t.Fatalf("rewritten record = %v, want open_pub=%s open_priv=%s filled_pub=%s filled_priv=%s mode=ranked",
				rec, wantOpenPub, wantOpenPriv, wantFilledPub, wantFilledPriv)
		}
	}

	// Host alone: 1/3 pub, 0/2 priv -> open_public=2, open_private=2, filled_public=1, filled_private=0.
	ls := f.listed(9, "b")
	if len(ls) != 1 {
		t.Fatalf("Search = %d rooms, want 1", len(ls))
	}
	checkRec(ls[0].Record, "2", "2", "1", "0")

	// P2 joins public -> 2/3 pub, 0/2 priv.
	f.join(mem(2, "b"), s1, StatusDone)
	ls = f.listed(9, "b")
	checkRec(ls[0].Record, "1", "2", "2", "0")

	// P3 invited and joins private -> 2/3 pub, 1/2 priv.
	if _, st := f.tab.Invite(1, "p1", 3, s1); st != StatusDone {
		t.Fatalf("Invite P3: %d", st)
	}
	f.join(mem(3, "b"), s1, StatusDone)
	ls = f.listed(9, "b")
	checkRec(ls[0].Record, "1", "1", "2", "1")
	lr := f.tab.Lookup(9, "b", s1, false)
	if lr.Status != StatusDone {
		t.Fatalf("Lookup: %d", lr.Status)
	}
	checkRec(lr.Listing.Record, "1", "1", "2", "1")

	// Non-record dummy bytes in a second room are preserved unchanged and copied.
	s2 := sidOf(2)
	if _, st := f.tab.Create(mem(10, "b"), "a10", s2, 3, 0, nil, []byte("dummy-raw-record"), nil); st != StatusDone {
		t.Fatalf("Create s2: %d", st)
	}
	ls = f.listed(9, "b")
	if len(ls) != 2 || !bytes.Equal(ls[1].Record, []byte("dummy-raw-record")) {
		t.Fatalf("dummy record = %q, want dummy-raw-record", ls[1].Record)
	}
}

func TestSlotClampingPreservesPrivateSlots(t *testing.T) {
	f := newFixture(t, Config{Cap: 6})

	// pub=6, priv=2 under Cap=6 -> privSlots=2 preserved, pubSlots=4, effectiveCap=6.
	s1 := sidOf(1)
	f.create(mem(1, "b"), s1, 6, 2)
	info, ok := f.tab.PlayerRoom(1)
	if !ok || info.PubSlots != 4 || info.PrivSlots != 2 || info.EffectiveCap != 6 || info.FilledPub != 1 || info.FilledPriv != 0 {
		t.Fatalf("clamped (6,2) cap 6 = (%+v, %v), want pub 1/4 priv 0/2 cap 6", info, ok)
	}
	// 3 more uninvited joiners fill the 4 public slots; 5th uninvited is refused; 2 invited take private slots.
	f.join(mem(2, "b"), s1, StatusDone)
	f.join(mem(3, "b"), s1, StatusDone)
	f.join(mem(4, "b"), s1, StatusDone)
	f.join(mem(5, "b"), s1, StatusFull)
	if _, st := f.tab.Invite(1, "p1", 5, s1); st != StatusDone {
		t.Fatalf("Invite P5: %d", st)
	}
	f.join(mem(5, "b"), s1, StatusDone)
	if _, st := f.tab.Invite(1, "p1", 6, s1); st != StatusDone {
		t.Fatalf("Invite P6: %d", st)
	}
	f.join(mem(6, "b"), s1, StatusDone)
	if info, _ := f.tab.PlayerRoom(1); info.FilledPub != 4 || info.FilledPriv != 2 {
		t.Fatalf("full clamped room = %+v, want 4 pub / 2 priv", info)
	}

	// priv > Cap: pub=2, priv=8 under Cap=6 -> one public slot stays, privSlots=5, host in SlotPublic.
	s2 := sidOf(2)
	f.create(mem(10, "b"), s2, 2, 8)
	if info, _ := f.tab.PlayerRoom(10); info.PubSlots != 1 || info.PrivSlots != 5 || info.EffectiveCap != 6 || info.FilledPub != 1 || info.FilledPriv != 0 {
		t.Fatalf("clamped (2,8) cap 6 = %+v, want pub 1/1 priv 0/5 cap 6", info)
	}

	// pub=0, priv=0 fallback -> pubSlots=Cap (6), privSlots=0, host in SlotPublic.
	s3 := sidOf(3)
	f.create(mem(20, "b"), s3, 0, 0)
	if info, _ := f.tab.PlayerRoom(20); info.PubSlots != 6 || info.PrivSlots != 0 || info.EffectiveCap != 6 || info.FilledPub != 1 || info.FilledPriv != 0 {
		t.Fatalf("fallback (0,0) cap 6 = %+v, want pub 1/6 priv 0/0 cap 6", info)
	}
}

func mustEncodeRecord(t *testing.T, m map[string]string) []byte {
	t.Helper()
	b, err := wire.EncodeRecord(m)
	if err != nil {
		t.Fatalf("EncodeRecord(%v): %v", m, err)
	}
	return b
}

func mustDecodeRecord(t *testing.T, b []byte) map[string]string {
	t.Helper()
	m, err := wire.DecodeRecord(b)
	if err != nil {
		t.Fatalf("DecodeRecord(%x): %v", b, err)
	}
	return m
}

func TestCreateWhyMaxPingValidationAndOmitZero(t *testing.T) {
	f := newFixture(t, Config{Cap: 4, MaxRooms: 16, MaxPerAddr: 16})

	// Allowed values: absent, "0", "50", "100", "150", "200".
	cases := []struct {
		name    string
		rec     map[string]string
		wantKey string
		wantHas bool
		wantCap uint16
	}{
		{"absent", map[string]string{"mode": "ranked"}, "", false, 0},
		{"zero", map[string]string{"rpo_max_ping": "0", "mode": "ranked"}, "", false, 0},
		{"50", map[string]string{"rpo_max_ping": "50"}, "50", true, 50},
		{"100", map[string]string{"rpo_max_ping": "100"}, "100", true, 100},
		{"150", map[string]string{"rpo_max_ping": "150"}, "150", true, 150},
		{"200", map[string]string{"rpo_max_ping": "200"}, "200", true, 200},
	}
	for i, tc := range cases {
		sid := sidOf(byte(i + 1))
		host := mem(uint32(i+1), "b")
		_, st, why := f.tab.CreateWhy(host, "a-"+tc.name, sid, 4, 0, nil, mustEncodeRecord(t, tc.rec), []byte("q"))
		if st != StatusDone || why != "" {
			t.Fatalf("%s: CreateWhy = (%d, %q), want (0, \"\")", tc.name, st, why)
		}
		lr := f.tab.Lookup(99, "b", sid, false)
		if lr.Status != StatusDone {
			t.Fatalf("%s: Lookup status %d", tc.name, lr.Status)
		}
		dec := mustDecodeRecord(t, lr.Listing.Record)
		got, has := dec["rpo_max_ping"]
		if has != tc.wantHas || got != tc.wantKey {
			t.Fatalf("%s: Lookup record rpo_max_ping = (%q, %v), want (%q, %v)", tc.name, got, has, tc.wantKey, tc.wantHas)
		}
		maxPing, hostNum, bypass, pst := f.tab.ProbeTarget(sid, 99)
		if pst != StatusDone || hostNum != host.Number || maxPing != tc.wantCap || bypass != (tc.wantCap == 0) {
			t.Fatalf("%s: ProbeTarget = (%d, %d, %v, %d), want (%d, %d, %v, 0)",
				tc.name, maxPing, hostNum, bypass, pst, tc.wantCap, host.Number, tc.wantCap == 0)
		}
	}

	// Rejected values.
	for i, bad := range []string{"250", "75", "050", "00", "-50", "abc", "", " 50", "50 "} {
		sid := sidOf(byte(50 + i))
		host := mem(uint32(50+i), "b")
		_, st, why := f.tab.CreateWhy(host, "bad-"+string(rune('a'+i)), sid, 4, 0, nil,
			mustEncodeRecord(t, map[string]string{"rpo_max_ping": bad}), nil)
		if st != StatusRefused || why != CauseMaxPing {
			t.Fatalf("bad %q: CreateWhy = (%d, %q), want (%d, %q)", bad, st, why, StatusRefused, CauseMaxPing)
		}
	}
}

func TestClaimWhyPreservesMaxPingAndProbeTargetFollowsNewHost(t *testing.T) {
	f := newFixture(t, Config{Cap: 4})
	s := sidOf(7)
	h1 := mem(1, "b")
	h2 := mem(2, "b")

	// Create with max ping 100.
	origTok, st, why := f.tab.CreateWhy(h1, "a1", s, 4, 0, nil, mustEncodeRecord(t, map[string]string{"rpo_max_ping": "100", "map": "1"}), []byte("q1"))
	if st != StatusDone || why != "" {
		t.Fatalf("CreateWhy: (%d, %q)", st, why)
	}
	f.join(h2, s, StatusDone)

	// Host 1 leaves -> hostAbsent: ProbeTarget bypasses.
	st, _, _ = f.tab.Delete(h1.Number, s)
	if st != StatusDone {
		t.Fatalf("Delete host: %d", st)
	}
	maxPing, hostNum, bypass, pst := f.tab.ProbeTarget(s, 3)
	if pst != StatusDone || !bypass || maxPing != 0 || hostNum != 0 {
		t.Fatalf("hostAbsent ProbeTarget = (%d, %d, %v, %d), want (0, 0, true, 0)", maxPing, hostNum, bypass, pst)
	}

	// Host 2 claims with a record that tries to override/drop rpo_max_ping (even invalid "250").
	claimTok, st, why := f.tab.ClaimWhy(h2, "a2", s, 4, 0, mustEncodeRecord(t, map[string]string{"rpo_max_ping": "250", "map": "2"}), []byte("q2"))
	if st != StatusDone || why != "" || claimTok != origTok {
		t.Fatalf("ClaimWhy: (%x, %d, %q), want origTok %x", claimTok, st, why, origTok)
	}
	// ROOM_LIST and ROOM_LOOKUP must advertise the inherited "100" cap.
	ls := f.listed(3, "b")
	if len(ls) != 1 {
		t.Fatalf("Search after ClaimWhy: %d rooms, want 1", len(ls))
	}
	dec := mustDecodeRecord(t, ls[0].Record)
	if dec["rpo_max_ping"] != "100" || dec["map"] != "2" {
		t.Fatalf("Search record after ClaimWhy = %v, want rpo_max_ping=100 map=2", dec)
	}
	lr := f.tab.Lookup(3, "b", s, false)
	if lr.Status != StatusDone || mustDecodeRecord(t, lr.Listing.Record)["rpo_max_ping"] != "100" {
		t.Fatalf("Lookup after ClaimWhy = %+v", lr)
	}
	// ProbeTarget must now target host 2 with original cap 100.
	maxPing, hostNum, bypass, pst = f.tab.ProbeTarget(s, 3)
	if pst != StatusDone || bypass || maxPing != 100 || hostNum != h2.Number {
		t.Fatalf("after ClaimWhy ProbeTarget = (%d, %d, %v, %d), want (100, %d, false, 0)", maxPing, hostNum, bypass, pst, h2.Number)
	}

	// Also claiming with empty record on a ping-capped room still injects rpo_max_ping.
	st, _, _ = f.tab.Delete(h2.Number, s)
	if st != StatusDone {
		t.Fatalf("pre-second-claim Delete: %d", st)
	}
	// Need a third member to keep room alive during second migration.
	s2 := sidOf(8)
	f.tab.CreateWhy(mem(10, "b"), "a10", s2, 4, 0, nil, mustEncodeRecord(t, map[string]string{"rpo_max_ping": "50"}), nil)
	f.join(mem(11, "b"), s2, StatusDone)
	f.tab.Delete(10, s2)
	if _, st, why := f.tab.ClaimWhy(mem(11, "b"), "a11", s2, 4, 0, nil, nil); st != StatusDone || why != "" {
		t.Fatalf("ClaimWhy empty record: (%d, %q)", st, why)
	}
	dec2 := mustDecodeRecord(t, f.listed(99, "b")[0].Record)
	if dec2["rpo_max_ping"] != "50" {
		t.Fatalf("empty claim record rpo_max_ping = %q, want 50", dec2["rpo_max_ping"])
	}

	// Claiming a maxPingMs=0 room strips any spoofed rpo_max_ping in RoomClaim.Record.
	s3 := sidOf(9)
	f.tab.CreateWhy(mem(20, "b"), "a20", s3, 4, 0, nil, mustEncodeRecord(t, map[string]string{"mode": "free"}), nil)
	f.join(mem(21, "b"), s3, StatusDone)
	f.tab.Delete(20, s3)
	if _, st, why := f.tab.ClaimWhy(mem(21, "b"), "a21", s3, 4, 0, mustEncodeRecord(t, map[string]string{"rpo_max_ping": "200"}), nil); st != StatusDone || why != "" {
		t.Fatalf("ClaimWhy uncapped: (%d, %q)", st, why)
	}
	lr3 := f.tab.Lookup(99, "b", s3, false)
	if _, has := mustDecodeRecord(t, lr3.Listing.Record)["rpo_max_ping"]; has {
		t.Fatalf("uncapped room gained rpo_max_ping after ClaimWhy")
	}
}

func TestProbeTargetInviteBypassAndJoinBypass(t *testing.T) {
	f := newFixture(t, Config{Cap: 4})
	s := sidOf(12)
	h := mem(1, "b")
	f.tab.CreateWhy(h, "a1", s, 2, 1, nil, mustEncodeRecord(t, map[string]string{"rpo_max_ping": "150"}), nil)

	// Uninvited player requires probe.
	maxPing, hostNum, bypass, pst := f.tab.ProbeTarget(s, 2)
	if pst != StatusDone || bypass || maxPing != 150 || hostNum != 1 {
		t.Fatalf("uninvited ProbeTarget = (%d, %d, %v, %d), want (150, 1, false, 0)", maxPing, hostNum, bypass, pst)
	}
	if _, st, _ := f.tab.JoinBypass(mem(2, "b"), s); st != StatusProbeRequired {
		t.Fatalf("uninvited JoinBypass = %d, want StatusProbeRequired (12)", st)
	}
	// Wrong build still returns StatusRefused, not StatusProbeRequired.
	if _, st, _ := f.tab.JoinBypass(mem(2, "other"), s); st != StatusRefused {
		t.Fatalf("wrong build JoinBypass = %d, want StatusRefused (2)", st)
	}

	// Invited friend bypasses probe and joins immediately.
	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusDone {
		t.Fatalf("Invite: %d", st)
	}
	maxPing, hostNum, bypass, pst = f.tab.ProbeTarget(s, 2)
	if pst != StatusDone || !bypass || maxPing != 0 || hostNum != 1 {
		t.Fatalf("invited ProbeTarget = (%d, %d, %v, %d), want (0, 1, true, 0)", maxPing, hostNum, bypass, pst)
	}
	if _, st, _ := f.tab.JoinBypass(mem(2, "b"), s); st != StatusDone {
		t.Fatalf("invited JoinBypass = %d, want StatusDone (0)", st)
	}

	// Expired invite no longer bypasses.
	if _, st := f.tab.Invite(1, "p1", 3, s); st != StatusDone {
		t.Fatalf("Invite 3: %d", st)
	}
	f.clk.advance(InviteTTL)
	maxPing, _, bypass, pst = f.tab.ProbeTarget(s, 3)
	if pst != StatusDone || bypass || maxPing != 150 {
		t.Fatalf("expired invite ProbeTarget = (%d, %v, %d), want (150, false, 0)", maxPing, bypass, pst)
	}
	// Unknown room returns StatusNoRoom.
	if _, _, _, pst := f.tab.ProbeTarget(sidOf(99), 3); pst != StatusNoRoom {
		t.Fatalf("unknown ProbeTarget status = %d, want StatusNoRoom (3)", pst)
	}
}

// The game's Create Lobby page offers 2 to 16 players and any part of them as friend slots, the live server's cap is 6.
// A host who asked for a public slot keeps at least one, so Search lists the room; one who asked for none gets none.
func TestClampSlotsKeepsAPublicSlot(t *testing.T) {
	for _, c := range []struct{ pub, priv, cap, wantPub, wantPriv, wantCap int }{
		{2, 6, 6, 1, 5, 6},  // the private slots alone reach the cap
		{1, 15, 6, 1, 5, 6}, // and pass it
		{10, 6, 6, 1, 5, 6},
		{3, 5, 6, 1, 5, 6}, // one below the cap: one public slot was left anyway
		{4, 4, 6, 2, 4, 6},
		{0, 6, 6, 0, 6, 6}, // none asked, none made
		{0, 16, 6, 0, 6, 6},
		{16, 0, 6, 6, 0, 6},
		{1, 5, 6, 1, 5, 6}, // fits: unchanged
		{1, 1, 1, 1, 0, 1}, // a cap of 1 is the host alone
	} {
		pub, priv, ecap := clampSlots(uint8(c.pub), uint8(c.priv), c.cap)
		if int(pub) != c.wantPub || int(priv) != c.wantPriv || int(ecap) != c.wantCap {
			t.Errorf("clampSlots(%d, %d, %d) = %d, %d, %d, want %d, %d, %d", c.pub, c.priv, c.cap, pub, priv, ecap, c.wantPub, c.wantPriv, c.wantCap)
		}
	}

	// Made and claimed alike: listed, its one public slot the host's own, the private ones for invited players only.
	f := newFixture(t, Config{Cap: 6})
	s := sidOf(1)
	f.create(mem(1, "b"), s, 2, 8)
	f.wantOrder("made with 2 public and 8 private slots", 9, 25, 1)
	f.join(mem(9, "b"), s, StatusFull)
	if _, st := f.tab.Invite(1, "p1", 2, s); st != StatusDone {
		t.Fatalf("Invite: status %d", st)
	}
	f.join(mem(2, "b"), s, StatusDone)
	f.tab.Delete(1, s)
	if _, st := f.tab.Claim(mem(2, "b"), "a2", s, 2, 8, nil, nil); st != StatusDone {
		t.Fatalf("Claim: status %d", st)
	}
	f.wantOrder("claimed with 2 public and 8 private slots", 9, 25, 1)
}

func TestJoinWithToken(t *testing.T) {
	f := newFixture(t, Config{Cap: 4})
	s := sidOf(20)
	tok, st, _ := f.tab.CreateWhy(mem(1, "b"), "a1", s, 1, 1, nil, mustEncodeRecord(t, map[string]string{"rpo_max_ping": "50"}), nil)
	if st != StatusDone {
		t.Fatalf("CreateWhy: %d", st)
	}
	// Wrong token refused.
	badTok := tok
	badTok[0] ^= 0xFF
	if gotTok, st, v := f.tab.JoinWithToken(mem(2, "b"), s, badTok); st != StatusRefused || v != 0 || gotTok != ([16]byte{}) {
		t.Fatalf("JoinWithToken wrong token = (%x, %d, %d), want (0, 2, 0)", gotTok, st, v)
	}
	// Correct token joins ping-capped room even into private slot (public slot 1/1 is full by host).
	gotTok, st, v := f.tab.JoinWithToken(mem(2, "b"), s, tok)
	if st != StatusDone || gotTok != tok || v == 0 {
		t.Fatalf("JoinWithToken right token = (%x, %d, %d), want (%x, 0, >0)", gotTok, st, v, tok)
	}
	// Already in room refused.
	if _, st, _ := f.tab.JoinWithToken(mem(2, "b"), s, tok); st != StatusInRoom {
		t.Fatalf("JoinWithToken in room = %d, want 5", st)
	}
	// Wrong build refused.
	if _, st, _ := f.tab.JoinWithToken(mem(3, "other"), s, tok); st != StatusRefused {
		t.Fatalf("JoinWithToken wrong build = %d, want 2", st)
	}
	// Host absent returns StatusNoRoom.
	f.tab.Delete(1, s)
	if _, st, _ := f.tab.JoinWithToken(mem(3, "b"), s, tok); st != StatusNoRoom {
		t.Fatalf("JoinWithToken hostAbsent = %d, want 3", st)
	}
}

func TestSetConnTypeNotifiesWithUpdatedConnType(t *testing.T) {
	f := newFixture(t, Config{Cap: 4})
	s := sidOf(30)
	h := mem(1, "b")
	h.ConnType = wire.ConnWired
	f.create(h, s, 4, 0)
	j := mem(2, "b")
	j.ConnType = wire.ConnUnknown
	f.join(j, s, StatusDone)

	before := f.rec.last(t)
	if before.Members[0].ConnType != wire.ConnWired || before.Members[1].ConnType != wire.ConnUnknown {
		t.Fatalf("initial conn types = %d, %d", before.Members[0].ConnType, before.Members[1].ConnType)
	}
	if ok := f.tab.SetConnType(99, wire.ConnWifi); ok {
		t.Fatalf("SetConnType non-member returned true")
	}
	if ok := f.tab.SetConnType(2, wire.ConnUnknown); ok {
		t.Fatalf("SetConnType unchanged returned true")
	}
	if ok := f.tab.SetConnType(2, wire.ConnWifi); !ok {
		t.Fatalf("SetConnType changed returned false")
	}
	after := f.rec.last(t)
	if after.Version <= before.Version {
		t.Fatalf("SetConnType did not advance Version: %d <= %d", after.Version, before.Version)
	}
	if !after.Members[0].Host || after.Members[0].ConnType != wire.ConnWired ||
		after.Members[1].Host || after.Members[1].ConnType != wire.ConnWifi {
		t.Fatalf("after SetConnType members = %+v", after.Members)
	}
}

func TestCreateWhyAlpha152ValidationAndCanonicalization(t *testing.T) {
	f := newFixture(t, Config{Cap: 4, MaxRooms: 16, MaxPerAddr: 16})

	cases := []struct {
		name      string
		rec       map[string]string
		wantAlpha bool
		wantHas   bool
		wantVal   string
	}{
		{"absent", map[string]string{"mode": "ranked"}, false, false, ""},
		{"zero", map[string]string{"rpo_alpha152": "0", "mode": "ranked"}, false, false, ""},
		{"one", map[string]string{"rpo_alpha152": "1", "mode": "ranked"}, true, true, "1"},
		{"one_with_max_ping", map[string]string{"rpo_alpha152": "1", "rpo_max_ping": "100"}, true, true, "1"},
	}
	for i, tc := range cases {
		sid := sidOf(byte(i + 1))
		host := mem(uint32(i+1), "b")
		_, st, why := f.tab.CreateWhy(host, "a-"+tc.name, sid, 4, 0, nil, mustEncodeRecord(t, tc.rec), []byte("q"))
		if st != StatusDone || why != "" {
			t.Fatalf("%s: CreateWhy = (%d, %q), want (0, \"\")", tc.name, st, why)
		}
		if got := f.tab.IsAlpha152(sid); got != tc.wantAlpha {
			t.Fatalf("%s: IsAlpha152 = %v, want %v", tc.name, got, tc.wantAlpha)
		}
		lr := f.tab.Lookup(99, "b", sid, false)
		if lr.Status != StatusDone {
			t.Fatalf("%s: Lookup status %d", tc.name, lr.Status)
		}
		dec := mustDecodeRecord(t, lr.Listing.Record)
		gotVal, has := dec["rpo_alpha152"]
		if has != tc.wantHas || gotVal != tc.wantVal {
			t.Fatalf("%s: Lookup rpo_alpha152 = (%q, %v), want (%q, %v)", tc.name, gotVal, has, tc.wantVal, tc.wantHas)
		}
		if tc.name == "one_with_max_ping" && dec["rpo_max_ping"] != "100" {
			t.Fatalf("%s: Lookup rpo_max_ping = %q, want 100", tc.name, dec["rpo_max_ping"])
		}
	}

	if f.tab.IsAlpha152(sidOf(99)) {
		t.Fatalf("IsAlpha152(unknown) = true, want false")
	}

	for i, bad := range []string{"2", "true", "01", "", " 1", "1 ", "-1", "yes"} {
		sid := sidOf(byte(50 + i))
		host := mem(uint32(50+i), "b")
		_, st, why := f.tab.CreateWhy(host, "bad-"+string(rune('a'+i)), sid, 4, 0, nil,
			mustEncodeRecord(t, map[string]string{"rpo_alpha152": bad}), nil)
		if st != StatusRefused || why != CauseAlpha152 {
			t.Fatalf("bad %q: CreateWhy = (%d, %q), want (%d, %q)", bad, st, why, StatusRefused, CauseAlpha152)
		}
	}
}

func TestClaimWhyPreservesAlpha152(t *testing.T) {
	f := newFixture(t, Config{Cap: 4})
	s := sidOf(40)
	h1 := mem(1, "b")
	h2 := mem(2, "b")

	origTok, st, why := f.tab.CreateWhy(h1, "a1", s, 4, 0, nil,
		mustEncodeRecord(t, map[string]string{"rpo_alpha152": "1", "rpo_max_ping": "100", "map": "1"}), []byte("q1"))
	if st != StatusDone || why != "" {
		t.Fatalf("CreateWhy: (%d, %q)", st, why)
	}
	f.join(h2, s, StatusDone)

	// Host 1 leaves -> hostAbsent; IsAlpha152 stays true.
	if st, _, _ := f.tab.Delete(h1.Number, s); st != StatusDone {
		t.Fatalf("Delete host: %d", st)
	}
	if !f.tab.IsAlpha152(s) {
		t.Fatalf("IsAlpha152 while hostAbsent = false, want true")
	}

	// Host 2 claims with a record attempting to clear or spoof rpo_alpha152.
	claimTok, st, why := f.tab.ClaimWhy(h2, "a2", s, 4, 0,
		mustEncodeRecord(t, map[string]string{"rpo_alpha152": "0", "map": "2"}), []byte("q2"))
	if st != StatusDone || why != "" || claimTok != origTok {
		t.Fatalf("ClaimWhy: (%x, %d, %q), want origTok %x", claimTok, st, why, origTok)
	}
	if !f.tab.IsAlpha152(s) {
		t.Fatalf("IsAlpha152 after ClaimWhy = false, want true")
	}
	dec := mustDecodeRecord(t, f.listed(9, "b")[0].Record)
	if dec["rpo_alpha152"] != "1" || dec["rpo_max_ping"] != "100" || dec["map"] != "2" {
		t.Fatalf("Search record after ClaimWhy = %v, want rpo_alpha152=1 rpo_max_ping=100 map=2", dec)
	}

	// Empty record on ClaimWhy still injects rpo_alpha152="1".
	s2 := sidOf(41)
	f.tab.CreateWhy(mem(10, "b"), "a10", s2, 4, 0, nil, mustEncodeRecord(t, map[string]string{"rpo_alpha152": "1"}), nil)
	f.join(mem(11, "b"), s2, StatusDone)
	f.tab.Delete(10, s2)
	if _, st, why := f.tab.ClaimWhy(mem(11, "b"), "a11", s2, 4, 0, nil, nil); st != StatusDone || why != "" {
		t.Fatalf("ClaimWhy empty record: (%d, %q)", st, why)
	}
	lr2 := f.tab.Lookup(9, "b", s2, false)
	if mustDecodeRecord(t, lr2.Listing.Record)["rpo_alpha152"] != "1" {
		t.Fatalf("empty claim record rpo_alpha152 = %v, want 1", mustDecodeRecord(t, lr2.Listing.Record))
	}

	// Non-Alpha room strips spoofed rpo_alpha152="1" on ClaimWhy.
	s3 := sidOf(42)
	f.tab.CreateWhy(mem(20, "b"), "a20", s3, 4, 0, nil, mustEncodeRecord(t, map[string]string{"mode": "free"}), nil)
	f.join(mem(21, "b"), s3, StatusDone)
	f.tab.Delete(20, s3)
	if _, st, why := f.tab.ClaimWhy(mem(21, "b"), "a21", s3, 4, 0, mustEncodeRecord(t, map[string]string{"rpo_alpha152": "1"}), nil); st != StatusDone || why != "" {
		t.Fatalf("ClaimWhy non-alpha: (%d, %q)", st, why)
	}
	if f.tab.IsAlpha152(s3) {
		t.Fatalf("non-alpha room gained IsAlpha152 after ClaimWhy")
	}
	lr3 := f.tab.Lookup(9, "b", s3, false)
	if _, has := mustDecodeRecord(t, lr3.Listing.Record)["rpo_alpha152"]; has {
		t.Fatalf("non-alpha room gained rpo_alpha152 in record after ClaimWhy")
	}
}

func TestSearchOrdersNonAlphaAheadOfAlpha152(t *testing.T) {
	f := newFixture(t, Config{Cap: 6, MaxRooms: 16, MaxPerAddr: 16})
	mk := func(id byte, build string, pub uint8, alpha bool) {
		t.Helper()
		rec := map[string]string{"mode": "ranked"}
		if alpha {
			rec["rpo_alpha152"] = "1"
		}
		if _, st, why := f.tab.CreateWhy(mem(uint32(id), build), "a-"+string(rune('0'+id)), sidOf(id), pub, 0, nil, mustEncodeRecord(t, rec), nil); st != StatusDone {
			t.Fatalf("CreateWhy %d: (%d, %q)", id, st, why)
		}
	}

	// Interleaved creation order across open/full and non-Alpha/Alpha-152:
	mk(1, "b", 3, true)  // open Alpha #1
	mk(2, "b", 1, false) // full non-Alpha #1
	mk(3, "b", 3, false) // open non-Alpha #1
	mk(4, "b", 1, true)  // full Alpha #1
	mk(5, "b", 3, true)  // open Alpha #2
	mk(6, "b", 3, false) // open non-Alpha #2
	mk(7, "b", 1, false) // full non-Alpha #2
	mk(8, "b", 1, true)  // full Alpha #2

	// Open non-Alpha (3, 6), open Alpha (1, 5), full non-Alpha (2, 7), full Alpha (4, 8).
	f.wantOrder("all rooms", 99, 25, 3, 6, 1, 5, 2, 7, 4, 8)
	f.wantOrder("max 3", 99, 3, 3, 6, 1)
	f.wantOrder("max 5", 99, 5, 3, 6, 1, 5, 2)

	// Older freeOnly client (0.4.45) omits full rooms and still puts non-Alpha ahead of Alpha.
	g := newFixture(t, Config{Cap: 6, MaxRooms: 16, MaxPerAddr: 16})
	mkOld := func(id byte, pub uint8, alpha bool) {
		rec := map[string]string{"mode": "ranked"}
		if alpha {
			rec["rpo_alpha152"] = "1"
		}
		if _, st, why := g.tab.CreateWhy(mem(uint32(id), "0.4.45"), "o-"+string(rune('0'+id)), sidOf(id), pub, 0, nil, mustEncodeRecord(t, rec), nil); st != StatusDone {
			t.Fatalf("CreateWhy old %d: (%d, %q)", id, st, why)
		}
	}
	mkOld(1, 3, true)
	mkOld(2, 1, false)
	mkOld(3, 3, false)
	mkOld(4, 1, true)
	mkOld(5, 3, true)
	mkOld(6, 3, false)
	var got []byte
	for _, l := range g.tab.Search(99, "0.4.45", 25) {
		got = append(got, l.Sid[0])
	}
	if !bytes.Equal(got, []byte{3, 6, 1, 5}) {
		t.Fatalf("0.4.45 Search order = %v, want [3 6 1 5]", got)
	}
}

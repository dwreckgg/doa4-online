package reqside

// The disconnect penalty as players meet it (0.4.46 review, B1), and what the
// match table is told about seats: every case here runs over real sessions.

import (
	"slices"
	"sync"
	"testing"
	"time"

	"d4ro/internal/matches"
	"d4ro/internal/rooms"
	"d4ro/internal/wire"
)

// nextType returns c's next frame of type typ, skipping others (MEMBERS,
// presence and settlement pushes come in between).
func nextType(c *sclient, typ uint8) wire.Frame {
	c.t.Helper()
	for i := 0; i < 64; i++ {
		if f := c.next(); f.Type == typ {
			return f
		}
	}
	c.t.Fatalf("no frame of type %d within 64 frames", typ)
	return wire.Frame{}
}

// fight is a host and a joiner in sidA with a confirmed match of theirs.
type fight struct {
	se   *senv
	a, b *sclient // host, joiner
	tok  [16]byte
}

func newFight(t *testing.T, mod func(*ServeConfig)) *fight {
	t.Helper()
	se := newServeEnv(t, mod)
	f := &fight{se: se, a: se.signIn("KASUMI", 0x10, signOpt{}), b: se.signIn("HAYATE", 0x20, signOpt{})}
	f.tok = f.a.create(sidA)
	if rj := f.b.join(sidA); rj.Status != 0 {
		t.Fatalf("join: %+v", rj)
	}
	members(t, f.a.next())
	f.start(f.a, 1)
	f.start(f.b, 1)
	return f
}

func (f *fight) start(c *sclient, seq uint32) {
	f.se.t.Helper()
	req := c.send(wire.TypeMatchStart, wire.MatchStart{Sid: sidA, MatchSeq: seq, Track: 1, Mode: matches.ModeSingle,
		Rounds: 2, TeamA: []uint64{f.a.w.Xuid}, TeamB: []uint64{f.b.w.Xuid}}.Marshal())
	if st := ack(f.se.t, nextType(c, wire.TypeAck), req); st != StatusOk {
		f.se.t.Fatalf("MATCH_START of %s: status %d", c.srvEnd.name, st)
	}
}

// result sends c's MATCH_RESULT and returns the ACK status.
func (f *fight) result(c *sclient, seq uint32, outcome uint8) uint8 {
	f.se.t.Helper()
	req := c.send(wire.TypeMatchResult, wire.MatchResult{Sid: sidA, MatchSeq: seq, Outcome: outcome}.Marshal())
	return ack(f.se.t, nextType(c, wire.TypeAck), req)
}

func (f *fight) settled(c *sclient) wire.MatchSettled {
	f.se.t.Helper()
	m, err := wire.UnmarshalMatchSettled(nextType(c, wire.TypeMatchSettled).Body)
	if err != nil {
		f.se.t.Fatal(err)
	}
	return m
}

// gp returns a player's stored GP and win streak on track 1.
func (f *fight) gp(c *sclient) (int64, uint32) {
	f.se.t.Helper()
	p, err := f.se.st.InspectPlayer(c.w.Number)
	if err != nil {
		f.se.t.Fatal(err)
	}
	return p.Gp0f, p.WinStreak0f
}

func (f *fight) drop(c *sclient) {
	f.se.t.Helper()
	c.conn.Close()
	if n := <-f.se.ended; n != c.w.Number {
		f.se.t.Fatalf("session end of %d, want %d", n, c.w.Number)
	}
}

// pass moves the clock second by second, so every expiry tick runs.
func (f *fight) pass(seconds int) {
	f.se.t.Helper()
	for i := 0; i < seconds; i++ {
		f.se.advance(time.Second)
	}
}

func (f *fight) wantForfeits(what string, n int) {
	f.se.t.Helper()
	if got := f.se.log.get("match_forfeits"); got != n {
		f.se.t.Fatalf("%s: match_forfeits = %d, want %d", what, got, n)
	}
}

// (a) of the finding, the joiner: his connection drops during the fight, he
// signs in again within the 5 s his seat is held, and the result counts.
func TestMatchJoinerBackInHeldSeatIsNotPenalised(t *testing.T) {
	f := newFight(t, nil)
	f.drop(f.b)
	f.pass(3)
	b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
	f.pass(40)
	f.wantForfeits("back in the held seat", 0)

	if st := f.result(f.a, 1, wire.MatchOutcomeTeamBWin); st != StatusOk {
		t.Fatalf("host's result: status %d", st)
	}
	if st := f.result(b2, 1, wire.MatchOutcomeTeamBWin); st != StatusOk {
		t.Fatalf("joiner's result: status %d", st)
	}
	if m := f.settled(b2); m.Status != wire.MatchStatusSettled || m.GpDelta != 100 {
		t.Fatalf("joiner's MATCH_SETTLED = %+v, want +100", m)
	}
}

// The joiner whose seat was given up after 5 s and who comes back with
// ROOM_REJOIN (what the released client sends) at 9 s.
func TestMatchJoinerRejoinInGraceIsNotPenalised(t *testing.T) {
	f := newFight(t, nil)
	f.drop(f.b)
	f.pass(9)
	if _, in := f.se.srv.rooms.RoomOf(f.b.w.Number); in {
		t.Fatal("the seat is still held at 9 s: the test does not reach the re-join")
	}
	b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
	req := b2.send(wire.TypeRoomRejoin, wire.RoomRejoin{Sid: sidA, Token: f.tok}.Marshal())
	if rj, err := wire.UnmarshalRoomJoined(nextType(b2, wire.TypeRoomJoined).Body); err != nil || rj.Req != req || rj.Status != 0 {
		t.Fatalf("ROOM_REJOIN = (%+v, %v)", rj, err)
	}
	f.pass(40)
	f.wantForfeits("re-joined at 9 s", 0)

	// He leaves again, for good this time.
	f.drop(b2)
	f.pass(14)
	f.wantForfeits("14 s after the second drop", 0)
	f.pass(2)
	f.wantForfeits("16 s after the second drop, nobody claims", 0)
	if gp, streak := f.gp(f.b); gp != 10_000 || streak != 0 {
		t.Fatalf("the one who dropped holds %d GP, streak %d, want 10000 and 0", gp, streak)
	}
	if gp, _ := f.gp(f.a); gp != 10_000 {
		t.Fatalf("the one who stayed holds %d GP, want 10000", gp)
	}
}

// The released client signs in again 1, 3, 7 and 15 s after the loss. His seat
// goes at 5 s, so the opponent's game ends the fight and claims that he left;
// back at the fourth attempt he pays nothing.
func TestMatchFourthReconnectAttemptIsInTime(t *testing.T) {
	f := newFight(t, nil)
	f.drop(f.b)
	f.pass(7)
	f.result(f.a, 1, wire.MatchOutcomeForfeitByOther)
	f.pass(9)
	b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
	b2.send(wire.TypeRoomRejoin, wire.RoomRejoin{Sid: sidA, Token: f.tok}.Marshal())
	if rj, err := wire.UnmarshalRoomJoined(nextType(b2, wire.TypeRoomJoined).Body); err != nil || rj.Status != 0 {
		t.Fatalf("ROOM_REJOIN = (%+v, %v)", rj, err)
	}
	f.pass(40)
	f.wantForfeits("back at 16 s", 0)

	// The same without coming back is the pulled cable.
	f = newFight(t, nil)
	f.drop(f.b)
	f.pass(7)
	f.result(f.a, 1, wire.MatchOutcomeForfeitByOther)
	f.pass(12)
	f.wantForfeits("19 s", 0)
	f.pass(2)
	f.wantForfeits("21 s", 1)
	if gp, streak := f.gp(f.b); gp != 9600 || streak != 0 {
		t.Fatalf("the one who pulled the cable holds %d GP, streak %d, want 9600 and 0", gp, streak)
	}
	if gp, _ := f.gp(f.a); gp != 10_000 {
		t.Fatalf("the one who stayed holds %d GP, want 10000", gp)
	}
}

// He was back in time after the opponent's claim, or just before it, stays in
// the lobby for a while, and then leaves it or closes the game as everybody does.
func TestMatchReturnAfterAClaimIsFree(t *testing.T) {
	for _, claimFirst := range []bool{true, false} {
		for _, leaves := range []bool{true, false} {
			f := newFight(t, nil)
			f.drop(f.b)
			f.pass(6)
			if claimFirst {
				f.result(f.a, 1, wire.MatchOutcomeForfeitByOther)
			}
			f.pass(1)
			b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
			b2.send(wire.TypeRoomRejoin, wire.RoomRejoin{Sid: sidA, Token: f.tok}.Marshal())
			if rj, err := wire.UnmarshalRoomJoined(nextType(b2, wire.TypeRoomJoined).Body); err != nil || rj.Status != 0 {
				t.Fatalf("ROOM_REJOIN = (%+v, %v)", rj, err)
			}
			f.pass(1)
			if !claimFirst {
				f.result(f.a, 1, wire.MatchOutcomeForfeitByOther)
			}
			f.pass(1)
			if m := f.settled(b2); m.Status != wire.MatchStatusTimeout || m.GpDelta != 0 || m.NewGp != 10_000 {
				t.Fatalf("claim first %v: MATCH_SETTLED = %+v, want a no-op a second later", claimFirst, m)
			}
			f.pass(40)
			if leaves {
				f.leave(b2)
			} else {
				f.drop(b2)
			}
			f.pass(30)
			f.wantForfeits("back at 7 s, gone at 50 s", 0)
			if gp, _ := f.gp(f.b); gp != 10_000 {
				t.Fatalf("claim first %v, leaves %v: he holds %d GP, want 10000", claimFirst, leaves, gp)
			}
		}
	}
}

// The server hears nobody for half a minute, its own network being down: the
// host is evicted, nobody reports anything, nobody pays.
func TestMatchDeafServerChargesNobody(t *testing.T) {
	f := newFight(t, func(c *ServeConfig) { c.Rooms.Expiry = 15 * time.Second })
	f.pass(50)
	f.wantForfeits("50 s of silence", 0)
	for _, c := range []*sclient{f.a, f.b} {
		if gp, _ := f.gp(c); gp != 10_000 {
			t.Fatalf("%s holds %d GP, want 10000", c.srvEnd.name, gp)
		}
	}
}

// The host keeps his seat while he is away, so signing in again is enough.
func TestMatchHostBackInGraceIsNotPenalised(t *testing.T) {
	f := newFight(t, nil)
	f.drop(f.a)
	f.pass(10)
	a2 := f.se.signIn("KASUMI", 0x11, signOpt{player: f.a.player})
	f.pass(40)
	f.wantForfeits("host back at 10 s", 0)
	f.result(a2, 1, wire.MatchOutcomeTeamAWin)
	f.result(f.b, 1, wire.MatchOutcomeTeamAWin)
	if m := f.settled(a2); m.Status != wire.MatchStatusSettled || m.GpDelta != 100 {
		t.Fatalf("host's MATCH_SETTLED = %+v, want +100", m)
	}
}

// A second sign-in replaces the session the server still thinks is alive (the
// client noticed the dead connection first). The host never lost his seat; the
// joiner did, and takes it again.
func TestMatchReplacedSessionIsNotPenalised(t *testing.T) {
	f := newFight(t, nil)
	a2 := f.se.signIn("KASUMI", 0x11, signOpt{player: f.a.player})
	b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
	if rj := b2.join(sidA); rj.Status != 0 {
		t.Fatalf("joiner's re-join: %+v", rj)
	}
	f.pass(40)
	f.wantForfeits("both replaced", 0)
	f.result(a2, 1, wire.MatchOutcomeTeamAWin)
	f.result(b2, 1, wire.MatchOutcomeTeamAWin)
	if m := f.settled(b2); m.Status != wire.MatchStatusSettled {
		t.Fatalf("joiner's MATCH_SETTLED = %+v, want settled", m)
	}
}

// The end of the old session handled after the new one registered (they run on
// two goroutines) must not leave a returned host marked as gone.
func TestMatchLateEndOfOldSessionIsNotPenalised(t *testing.T) {
	f := newFight(t, nil)
	reached, goOn := make(chan struct{}), make(chan struct{})
	var once sync.Once
	f.se.srv.hookLost = func(n uint32) {
		if n == f.a.w.Number {
			once.Do(func() { close(reached); <-goOn })
		}
	}
	f.a.conn.Close()
	<-reached // the old session is off the books, its loss not yet told
	f.se.signIn("KASUMI", 0x11, signOpt{player: f.a.player})
	close(goOn)
	<-f.se.ended
	f.pass(40)
	f.wantForfeits("the loss was told after the return", 0)
}

// (b) over the wire: both say the other one left, then both leave the room.
func TestMatchBothForfeitClaimsOverTheWire(t *testing.T) {
	f := newFight(t, nil)
	f.result(f.a, 1, wire.MatchOutcomeForfeitByOther)
	f.result(f.b, 1, wire.MatchOutcomeForfeitByOther)
	if m := f.settled(f.a); m.Status != wire.MatchStatusConflict || m.GpDelta != 0 || m.NewGp != 10_000 {
		t.Fatalf("host's MATCH_SETTLED = %+v, want a no-op", m)
	}
	req := f.b.send(wire.TypeRoomLeave, wire.RoomLeave{Sid: sidA}.Marshal())
	ack(t, nextType(f.b, wire.TypeAck), req)
	req = f.a.send(wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal())
	ack(t, nextType(f.a, wire.TypeAck), req)
	f.pass(40)
	f.wantForfeits("both claimed, both left", 0)
}

// A host whose heartbeats stopped is taken out of his room; that is a lost
// connection, not a request to leave, so the opponent's claim waits for 20 s.
func TestMatchEvictedHostKeepsHisGrace(t *testing.T) {
	f := newFight(t, func(c *ServeConfig) { c.Rooms.Expiry = 15 * time.Second })
	f.pass(15)
	if _, in := f.se.srv.rooms.RoomOf(f.a.w.Number); in {
		t.Fatal("the host was not evicted")
	}
	f.result(f.b, 1, wire.MatchOutcomeForfeitByOther)
	f.pass(10)
	f.wantForfeits("10 s after the eviction", 0)
	f.pass(11)
	f.wantForfeits("21 s after the eviction", 1)
}

// The host's recovery after his empty room expired: ROOM_CREATE with the same
// sid. It counts as being back.
func TestMatchHostRecreatesRoomInGrace(t *testing.T) {
	f := newFight(t, func(c *ServeConfig) { c.Rooms.Expiry = 8 * time.Second })
	f.drop(f.b) // his seat goes after 5 s, the room of the silent host after 8 s
	f.pass(8)
	if _, ok := f.se.srv.rooms.MemberXuids(sidA); ok {
		t.Fatal("the room is still there at 8 s")
	}
	req := f.a.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sidA, PublicSlots: 2, HasToken: 1, Token: f.tok}.Marshal())
	if rc, err := wire.UnmarshalRoomCreated(nextType(f.a, wire.TypeRoomCreated).Body); err != nil || rc.Req != req || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED = (%+v, %v)", rc, err)
	}
	b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
	if rj := b2.join(sidA); rj.Status != rooms.StatusDone {
		t.Fatalf("re-join: %+v", rj)
	}
	f.pass(7)
	f.wantForfeits("both back", 0)
	if n := f.se.log.get("match_timeouts"); n != 0 {
		t.Fatalf("match_timeouts = %d, want 0", n)
	}
}

// leave takes c out of the room by his own request.
func (f *fight) leave(c *sclient) {
	f.se.t.Helper()
	typ, body := uint8(wire.TypeRoomLeave), wire.RoomLeave{Sid: sidA}.Marshal()
	if c.w.Number == f.a.w.Number {
		typ, body = wire.TypeRoomDelete, wire.RoomDelete{Sid: sidA}.Marshal()
	}
	req := c.send(typ, body)
	if st := ack(f.se.t, nextType(c, wire.TypeAck), req); st != StatusOk {
		f.se.t.Fatalf("leaving the room: status %d", st)
	}
}

// The joiner pulls the cable at the KO, or shuts the server out: the server
// hears nothing more and closes his connection a minute later. He went when he
// fell silent, not when the server noticed. Silent only later, he went from the
// lobby.
func TestMatchSilentFromTheKO(t *testing.T) {
	for _, inTheLobby := range []bool{false, true} {
		f := newFight(t, func(c *ServeConfig) { c.Tcp.Idle, c.Tcp.PingAfter = 60*time.Second, 20*time.Second })
		pass := func(seconds int, cs ...*sclient) {
			for i := 0; i < seconds; i += 10 {
				f.pass(10)
				for _, c := range cs {
					c.send(wire.TypePing, nil)
				}
			}
		}
		pass(30, f.a, f.b)
		f.result(f.a, 1, wire.MatchOutcomeTeamAWin)
		if inTheLobby {
			pass(30, f.a, f.b)
		}
		pass(60, f.a)
		if n := <-f.se.ended; n != f.b.w.Number {
			t.Fatalf("the session of %d ended, want the joiner's", n)
		}
		pass(30, f.a)
		want := []int64{10_100, 9_900}
		if inTheLobby {
			want = []int64{10_000, 10_000}
		}
		for i, c := range []*sclient{f.a, f.b} {
			if gp, _ := f.gp(c); gp != want[i] {
				t.Errorf("silent in the lobby only %v: %s holds %d GP, want %d", inTheLobby, c.srvEnd.name, gp, want[i])
			}
		}
	}
}

// The same when the server learns of it before its minute is over: the end of
// the connection gets through, or he signs in again and stays out of the room.
// A released client sends something every 20 s at the latest, so one that was
// silent for longer went with his last frame, and one that was not went now.
func TestMatchSilentFromTheKOThenHeard(t *testing.T) {
	for _, tc := range []struct {
		lastFrame, end int // s after the result
		rated          bool
	}{
		{0, 23, true},
		{0, 45, true},
		{3, 24, false}, // 21 s: his next frame may be on the way
		{30, 45, false},
		{25, 55, false}, // silent for long, but from the lobby
	} {
		for how, ends := range map[string]func(f *fight){
			"the connection ends": func(f *fight) { f.drop(f.b) },
			"signs in again":      func(f *fight) { f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player}) },
		} {
			f := newFight(t, func(c *ServeConfig) { c.Tcp.Idle, c.Tcp.PingAfter = 60*time.Second, 20*time.Second })
			pass := func(from, to int) {
				for i := from + 1; i <= to; i++ {
					f.pass(1)
					if i%10 == 0 {
						f.a.send(wire.TypePing, nil)
					}
					if i == tc.lastFrame || i < tc.lastFrame && i%10 == 0 {
						f.b.send(wire.TypePing, nil)
					}
				}
			}
			pass(-30, 0)
			f.result(f.a, 1, wire.MatchOutcomeTeamAWin)
			pass(0, tc.end)
			ends(f)
			pass(tc.end, tc.end+30)
			want := []int64{10_000, 10_000}
			if tc.rated {
				want = []int64{10_100, 9_900}
			}
			for i, c := range []*sclient{f.a, f.b} {
				if gp, _ := f.gp(c); gp != want[i] {
					t.Errorf("last frame at %d s, %s at %d s: %s holds %d GP, want %d", tc.lastFrame, how, tc.end, c.srvEnd.name, gp, want[i])
				}
			}
		}
	}
}

// The joiner's result is lost with a short drop at the end of the fight. Both
// stay a while, then one of them leaves the lobby as everybody does.
func TestMatchLeaveAfterALostResultIsFree(t *testing.T) {
	for _, hostLeaves := range []bool{true, false} {
		f := newFight(t, nil)
		f.pass(30)
		f.result(f.a, 1, wire.MatchOutcomeTeamAWin)
		f.drop(f.b)
		f.pass(2)
		b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
		f.pass(40)
		if hostLeaves {
			f.leave(f.a)
		} else {
			f.leave(b2)
		}
		f.pass(30)
		f.wantForfeits("left the lobby 40 s after the match", 0)
		for _, c := range []*sclient{f.a, f.b} {
			if gp, _ := f.gp(c); gp != 10_000 {
				t.Fatalf("host leaves %v: %s holds %d GP, want 10000", hostLeaves, c.srvEnd.name, gp)
			}
		}
	}
}

// The same when the host's connection was lost and the joiner's game claimed
// that he left: making his room again within the 20 s is being back.
func TestMatchHostRecreatesRoomAfterAClaim(t *testing.T) {
	f := newFight(t, func(c *ServeConfig) { c.Rooms.Expiry = 8 * time.Second })
	f.result(f.b, 1, wire.MatchOutcomeForfeitByOther)
	f.drop(f.b)
	f.drop(f.a)
	f.pass(10)
	if _, ok := f.se.srv.rooms.MemberXuids(sidA); ok {
		t.Fatal("the room is still there at 10 s: signing in is enough to be back")
	}
	a2 := f.se.signIn("KASUMI", 0x11, signOpt{player: f.a.player})
	req := a2.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sidA, PublicSlots: 2, HasToken: 1, Token: f.tok}.Marshal())
	if rc, err := wire.UnmarshalRoomCreated(nextType(a2, wire.TypeRoomCreated).Body); err != nil || rc.Req != req || rc.Status != 0 {
		t.Fatalf("ROOM_CREATED = (%+v, %v)", rc, err)
	}
	f.pass(40)
	f.wantForfeits("the host made his room again at 10 s", 0)
}

// B2 over the wire: the joiner's result is lost with his connection, the two
// play again, and the rematch counts; the first match ends without touching
// what they hold.
func TestRematchAfterLostResultOverTheWire(t *testing.T) {
	f := newFight(t, nil)
	f.result(f.a, 1, wire.MatchOutcomeTeamAWin)
	f.drop(f.b)
	f.pass(2)
	b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
	f.pass(30)

	f.start(f.a, 2)
	f.start(b2, 2)
	f.pass(1)
	if m := f.settled(f.a); m.MatchSeq != 1 || m.Status != wire.MatchStatusTimeout || m.GpDelta != 0 {
		t.Fatalf("the first match's MATCH_SETTLED = %+v, want seq 1 aborted", m)
	}
	if st := f.result(b2, 1, wire.MatchOutcomeTeamAWin); st != StatusInvalid {
		t.Fatalf("late result: status %d, want 2", st)
	}
	f.pass(30)
	f.result(f.a, 2, wire.MatchOutcomeTeamAWin)
	f.result(b2, 2, wire.MatchOutcomeTeamAWin)
	if m := f.settled(f.a); m.MatchSeq != 2 || m.Status != wire.MatchStatusSettled || m.NewGp != 10_100 {
		t.Fatalf("the rematch's MATCH_SETTLED = %+v, want seq 2 settled at 10100", m)
	}
	if gp, streak := f.gp(f.a); gp != 10_100 || streak != 1 {
		t.Fatalf("the winner holds %d GP, streak %d, want 10100 and 1", gp, streak)
	}
}

// The joiner's game dies at the end of the fight. Started again, it counts its
// matches from 1 again; back in the same lobby he wins the rematch, and it counts.
func TestRematchAfterARestartOverTheWire(t *testing.T) {
	f := newFight(t, nil)
	f.pass(40)
	f.drop(f.b)
	f.result(f.a, 1, wire.MatchOutcomeTeamAWin)
	f.pass(18)
	b2 := f.se.signIn("HAYATE", 0x21, signOpt{player: f.b.player})
	if rj := b2.join(sidA); rj.Status != 0 {
		t.Fatalf("join: %+v", rj)
	}
	f.start(b2, 1)
	f.start(f.a, 2)
	f.pass(30)
	for _, r := range []struct {
		c   *sclient
		seq uint32
	}{{f.a, 2}, {b2, 1}} {
		if st := f.result(r.c, r.seq, wire.MatchOutcomeTeamBWin); st != StatusOk {
			t.Fatalf("the rematch's result of %s: status %d", r.c.srvEnd.name, st)
		}
	}
	if gp, streak := f.gp(f.b); gp != 10_100 || streak != 1 {
		t.Fatalf("the rematch's winner holds %d GP, streak %d, want 10100 and 1", gp, streak)
	}
	if gp, _ := f.gp(f.a); gp != 9_900 {
		t.Fatalf("the rematch's loser holds %d GP, want 9900", gp)
	}
}

// B3 over the wire: a win no real match can end in leaves both players as they
// were, keeps them connected and in the room, and names them in the log once.
func TestTooFastWinOverTheWire(t *testing.T) {
	f := newFight(t, func(c *ServeConfig) { c.MatchLimits.MinDuration = 8 * time.Second })
	for seq := uint32(1); seq <= 2; seq++ {
		if seq > 1 {
			f.start(f.a, seq)
			f.start(f.b, seq)
		}
		f.result(f.a, seq, wire.MatchOutcomeTeamAWin)
		if st := f.result(f.b, seq, wire.MatchOutcomeTeamAWin); st != StatusOk {
			t.Fatalf("MATCH_RESULT status %d, want 0", st)
		}
		for _, c := range []*sclient{f.a, f.b} {
			if m := f.settled(c); m.MatchSeq != seq || m.Status != wire.MatchStatusTimeout || m.GpDelta != 0 || m.CashDelta != 0 || m.NewGp != 10_000 {
				t.Fatalf("MATCH_SETTLED = %+v, want an unrated match", m)
			}
		}
	}
	if n := f.se.log.get("match_too_fast"); n != 2 {
		t.Errorf("match_too_fast = %d, want 2", n)
	}
	f.se.log.mu.Lock()
	lines := slices.Clone(f.se.log.errs)
	f.se.log.mu.Unlock()
	if len(lines) != 1 || lines[0] != "match unrated: too_fast: players [1 2]" {
		t.Errorf("log lines %q, want one a minute", lines)
	}
	f.start(f.a, 3)
	f.start(f.b, 3)
	f.pass(8)
	f.result(f.a, 3, wire.MatchOutcomeTeamAWin)
	f.result(f.b, 3, wire.MatchOutcomeTeamAWin)
	if m := f.settled(f.a); m.Status != wire.MatchStatusSettled || m.NewGp != 10_100 {
		t.Fatalf("a real match after them = %+v, want it rated", m)
	}
}

package matches

// The disconnect penalty (0.4.46 review, B1): who pays when a connection drops
// during a match, and who does not.

import (
	"testing"
	"time"

	"d4ro/internal/wire"
)

// duel is one confirmed 1v1 between a (1, side A) and b (2, side B), both at
// 10000 GP with a win streak of 4, on a table with a fake clock.
type duel struct {
	t   *testing.T
	clk *fakeClock
	tbl *Table
	sid [8]byte
}

const (
	duelA uint64 = 1
	duelB uint64 = 2
)

func newDuel(t *testing.T) *duel {
	t.Helper()
	clk := newClock()
	d := &duel{t: t, clk: clk, tbl: New(clk.now), sid: [8]byte{0xD1}}
	d.start(1, 1)
	return d
}

func duelSnap(xuid uint64, _ uint8) PlayerSnapshot {
	return PlayerSnapshot{Xuid: xuid, Gp: 10_000, Streak: 4}
}

// start sends both sides' Start with their own sequence numbers.
func (d *duel) start(seqA, seqB uint32) {
	d.t.Helper()
	in := makeRoomMembers(duelA, duelB)
	if _, err := d.tbl.Start(d.sid, seqA, duelA, 1, ModeSingle, 2, []uint64{duelA}, []uint64{duelB}, in, duelSnap); err != nil {
		d.t.Fatalf("Start A(%d): %v", seqA, err)
	}
	if ok, err := d.tbl.Start(d.sid, seqB, duelB, 1, ModeSingle, 2, []uint64{duelA}, []uint64{duelB}, in, duelSnap); err != nil || !ok {
		d.t.Fatalf("Start B(%d) = (%v, %v), want confirmed", seqB, ok, err)
	}
}

func (d *duel) report(xuid uint64, seq uint32, outcome uint8) *Settlement {
	d.t.Helper()
	s, _, err := d.tbl.Report(d.sid, seq, xuid, outcome)
	if err != nil {
		d.t.Fatalf("Report(%d, seq %d, outcome %d): %v", xuid, seq, outcome, err)
	}
	return s
}

// tick moves the clock and returns what settled.
func (d *duel) tick(dt time.Duration) []Settlement {
	d.clk.advance(dt)
	return d.tbl.Tick(d.clk.now())
}

func (d *duel) quiet(what string, dt time.Duration) {
	d.t.Helper()
	if got := d.tick(dt); len(got) != 0 {
		d.t.Fatalf("%s: settled %+v, want nothing", what, got)
	}
}

// wantUntouched checks that s changes nobody's GP or streak.
func wantUntouched(t *testing.T, what string, s *Settlement, xuids ...uint64) {
	t.Helper()
	if s == nil {
		t.Fatalf("%s: no settlement, want a no-op", what)
	}
	if s.Status == wire.MatchStatusForfeit || s.Status == wire.MatchStatusSettled {
		t.Fatalf("%s: status %d, want an aborted match (conflict or timeout)", what, s.Status)
	}
	for _, x := range xuids {
		if ch := findChange(t, s, x); ch.GpDelta != 0 || ch.NewGP != 10_000 || ch.NewStreak != 4 || ch.Won {
			t.Fatalf("%s: change of %d = %+v, want GP and streak untouched", what, x, ch)
		}
	}
}

// wantPenalty checks that only payer pays (loss 100 + 300 GP, streak 0).
func wantPenalty(t *testing.T, what string, s *Settlement, payer uint64, others ...uint64) {
	t.Helper()
	if s == nil || s.Status != wire.MatchStatusForfeit {
		t.Fatalf("%s: settlement %+v, want a forfeit", what, s)
	}
	if ch := findChange(t, s, payer); ch.GpDelta != -400 || ch.NewStreak != 0 {
		t.Fatalf("%s: payer %d = %+v, want -400 GP and streak 0", what, payer, ch)
	}
	for _, x := range others {
		if ch := findChange(t, s, x); ch.GpDelta != 0 || ch.NewStreak != 4 {
			t.Fatalf("%s: %d = %+v, want GP and streak untouched", what, x, ch)
		}
	}
}

func one(t *testing.T, what string, got []Settlement) *Settlement {
	t.Helper()
	if len(got) != 1 {
		t.Fatalf("%s: %d settlements (%+v), want 1", what, len(got), got)
	}
	return &got[0]
}

// (a) of the finding: the server connection drops, the fight goes on between
// the two players, and the player is back in the room before 15 s are over.
func TestDropAndReturnInGraceIsNotPenalised(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("4 s away", 4*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("60 s after coming back", 60*time.Second)

	if s := d.report(duelA, 1, wire.MatchOutcomeTeamAWin); s != nil {
		t.Fatalf("first result settled alone: %+v", s)
	}
	s := d.report(duelB, 1, wire.MatchOutcomeTeamAWin)
	if s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("after coming back the results settle = %+v, want settled", s)
	}
	if ch := findChange(t, s, duelA); !ch.Won || ch.GpDelta != 140 || ch.NewStreak != 5 {
		t.Fatalf("winner = %+v, want +140 GP and streak 5", ch)
	}
}

// Back at 14.999 s or not at all: without a claim nobody pays (the edge of the
// grace is in TestPulledCableIsCharged).
func TestDropGraceEdge(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("14.999 s away", 14_999*time.Millisecond)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("back at 14.999 s", time.Second)

	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("15 s away, nobody claims", 15*time.Second)
}

// Dropping again after coming back, without a claim (TestGraceRunsPerDeparture has one).
func TestDropReturnAndLeaveAgain(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA) // t = 0
	d.quiet("10 s", 10*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("back", 2*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA) // t = 12 s
	d.quiet("14 s after the second drop (26 s after the first)", 14*time.Second)
	d.quiet("15 s after the second drop, nobody claims", time.Second)
}

// A seat given up 5 s after the connection was lost is the same departure;
// without a claim it costs nothing either.
func TestSeatLostDoesNotRestartGrace(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA) // the connection
	d.quiet("5 s", 5*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA) // the seat (JoinerGrace)
	d.quiet("9 s more", 9*time.Second)
	d.quiet("15 s after the loss, nobody claims", time.Second)
}

// Both drop, one after the other, and nobody claims: nobody pays.
func TestGraceIsPerPlayer(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("10 s", 10*time.Second)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.quiet("14 s", 4*time.Second)
	d.quiet("15 s, nobody claims", time.Second)

	// The first one is back, the second one is not.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("10 s", 10*time.Second)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("24 s", 14*time.Second)
	d.quiet("25 s, nobody claims", time.Second)
}

// The opponent's "he left" does not end the grace of a lost connection, but it
// does settle at once against a player who left the room himself.
func TestForfeitClaimWaitsForALostConnection(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.clk.advance(3 * time.Second)
	if s := d.report(duelB, 1, wire.MatchOutcomeForfeitByOther); s != nil {
		t.Fatalf("claim against a lost connection settled at once: %+v", s)
	}
	d.quiet("14 s", 11*time.Second)
	wantPenalty(t, "never came back", one(t, "20 s", d.tick(6*time.Second)), duelA, duelB)

	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	if s := d.report(duelB, 1, wire.MatchOutcomeForfeitByOther); s != nil {
		t.Fatalf("claim against a lost connection settled at once: %+v", s)
	}
	d.quiet("4 s", 4*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	wantUntouched(t, "back in time", one(t, "next tick", d.tick(time.Second)), duelA, duelB)

	// Lost first, then the room left by his own request: settles at once.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.tbl.OnMemberLeft(d.sid, duelA)
	wantPenalty(t, "left the room", d.report(duelB, 1, wire.MatchOutcomeForfeitByOther), duelA, duelB)
}

// (b): the link between the players dies while both stay on the server; each
// one says the other left. Nobody pays, in whichever order they report and leave.
func TestBothSidesClaimForfeitIsNoOp(t *testing.T) {
	d := newDuel(t)
	if s := d.report(duelA, 1, wire.MatchOutcomeForfeitByOther); s != nil {
		t.Fatalf("one claim settled: %+v", s)
	}
	wantUntouched(t, "both claim", d.report(duelB, 1, wire.MatchOutcomeForfeitByOther), duelA, duelB)
	d.quiet("nothing left", time.Hour)

	// a reports, leaves the room at once; b reports after that.
	d = newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeForfeitByOther)
	d.tbl.OnMemberLeft(d.sid, duelA)
	d.clk.advance(2 * time.Second)
	wantUntouched(t, "a left after his claim", d.report(duelB, 1, wire.MatchOutcomeForfeitByOther), duelA, duelB)

	// b's report never arrives and both leave within 20 s: only the one who
	// said nothing can be asked to pay.
	d = newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeForfeitByOther)
	d.tbl.OnMemberLeft(d.sid, duelA)
	d.clk.advance(5 * time.Second)
	d.tbl.OnMemberLeft(d.sid, duelB)
	d.quiet("15 s", 10*time.Second)
	wantPenalty(t, "b's 20 s are over", one(t, "25 s", d.tick(10*time.Second)), duelB, duelA)
}

// (c): the loser pulls the cable and the server has not noticed yet when the
// winner, who reported it, leaves the room.
func TestReporterWhoLeavesFirstIsNotPenalised(t *testing.T) {
	d := newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeForfeitByOther)
	d.tbl.OnMemberLeft(d.sid, duelA)
	d.quiet("14 s", 14*time.Second)
	wantUntouched(t, "the reporter's 20 s are over", one(t, "20 s", d.tick(6*time.Second)), duelA, duelB)

	// Noticed in time, the one who pulled the cable pays, on his own 20 s.
	d = newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeForfeitByOther)
	d.tbl.OnMemberLeft(d.sid, duelA)
	d.clk.advance(10 * time.Second)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.quiet("24 s", 14*time.Second)
	wantPenalty(t, "the silent one", one(t, "30 s", d.tick(6*time.Second)), duelB, duelA)
}

// A claim made only after leaving the room is no excuse. A result reported
// before is one while no opponent claims that he left.
func TestLeaverCannotExcuseHimselfAfterwards(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLeft(d.sid, duelA)
	if s := d.report(duelA, 1, wire.MatchOutcomeForfeitByOther); s != nil {
		t.Fatalf("the leaver's own claim settled: %+v", s)
	}
	wantPenalty(t, "claimed after leaving", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)

	d = newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	d.tbl.OnMemberLeft(d.sid, duelA)
	wantUntouched(t, "reported a win and left", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)
}

// A returned player whose reports can never agree ends the match as a no-op on
// the next tick instead of holding it for ten minutes.
func TestReturnAfterContradictingReportsAborts(t *testing.T) {
	d := newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	d.tbl.OnMemberLost(d.sid, duelA)
	if s := d.report(duelB, 1, wire.MatchOutcomeForfeitByOther); s != nil {
		t.Fatalf("claim against a lost connection settled at once: %+v", s)
	}
	d.quiet("3 s", 3*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	wantUntouched(t, "back, reports contradict", one(t, "next tick", d.tick(time.Second)), duelA, duelB)
}

// 2v2: neither a returned player nor his lost teammate pays without a claim.
func TestTagReturnedTeammateIsNotPenalised(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{0xD2}
	teamA, teamB := []uint64{1, 3}, []uint64{2, 4}
	in := makeRoomMembers(1, 2, 3, 4)
	for _, x := range []uint64{1, 2} {
		if _, err := tbl.Start(sid, 1, x, 0, ModeTag, 2, teamA, teamB, in, duelSnap); err != nil {
			t.Fatal(err)
		}
	}
	tbl.OnMemberLost(sid, 1)
	tbl.OnMemberLost(sid, 3)
	clk.advance(5 * time.Second)
	tbl.OnMemberReturned(sid, 1)
	clk.advance(10 * time.Second)
	if got := tbl.Tick(clk.now()); len(got) != 0 {
		t.Fatalf("15 s, nobody claims: settled %+v, want nothing", got)
	}
}

// A match that runs out of time never charges somebody whose own 20 s still run.
func TestTimeoutDoesNotCutGraceShort(t *testing.T) {
	d := newDuel(t)
	d.clk.advance(staleMatchTimeout - 5*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA)
	wantUntouched(t, "timeout 5 s after a drop", one(t, "timeout", d.tick(5*time.Second)), duelA, duelB)
}

// A room created again with the same sid (the host's own recovery) brings its
// host back, and the match is no longer waiting to be thrown away with the room.
func TestReturnToARecreatedRoomKeepsTheMatch(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.tbl.OnRoomRemoved(d.sid, nil)
	d.quiet("8 s", 8*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("40 s after the removal", 32*time.Second)
	d.report(duelA, 1, wire.MatchOutcomeTeamBWin)
	if s := d.report(duelB, 1, wire.MatchOutcomeTeamBWin); s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("results after the room came back = %+v, want settled", s)
	}

	// The same for a player whose own absence was never noticed.
	d = newDuel(t)
	d.tbl.OnRoomRemoved(d.sid, nil)
	d.quiet("8 s", 8*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("a minute after the removal", 52*time.Second)
	d.report(duelA, 1, wire.MatchOutcomeTeamBWin)
	if s := d.report(duelB, 1, wire.MatchOutcomeTeamBWin); s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("nobody was noted as gone: results = %+v, want settled", s)
	}
}

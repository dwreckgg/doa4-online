package matches

// Who pays for being gone, second round (0.4.46 review of the server fixes): a
// player who leaves after the fight, and one who only lost the server.

import (
	"testing"
	"time"

	"d4ro/internal/wire"
)

// The fight is over and a result is in; the other side's never came. Whoever
// leaves the lobby then has not run away from a fight and pays nothing,
// whether he won, lost, or his own report is the missing one.
func TestLeavingAfterTheResultIsFree(t *testing.T) {
	for _, tc := range []struct {
		what             string
		reporter, leaver uint64
		outcome          uint8
	}{
		{"the winner reported and leaves", duelA, duelA, wire.MatchOutcomeTeamAWin},
		{"the loser reported and leaves", duelA, duelA, wire.MatchOutcomeTeamBWin},
		{"the winner reported, the loser leaves", duelA, duelB, wire.MatchOutcomeTeamAWin},
		{"the loser reported, the winner leaves", duelA, duelB, wire.MatchOutcomeTeamBWin},
		{"a draw", duelB, duelB, wire.MatchOutcomeDraw},
	} {
		t.Run(tc.what, func(t *testing.T) {
			d := newDuel(t)
			d.report(tc.reporter, 1, tc.outcome)
			d.quiet("still in the lobby", 100*time.Second)
			d.tbl.OnMemberLeft(d.sid, tc.leaver)
			d.quiet("he may come back", 14*time.Second)
			wantUntouched(t, "his time is over", one(t, "30 s", d.tick(16*time.Second)), duelA, duelB)
			d.quiet("nothing left", time.Hour)
		})
	}

	// The opponent says he ran: that is evidence, and it settles at once.
	d := newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	d.tbl.OnMemberLeft(d.sid, duelA)
	d.clk.advance(time.Second)
	wantPenalty(t, "claimed a win and ran", d.report(duelB, 1, wire.MatchOutcomeForfeitByOther), duelA, duelB)

	// Leaving while nobody has reported anything is leaving a running fight.
	d = newDuel(t)
	d.clk.advance(30 * time.Second)
	d.tbl.OnMemberLeft(d.sid, duelA)
	wantPenalty(t, "left the fight", one(t, "30 s", d.tick(30*time.Second)), duelA, duelB)
}

// 2v2: the word of the leaver's own teammate is no evidence against him.
func TestOnlyAnOpponentsWordCounts(t *testing.T) {
	start := func() *duel {
		d := &duel{t: t, clk: newClock(), sid: [8]byte{0xD6}}
		d.tbl = New(d.clk.now)
		for _, x := range []uint64{1, 2} {
			d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2, 4})
		}
		d.report(1, 1, wire.MatchOutcomeTeamAWin)
		d.tbl.OnMemberLeft(d.sid, 1)
		return d
	}
	d := start()
	if s := d.report(3, 1, wire.MatchOutcomeForfeitByOther); s != nil && s.Status == wire.MatchStatusForfeit {
		t.Fatalf("the teammate's word settled %+v", s)
	}
	for _, s := range d.tick(30 * time.Second) {
		wantUntouched(t, "the teammate's word", &s, 1, 2, 3, 4)
	}

	d = start()
	wantPenalty(t, "an opponent's word", d.report(4, 1, wire.MatchOutcomeForfeitByOther), 1, 2, 3, 4)
}

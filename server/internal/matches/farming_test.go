package matches

// Two accounts of one person winning against each other (0.4.46 review, B3).
// Whatever these limits do, a real match is never refused or punished: the
// match stays unrated and both players keep what they have.

import (
	"testing"
	"time"

	"d4ro/internal/limits"
	"d4ro/internal/wire"
)

func newLimited(t *testing.T, lim limits.MatchLimits) *duel {
	d := &duel{t: t, clk: newClock(), sid: [8]byte{0xFA}}
	d.tbl = New(d.clk.now)
	d.tbl.SetLimits(lim)
	return d
}

func wantUnrated(t *testing.T, s *Settlement, reason string) {
	t.Helper()
	if s == nil || s.Status != wire.MatchStatusTimeout || s.Unrated != reason {
		t.Fatalf("settlement = %+v, want status 2, unrated %q", s, reason)
	}
	for _, ch := range s.Changes {
		if ch.GpDelta != 0 || ch.Won || !ch.KeepStreak {
			t.Fatalf("change = %+v, want none", ch)
		}
	}
}

func wantRated(t *testing.T, s *Settlement) {
	t.Helper()
	if s == nil || s.Status != wire.MatchStatusSettled || s.Unrated != "" || findChange(t, s, s.Changes[0].Xuid).GpDelta == 0 {
		t.Fatalf("settlement = %+v, want a rated win", s)
	}
}

// play is one whole match: both start, dur passes, both report A's win.
func (d *duel) play(seq uint32, a, b []uint64, dur time.Duration) *Settlement {
	d.t.Helper()
	d.startAs(a[0], seq, ModeSingle, 1, a, b)
	d.startAs(b[0], seq, ModeSingle, 1, a, b)
	d.clk.advance(dur)
	if s := d.report(a[0], seq, wire.MatchOutcomeTeamAWin); s != nil {
		d.t.Fatalf("settled by one report: %+v", s)
	}
	return d.report(b[0], seq, wire.MatchOutcomeTeamAWin)
}

func TestTooFastWinIsUnrated(t *testing.T) {
	d := newLimited(t, limits.MatchLimits{MinDuration: 8 * time.Second})
	a, b := []uint64{duelA}, []uint64{duelB}
	wantUnrated(t, d.play(1, a, b, 8*time.Second-time.Millisecond), UnratedTooFast)
	wantRated(t, d.play(2, a, b, 8*time.Second)) // the limit itself is long enough, and the last match does not follow them

	// One early report spoils the match, whenever the other arrives.
	d.startAs(duelA, 3, ModeSingle, 1, a, b)
	d.startAs(duelB, 3, ModeSingle, 1, a, b)
	d.report(duelA, 3, wire.MatchOutcomeTeamAWin)
	d.clk.advance(time.Minute)
	wantUnrated(t, d.report(duelB, 3, wire.MatchOutcomeTeamAWin), UnratedTooFast)

	// The clock runs from the first start: a slow second player changes nothing.
	d.startAs(duelA, 4, ModeSingle, 1, a, b)
	d.clk.advance(5 * time.Second)
	d.startAs(duelB, 4, ModeSingle, 1, a, b)
	d.clk.advance(3 * time.Second)
	d.report(duelA, 4, wire.MatchOutcomeTeamAWin)
	wantRated(t, d.report(duelB, 4, wire.MatchOutcomeTeamAWin))

	// Zero is off.
	d = newLimited(t, limits.MatchLimits{})
	wantRated(t, d.play(1, a, b, 0))
}

// With one report only, the match is as old as the second START: a changed
// client that sends its own START early wins nothing 1 s after the other one's.
// Agreed by both sides the win counts from the first START as before.
func TestTooFastWinOverAVanishedPlayer(t *testing.T) {
	a, b := []uint64{duelA}, []uint64{duelB}
	won := func(after time.Duration) *Settlement {
		d := newLimited(t, limits.MatchLimits{MinDuration: 5 * time.Second})
		d.startAs(duelA, 1, ModeSingle, 1, a, b)
		d.clk.advance(6 * time.Second)
		d.startAs(duelB, 1, ModeSingle, 1, a, b)
		d.clk.advance(after)
		d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
		d.tbl.OnMemberLost(d.sid, duelB)
		return one(t, "20 s", d.tick(20*time.Second))
	}
	wantUnrated(t, won(time.Second), UnratedTooFast)
	wantUnrated(t, won(4_999*time.Millisecond), UnratedTooFast)
	wantRated(t, won(5*time.Second))
}

// Quitting early is not winning early: the penalty is as before.
func TestEarlyForfeitStillCosts(t *testing.T) {
	d := newLimited(t, limits.MatchLimits{MinDuration: 8 * time.Second, PairPerHour: 1})
	wantRated(t, d.play(1, []uint64{duelA}, []uint64{duelB}, time.Minute)) // the pair is at its limit now
	d.startAs(duelA, 2, ModeSingle, 1, []uint64{duelA}, []uint64{duelB})
	d.startAs(duelB, 2, ModeSingle, 1, []uint64{duelA}, []uint64{duelB})
	d.clk.advance(time.Second)
	s := d.report(duelB, 2, wire.MatchOutcomeForfeitBySelf)
	if s == nil || s.Status != wire.MatchStatusForfeit || findChange(t, s, duelB).GpDelta >= 0 {
		t.Fatalf("early quit = %+v, want the penalty", s)
	}
}

func TestPairLimitOverARollingHour(t *testing.T) {
	d := newLimited(t, limits.MatchLimits{PairPerHour: 3})
	a, b, c := []uint64{duelA}, []uint64{duelB}, []uint64{3}
	wantRated(t, d.play(1, a, b, 10*time.Minute)) // at 10
	wantRated(t, d.play(2, b, a, 10*time.Minute)) // at 20, the sides changed: the same pair
	d.draw(3, a, b)                               // a draw moves nothing and counts nothing
	wantRated(t, d.play(4, a, b, 10*time.Minute)) // at 30
	wantUnrated(t, d.play(5, a, b, 10*time.Minute), UnratedPairLimit)
	wantRated(t, d.play(6, a, c, time.Minute)) // at 41: other opponents are free
	wantRated(t, d.play(7, b, c, time.Minute))
	d.clk.advance(28*time.Minute - time.Second) // at 70 less a second: the first is not an hour old yet
	wantUnrated(t, d.play(8, a, b, 0), UnratedPairLimit)
	d.clk.advance(time.Second)
	wantRated(t, d.play(9, a, b, 0))
	wantUnrated(t, d.play(10, a, b, 0), UnratedPairLimit)

	// Nothing is remembered for longer than the hour.
	d.clk.advance(time.Hour)
	d.tbl.Tick(d.clk.now())
	if n := d.tbl.pairs.Len(); n != 0 {
		t.Fatalf("%d pairs remembered after an hour, want 0", n)
	}
}

// In a tag match every two opponents are a pair, partners are not.
func TestPairLimitInTagMatches(t *testing.T) {
	d := newLimited(t, limits.MatchLimits{PairPerHour: 1})
	tag := func(seq uint32, a, b []uint64) *Settlement {
		t.Helper()
		all := append(append([]uint64(nil), a...), b...)
		for _, x := range all {
			d.startAs(x, seq, ModeSingle, 1, a, b)
		}
		d.clk.advance(time.Minute)
		var s *Settlement
		for _, x := range all {
			s = d.report(x, seq, wire.MatchOutcomeTeamAWin)
		}
		return s
	}
	wantRated(t, tag(1, []uint64{1, 2}, []uint64{3, 4}))
	wantRated(t, tag(2, []uint64{1}, []uint64{2})) // partners before, opponents now
	wantUnrated(t, tag(3, []uint64{4, 3}, []uint64{1}), UnratedPairLimit)
	d.clk.advance(57 * time.Minute)                                          // in tag 4 the first match is an hour old, the second is not
	wantUnrated(t, tag(4, []uint64{4, 1}, []uint64{2, 3}), UnratedPairLimit) // 1 and 2
	wantRated(t, tag(5, []uint64{4}, []uint64{2}))                           // the unrated match counted for nobody
}

// The 2 s wait for the teammates' reports ends in the same check.
func TestTooFastTagWinIsUnratedAfterTheWait(t *testing.T) {
	d := newLimited(t, limits.MatchLimits{MinDuration: 8 * time.Second})
	a, b := []uint64{1, 2}, []uint64{3, 4}
	for _, x := range []uint64{1, 2, 3, 4} {
		d.startAs(x, 1, ModeSingle, 1, a, b)
	}
	d.report(1, 1, wire.MatchOutcomeTeamAWin)
	d.report(3, 1, wire.MatchOutcomeTeamAWin)
	d.clk.advance(time.Minute)
	out := d.tbl.Tick(d.clk.now())
	if len(out) != 1 {
		t.Fatalf("Tick settled %d matches, want 1", len(out))
	}
	wantUnrated(t, &out[0], UnratedTooFast)
}

func (d *duel) draw(seq uint32, a, b []uint64) {
	d.t.Helper()
	d.startAs(a[0], seq, ModeSingle, 1, a, b)
	d.startAs(b[0], seq, ModeSingle, 1, a, b)
	d.report(a[0], seq, wire.MatchOutcomeDraw)
	if s := d.report(b[0], seq, wire.MatchOutcomeDraw); s == nil || s.Unrated != "" || s.Status != wire.MatchStatusSettled {
		d.t.Fatalf("draw = %+v", s)
	}
}

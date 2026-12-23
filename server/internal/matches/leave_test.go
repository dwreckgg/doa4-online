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
// whether he won, lost, or his own report is the missing one. Vanishing at the
// KO is another matter (TestGoneWithoutAReport).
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

// wantWinAndLoss checks a normal win and a normal loss, without the penalty.
func wantWinAndLoss(t *testing.T, what string, s *Settlement, winner, loser uint64) {
	t.Helper()
	if s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("%s: settlement %+v, want a rated match", what, s)
	}
	if ch := findChange(t, s, winner); !ch.Won || ch.GpDelta != 140 || ch.NewStreak != 5 {
		t.Fatalf("%s: winner %+v, want +140 GP and streak 5", what, ch)
	}
	if ch := findChange(t, s, loser); ch.Won || ch.GpDelta != -100 || ch.NewStreak != 0 {
		t.Fatalf("%s: loser %+v, want -100 GP and streak 0", what, ch)
	}
}

// 2v1: 1 vanished at the KO, his teammate 3 is still in the room. 3 has 20 s
// from the last result to report himself before the match settles without him.
func TestPresentTeammateIsWaitedFor(t *testing.T) {
	for how, goes := range map[string]func(*Table, [8]byte, uint64){"leaves": (*Table).OnMemberLeft, "lost": (*Table).OnMemberLost} {
		t.Run(how, func(t *testing.T) {
			ko := func() *duel {
				d := &duel{t: t, clk: newClock(), sid: [8]byte{0xE3}}
				d.tbl = New(d.clk.now)
				for _, x := range []uint64{1, 2, 3} {
					d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2})
				}
				d.clk.advance(40 * time.Second)
				goes(d.tbl, d.sid, 1)
				d.quiet("19 s", 19*time.Second)
				d.report(2, 1, wire.MatchOutcomeTeamBWin)
				d.quiet("1's time is over, 3 may still speak", 19_999*time.Millisecond)
				return d
			}
			d := ko()
			s := one(t, "20 s after the result", d.tick(time.Millisecond))
			wantWinAndLoss(t, "3 kept silent", s, 2, 1)
			wantWinAndLoss(t, "3 kept silent", s, 2, 3)

			d = ko()
			wantUntouched(t, "3 disagrees", d.report(3, 1, wire.MatchOutcomeTeamAWin), 1, 2, 3)

			d = ko()
			d.report(3, 1, wire.MatchOutcomeTeamBWin)
			wantWinAndLoss(t, "3 agrees", one(t, "2 s later", d.tick(2*time.Second)), 2, 3)
		})
	}

	// The result comes when 1 has been away for longer than his 20 s.
	d := &duel{t: t, clk: newClock(), sid: [8]byte{0xE4}}
	d.tbl = New(d.clk.now)
	for _, x := range []uint64{1, 2, 3} {
		d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2})
	}
	d.tbl.OnMemberLost(d.sid, 1)
	d.quiet("25 s", 25*time.Second)
	d.report(2, 1, wire.MatchOutcomeTeamBWin)
	d.quiet("0.1 s", 100*time.Millisecond)
	wantUntouched(t, "3 disagrees", d.report(3, 1, wire.MatchOutcomeTeamAWin), 1, 2, 3)
}

// He vanished around the KO, is gone for good and never reported a result, and
// the other side reported a finished one: that counts, as a normal match
// without the penalty.
func TestGoneWithoutAReport(t *testing.T) {
	for how, goes := range map[string]func(*Table, [8]byte, uint64){"leaves": (*Table).OnMemberLeft, "lost": (*Table).OnMemberLost} {
		t.Run(how, func(t *testing.T) {
			// He goes at the KO; the winner's report comes 3 s later.
			d := newDuel(t)
			d.clk.advance(40 * time.Second)
			goes(d.tbl, d.sid, duelA)
			d.quiet("3 s", 3*time.Second)
			d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
			d.quiet("19.999 s", 16_999*time.Millisecond)
			wantWinAndLoss(t, "gone at the KO", one(t, "20 s", d.tick(time.Millisecond)), duelB, duelA)
			d.quiet("nothing left", time.Hour)

			// The loser's word for the other one's win counts as well, up to
			// 20 s after it.
			d = newDuel(t)
			d.clk.advance(40 * time.Second)
			d.report(duelB, 1, wire.MatchOutcomeTeamAWin)
			d.quiet("in the lobby", 20*time.Second)
			goes(d.tbl, d.sid, duelA)
			wantWinAndLoss(t, "the winner's report is missing", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)

			// Going later is leaving the lobby: the match stays unrated.
			unrated := func(d *duel) {
				t.Helper()
				got := d.tick(20 * time.Second)
				if how == "lost" { // it waits for him or for a claim
					if len(got) != 0 {
						t.Fatalf("a lost connection long after the KO settled %+v", got)
					}
					got = d.tick(staleMatchTimeout)
				}
				wantUntouched(t, "left the lobby", one(t, "in the end", got), duelA, duelB)
			}
			d = newDuel(t)
			d.clk.advance(40 * time.Second)
			d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
			d.quiet("in the lobby", 20_001*time.Millisecond)
			goes(d.tbl, d.sid, duelA)
			unrated(d)

			// Away at the KO and his report lost with it, but back in time.
			for _, away := range []time.Duration{2 * time.Second, 7 * time.Second} {
				d = newDuel(t)
				d.clk.advance(40 * time.Second)
				d.tbl.OnMemberLost(d.sid, duelA)
				d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
				d.quiet("away", away)
				d.tbl.OnMemberReturned(d.sid, duelA)
				d.quiet("in the lobby", 5*time.Minute)
				goes(d.tbl, d.sid, duelA)
				unrated(d)
			}

			// The winner goes on to another match, or leaves, before the 20 s are over.
			d = newDuel(t)
			d.clk.advance(40 * time.Second)
			goes(d.tbl, d.sid, duelA)
			d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
			d.quiet("5 s", 5*time.Second)
			d.startAs(duelB, 2, ModeSingle, 2, []uint64{duelB}, []uint64{3})
			d.startAs(3, 1, ModeSingle, 2, []uint64{duelB}, []uint64{3})
			d.quiet("the next match", 14*time.Second)
			wantWinAndLoss(t, "the winner moved on", one(t, "20 s", d.tick(time.Second)), duelB, duelA)
			d = newDuel(t)
			d.clk.advance(40 * time.Second)
			goes(d.tbl, d.sid, duelA)
			d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
			d.quiet("5 s", 5*time.Second)
			d.tbl.OnMemberLeft(d.sid, duelB)
			d.quiet("24.999 s", 19_999*time.Millisecond)
			wantWinAndLoss(t, "the winner left, too", one(t, "25 s", d.tick(time.Millisecond)), duelB, duelA)

			// Back in time: his own report is waited for.
			d = newDuel(t)
			d.clk.advance(40 * time.Second)
			goes(d.tbl, d.sid, duelA)
			d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
			d.quiet("19 s", 19*time.Second)
			d.tbl.OnMemberReturned(d.sid, duelA)
			d.quiet("back", time.Minute)

			// A draw changes nobody.
			d = newDuel(t)
			d.clk.advance(40 * time.Second)
			goes(d.tbl, d.sid, duelA)
			d.report(duelB, 1, wire.MatchOutcomeDraw)
			s := one(t, "20 s", d.tick(20*time.Second))
			if a, b := findChange(t, s, duelA), findChange(t, s, duelB); s.Status != wire.MatchStatusSettled || a.GpDelta != 0 || b.GpDelta != 0 {
				t.Fatalf("a draw = %+v, want it settled without a change", s)
			}
		})
	}

	// The server gave up a connection silent since the KO a minute later: his
	// 20 s to come back run from there.
	silent := func() *duel {
		d := newDuel(t)
		d.clk.advance(40 * time.Second)
		ko := d.clk.now()
		d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
		d.quiet("a minute", time.Minute)
		d.tbl.OnMemberSilent(d.sid, duelA, ko)
		d.quiet("19.999 s", 19_999*time.Millisecond)
		return d
	}
	wantWinAndLoss(t, "silent from the KO", one(t, "20 s", silent().tick(time.Millisecond)), duelB, duelA)
	d := silent()
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("back in time", time.Minute)

	// He reported himself: the reports decide, and one alone settles nothing.
	d = newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	d.quiet("a second", time.Second)
	d.tbl.OnMemberLeft(d.sid, duelA)
	wantUntouched(t, "b never spoke", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)

	// 2v1: 1 reported and is gone; 3 still has his 2 s to disagree.
	d = &duel{t: t, clk: newClock(), sid: [8]byte{0xE2}}
	d.tbl = New(d.clk.now)
	for _, x := range []uint64{1, 2} {
		d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2})
	}
	d.clk.advance(40 * time.Second)
	d.report(1, 1, wire.MatchOutcomeTeamAWin)
	d.tbl.OnMemberLost(d.sid, 1)
	d.clk.advance(21 * time.Second)
	d.report(2, 1, wire.MatchOutcomeTeamAWin)
	d.quiet("waiting for 3", time.Second)
	wantUntouched(t, "3 disagrees", d.report(3, 1, wire.MatchOutcomeTeamBWin), 1, 2, 3)

	// 2v1: 1 vanished at the KO and 3 reported their win, but 2's report was
	// lost and 2 left the lobby later. 3 is no opponent of 1's: his result says
	// nothing about 1, and 2 went too late for it to count against him.
	d = &duel{t: t, clk: newClock(), sid: [8]byte{0xE5}}
	d.tbl = New(d.clk.now)
	for _, x := range []uint64{1, 2} {
		d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2})
	}
	d.clk.advance(40 * time.Second)
	d.tbl.OnMemberLost(d.sid, 1)
	d.report(3, 1, wire.MatchOutcomeTeamAWin)
	d.quiet("in the lobby", 100*time.Second)
	d.tbl.OnMemberLeft(d.sid, 2)
	wantUntouched(t, "2 left the lobby", one(t, "20 s", d.tick(20*time.Second)), 1, 2, 3)

	// 2v2, 1 is gone: everybody who spoke must agree, and both opponents speak.
	tag := func(reports map[uint64]uint8) *duel {
		d := &duel{t: t, clk: newClock(), sid: [8]byte{0xE1}}
		d.tbl = New(d.clk.now)
		for _, x := range []uint64{1, 2} {
			d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2, 4})
		}
		d.clk.advance(40 * time.Second)
		d.tbl.OnMemberLost(d.sid, 1)
		for _, x := range []uint64{2, 4, 3} {
			if o, ok := reports[x]; ok {
				d.report(x, 1, o)
			}
		}
		return d
	}
	d = tag(map[uint64]uint8{2: wire.MatchOutcomeTeamBWin, 4: wire.MatchOutcomeTeamBWin})
	s := one(t, "both opponents", d.tick(20*time.Second))
	wantWinAndLoss(t, "tag", s, 2, 1)
	wantWinAndLoss(t, "tag", s, 4, 3)
	d = tag(map[uint64]uint8{2: wire.MatchOutcomeTeamBWin})
	d.quiet("4 has not spoken", time.Minute)
	d.tbl.OnMemberLeft(d.sid, 4)
	wantWinAndLoss(t, "4 is gone, too", one(t, "20 s later", d.tick(20*time.Second)), 2, 1)
	d = tag(map[uint64]uint8{2: wire.MatchOutcomeTeamBWin, 3: wire.MatchOutcomeTeamAWin})
	d.quiet("the teammate disagreed: ended as a conflict", time.Hour)
}

// He reported his result and went more than 20 s later: the fight had long
// ended. An opponent who kept his own result back and claims now that the other
// one left is not believed.
func TestLateClaimAfterTheResultIsIgnored(t *testing.T) {
	for how, goes := range map[string]func(*Table, [8]byte, uint64){"leaves": (*Table).OnMemberLeft, "closes his game": (*Table).OnMemberLost} {
		t.Run(how, func(t *testing.T) {
			d := newDuel(t)
			d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
			d.quiet("20.001 s", 20_001*time.Millisecond)
			goes(d.tbl, d.sid, duelA)
			d.quiet("a second later", time.Second)
			wantUntouched(t, "claimed at once", d.report(duelB, 1, wire.MatchOutcomeForfeitByOther), duelA, duelB)
			d.quiet("nothing left", time.Hour)

			// Going 20 s after it, he may have made it up and run.
			d = newDuel(t)
			d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
			d.quiet("20 s", 20*time.Second)
			goes(d.tbl, d.sid, duelA)
			s := d.report(duelB, 1, wire.MatchOutcomeForfeitByOther)
			if s == nil {
				s = one(t, "his time is over", d.tick(20*time.Second))
			}
			wantPenalty(t, "went 20 s after his report", s, duelA, duelB)
		})
	}

	// 2v2: his teammate, who reported nothing and is gone, still pays.
	d := &duel{t: t, clk: newClock(), sid: [8]byte{0xDE}}
	d.tbl = New(d.clk.now)
	for _, x := range []uint64{1, 2} {
		d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2, 4})
	}
	d.report(1, 1, wire.MatchOutcomeTeamAWin)
	d.quiet("30 s", 30*time.Second)
	d.tbl.OnMemberLeft(d.sid, 1)
	d.tbl.OnMemberLost(d.sid, 3)
	d.report(2, 1, wire.MatchOutcomeForfeitByOther)
	d.quiet("19.999 s", 19_999*time.Millisecond)
	wantPenalty(t, "tag", one(t, "20 s", d.tick(time.Millisecond)), 3, 1, 2, 4)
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

// A lost connection to the server is no proof of anything: the fight runs
// between the players. Without an opponent's word nobody pays, however long he
// is away, and the match waits for him.
func TestLostConnectionIsNotChargedOnSilence(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("a minute away", time.Minute)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	if s := d.report(duelB, 1, wire.MatchOutcomeTeamAWin); s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("the results after his return = %+v, want settled", s)
	}

	// He never comes back and nobody says a word.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("nine minutes", 9*time.Minute)
	wantUntouched(t, "nobody spoke", one(t, "ten minutes", d.tick(time.Minute)), duelA, duelB)

	// The server's own network fails: it loses both at once.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.tbl.OnRoomRemoved(d.sid, nil)
	wantUntouched(t, "both lost", one(t, "30 s", d.tick(30*time.Second)), duelA, duelB)

	// The opponent goes on to another match without a word.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.clk.advance(10 * time.Second)
	d.startAs(duelB, 2, ModeSingle, 2, []uint64{duelB}, []uint64{3})
	d.startAs(3, 1, ModeSingle, 2, []uint64{duelB}, []uint64{3})
	d.quiet("19.999 s", 9_999*time.Millisecond)
	wantUntouched(t, "the opponent moved on", one(t, "20 s", d.tick(time.Millisecond)), duelA, duelB)
}

// The pulled cable: the opponent's game sees the silence after 6 to 20 s and
// reports it. The server may notice the loss before that, or up to a minute
// after it, and the player has 20 s from there: his client's fourth attempt to
// sign in again comes at 15 s.
func TestPulledCableIsCharged(t *testing.T) {
	claim := func(d *duel) {
		t.Helper()
		if s := d.report(duelB, 1, wire.MatchOutcomeForfeitByOther); s != nil {
			t.Fatalf("the claim settled at once: %+v", s)
		}
	}
	d := newDuel(t)
	claim(d)
	d.quiet("not noticed yet", 52*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("19.999 s", 19_999*time.Millisecond)
	wantPenalty(t, "claimed, then noticed", one(t, "20 s", d.tick(time.Millisecond)), duelA, duelB)

	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("7 s", 7*time.Second)
	claim(d)
	d.quiet("19.999 s", 12_999*time.Millisecond)
	wantPenalty(t, "noticed, then claimed", one(t, "20 s", d.tick(time.Millisecond)), duelA, duelB)

	// The claim comes when his time is over already.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("25 s", 25*time.Second)
	claim(d)
	wantPenalty(t, "claimed late", one(t, "next tick", d.tick(time.Second)), duelA, duelB)

	// Back at the fourth attempt.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("7 s", 7*time.Second)
	claim(d)
	d.quiet("16 s", 9*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	wantUntouched(t, "back", one(t, "next tick", d.tick(time.Second)), duelA, duelB)
}

// Back within the 20 s after an opponent claimed that he left: that fight is
// over and nobody ran from it. It ends on the next tick, and whatever the
// player does after his return costs him nothing.
func TestReturnEndsAClaimedMatch(t *testing.T) {
	claim := func(d *duel) {
		t.Helper()
		if s := d.report(duelB, 1, wire.MatchOutcomeForfeitByOther); s != nil {
			t.Fatalf("the claim settled at once: %+v", s)
		}
	}
	for _, tc := range []struct {
		what string
		run  func(d *duel)
	}{
		{"claimed at 7 s, back at 15 s", func(d *duel) {
			d.tbl.OnMemberLost(d.sid, duelA)
			d.quiet("7 s", 7*time.Second)
			claim(d)
			d.quiet("15 s", 8*time.Second)
			d.tbl.OnMemberReturned(d.sid, duelA)
		}},
		{"claimed, then noticed", func(d *duel) {
			claim(d)
			d.quiet("8 s", 8*time.Second)
			d.tbl.OnMemberLost(d.sid, duelA)
			d.tbl.OnMemberReturned(d.sid, duelA)
		}},
		{"back at 7 s, claimed at 8 s", func(d *duel) {
			d.tbl.OnMemberLost(d.sid, duelA)
			d.quiet("7 s", 7*time.Second)
			d.tbl.OnMemberReturned(d.sid, duelA)
			d.quiet("8 s", time.Second)
			claim(d)
		}},
		{"claimed 19.999 s after his return", func(d *duel) {
			d.tbl.OnMemberLost(d.sid, duelA)
			d.quiet("7 s", 7*time.Second)
			d.tbl.OnMemberReturned(d.sid, duelA)
			d.quiet("26.999 s", 19_999*time.Millisecond)
			claim(d)
		}},
	} {
		for how, goes := range map[string]func(d *duel){
			"stays":           func(*duel) {},
			"leaves":          func(d *duel) { d.tbl.OnMemberLeft(d.sid, duelA) },
			"closes his game": func(d *duel) { d.tbl.OnMemberLost(d.sid, duelA) },
		} {
			t.Run(tc.what+", "+how, func(t *testing.T) {
				d := newDuel(t)
				tc.run(d)
				goes(d) // before the next tick, on purpose
				wantUntouched(t, "back in time", one(t, "next tick", d.tick(time.Second)), duelA, duelB)
				goes(d)
				d.quiet("nothing left", time.Hour)
			})
		}
	}

	// A claim that comes 20 s after his return is about something else.
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("7 s", 7*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("27 s", 20*time.Second)
	claim(d)
	d.quiet("he pulled the cable, not noticed yet", 30*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA)
	wantPenalty(t, "gone for good", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)

	// The claimant's own short loss says nothing about the one he claims about.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.quiet("3 s", 3*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelB)
	d.quiet("8 s", 5*time.Second)
	claim(d)
	d.quiet("a pulled the cable, not noticed yet", 30*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA)
	wantPenalty(t, "b was back, a is gone", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)

	// Being told that he is in the room when he was never away is no return.
	for _, claimFirst := range []bool{true, false} {
		d = newDuel(t)
		if claimFirst {
			claim(d)
		}
		d.tbl.OnMemberReturned(d.sid, duelA)
		if !claimFirst {
			claim(d)
		}
		d.quiet("a pulled the cable, not noticed yet", 30*time.Second)
		d.tbl.OnMemberLost(d.sid, duelA)
		wantPenalty(t, "never away before", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)
	}

	// 2v2: 1 is back in time and goes again; 3 is not, and pays alone.
	d = &duel{t: t, clk: newClock(), sid: [8]byte{0xDD}}
	d.tbl = New(d.clk.now)
	for _, x := range []uint64{1, 2} {
		d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2, 4})
	}
	d.tbl.OnMemberLost(d.sid, 1)
	d.quiet("5 s", 5*time.Second)
	d.tbl.OnMemberLost(d.sid, 3)
	d.quiet("7 s", 2*time.Second)
	d.report(2, 1, wire.MatchOutcomeForfeitByOther)
	d.tbl.OnMemberReturned(d.sid, 1)
	d.tbl.OnMemberLeft(d.sid, 1)
	d.quiet("24.999 s", 17_999*time.Millisecond)
	wantPenalty(t, "tag", one(t, "25 s", d.tick(time.Millisecond)), 3, 1, 2, 4)
}

// With a claim, the 20 s are each player's own, run from the first loss of a
// departure, and start anew when he goes again after coming back.
func TestGraceRunsPerDeparture(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("10 s", 10*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.quiet("back", 2*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA) // the connection
	d.report(duelB, 1, wire.MatchOutcomeForfeitByOther)
	d.quiet("5 s", 5*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA) // the seat
	d.quiet("19 s after the second loss", 14*time.Second)
	wantPenalty(t, "second departure", one(t, "20 s", d.tick(time.Second)), duelA, duelB)

	// 2v2: 1 comes back in time, 3 does not, 4 dropped later than both.
	d = &duel{t: t, clk: newClock(), sid: [8]byte{0xD8}}
	d.tbl = New(d.clk.now)
	for _, x := range []uint64{1, 2} {
		d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2, 4})
	}
	d.tbl.OnMemberLost(d.sid, 1)
	d.tbl.OnMemberLost(d.sid, 3)
	d.quiet("7 s", 7*time.Second)
	d.report(2, 1, wire.MatchOutcomeForfeitByOther)
	d.tbl.OnMemberReturned(d.sid, 1)
	d.tbl.OnMemberLost(d.sid, 4)
	d.quiet("19 s", 12*time.Second)
	wantPenalty(t, "tag", one(t, "20 s", d.tick(time.Second)), 3, 1, 2, 4)

	// The claim stands when the opponent goes on to another match.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.quiet("7 s", 7*time.Second)
	d.report(duelA, 1, wire.MatchOutcomeForfeitByOther)
	d.startAs(duelA, 2, ModeSingle, 2, []uint64{duelA}, []uint64{3})
	d.startAs(3, 1, ModeSingle, 2, []uint64{duelA}, []uint64{3})
	d.quiet("19 s", 12*time.Second)
	wantPenalty(t, "claimed, then moved on", one(t, "20 s", d.tick(time.Second)), duelB, duelA)
}

// Leaving the room by request stays that when the connection ends after it.
func TestLeavingThenClosingTheGameIsLeaving(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLeft(d.sid, duelA)
	d.quiet("a second", time.Second)
	d.tbl.OnMemberLost(d.sid, duelA)
	wantPenalty(t, "left the fight", one(t, "20 s", d.tick(19*time.Second)), duelA, duelB)
}

// He claimed that the other one left and lost his own connection after that.
// He does not pay, and the match does not wait ten minutes for him.
func TestLostAfterHisOwnClaimEndsTheMatch(t *testing.T) {
	d := newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeForfeitByOther)
	d.quiet("a second", time.Second)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("19.999 s", 19_999*time.Millisecond)
	wantUntouched(t, "his time is over", one(t, "20 s", d.tick(time.Millisecond)), duelA, duelB)
}

// Leaving a fight costs without a report only when an opponent was connected
// all the time and could have sent one. When his connection was lost, his game
// may have frozen for the one who leaves, and his report is lost with it.
func TestLeavingADeadFightIsFree(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("3 s of a frozen fight", 3*time.Second)
	d.tbl.OnMemberLeft(d.sid, duelB)
	d.quiet("19.999 s", 19_999*time.Millisecond)
	wantUntouched(t, "left a frozen fight", one(t, "20 s", d.tick(time.Millisecond)), duelA, duelB)

	// He leaves first, and the server notices the loss after that.
	d = newDuel(t)
	d.tbl.OnMemberLeft(d.sid, duelB)
	d.quiet("10 s", 10*time.Second)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("a's time runs", 10*time.Second)
	wantUntouched(t, "noticed after he left", one(t, "30 s", d.tick(10*time.Second)), duelA, duelB)

	// Both results went down with a short drop of both; the lobby is left later.
	d = newDuel(t)
	for _, x := range []uint64{duelA, duelB} {
		d.tbl.OnMemberLost(d.sid, x)
	}
	d.quiet("3 s", 3*time.Second)
	for _, x := range []uint64{duelA, duelB} {
		d.tbl.OnMemberReturned(d.sid, x)
	}
	d.quiet("in the lobby", time.Minute)
	d.tbl.OnMemberLeft(d.sid, duelA)
	wantUntouched(t, "left the lobby", one(t, "20 s", d.tick(20*time.Second)), duelA, duelB)

	// 2v2: one opponent was cut off, the other one was there all the time.
	d = &duel{t: t, clk: newClock(), sid: [8]byte{0xDF}}
	d.tbl = New(d.clk.now)
	for _, x := range []uint64{1, 2} {
		d.startAs(x, 1, ModeTag, 2, []uint64{1, 3}, []uint64{2, 4})
	}
	d.tbl.OnMemberLost(d.sid, 2)
	d.quiet("3 s", 3*time.Second)
	d.tbl.OnMemberReturned(d.sid, 2)
	d.tbl.OnMemberLeft(d.sid, 1)
	wantPenalty(t, "4 could have spoken", one(t, "20 s", d.tick(20*time.Second)), 1, 2, 3, 4)

	// An opponent who left the lobby and came back was connected all the time.
	d = newDuel(t)
	d.tbl.OnMemberLeft(d.sid, duelA)
	d.quiet("3 s", 3*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.tbl.OnMemberLeft(d.sid, duelB)
	wantPenalty(t, "a could have spoken", one(t, "20 s", d.tick(20*time.Second)), duelB, duelA)

	// The one he left is back and says so.
	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("3 s", 3*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	d.tbl.OnMemberLeft(d.sid, duelB)
	wantPenalty(t, "claimed", d.report(duelA, 1, wire.MatchOutcomeForfeitByOther), duelB, duelA)
}

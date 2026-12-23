package matches

// Matches that never settled and what a new match does to them (0.4.46 review, B2).

import (
	"errors"
	"slices"
	"testing"
	"time"

	"d4ro/internal/wire"
)

// startAs is one Start of the duel's players with free rules.
func (d *duel) startAs(xuid uint64, seq uint32, mode, rounds uint8, teamA, teamB []uint64) bool {
	d.t.Helper()
	in := makeRoomMembers(1, 2, 3, 4)
	ok, err := d.tbl.Start(d.sid, seq, xuid, 1, mode, rounds, teamA, teamB, in, duelSnap)
	if err != nil {
		d.t.Fatalf("Start(%d, seq %d): %v", xuid, seq, err)
	}
	return ok
}

// B2: the first match lost a result; the rematch with the same rules is rated,
// the first ends as a no-op, and its late result changes nothing.
func TestRematchAfterLostResultIsRated(t *testing.T) {
	d := newDuel(t) // seq 1 on both sides
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	d.clk.advance(60 * time.Second)

	d.start(2, 2)
	wantUntouched(t, "the first match", one(t, "first tick after the rematch began", d.tick(time.Second)), duelA, duelB)

	// b's result of the first match arrives now (it said A won, too).
	if s, _, err := d.tbl.Report(d.sid, 1, duelB, wire.MatchOutcomeTeamAWin); !errors.Is(err, ErrMatchNotFound) || s != nil {
		t.Fatalf("late result of the ended match = (%+v, %v), want ErrMatchNotFound", s, err)
	}
	d.clk.advance(60 * time.Second)
	if s := d.report(duelB, 2, wire.MatchOutcomeTeamBWin); s != nil {
		t.Fatalf("one report settled the rematch (the late one counted): %+v", s)
	}
	s := d.report(duelA, 2, wire.MatchOutcomeTeamBWin)
	if s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("rematch = %+v, want settled", s)
	}
	if ch := findChange(t, s, duelB); !ch.Won || ch.MatchSeq != 2 {
		t.Fatalf("rematch winner = %+v", ch)
	}
	d.quiet("nothing left", time.Hour)
}

// One side is slow: the other side's Start of the rematch arrives first. The
// slow side's requests come in order, so its last result still counts.
func TestLateResultBeforeTheOtherSideStarts(t *testing.T) {
	d := newDuel(t)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	d.clk.advance(60 * time.Second)
	if d.startAs(duelA, 2, ModeSingle, 2, []uint64{duelA}, []uint64{duelB}) {
		t.Fatal("the rematch was confirmed by one side")
	}
	d.quiet("the first match is still open", 5*time.Second)
	if s := d.report(duelB, 1, wire.MatchOutcomeTeamAWin); s == nil || s.Status != wire.MatchStatusSettled || s.MatchSeq != 1 {
		t.Fatalf("slow result of the first match = %+v, want it settled", s)
	}
	if !d.startAs(duelB, 2, ModeSingle, 2, []uint64{duelA}, []uint64{duelB}) {
		t.Fatal("the rematch was not confirmed by the second side")
	}
	d.quiet("only the rematch is open", time.Minute)
}

// A Start sent twice with the same number is the same match.
func TestRepeatedStartKeepsTheMatch(t *testing.T) {
	d := newDuel(t)
	d.start(1, 1)
	d.quiet("same numbers again", time.Minute)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	if s := d.report(duelB, 1, wire.MatchOutcomeTeamAWin); s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("settlement = %+v", s)
	}
}

// New rules or a new opponent end the old match as well: the player who leaves
// the room long after it is not charged for it.
func TestNewMatchWithOtherRulesEndsTheOldOne(t *testing.T) {
	for _, tc := range []struct {
		name         string
		mode         uint8
		teamA, teamB []uint64
		second       uint64
	}{
		{"other rules", ModeWinnerStays, []uint64{duelA}, []uint64{duelB}, duelB},
		{"other opponent", ModeSingle, []uint64{duelA}, []uint64{3}, 3},
	} {
		t.Run(tc.name, func(t *testing.T) {
			d := newDuel(t)
			d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
			d.clk.advance(30 * time.Second)
			d.startAs(duelA, 2, tc.mode, 2, tc.teamA, tc.teamB)
			d.startAs(tc.second, 9, tc.mode, 2, tc.teamA, tc.teamB)
			d.tbl.OnMemberLeft(d.sid, duelB) // before the next tick, on purpose
			got := d.tick(time.Second)
			if tc.second == duelB { // he left the new match, too: that one is his to pay
				wantUntouched(t, "the old match", one(t, "tick", got), duelA, duelB)
				wantPenalty(t, "the new match", one(t, "20 s", d.tick(20*time.Second)), duelB, duelA)
				return
			}
			wantUntouched(t, "the old match", one(t, "tick", got), duelA, duelB)
			d.quiet("b, who is in no open match, left", 60*time.Second)
		})
	}
}

// A match of two other players in the same room is left alone.
func TestNewMatchLeavesStrangersAlone(t *testing.T) {
	d := newDuel(t)
	d.startAs(3, 1, ModeSingle, 2, []uint64{3}, []uint64{4})
	d.startAs(4, 1, ModeSingle, 2, []uint64{3}, []uint64{4})
	d.quiet("both open", time.Minute)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	if s := d.report(duelB, 1, wire.MatchOutcomeTeamAWin); s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("settlement = %+v", s)
	}
}

// Somebody who dropped out keeps his 20 s when the others go on to a new match.
// Without a claim he does not pay then (TestGraceRunsPerDeparture has one).
func TestNewMatchDoesNotLetTheQuitterOff(t *testing.T) {
	d := newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.clk.advance(10 * time.Second)
	d.startAs(duelA, 2, ModeSingle, 2, []uint64{duelA}, []uint64{3})
	d.startAs(3, 1, ModeSingle, 2, []uint64{duelA}, []uint64{3})
	d.quiet("14 s after the drop", 4*time.Second)
	wantUntouched(t, "nobody claims", one(t, "20 s", d.tick(6*time.Second)), duelB, duelA)

	d = newDuel(t)
	d.tbl.OnMemberLost(d.sid, duelB)
	d.clk.advance(10 * time.Second)
	d.startAs(duelA, 2, ModeSingle, 2, []uint64{duelA}, []uint64{3})
	d.startAs(3, 1, ModeSingle, 2, []uint64{duelA}, []uint64{3})
	d.tbl.OnMemberReturned(d.sid, duelB)
	wantUntouched(t, "back in time", one(t, "tick", d.tick(time.Second)), duelA, duelB)
}

// 2v2: a teammate who never sent Start for the new match reports the old one
// late. His report must not count for the new match.
func TestLateTeammateResultIsNotTakenForTheRematch(t *testing.T) {
	clk := newClock()
	d := &duel{t: t, clk: clk, tbl: New(clk.now), sid: [8]byte{0xD3}}
	teamA, teamB := []uint64{1, 3}, []uint64{2, 4}
	for _, x := range []uint64{1, 2, 3, 4} {
		d.startAs(x, 5, ModeTag, 2, teamA, teamB)
	}
	d.clk.advance(60 * time.Second)
	d.startAs(1, 6, ModeTag, 2, teamA, teamB)
	d.startAs(2, 6, ModeTag, 2, teamA, teamB)
	one(t, "the first match ends", d.tick(time.Second))
	if s, _, err := d.tbl.Report(d.sid, 5, 3, wire.MatchOutcomeTeamAWin); !errors.Is(err, ErrMatchNotFound) {
		t.Fatalf("late result of the first match = (%+v, %v), want ErrMatchNotFound", s, err)
	}
	d.clk.advance(60 * time.Second)
	// All four report the rematch, 3 and 4 without a Start of their own.
	d.report(1, 6, wire.MatchOutcomeTeamBWin)
	d.report(2, 6, wire.MatchOutcomeTeamBWin)
	d.report(3, 6, wire.MatchOutcomeTeamBWin)
	if s := d.report(4, 6, wire.MatchOutcomeTeamBWin); s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("rematch = %+v, want settled", s)
	}
}

// 2v2: both sides reported the same win and it waits 2 s for the teammates.
// A rematch confirmed inside these 2 s does not take the win away.
func TestAgreedTagWinSurvivesTheRematch(t *testing.T) {
	d := &duel{t: t, clk: newClock(), sid: [8]byte{0xD7}}
	d.tbl = New(d.clk.now)
	teamA, teamB := []uint64{1, 3}, []uint64{2, 4}
	for _, x := range []uint64{1, 2, 3, 4} {
		d.startAs(x, 5, ModeTag, 2, teamA, teamB)
	}
	d.clk.advance(60 * time.Second)
	d.report(1, 5, wire.MatchOutcomeTeamAWin)
	d.report(2, 5, wire.MatchOutcomeTeamAWin)
	d.clk.advance(time.Second)
	d.startAs(1, 6, ModeTag, 2, teamA, teamB)
	d.startAs(2, 6, ModeTag, 2, teamA, teamB)
	d.quiet("1.5 s: still waiting for 3 and 4", 500*time.Millisecond)
	s := one(t, "2 s", d.tick(500*time.Millisecond))
	if s.Status != wire.MatchStatusSettled || !findChange(t, s, 1).Won || !findChange(t, s, 3).Won || findChange(t, s, 2).GpDelta >= 0 {
		t.Fatalf("the agreed win ended as %+v, want it settled", s)
	}
	d.quiet("the rematch goes on", time.Minute)
}

// A START that never reached the server costs its own match the rating, not the
// ones after it: the next match all STARTs of came in for is rated, whichever
// came first, and with everybody's own number.
func TestLostStartSpoilsOnlyItsOwnMatch(t *testing.T) {
	single, tag := [2][]uint64{{1}, {2}}, [2][]uint64{{1, 3}, {2, 4}}
	for _, tc := range []struct {
		what   string
		teams  [2][]uint64
		starts [][]uint64 // of each match in turn: whose START arrives, in this order
	}{
		{"b's lost, b first", single, [][]uint64{{1}, {2, 1}, {2, 1}, {2, 1}}},
		{"b's lost, a first", single, [][]uint64{{1}, {1, 2}, {1, 2}, {2, 1}}},
		{"b's lost twice, b first", single, [][]uint64{{1}, {1}, {2, 1}, {2, 1}}},
		{"b's lost twice, a first", single, [][]uint64{{1}, {1}, {1, 2}, {2, 1}}},
		{"b's lost, then a's, b first", single, [][]uint64{{1}, {2}, {2, 1}, {1, 2}}},
		{"b's lost, then a's, a first", single, [][]uint64{{1}, {2}, {1, 2}, {2, 1}}},
		{"b's lost after a good one", single, [][]uint64{{2, 1}, {1}, {2, 1}, {2, 1}}},
		{"tag, one side lost, that side first", tag, [][]uint64{{1, 3}, {2, 4, 1, 3}, {2, 4, 1, 3}}},
		{"tag, one side lost, taking turns", tag, [][]uint64{{1, 3}, {2, 1, 4, 3}, {4, 3, 2, 1}}},
		{"tag, one side lost, the other side first", tag, [][]uint64{{1, 3}, {1, 2, 3, 4}, {3, 1, 4, 2}}},
		{"tag, one side lost twice", tag, [][]uint64{{1, 3}, {3, 1}, {4, 2, 3, 1}, {2, 4, 1, 3}}},
		{"tag, one side lost, then the other", tag, [][]uint64{{1, 3}, {2, 4}, {4, 1, 2, 3}, {2, 4, 1, 3}}},
		{"tag, three lost", tag, [][]uint64{{1}, {2, 4, 3, 1}, {2, 4, 1, 3}}},
	} {
		t.Run(tc.what, func(t *testing.T) {
			d := &duel{t: t, clk: newClock(), sid: [8]byte{0xDB}}
			d.tbl = New(d.clk.now)
			mode, players := uint8(ModeSingle), append(slices.Clone(tc.teams[0]), tc.teams[1]...)
			if len(players) == 4 {
				mode = ModeTag
			}
			for i, order := range tc.starts {
				seq := uint32(i + 1)
				for _, x := range order {
					d.startAs(x, seq, mode, 2, tc.teams[0], tc.teams[1])
					d.clk.advance(300 * time.Millisecond)
				}
				d.tick(time.Second) // the match before may end here
				if got := d.tick(40 * time.Second); len(got) != 0 {
					t.Fatalf("match %d: settled in the fight: %+v", seq, got)
				}
				var s *Settlement
				for _, x := range players {
					if got, _, err := d.tbl.Report(d.sid, seq, x, wire.MatchOutcomeTeamAWin); got != nil {
						s = got
					} else if err != nil && len(order) == len(players) {
						t.Errorf("match %d: the result of %d: %v", seq, x, err)
					}
				}
				if len(order) < len(players) {
					continue
				}
				if s == nil || s.Status != wire.MatchStatusSettled || !findChange(t, s, 1).Won {
					t.Fatalf("match %d = %+v, want a's win settled", seq, s)
				}
				for _, x := range players {
					if ch := findChange(t, s, x); ch.MatchSeq != seq {
						t.Fatalf("match %d: %d gets number %d", seq, x, ch.MatchSeq)
					}
				}
			}
			for i := 0; i < 11; i++ {
				d.tick(time.Minute)
			}
			if n := len(d.tbl.matches); n != 0 {
				t.Fatalf("%d matches left open", n)
			}
		})
	}
}

// A START with a new number joins a match that began already only when an
// opponent answered its sender's older START just now. Everything else is a new
// match: a rematch, or the START of a player who was out of the room.
func TestStartOfARematchIsNotTakenForTheOldMatch(t *testing.T) {
	startB := func(d *duel, seq uint32) bool {
		return d.startAs(duelB, seq, ModeSingle, 2, []uint64{duelA}, []uint64{duelB})
	}
	startA := func(d *duel, seq uint32) bool {
		return d.startAs(duelA, seq, ModeSingle, 2, []uint64{duelA}, []uint64{duelB})
	}
	answered := func() *duel { // a's START 1 waited a minute for b's START 2
		d := &duel{t: t, clk: newClock(), sid: [8]byte{0xDA}}
		d.tbl = New(d.clk.now)
		startA(d, 1)
		d.quiet("the first match", time.Minute)
		if !startB(d, 2) {
			t.Fatal("b's START did not answer a's")
		}
		return d
	}
	d := answered()
	d.quiet("9.999 s", 9_999*time.Millisecond)
	if !startA(d, 2) {
		t.Fatal("9.999 s after b's: a's START did not join")
	}
	d = answered()
	d.quiet("10 s", 10*time.Second)
	if startA(d, 2) {
		t.Fatal("10 s after b's: a's START joined")
	}

	// He was out of the room since b's START, however shortly.
	d = answered()
	d.tbl.OnMemberLost(d.sid, duelA)
	d.quiet("2 s", 2*time.Second)
	d.tbl.OnMemberReturned(d.sid, duelA)
	if startA(d, 2) {
		t.Fatal("a's START joined a match he had been out of")
	}

	// A quick win, reported by one side only, and a rematch 9 s after the start.
	d = newDuel(t)
	d.quiet("7 s", 7*time.Second)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	d.quiet("9 s", 2*time.Second)
	if startB(d, 2) {
		t.Fatal("b's START of the rematch joined the match that has a result")
	}
	if !startA(d, 2) {
		t.Fatal("the rematch was not confirmed")
	}
	wantUntouched(t, "the first match", one(t, "next tick", d.tick(time.Second)), duelA, duelB)
}

// A player fights one match at a time: a Start of his that nobody answered is
// forgotten when he starts another.
func TestUnansweredStartIsForgotten(t *testing.T) {
	d := &duel{t: t, clk: newClock(), sid: [8]byte{0xD4}}
	d.tbl = New(d.clk.now)
	d.startAs(duelA, 1, ModeSingle, 2, []uint64{duelA}, []uint64{duelB})
	d.startAs(duelA, 2, ModeSingle, 3, []uint64{duelA}, []uint64{duelB})
	if d.startAs(duelB, 1, ModeSingle, 2, []uint64{duelA}, []uint64{duelB}) {
		t.Fatal("b's Start confirmed a match a had given up")
	}
	if !d.startAs(duelB, 2, ModeSingle, 3, []uint64{duelA}, []uint64{duelB}) {
		t.Fatal("b's Start of the current match did not confirm it")
	}
}

// A game that is started again counts its matches from 1 again. The START of a
// player who was out of the room in between is never one for the match he was
// out of, even with the same number: that match ends as a no-op and the rematch
// is rated.
func TestRestartedGameStartsANewMatch(t *testing.T) {
	for _, tc := range []struct {
		what  string
		gone  func(d *duel)
		first uint64 // whose START of the rematch arrives first
	}{
		{"lost, his START first", func(d *duel) { d.tbl.OnMemberLost(d.sid, duelB) }, duelB},
		{"lost, his START second", func(d *duel) { d.tbl.OnMemberLost(d.sid, duelB) }, duelA},
		{"left, his START first", func(d *duel) { d.tbl.OnMemberLeft(d.sid, duelB) }, duelB},
		{"left, his START second", func(d *duel) { d.tbl.OnMemberLeft(d.sid, duelB) }, duelA},
	} {
		t.Run(tc.what, func(t *testing.T) {
			d := newDuel(t) // number 1 on both sides
			d.clk.advance(40 * time.Second)
			d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
			tc.gone(d)
			d.quiet("starting the game again", 15*time.Second)
			d.tbl.OnMemberReturned(d.sid, duelB)
			d.quiet("in the lobby", 30*time.Second)

			seq := map[uint64]uint32{duelA: 2, duelB: 1}
			second := duelA + duelB - tc.first
			if d.startAs(tc.first, seq[tc.first], ModeSingle, 2, []uint64{duelA}, []uint64{duelB}) {
				t.Fatal("one START alone confirmed a match: it joined the old one")
			}
			if !d.startAs(second, seq[second], ModeSingle, 2, []uint64{duelA}, []uint64{duelB}) {
				t.Fatal("the second START did not confirm the rematch")
			}
			wantUntouched(t, "the old match", one(t, "next tick", d.tick(time.Second)), duelA, duelB)
			d.quiet("the rematch", 40*time.Second)
			d.report(duelA, 2, wire.MatchOutcomeTeamBWin)
			s := d.report(duelB, 1, wire.MatchOutcomeTeamBWin)
			if s == nil || s.Status != wire.MatchStatusSettled || !findChange(t, s, duelB).Won || findChange(t, s, duelA).GpDelta != -100 {
				t.Fatalf("the rematch = %+v, want b's win settled", s)
			}
			d.quiet("nothing left", time.Hour)
		})
	}

	// 2v2: 3, whose own START of the first match never came, was out of the room.
	d := &duel{t: t, clk: newClock(), sid: [8]byte{0xDC}}
	d.tbl = New(d.clk.now)
	teamA, teamB := []uint64{1, 3}, []uint64{2, 4}
	for _, x := range []uint64{1, 2, 4} {
		d.startAs(x, 5, ModeTag, 2, teamA, teamB)
	}
	d.tbl.OnMemberLost(d.sid, 3)
	d.quiet("10 s", 10*time.Second)
	d.tbl.OnMemberReturned(d.sid, 3)
	if d.startAs(3, 1, ModeTag, 2, teamA, teamB) {
		t.Fatal("3's START joined the match he had been out of")
	}
	if !d.startAs(2, 6, ModeTag, 2, teamA, teamB) {
		t.Fatal("2's START did not confirm the rematch")
	}
}

// The bonus for a won tournament is GP only: it is not one more win.
func TestRoomBonusKeepsTheStreak(t *testing.T) {
	d := &duel{t: t, clk: newClock(), sid: [8]byte{0xD5}}
	d.tbl = New(d.clk.now)
	in := makeRoomMembers(duelA, duelB) // two entrants: one win takes the tournament
	for _, x := range []uint64{duelA, duelB} {
		if _, err := d.tbl.Start(d.sid, 1, x, 1, ModeTournament, 2, []uint64{duelA}, []uint64{duelB}, in, duelSnap); err != nil {
			t.Fatal(err)
		}
	}
	d.clk.advance(time.Minute)
	d.report(duelA, 1, wire.MatchOutcomeTeamAWin)
	if s := d.report(duelB, 1, wire.MatchOutcomeTeamAWin); s == nil || findChange(t, s, duelA).KeepStreak || findChange(t, s, duelB).KeepStreak {
		t.Fatalf("a played match = %+v, want both streaks to change", s)
	}
	s, err := d.tbl.ClaimRoomBonus(d.sid, duelA, 1, ModeTournament, 2, duelSnap)
	if err != nil {
		t.Fatal(err)
	}
	if ch := findChange(t, s, duelA); !ch.KeepStreak || ch.GpDelta != 40 {
		t.Fatalf("bonus = %+v, want +40 GP and the streak kept", ch)
	}
}

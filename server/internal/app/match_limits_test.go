package app

import (
	"testing"
	"time"

	"d4ro/internal/limits"
	"d4ro/internal/matches"
	"d4ro/internal/wire"
)

// The default limits on rated wins stay out of a real player's way. The
// hardest real case is Survival: 100 wins in a row against one opponent, at
// 30 s a match, and right after it the same again.
func TestDefaultLimitsKeepSurvivalRated(t *testing.T) {
	st := Defaults()
	now := time.Date(2026, 12, 23, 12, 0, 0, 0, time.UTC)
	tbl := matches.New(func() time.Time { return now })
	tbl.SetLimits(limits.MatchLimits{MinDuration: time.Duration(st.MatchMinS) * time.Second, PairPerHour: st.MatchPairWinsPerH})
	sid := [8]byte{'S', 'U', 'R', 'V'}
	teamA, teamB := []uint64{1}, []uint64{2}
	seq := uint32(0)
	play := func(dur time.Duration) *matches.Settlement {
		t.Helper()
		seq++
		for _, x := range []uint64{1, 2} {
			if _, err := tbl.Start(sid, seq, x, 0, matches.ModeSurvival, 1, teamA, teamB, map[uint64]bool{1: true, 2: true},
				func(x uint64, _ uint8) matches.PlayerSnapshot { return matches.PlayerSnapshot{Xuid: x, Gp: 10_000} }); err != nil {
				t.Fatal(err)
			}
		}
		now = now.Add(dur)
		if _, _, err := tbl.Report(sid, seq, 1, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
		s, _, err := tbl.Report(sid, seq, 2, wire.MatchOutcomeTeamAWin)
		if err != nil || s == nil {
			t.Fatalf("match %d = (%+v, %v)", seq, s, err)
		}
		return s
	}
	for i := 1; i <= 200; i++ {
		if s := play(30 * time.Second); s.Status != wire.MatchStatusSettled {
			t.Fatalf("win %d in a row ended as status %d (%q), want it rated", i, s.Status, s.Unrated)
		}
	}
	now = now.Add(time.Hour)
	if s := play(5 * time.Second); s.Status != wire.MatchStatusSettled {
		t.Fatalf("a win after 5 s ended as status %d (%q), want it rated", s.Status, s.Unrated)
	}
	if s := play(4999 * time.Millisecond); s.Unrated != matches.UnratedTooFast {
		t.Fatalf("a win after 4.999 s = %+v, want it unrated", s)
	}
}

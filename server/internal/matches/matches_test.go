package matches

import (
	"errors"
	"math"
	"testing"
	"time"

	"d4ro/internal/limits"
	"d4ro/internal/wire"
)

type fakeClock struct {
	t time.Time
}

func newClock() *fakeClock {
	return &fakeClock{t: time.Date(2026, 12, 8, 12, 0, 0, 0, time.UTC)}
}

func (c *fakeClock) now() time.Time          { return c.t }
func (c *fakeClock) advance(d time.Duration) { c.t = c.t.Add(d) }

type snapStore map[uint64]PlayerSnapshot

func (s snapStore) snap(xuid uint64, track uint8) PlayerSnapshot {
	if p, ok := s[xuid]; ok {
		return p
	}
	return PlayerSnapshot{Xuid: xuid, Gp: 10_000, Streak: 0}
}

func makeRoomMembers(xuids ...uint64) map[uint64]bool {
	m := make(map[uint64]bool, len(xuids))
	for _, x := range xuids {
		m[x] = true
	}
	return m
}

func findChange(t *testing.T, s *Settlement, xuid uint64) PlayerChange {
	t.Helper()
	for _, c := range s.Changes {
		if c.Xuid == xuid {
			return c
		}
	}
	t.Fatalf("missing PlayerChange for xuid %d in %+v", xuid, s.Changes)
	return PlayerChange{}
}

func TestComputeDeltaMatches824439F8(t *testing.T) {
	// Equal 10k GP, 2 rounds.
	win, loss, dc := ComputeDelta(2, ModeSingle, 10_000, 10_000, 0, 0)
	if win != 10_100 || loss != 9_900 || dc != 9_600 {
		t.Fatalf("equal 10k 2r = (%d, %d, %d), want (10100, 9900, 9600)", win, loss, dc)
	}

	// 10k vs 164k GP, 3 rounds hits 1000 upset cap.
	win, loss, dc = ComputeDelta(3, ModeSingle, 10_000, 164_000, 0, 0)
	if win != 11_150 || loss != 9_850 || dc != 9_550 {
		t.Fatalf("10k vs 164k 3r = (%d, %d, %d), want (11150, 9850, 9550)", win, loss, dc)
	}

	// Reverse: 164k vs 10k GP, 3 rounds hits 1000 upset loss cap.
	win, loss, dc = ComputeDelta(3, ModeSingle, 164_000, 10_000, 0, 0)
	if win != 164_150 || loss != 162_850 || dc != 162_550 {
		t.Fatalf("164k vs 10k 3r = (%d, %d, %d), want (164150, 162850, 162550)", win, loss, dc)
	}

	// 20-win streak hits 200 cap at 2 rounds.
	win, _, _ = ComputeDelta(2, ModeSingle, 10_000, 10_000, 20, 0)
	if win != 10_300 {
		t.Fatalf("20-win streak winGP = %d, want 10300", win)
	}
	win, _, _ = ComputeDelta(2, ModeSingle, 10_000, 10_000, 35, 0)
	if win != 10_300 {
		t.Fatalf("35-win streak winGP = %d, want 10300", win)
	}

	// Modes 1, 4, 5 also apply streak bonus up to 200.
	for _, m := range []uint8{ModeTournament, ModeTag, ModeWinnerStays} {
		win, _, _ = ComputeDelta(2, m, 10_000, 10_000, 5, 0)
		if win != 10_150 {
			t.Fatalf("mode %d streak 5 winGP = %d, want 10150", m, win)
		}
	}

	// Mode 2 (Team) gives 0 streak bonus.
	win, loss, dc = ComputeDelta(2, ModeTeam, 10_000, 10_000, 20, 0)
	if win != 10_100 || loss != 9_900 || dc != 9_600 {
		t.Fatalf("mode 2 team = (%d, %d, %d), want (10100, 9900, 9600)", win, loss, dc)
	}

	// Mode 3 (Survival) uses survivalRound instead of streak, capped at 200.
	win, _, _ = ComputeDelta(2, ModeSurvival, 10_000, 10_000, 20, 5)
	if win != 10_150 {
		t.Fatalf("mode 3 survivalRound 5 winGP = %d, want 10150", win)
	}
	win, _, _ = ComputeDelta(2, ModeSurvival, 10_000, 10_000, 0, 25)
	if win != 10_300 {
		t.Fatalf("mode 3 survivalRound 25 winGP = %d, want 10300", win)
	}

	// rounds clamped 1..5.
	win, loss, _ = ComputeDelta(0, ModeSingle, 10_000, 10_000, 0, 0)
	if win != 10_050 || loss != 9_950 {
		t.Fatalf("rounds=0 clamp = (%d, %d), want (10050, 9950)", win, loss)
	}
	win, loss, _ = ComputeDelta(99, ModeSingle, 10_000, 10_000, 0, 0)
	if win != 10_250 || loss != 9_750 {
		t.Fatalf("rounds=99 clamp = (%d, %d), want (10250, 9750)", win, loss)
	}

	// loss and dc floor at 0.
	_, loss, dc = ComputeDelta(2, ModeSingle, 50, 50, 0, 0)
	if loss != 0 || dc != 0 {
		t.Fatalf("floor at 0 (own=50) = (%d, %d), want (0, 0)", loss, dc)
	}
	_, loss, dc = ComputeDelta(2, ModeSingle, 200, 200, 0, 0)
	if loss != 100 || dc != 0 {
		t.Fatalf("dc floor at 0 (own=200) = (%d, %d), want (100, 0)", loss, dc)
	}

	// Overflow guard for huge opponent GP.
	win, _, _ = ComputeDelta(5, ModeSingle, 10_000, math.MaxInt64, 0, 0)
	if win != 11_250 {
		t.Fatalf("MaxInt64 oppGP winGP = %d, want 11250", win)
	}
}

func TestStartValidationAndIndependentMatchSeq(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{1, 2, 3, 4, 5, 6, 7, 8}
	members := makeRoomMembers(101, 102, 103)
	snaps := snapStore{
		101: {Xuid: 101, Gp: 10_000, Streak: 2},
		102: {Xuid: 102, Gp: 10_000, Streak: 1},
	}

	// Invalid track, mode, rounds, team sizes, duplicates, missing members, sender outside teams.
	badCases := []struct {
		name   string
		sender uint64
		track  uint8
		mode   uint8
		rounds uint8
		a, b   []uint64
		snap   func(uint64, uint8) PlayerSnapshot
	}{
		{"bad track", 101, 2, 0, 2, []uint64{101}, []uint64{102}, snaps.snap},
		{"bad mode", 101, 1, 6, 2, []uint64{101}, []uint64{102}, snaps.snap},
		{"rounds 0", 101, 1, 0, 0, []uint64{101}, []uint64{102}, snaps.snap},
		{"rounds 6", 101, 1, 0, 6, []uint64{101}, []uint64{102}, snaps.snap},
		{"empty teamA", 102, 1, 0, 2, nil, []uint64{102}, snaps.snap},
		{"3 players teamA", 101, 1, 0, 2, []uint64{101, 102, 103}, []uint64{102}, snaps.snap},
		{"dup within team", 101, 1, 0, 2, []uint64{101, 101}, []uint64{102}, snaps.snap},
		{"dup across teams", 101, 1, 0, 2, []uint64{101}, []uint64{101}, snaps.snap},
		{"non-member", 101, 1, 0, 2, []uint64{101}, []uint64{999}, snaps.snap},
		{"sender not fighting", 103, 1, 0, 2, []uint64{101}, []uint64{102}, snaps.snap},
		{"nil snap", 101, 1, 0, 2, []uint64{101}, []uint64{102}, nil},
	}
	for _, tc := range badCases {
		confirmed, err := tbl.Start(sid, 1, tc.sender, tc.track, tc.mode, tc.rounds, tc.a, tc.b, members, tc.snap)
		if err == nil || confirmed {
			t.Errorf("%s: got confirmed=%v err=%v, want false and non-nil error", tc.name, confirmed, err)
		}
	}

	// Peer A calls Start with matchSeq=41; duplicate Start by A must not confirm.
	confirmed, err := tbl.Start(sid, 41, 101, 1, ModeSingle, 2, []uint64{101}, []uint64{102}, members, snaps.snap)
	if err != nil || confirmed {
		t.Fatalf("first Start: confirmed=%v err=%v, want false, nil", confirmed, err)
	}
	confirmed, err = tbl.Start(sid, 41, 101, 1, ModeSingle, 2, []uint64{101}, []uint64{102}, members, snaps.snap)
	if err != nil || confirmed {
		t.Fatalf("dup Start from A: confirmed=%v err=%v, want false, nil", confirmed, err)
	}

	// Report before confirmation must fail.
	if s, conflict, err := tbl.Report(sid, 41, 101, wire.MatchOutcomeTeamAWin); err == nil || s != nil || conflict {
		t.Fatalf("Report on unconfirmed match = (%v, %v, %v), want error", s, conflict, err)
	}

	// Update snapshot before confirmation to verify snapshot happens when confirmed.
	snaps[101] = PlayerSnapshot{Xuid: 101, Gp: 10_500, Streak: 3}

	// Peer B calls Start with independent matchSeq=7 -> confirms!
	confirmed, err = tbl.Start(sid, 7, 102, 1, ModeSingle, 2, []uint64{101}, []uint64{102}, members, snaps.snap)
	if err != nil || !confirmed {
		t.Fatalf("second Start: confirmed=%v err=%v, want true, nil", confirmed, err)
	}

	// Wrong matchSeq or invalid outcome on Report rejected.
	if _, _, err := tbl.Report(sid, 99, 101, wire.MatchOutcomeTeamAWin); err == nil {
		t.Fatal("Report with wrong matchSeq succeeded, want error")
	}
	if _, _, err := tbl.Report(sid, 41, 101, 99); err == nil {
		t.Fatal("Report with invalid outcome succeeded, want error")
	}

	// Valid reports with each peer's own matchSeq settle cleanly.
	if s, conflict, err := tbl.Report(sid, 41, 101, wire.MatchOutcomeTeamAWin); err != nil || s != nil || conflict {
		t.Fatalf("first Report = (%v, %v, %v), want nil, false, nil", s, conflict, err)
	}
	s, conflict, err := tbl.Report(sid, 7, 102, wire.MatchOutcomeTeamAWin)
	if err != nil || conflict || s == nil {
		t.Fatalf("second Report = (%v, %v, %v), want Settlement, false, nil", s, conflict, err)
	}
	if s.Status != wire.MatchStatusSettled {
		t.Fatalf("Status = %d, want %d", s.Status, wire.MatchStatusSettled)
	}
	c101 := findChange(t, s, 101)
	if c101.OldGP != 10_500 || c101.NewGP != 10_630 || c101.GpDelta != 130 || c101.NewStreak != 4 || !c101.Won || c101.MatchSeq != 41 {
		t.Fatalf("c101 = %+v, want OldGP=10500 NewGP=10630 GpDelta=130 NewStreak=4 Won=true MatchSeq=41", c101)
	}
	c102 := findChange(t, s, 102)
	if c102.OldGP != 10_000 || c102.NewGP != 9_900 || c102.GpDelta != -100 || c102.NewStreak != 0 || c102.Won || c102.MatchSeq != 7 {
		t.Fatalf("c102 = %+v, want OldGP=10000 NewGP=9900 GpDelta=-100 NewStreak=0 Won=false MatchSeq=7", c102)
	}
}

func TestSinglesAgreementAndConflict(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{2}
	members := makeRoomMembers(1, 2)
	snaps := snapStore{
		1: {Xuid: 1, Gp: 10_000, Streak: 2},
		2: {Xuid: 2, Gp: 10_000, Streak: 4},
	}

	// Match 1: Team A wins.
	if _, err := tbl.Start(sid, 1, 1, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 1, 2, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil || !ok {
		t.Fatalf("confirm failed: ok=%v err=%v", ok, err)
	}
	if s, _, err := tbl.Report(sid, 1, 1, wire.MatchOutcomeTeamAWin); err != nil || s != nil {
		t.Fatalf("report 1: s=%v err=%v", s, err)
	}
	s, conflict, err := tbl.Report(sid, 1, 2, wire.MatchOutcomeTeamAWin)
	if err != nil || conflict || s == nil {
		t.Fatalf("report 2: s=%v conflict=%v err=%v", s, conflict, err)
	}
	if s.Status != wire.MatchStatusSettled || s.Track != 1 || s.MatchSeq != 1 {
		t.Fatalf("settlement header = %+v", s)
	}
	c1 := findChange(t, s, 1)
	if c1.GpDelta != 120 || c1.NewGP != 10_120 || c1.NewStreak != 3 || !c1.Won {
		t.Fatalf("winner c1 = %+v", c1)
	}
	c2 := findChange(t, s, 2)
	if c2.GpDelta != -100 || c2.NewGP != 9_900 || c2.NewStreak != 0 || c2.Won {
		t.Fatalf("loser c2 = %+v", c2)
	}

	// Match 2: Conflicting reports (team_a_win vs team_b_win).
	snaps[1] = PlayerSnapshot{Xuid: 1, Gp: c1.NewGP, Streak: c1.NewStreak}
	snaps[2] = PlayerSnapshot{Xuid: 2, Gp: c2.NewGP, Streak: c2.NewStreak}
	if _, err := tbl.Start(sid, 2, 1, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 2, 2, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil || !ok {
		t.Fatalf("confirm match 2 failed: ok=%v err=%v", ok, err)
	}
	if s, conflict, err := tbl.Report(sid, 2, 1, wire.MatchOutcomeTeamAWin); err != nil || conflict || s != nil {
		t.Fatalf("conflict report 1: s=%v conflict=%v err=%v", s, conflict, err)
	}
	s, conflict, err = tbl.Report(sid, 2, 2, wire.MatchOutcomeTeamBWin)
	if err != nil || !conflict || s == nil {
		t.Fatalf("conflict report 2: s=%v conflict=%v err=%v, want Settlement, true, nil", s, conflict, err)
	}
	if s.Status != wire.MatchStatusConflict {
		t.Fatalf("Status = %d, want MatchStatusConflict (%d)", s.Status, wire.MatchStatusConflict)
	}
	for _, x := range []uint64{1, 2} {
		ch := findChange(t, s, x)
		if ch.GpDelta != 0 || ch.NewGP != ch.OldGP || ch.NewStreak != snaps[x].Streak || ch.Won {
			t.Fatalf("conflict change for %d = %+v, want 0 GP delta and preserved streak %d", x, ch, snaps[x].Streak)
		}
	}
}

func TestDrawPreservesGpAndStreak(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{3}
	members := makeRoomMembers(10, 20)
	snaps := snapStore{
		10: {Xuid: 10, Gp: 12_000, Streak: 5},
		20: {Xuid: 20, Gp: 15_000, Streak: 7},
	}

	if _, err := tbl.Start(sid, 1, 10, 0, ModeSingle, 3, []uint64{10}, []uint64{20}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 1, 20, 0, ModeSingle, 3, []uint64{10}, []uint64{20}, members, snaps.snap); err != nil || !ok {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sid, 1, 10, wire.MatchOutcomeDraw); err != nil {
		t.Fatal(err)
	}
	s, conflict, err := tbl.Report(sid, 1, 20, wire.MatchOutcomeDraw)
	if err != nil || conflict || s == nil {
		t.Fatalf("draw Report = (%v, %v, %v)", s, conflict, err)
	}
	if s.Status != wire.MatchStatusSettled || s.Track != 0 {
		t.Fatalf("draw settlement = %+v", s)
	}
	for _, x := range []uint64{10, 20} {
		ch := findChange(t, s, x)
		if ch.GpDelta != 0 || ch.NewGP != snaps[x].Gp || ch.NewStreak != snaps[x].Streak || ch.Won {
			t.Fatalf("draw change for %d = %+v", x, ch)
		}
	}
}

func TestUnilateralForfeitWhileConnectedRefused(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{4}
	members := makeRoomMembers(1, 2, 3)
	snaps := snapStore{
		1: {Xuid: 1, Gp: 10_000, Streak: 3},
		2: {Xuid: 2, Gp: 10_000, Streak: 4},
	}

	if _, err := tbl.Start(sid, 1, 1, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sid, 1, 2, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}

	// A sends forfeit_by_other while B is still connected in room (OnMemberLeft NOT called).
	s, conflict, err := tbl.Report(sid, 1, 1, wire.MatchOutcomeForfeitByOther)
	if err != nil || conflict || s != nil {
		t.Fatalf("unilateral forfeit_by_other = (%v, %v, %v), want nil, false, nil", s, conflict, err)
	}

	// Spectator leaving must NOT trigger forfeit on A vs B.
	tbl.OnMemberLeft(sid, 3)

	// 20 seconds pass: must NOT penalize B.
	clk.advance(20 * time.Second)
	if settled := tbl.Tick(clk.now()); len(settled) != 0 {
		t.Fatalf("Tick(+20s) unexpectedly settled: %+v", settled)
	}

	// Only 10-minute stale timeout aborts with 0 GP delta.
	clk.advance(10 * time.Minute)
	settled := tbl.Tick(clk.now())
	if len(settled) != 1 {
		t.Fatalf("Tick(+10m20s) len = %d, want 1", len(settled))
	}
	if settled[0].Status != wire.MatchStatusTimeout {
		t.Fatalf("Status = %d, want MatchStatusTimeout (%d)", settled[0].Status, wire.MatchStatusTimeout)
	}
	for _, x := range []uint64{1, 2} {
		ch := findChange(t, &settled[0], x)
		if ch.GpDelta != 0 || ch.NewGP != snaps[x].Gp || ch.NewStreak != snaps[x].Streak {
			t.Fatalf("timeout change for %d = %+v", x, ch)
		}
	}

	// Explicit forfeit_by_self penalizes ONLY the sender immediately.
	if _, err := tbl.Start(sid, 2, 1, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sid, 2, 2, 1, ModeSingle, 2, []uint64{1}, []uint64{2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	s, conflict, err = tbl.Report(sid, 2, 1, wire.MatchOutcomeForfeitBySelf)
	if err != nil || conflict || s == nil {
		t.Fatalf("forfeit_by_self = (%v, %v, %v)", s, conflict, err)
	}
	if s.Status != wire.MatchStatusForfeit {
		t.Fatalf("Status = %d, want MatchStatusForfeit", s.Status)
	}
	c1 := findChange(t, s, 1)
	if c1.NewGP != 9_600 || c1.GpDelta != -400 || c1.NewStreak != 0 || c1.Won {
		t.Fatalf("self-forfeiter c1 = %+v, want NewGP=9600 GpDelta=-400 NewStreak=0", c1)
	}
	c2 := findChange(t, s, 2)
	if c2.NewGP != 10_000 || c2.GpDelta != 0 || c2.NewStreak != 4 || c2.Won {
		t.Fatalf("opponent c2 = %+v, want 0 delta and preserved streak 4", c2)
	}
}

func TestHostRoomDeleteSurvivesForJoinerForfeit(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{5}
	host := uint64(100)
	joiner := uint64(200)
	members := makeRoomMembers(host, joiner)
	snaps := snapStore{
		host:   {Xuid: host, Gp: 10_000, Streak: 5},
		joiner: {Xuid: joiner, Gp: 10_000, Streak: 2},
	}

	if _, err := tbl.Start(sid, 1, host, 1, ModeSingle, 2, []uint64{host}, []uint64{joiner}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sid, 1, joiner, 1, ModeSingle, 2, []uint64{host}, []uint64{joiner}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}

	// Host rage-quits via ROOM_DELETE.
	tbl.OnMemberLeft(sid, host)
	tbl.OnRoomRemoved(sid, []uint64{host, joiner})

	// 2s later joiner sends MATCH_RESULT(forfeit_by_other) -> settles immediately against host!
	clk.advance(2 * time.Second)
	s, conflict, err := tbl.Report(sid, 1, joiner, wire.MatchOutcomeForfeitByOther)
	if err != nil || conflict || s == nil {
		t.Fatalf("joiner Report(forfeit_by_other) = (%v, %v, %v), want immediate settlement", s, conflict, err)
	}
	if s.Status != wire.MatchStatusForfeit {
		t.Fatalf("Status = %d, want MatchStatusForfeit", s.Status)
	}
	chHost := findChange(t, s, host)
	if chHost.NewGP != 9_600 || chHost.GpDelta != -400 || chHost.NewStreak != 0 || chHost.Won {
		t.Fatalf("departed host = %+v, want NewGP=9600 GpDelta=-400 NewStreak=0", chHost)
	}
	chJoiner := findChange(t, s, joiner)
	if chJoiner.NewGP != 10_000 || chJoiner.GpDelta != 0 || chJoiner.NewStreak != 2 || chJoiner.Won {
		t.Fatalf("joiner = %+v, want 0 delta and preserved streak 2", chJoiner)
	}

	// Also verify 20s post-disconnect grace window settles in Tick if joiner never reports.
	sid2 := [8]byte{6}
	if _, err := tbl.Start(sid2, 1, host, 1, ModeSingle, 2, []uint64{host}, []uint64{joiner}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sid2, 1, joiner, 1, ModeSingle, 2, []uint64{host}, []uint64{joiner}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	tbl.OnMemberLeft(sid2, host)
	tbl.OnRoomRemoved(sid2, []uint64{host, joiner})
	clk.advance(14 * time.Second)
	if got := tbl.Tick(clk.now()); len(got) != 0 {
		t.Fatalf("Tick(+14s) settled too early: %+v", got)
	}
	clk.advance(6 * time.Second)
	got := tbl.Tick(clk.now())
	if len(got) != 1 || got[0].Status != wire.MatchStatusForfeit {
		t.Fatalf("Tick(+20s) = %+v, want 1 forfeit settlement", got)
	}
	if ch := findChange(t, &got[0], host); ch.NewGP != 9_600 || ch.NewStreak != 0 {
		t.Fatalf("20s grace host = %+v", ch)
	}
	if ch := findChange(t, &got[0], joiner); ch.GpDelta != 0 || ch.NewStreak != 2 {
		t.Fatalf("20s grace joiner = %+v", ch)
	}
}

func TestTag2v2LeaverOnlyPenalty(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{7}
	const a1, a2, b1, b2 uint64 = 11, 12, 21, 22
	members := makeRoomMembers(a1, a2, b1, b2)
	snaps := snapStore{
		a1: {Xuid: a1, Gp: 10_000, Streak: 2},
		a2: {Xuid: a2, Gp: 10_000, Streak: 6},
		b1: {Xuid: b1, Gp: 10_000, Streak: 3},
		b2: {Xuid: b2, Gp: 10_000, Streak: 1},
	}

	if _, err := tbl.Start(sid, 1, a1, 1, ModeTag, 2, []uint64{a1, a2}, []uint64{b1, b2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 1, b1, 1, ModeTag, 2, []uint64{a2, a1}, []uint64{b2, b1}, members, snaps.snap); err != nil || !ok {
		t.Fatalf("2v2 confirm failed: ok=%v err=%v", ok, err)
	}

	// Only A2 disconnects, B1 reports forfeit_by_other.
	tbl.OnMemberLeft(sid, a2)
	s, conflict, err := tbl.Report(sid, 1, b1, wire.MatchOutcomeForfeitByOther)
	if err != nil || conflict || s == nil {
		t.Fatalf("2v2 forfeit report = (%v, %v, %v)", s, conflict, err)
	}
	if s.Status != wire.MatchStatusForfeit {
		t.Fatalf("Status = %d, want MatchStatusForfeit", s.Status)
	}

	chA2 := findChange(t, s, a2)
	if chA2.NewGP != 9_600 || chA2.GpDelta != -400 || chA2.NewStreak != 0 || chA2.Won {
		t.Fatalf("leaver a2 = %+v, want NewGP=9600 GpDelta=-400 NewStreak=0", chA2)
	}
	for _, x := range []uint64{a1, b1, b2} {
		ch := findChange(t, s, x)
		if ch.GpDelta != 0 || ch.NewGP != snaps[x].Gp || ch.NewStreak != snaps[x].Streak || ch.Won {
			t.Fatalf("innocent player %d = %+v, want 0 delta and preserved streak %d", x, ch, snaps[x].Streak)
		}
	}
}

func TestTag2v2UsesMaxTeammateGP(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{8}
	const a1, a2, b1, b2 uint64 = 101, 102, 201, 202
	members := makeRoomMembers(a1, a2, b1, b2)
	snaps := snapStore{
		a1: {Xuid: a1, Gp: 10_000, Streak: 0},
		a2: {Xuid: a2, Gp: 30_000, Streak: 0},
		b1: {Xuid: b1, Gp: 10_000, Streak: 0},
		b2: {Xuid: b2, Gp: 12_000, Streak: 0},
	}

	// Start with A1 and B1 (also verifies canonical sorted key across teammate order).
	if _, err := tbl.Start(sid, 1, a1, 1, ModeTag, 2, []uint64{a1, a2}, []uint64{b1, b2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 1, b1, 1, ModeTag, 2, []uint64{a2, a1}, []uint64{b2, b1}, members, snaps.snap); err != nil || !ok {
		t.Fatalf("2v2 confirm failed: ok=%v err=%v", ok, err)
	}

	// B1 and A1 report Team B win -> triggers 2s tag collection window until all 4 report or 2s elapses.
	if s, _, err := tbl.Report(sid, 1, a1, wire.MatchOutcomeTeamBWin); err != nil || s != nil {
		t.Fatalf("a1 report = (%v, %v)", s, err)
	}
	if s, _, err := tbl.Report(sid, 1, b1, wire.MatchOutcomeTeamBWin); err != nil || s != nil {
		t.Fatalf("b1 report should wait 2s collection window, got %v err=%v", s, err)
	}
	clk.advance(1500 * time.Millisecond)
	if settled := tbl.Tick(clk.now()); len(settled) != 0 {
		t.Fatalf("Tick(+1.5s) settled early: %+v", settled)
	}
	clk.advance(500 * time.Millisecond)
	settled := tbl.Tick(clk.now())
	if len(settled) != 1 {
		t.Fatalf("Tick(+2s) len = %d, want 1", len(settled))
	}
	s := &settled[0]
	if s.Status != wire.MatchStatusSettled {
		t.Fatalf("Status = %d, want MatchStatusSettled", s.Status)
	}

	// 30000 vs 12000, 2 rounds -> base=100, upset=((30000-12000)*2)/50 = 720 -> +/-820.
	if c := findChange(t, s, b1); c.NewGP != 10_820 || c.GpDelta != 820 || c.NewStreak != 1 || !c.Won {
		t.Fatalf("b1 = %+v, want NewGP=10820 GpDelta=820", c)
	}
	if c := findChange(t, s, b2); c.NewGP != 12_820 || c.GpDelta != 820 || c.NewStreak != 1 || !c.Won {
		t.Fatalf("b2 = %+v, want NewGP=12820 GpDelta=820", c)
	}
	if c := findChange(t, s, a1); c.NewGP != 9_180 || c.GpDelta != -820 || c.NewStreak != 0 || c.Won {
		t.Fatalf("a1 = %+v, want NewGP=9180 GpDelta=-820", c)
	}
	if c := findChange(t, s, a2); c.NewGP != 29_180 || c.GpDelta != -820 || c.NewStreak != 0 || c.Won {
		t.Fatalf("a2 = %+v, want NewGP=29180 GpDelta=-820", c)
	}
}

func TestMultiRunRoomBonus(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{9}
	const p1, p2, p3, p4 uint64 = 1, 2, 3, 4
	members := makeRoomMembers(p1, p2, p3, p4)
	snaps := snapStore{
		p1: {Xuid: p1, Gp: 10_000, Streak: 2},
		p2: {Xuid: p2, Gp: 10_000, Streak: 0},
		p3: {Xuid: p3, Gp: 10_000, Streak: 0},
		p4: {Xuid: p4, Gp: 10_000, Streak: 0},
	}

	settle1v1 := func(seq uint32, mode, rounds uint8, a, b uint64, outcome uint8) {
		t.Helper()
		if _, err := tbl.Start(sid, seq, a, 1, mode, rounds, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
			t.Fatalf("Start A: %v", err)
		}
		if ok, err := tbl.Start(sid, seq, b, 1, mode, rounds, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil || !ok {
			t.Fatalf("Start B: ok=%v err=%v", ok, err)
		}
		if _, _, err := tbl.Report(sid, seq, a, outcome); err != nil {
			t.Fatalf("Report A: %v", err)
		}
		s, conflict, err := tbl.Report(sid, seq, b, outcome)
		if err != nil || conflict || s == nil {
			t.Fatalf("Report B: s=%v conflict=%v err=%v", s, conflict, err)
		}
		for _, ch := range s.Changes {
			snaps[ch.Xuid] = PlayerSnapshot{Xuid: ch.Xuid, Gp: ch.NewGP, Streak: ch.NewStreak}
		}
	}

	// 4-player Tournament: requires 2 wins + latest match win.
	tbl.RecordRoomPeak(sid, 4)
	settle1v1(1, ModeTournament, 3, p1, p2, wire.MatchOutcomeTeamAWin)
	if _, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeTournament, 3, snaps.snap); err == nil {
		t.Fatal("ClaimRoomBonus at 1/2 tournament wins succeeded, want error")
	}

	settle1v1(2, ModeTournament, 3, p1, p3, wire.MatchOutcomeTeamAWin)
	// Non-winner cannot claim.
	if _, err := tbl.ClaimRoomBonus(sid, p3, 1, ModeTournament, 3, snaps.snap); err == nil {
		t.Fatal("ClaimRoomBonus by loser succeeded, want error")
	}

	// Claimant p1 claims 3 * 4 * 10 = 120 GP.
	preGP := snaps[p1].Gp
	preStreak := snaps[p1].Streak
	bonus, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeTournament, 3, snaps.snap)
	if err != nil {
		t.Fatalf("ClaimRoomBonus tournament 1: %v", err)
	}
	if bonus.MatchSeq != 0 || bonus.Status != wire.MatchStatusSettled {
		t.Fatalf("bonus header = %+v", bonus)
	}
	ch := findChange(t, bonus, p1)
	if ch.OldGP != preGP || ch.NewGP != preGP+120 || ch.GpDelta != 120 || ch.NewStreak != preStreak || !ch.Won {
		t.Fatalf("tournament 1 bonus = %+v, want +120 GP and preserved streak %d", ch, preStreak)
	}
	snaps[p1] = PlayerSnapshot{Xuid: p1, Gp: ch.NewGP, Streak: ch.NewStreak}

	// Immediate duplicate claim must fail.
	if _, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeTournament, 3, snaps.snap); err == nil {
		t.Fatal("duplicate ClaimRoomBonus succeeded, want error")
	}

	// Second tournament in same sid after 2 more settled wins.
	settle1v1(3, ModeTournament, 3, p1, p4, wire.MatchOutcomeTeamAWin)
	settle1v1(4, ModeTournament, 3, p1, p2, wire.MatchOutcomeTeamAWin)
	preGP = snaps[p1].Gp
	preStreak = snaps[p1].Streak
	bonus2, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeTournament, 3, snaps.snap)
	if err != nil {
		t.Fatalf("ClaimRoomBonus tournament 2: %v", err)
	}
	ch2 := findChange(t, bonus2, p1)
	if ch2.GpDelta != 120 || ch2.NewGP != preGP+120 || ch2.NewStreak != preStreak || !ch2.Won {
		t.Fatalf("tournament 2 bonus = %+v", ch2)
	}

	// Team Battle bonus: (losing_team_size * 50) / winning_team_size.
	sidTeam := [8]byte{10}
	tbl.RecordRoomPeak(sidTeam, 5)
	teamMembers := makeRoomMembers(1, 2, 3, 4, 5)
	settleTeam := func(seq uint32, a, b uint64, outcome uint8) {
		t.Helper()
		if _, err := tbl.Start(sidTeam, seq, a, 1, ModeTeam, 2, []uint64{a}, []uint64{b}, teamMembers, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, err := tbl.Start(sidTeam, seq, b, 1, ModeTeam, 2, []uint64{a}, []uint64{b}, teamMembers, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sidTeam, seq, a, outcome); err != nil {
			t.Fatal(err)
		}
		if s, _, err := tbl.Report(sidTeam, seq, b, outcome); err != nil || s == nil {
			t.Fatalf("team settle: %v %v", s, err)
		}
	}
	// Team A: {1, 2} (2 wins); Team B: {3, 4, 5} (1 win) -> (3 * 50) / 2 = 75.
	settleTeam(1, 1, 3, wire.MatchOutcomeTeamAWin)
	settleTeam(2, 2, 4, wire.MatchOutcomeTeamBWin)
	settleTeam(3, 2, 5, wire.MatchOutcomeTeamAWin)
	if _, err := tbl.ClaimRoomBonus(sidTeam, 3, 1, ModeTeam, 2, snaps.snap); err == nil {
		t.Fatal("losing team claimed Team Battle bonus, want error")
	}
	tb, err := tbl.ClaimRoomBonus(sidTeam, 1, 1, ModeTeam, 2, snaps.snap)
	if err != nil {
		t.Fatalf("winning team claim failed: %v", err)
	}
	if ch := findChange(t, tb, 1); ch.GpDelta != 75 || !ch.Won {
		t.Fatalf("team battle bonus = %+v, want +75", ch)
	}
	if _, err := tbl.ClaimRoomBonus(sidTeam, 1, 1, ModeTeam, 2, snaps.snap); err == nil {
		t.Fatal("duplicate Team Battle claim by player 1 succeeded, want error")
	}
	// Teammate 2 on the winning team can also claim once; claiming resets the run cleanly.
	tb2, err := tbl.ClaimRoomBonus(sidTeam, 2, 1, ModeTeam, 2, snaps.snap)
	if err != nil {
		t.Fatalf("winning teammate 2 claim failed: %v", err)
	}
	if ch := findChange(t, tb2, 2); ch.GpDelta != 75 || !ch.Won {
		t.Fatalf("team battle teammate 2 bonus = %+v, want +75", ch)
	}
	if _, err := tbl.ClaimRoomBonus(sidTeam, 2, 1, ModeTeam, 2, snaps.snap); err == nil {
		t.Fatal("duplicate Team Battle claim by player 2 succeeded, want error")
	}
	// Back-to-back Team Battle run in same sid.
	settleTeam(4, 1, 3, wire.MatchOutcomeTeamBWin)
	if _, err := tbl.ClaimRoomBonus(sidTeam, 3, 1, ModeTeam, 2, snaps.snap); err != nil {
		t.Fatalf("second Team Battle run winner claim failed: %v", err)
	}

	// Survival-100: rejects at 99, grants +500 at 100 consecutive settled wins.
	sidSurv := [8]byte{11}
	tbl.RecordRoomPeak(sidSurv, 2)
	survMembers := makeRoomMembers(p1, p2)
	for i := uint32(1); i <= 99; i++ {
		if _, err := tbl.Start(sidSurv, i, p1, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, survMembers, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, err := tbl.Start(sidSurv, i, p2, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, survMembers, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sidSurv, i, p1, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
		s, _, err := tbl.Report(sidSurv, i, p2, wire.MatchOutcomeTeamAWin)
		if err != nil || s == nil {
			t.Fatalf("survival win %d failed: %v %v", i, s, err)
		}
		for _, ch := range s.Changes {
			snaps[ch.Xuid] = PlayerSnapshot{Xuid: ch.Xuid, Gp: ch.NewGP, Streak: ch.NewStreak}
		}
	}
	if _, err := tbl.ClaimRoomBonus(sidSurv, p1, 1, ModeSurvival, 2, snaps.snap); err == nil {
		t.Fatal("ClaimRoomBonus at 99 survival wins succeeded, want error")
	}

	// 100th win.
	if _, err := tbl.Start(sidSurv, 100, p1, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, survMembers, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sidSurv, 100, p2, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, survMembers, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sidSurv, 100, p1, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	s100, _, err := tbl.Report(sidSurv, 100, p2, wire.MatchOutcomeTeamAWin)
	if err != nil || s100 == nil {
		t.Fatalf("survival win 100 failed: %v", err)
	}
	for _, ch := range s100.Changes {
		snaps[ch.Xuid] = PlayerSnapshot{Xuid: ch.Xuid, Gp: ch.NewGP, Streak: ch.NewStreak}
	}

	preGP = snaps[p1].Gp
	preStreak = snaps[p1].Streak
	sb, err := tbl.ClaimRoomBonus(sidSurv, p1, 1, ModeSurvival, 2, snaps.snap)
	if err != nil {
		t.Fatalf("ClaimRoomBonus survival-100 failed: %v", err)
	}
	chS := findChange(t, sb, p1)
	if chS.GpDelta != 500 || chS.NewGP != preGP+500 || chS.NewStreak != preStreak || !chS.Won {
		t.Fatalf("survival-100 bonus = %+v, want +500 GP", chS)
	}
	if _, err := tbl.ClaimRoomBonus(sidSurv, p1, 1, ModeSurvival, 2, snaps.snap); err == nil {
		t.Fatal("duplicate survival-100 claim succeeded, want error")
	}
}

func TestTag2v2And2v1EdgeCases(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{20}
	const a1, a2, b1, b2 uint64 = 1, 2, 3, 4
	members := makeRoomMembers(a1, a2, b1, b2)
	snaps := snapStore{
		a1: {Xuid: a1, Gp: 10_000, Streak: 0},
		a2: {Xuid: a2, Gp: 10_000, Streak: 0},
		b1: {Xuid: b1, Gp: 10_000, Streak: 0},
		b2: {Xuid: b2, Gp: 10_000, Streak: 0},
	}

	// All 4 reporting settles immediately without waiting 2s, and teammates who didn't Start can still Report.
	if _, err := tbl.Start(sid, 10, a1, 1, ModeTag, 2, []uint64{a1, a2}, []uint64{b1, b2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 20, b1, 1, ModeTag, 2, []uint64{a1, a2}, []uint64{b1, b2}, members, snaps.snap); err != nil || !ok {
		t.Fatal(err)
	}
	// Late Start from a2 after confirmation returns true cleanly.
	if ok, err := tbl.Start(sid, 30, a2, 1, ModeTag, 2, []uint64{a1, a2}, []uint64{b1, b2}, members, snaps.snap); err != nil || !ok {
		t.Fatalf("late Start from a2 = (%v, %v)", ok, err)
	}
	if _, _, err := tbl.Report(sid, 10, a1, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sid, 20, b1, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	if s, _, err := tbl.Report(sid, 30, a2, wire.MatchOutcomeTeamAWin); err != nil || s != nil {
		t.Fatalf("3/4 report = (%v, %v)", s, err)
	}
	s, conflict, err := tbl.Report(sid, 40, b2, wire.MatchOutcomeTeamAWin)
	if err != nil || conflict || s == nil {
		t.Fatalf("4/4 report = (%v, %v, %v), want immediate settlement", s, conflict, err)
	}
	if c := findChange(t, s, b2); c.MatchSeq != 40 || c.NewGP != 9_900 {
		t.Fatalf("b2 = %+v", c)
	}

	// Conflict during 2s collection window aborts with MatchStatusConflict.
	if _, err := tbl.Start(sid, 11, a1, 1, ModeTag, 2, []uint64{a1, a2}, []uint64{b1}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sid, 21, b1, 1, ModeTag, 2, []uint64{a1, a2}, []uint64{b1}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sid, 11, a1, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	if s, _, err := tbl.Report(sid, 21, b1, wire.MatchOutcomeTeamAWin); err != nil || s != nil {
		t.Fatalf("2v1 2/3 report = (%v, %v)", s, err)
	}
	s, conflict, err = tbl.Report(sid, 31, a2, wire.MatchOutcomeTeamBWin)
	if err != nil || !conflict || s == nil || s.Status != wire.MatchStatusConflict {
		t.Fatalf("2v1 conflicting 3rd report = (%v, %v, %v)", s, conflict, err)
	}
	for _, x := range []uint64{a1, a2, b1} {
		if c := findChange(t, s, x); c.GpDelta != 0 || c.NewGP != 10_000 {
			t.Fatalf("conflict %d = %+v", x, c)
		}
	}
}

func TestDisconnectAndRoomDeleteEdgeCases(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{30}
	const a, b uint64 = 1, 2
	members := makeRoomMembers(a, b)
	snaps := snapStore{
		a: {Xuid: a, Gp: 10_000, Streak: 2},
		b: {Xuid: b, Gp: 10_000, Streak: 2},
	}

	// Normal matching report within 15s grace window after A leaves settles normally (no DC penalty).
	if _, err := tbl.Start(sid, 1, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sid, 1, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sid, 1, a, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	tbl.OnMemberLeft(sid, a)
	clk.advance(3 * time.Second)
	s, conflict, err := tbl.Report(sid, 1, b, wire.MatchOutcomeTeamAWin)
	if err != nil || conflict || s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("normal settle during grace = (%v, %v, %v)", s, conflict, err)
	}
	if ch := findChange(t, s, a); ch.NewGP != 10_120 || !ch.Won {
		t.Fatalf("winner a during grace = %+v", ch)
	}

	// Rage-quitter sending fake TeamAWin before pulling the plug still takes DC penalty on forfeit_by_other.
	if _, err := tbl.Start(sid, 2, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sid, 2, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sid, 2, a, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	tbl.OnMemberLeft(sid, a)
	s, conflict, err = tbl.Report(sid, 2, b, wire.MatchOutcomeForfeitByOther)
	if err != nil || conflict || s == nil || s.Status != wire.MatchStatusForfeit {
		t.Fatalf("rage-quit forfeit = (%v, %v, %v)", s, conflict, err)
	}
	if ch := findChange(t, s, a); ch.NewGP != 9_600 || ch.NewStreak != 0 {
		t.Fatalf("rage-quitter a = %+v, want dcGP 9600", ch)
	}

	// OnRoomRemoved without OnMemberLeft survives 29s and expires at 30s with MatchStatusTimeout.
	sidRm := [8]byte{31}
	if _, err := tbl.Start(sidRm, 1, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sidRm, 1, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	tbl.OnRoomRemoved(sidRm, []uint64{a, b})
	clk.advance(29 * time.Second)
	if got := tbl.Tick(clk.now()); len(got) != 0 {
		t.Fatalf("Tick(+29s) expired removed room early: %+v", got)
	}
	clk.advance(1 * time.Second)
	got := tbl.Tick(clk.now())
	if len(got) != 1 || got[0].Status != wire.MatchStatusTimeout {
		t.Fatalf("Tick(+30s) = %+v, want 1 timeout", got)
	}

	// Unconfirmed match is pruned cleanly when a starter leaves.
	sidUnconf := [8]byte{32}
	if _, err := tbl.Start(sidUnconf, 1, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	tbl.OnMemberLeft(sidUnconf, a)
	if ok, err := tbl.Start(sidUnconf, 1, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil || ok {
		t.Fatalf("B starting after A left unconfirmed match = (%v, %v), want false, nil", ok, err)
	}
}

func TestRoomBonusEdgeCases(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{40}
	const p1, p2 uint64 = 1, 2
	members := makeRoomMembers(p1, p2)
	snaps := snapStore{
		p1: {Xuid: p1, Gp: 10_000, Streak: 0},
		p2: {Xuid: p2, Gp: 10_000, Streak: 0},
	}

	// Invalid ClaimRoomBonus inputs.
	if _, err := tbl.ClaimRoomBonus(sid, p1, 2, ModeTournament, 2, snaps.snap); err == nil {
		t.Fatal("invalid track accepted")
	}
	if _, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeTournament, 0, snaps.snap); err == nil {
		t.Fatal("rounds=0 accepted")
	}
	if _, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeSingle, 2, snaps.snap); err == nil {
		t.Fatal("ModeSingle accepted for room bonus")
	}
	if _, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeTournament, 2, nil); err == nil {
		t.Fatal("nil snap accepted")
	}

	// Tournament cap at 800 AND round-spoofing capped to settled match rounds.
	tbl.RecordRoomPeak(sid, 20) // need ceil(log2(20)) = 5 wins; 5*20*10 = 1000 -> capped at 800
	for seq := uint32(1); seq <= 5; seq++ {
		if _, err := tbl.Start(sid, seq, p1, 1, ModeTournament, 5, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, err := tbl.Start(sid, seq, p2, 1, ModeTournament, 5, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sid, seq, p1, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
		if s, _, err := tbl.Report(sid, seq, p2, wire.MatchOutcomeTeamAWin); err != nil || s == nil {
			t.Fatalf("tourney match %d failed: %v", seq, err)
		}
	}
	b, err := tbl.ClaimRoomBonus(sid, p1, 1, ModeTournament, 5, snaps.snap)
	if err != nil {
		t.Fatalf("ClaimRoomBonus 800 cap: %v", err)
	}
	if c := findChange(t, b, p1); c.GpDelta != 800 {
		t.Fatalf("800 cap bonus = %+v", c)
	}

	// Team Battle 750 cap: 16 losing-team players vs 1 winning-team player -> 16*50/1 = 800 -> 750.
	sidTeamCap := [8]byte{43}
	capMembers := makeRoomMembers(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17)
	for opp := uint64(2); opp <= 17; opp++ {
		seq := uint32(opp - 1)
		if _, err := tbl.Start(sidTeamCap, seq, 1, 1, ModeTeam, 2, []uint64{1}, []uint64{opp}, capMembers, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, err := tbl.Start(sidTeamCap, seq, opp, 1, ModeTeam, 2, []uint64{1}, []uint64{opp}, capMembers, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sidTeamCap, seq, 1, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sidTeamCap, seq, opp, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
	}
	bTeamCap, err := tbl.ClaimRoomBonus(sidTeamCap, 1, 1, ModeTeam, 2, snaps.snap)
	if err != nil {
		t.Fatalf("ClaimRoomBonus team 750 cap: %v", err)
	}
	if c := findChange(t, bTeamCap, 1); c.GpDelta != 750 {
		t.Fatalf("team 750 cap bonus = %+v", c)
	}

	// Round-spoofing guard: 1-round tournament matches cannot claim 5-round bonus.
	sidSpoof := [8]byte{41}
	tbl.RecordRoomPeak(sidSpoof, 4)
	for seq := uint32(1); seq <= 2; seq++ {
		if _, err := tbl.Start(sidSpoof, seq, p1, 1, ModeTournament, 1, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, err := tbl.Start(sidSpoof, seq, p2, 1, ModeTournament, 1, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sidSpoof, seq, p1, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sidSpoof, seq, p2, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
	}
	bSpoof, err := tbl.ClaimRoomBonus(sidSpoof, p1, 1, ModeTournament, 5, snaps.snap)
	if err != nil {
		t.Fatalf("ClaimRoomBonus spoof test: %v", err)
	}
	if c := findChange(t, bSpoof, p1); c.GpDelta != 40 {
		t.Fatalf("round-spoof bonus = %+v, want 40 (1*4*10)", c)
	}

	// Survival loss at 99 resets survival streak so 1 more win does NOT unlock Survival-100.
	sidSurv := [8]byte{42}
	for seq := uint32(1); seq <= 99; seq++ {
		if _, err := tbl.Start(sidSurv, seq, p1, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, err := tbl.Start(sidSurv, seq, p2, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if _, _, err := tbl.Report(sidSurv, seq, p1, wire.MatchOutcomeTeamAWin); err != nil {
			t.Fatal(err)
		}
		s, _, err := tbl.Report(sidSurv, seq, p2, wire.MatchOutcomeTeamAWin)
		if err != nil || s == nil {
			t.Fatal(err)
		}
		// Verify survival bonus on match 1 is +10 (100+10=110) and on match 2 is +120.
		if seq == 1 && findChange(t, s, p1).GpDelta != 110 {
			t.Fatalf("survival match 1 delta = %d, want 110", findChange(t, s, p1).GpDelta)
		}
		if seq == 2 && findChange(t, s, p1).GpDelta != 120 {
			t.Fatalf("survival match 2 delta = %d, want 120", findChange(t, s, p1).GpDelta)
		}
	}
	// p1 loses match 100 -> resets p1 survival count to 0.
	if _, err := tbl.Start(sidSurv, 100, p1, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sidSurv, 100, p2, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sidSurv, 100, p1, wire.MatchOutcomeTeamBWin); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sidSurv, 100, p2, wire.MatchOutcomeTeamBWin); err != nil {
		t.Fatal(err)
	}
	// p1 wins match 101 -> still only 1 win, not 100!
	if _, err := tbl.Start(sidSurv, 101, p1, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.Start(sidSurv, 101, p2, 1, ModeSurvival, 2, []uint64{p1}, []uint64{p2}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sidSurv, 101, p1, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	if _, _, err := tbl.Report(sidSurv, 101, p2, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.ClaimRoomBonus(sidSurv, p1, 1, ModeSurvival, 2, snaps.snap); err == nil {
		t.Fatal("ClaimRoomBonus succeeded after interrupted 99-win survival streak")
	}
}

func TestUnrankedAlphaMatchSettlementAndStickyOR(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	sid := [8]byte{60}
	const a, b uint64 = 101, 102
	members := makeRoomMembers(a, b)
	snaps := snapStore{
		a: {Xuid: a, Gp: 10_000, Streak: 3},
		b: {Xuid: b, Gp: 10_000, Streak: 5},
	}

	// 1. Both peers attest unrankedAlpha=true -> GpDelta=0, KeepStreak=true, winner CashBase==winDelta (130), loser CashBase==0.
	if ok, err := tbl.StartWithFlags(sid, 1, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap); err != nil || ok {
		t.Fatalf("first StartWithFlags = (%v, %v), want (false, nil)", ok, err)
	}
	if ok, err := tbl.StartWithFlags(sid, 1, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap); err != nil || !ok {
		t.Fatalf("second StartWithFlags = (%v, %v), want (true, nil)", ok, err)
	}
	if _, _, err := tbl.Report(sid, 1, a, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	s, conflict, err := tbl.Report(sid, 1, b, wire.MatchOutcomeTeamAWin)
	if err != nil || conflict || s == nil || s.Status != wire.MatchStatusSettled {
		t.Fatalf("both-alpha settle = (%+v, %v, %v)", s, conflict, err)
	}
	ca := findChange(t, s, a)
	cb := findChange(t, s, b)
	if ca.OldGP != 10_000 || ca.NewGP != 10_000 || ca.GpDelta != 0 || ca.CashBase != 130 || ca.NewStreak != 3 || !ca.KeepStreak || !ca.Won {
		t.Fatalf("winner ca = %+v, want GpDelta=0 CashBase=130 KeepStreak=true Won=true NewStreak=3", ca)
	}
	if cb.OldGP != 10_000 || cb.NewGP != 10_000 || cb.GpDelta != 0 || cb.CashBase != 0 || cb.NewStreak != 5 || !cb.KeepStreak || cb.Won {
		t.Fatalf("loser cb = %+v, want GpDelta=0 CashBase=0 KeepStreak=true Won=false NewStreak=5", cb)
	}

	// 2. Sticky-OR anti-spoof: peer A sends false, peer B sends true -> unranked.
	if _, err := tbl.Start(sid, 2, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.StartWithFlags(sid, 2, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap); err != nil || !ok {
		t.Fatalf("sticky-OR B=true confirm = (%v, %v)", ok, err)
	}
	if _, _, err := tbl.Report(sid, 2, a, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	s, _, err = tbl.Report(sid, 2, b, wire.MatchOutcomeTeamAWin)
	if err != nil || s == nil {
		t.Fatalf("sticky-OR B=true settle = (%v, %v)", s, err)
	}
	if c := findChange(t, s, a); c.GpDelta != 0 || c.CashBase != 130 || !c.KeepStreak || !c.Won {
		t.Fatalf("sticky-OR B=true winner = %+v", c)
	}
	if c := findChange(t, s, b); c.GpDelta != 0 || c.CashBase != 0 || !c.KeepStreak || c.Won {
		t.Fatalf("sticky-OR B=true loser = %+v", c)
	}

	// 3. Sticky-OR reverse order: peer A sends true, peer B sends false -> unranked.
	if _, err := tbl.StartWithFlags(sid, 3, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 3, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil || !ok {
		t.Fatalf("sticky-OR A=true confirm = (%v, %v)", ok, err)
	}
	if _, _, err := tbl.Report(sid, 3, a, wire.MatchOutcomeTeamBWin); err != nil {
		t.Fatal(err)
	}
	s, _, err = tbl.Report(sid, 3, b, wire.MatchOutcomeTeamBWin)
	if err != nil || s == nil {
		t.Fatalf("sticky-OR A=true settle = (%v, %v)", s, err)
	}
	if c := findChange(t, s, b); c.GpDelta != 0 || c.CashBase != 150 || !c.KeepStreak || !c.Won {
		t.Fatalf("sticky-OR A=true winner B = %+v, want CashBase=150 (100+5*10)", c)
	}
	if c := findChange(t, s, a); c.GpDelta != 0 || c.CashBase != 0 || !c.KeepStreak || c.Won {
		t.Fatalf("sticky-OR A=true loser A = %+v", c)
	}

	// 4. Normal ranked match in the SAME room -> normal GP + streak, CashBase==0.
	if _, err := tbl.Start(sid, 4, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if ok, err := tbl.Start(sid, 4, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, members, snaps.snap); err != nil || !ok {
		t.Fatalf("ranked confirm = (%v, %v)", ok, err)
	}
	if _, _, err := tbl.Report(sid, 4, a, wire.MatchOutcomeTeamAWin); err != nil {
		t.Fatal(err)
	}
	s, _, err = tbl.Report(sid, 4, b, wire.MatchOutcomeTeamAWin)
	if err != nil || s == nil {
		t.Fatalf("ranked settle = (%v, %v)", s, err)
	}
	if c := findChange(t, s, a); c.GpDelta != 130 || c.CashBase != 0 || c.KeepStreak || c.NewStreak != 4 {
		t.Fatalf("ranked winner = %+v", c)
	}
	if c := findChange(t, s, b); c.GpDelta != -100 || c.CashBase != 0 || c.KeepStreak || c.NewStreak != 0 {
		t.Fatalf("ranked loser = %+v", c)
	}

	// 5. Anti-farm limits (MinDuration & PairPerHour) zero CashBase on unranked Alpha matches.
	tbl.SetLimits(limits.MatchLimits{MinDuration: 10 * time.Second, PairPerHour: 1})
	if _, err := tbl.StartWithFlags(sid, 5, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	if _, err := tbl.StartWithFlags(sid, 5, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap); err != nil {
		t.Fatal(err)
	}
	clk.advance(5 * time.Second) // too fast (< 10s)
	tbl.Report(sid, 5, a, wire.MatchOutcomeTeamAWin)
	s, _, err = tbl.Report(sid, 5, b, wire.MatchOutcomeTeamAWin)
	if err != nil || s == nil || s.Unrated != UnratedTooFast {
		t.Fatalf("too-fast alpha settle = (%+v, %v), want UnratedTooFast", s, err)
	}
	if c := findChange(t, s, a); c.CashBase != 0 || c.GpDelta != 0 || !c.KeepStreak {
		t.Fatalf("too-fast alpha winner = %+v, want CashBase=0", c)
	}

	// Valid duration (1st in hour) succeeds, 2nd in hour hits PairPerHour.
	tbl.StartWithFlags(sid, 6, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	tbl.StartWithFlags(sid, 6, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	clk.advance(15 * time.Second)
	tbl.Report(sid, 6, a, wire.MatchOutcomeTeamAWin)
	s, _, err = tbl.Report(sid, 6, b, wire.MatchOutcomeTeamAWin)
	if err != nil || s == nil || s.Unrated != "" || findChange(t, s, a).CashBase != 130 {
		t.Fatalf("first pair-limit alpha settle = (%+v, %v)", s, err)
	}
	tbl.StartWithFlags(sid, 7, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	tbl.StartWithFlags(sid, 7, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	clk.advance(15 * time.Second)
	tbl.Report(sid, 7, a, wire.MatchOutcomeTeamAWin)
	s, _, err = tbl.Report(sid, 7, b, wire.MatchOutcomeTeamAWin)
	if err != nil || s == nil || s.Unrated != UnratedPairLimit {
		t.Fatalf("second pair-limit alpha settle = (%+v, %v), want UnratedPairLimit", s, err)
	}
	if c := findChange(t, s, a); c.CashBase != 0 || c.GpDelta != 0 || !c.KeepStreak {
		t.Fatalf("pair-limit alpha winner = %+v, want CashBase=0", c)
	}

	// 6. Unranked forfeit settles as no-op (no DC penalty, CashBase=0, KeepStreak=true) and resets Survival streak.
	tbl.SetLimits(limits.MatchLimits{})
	sidForf := [8]byte{61}
	// Give player a 2 survival wins first.
	for seq := uint32(1); seq <= 2; seq++ {
		tbl.Start(sidForf, seq, a, 1, ModeSurvival, 2, []uint64{a}, []uint64{b}, members, snaps.snap)
		tbl.Start(sidForf, seq, b, 1, ModeSurvival, 2, []uint64{a}, []uint64{b}, members, snaps.snap)
		tbl.Report(sidForf, seq, a, wire.MatchOutcomeTeamAWin)
		tbl.Report(sidForf, seq, b, wire.MatchOutcomeTeamAWin)
	}
	// Player a forfeits an unranked Alpha match in ModeSurvival.
	tbl.StartWithFlags(sidForf, 3, a, 1, ModeSurvival, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	tbl.StartWithFlags(sidForf, 3, b, 1, ModeSurvival, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	tbl.OnMemberLeft(sidForf, a)
	s, _, err = tbl.Report(sidForf, 3, b, wire.MatchOutcomeForfeitByOther)
	if err != nil || s == nil || s.Status != wire.MatchStatusForfeit {
		t.Fatalf("alpha forfeit settle = (%+v, %v)", s, err)
	}
	for _, x := range []uint64{a, b} {
		c := findChange(t, s, x)
		if c.GpDelta != 0 || c.NewGP != c.OldGP || c.CashBase != 0 || !c.KeepStreak || c.Won {
			t.Fatalf("alpha forfeit change %d = %+v, want no-op", x, c)
		}
	}
	// Next ranked survival win for a starts from survivalWins=0 (survRound=1 -> +110, not +130).
	tbl.Start(sidForf, 4, a, 1, ModeSurvival, 2, []uint64{a}, []uint64{b}, members, snaps.snap)
	tbl.Start(sidForf, 4, b, 1, ModeSurvival, 2, []uint64{a}, []uint64{b}, members, snaps.snap)
	tbl.Report(sidForf, 4, a, wire.MatchOutcomeTeamAWin)
	s, _, err = tbl.Report(sidForf, 4, b, wire.MatchOutcomeTeamAWin)
	if err != nil || s == nil || findChange(t, s, a).GpDelta != 110 {
		t.Fatalf("post-forfeit survival win = %+v, want GpDelta=110 (reset survivalWins)", s)
	}
	// Self-forfeit on unranked Alpha match also settles as no-op without DC penalty.
	tbl.StartWithFlags(sidForf, 5, a, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	tbl.StartWithFlags(sidForf, 5, b, 1, ModeSingle, 2, []uint64{a}, []uint64{b}, true, members, snaps.snap)
	s, _, err = tbl.Report(sidForf, 5, a, wire.MatchOutcomeForfeitBySelf)
	if err != nil || s == nil || s.Status != wire.MatchStatusForfeit {
		t.Fatalf("alpha self-forfeit = (%+v, %v)", s, err)
	}
	for _, x := range []uint64{a, b} {
		if c := findChange(t, s, x); c.GpDelta != 0 || c.CashBase != 0 || !c.KeepStreak {
			t.Fatalf("alpha self-forfeit change %d = %+v, want no-op", x, c)
		}
	}
}

func TestUnrankedAlphaMixedRoomBonuses(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	snaps := snapStore{
		1: {Xuid: 1, Gp: 10_000},
		2: {Xuid: 2, Gp: 10_000},
		3: {Xuid: 3, Gp: 10_000},
		4: {Xuid: 4, Gp: 10_000},
	}
	members := makeRoomMembers(1, 2, 3, 4)

	play := func(sid [8]byte, seq uint32, mode uint8, a, b uint64, alpha bool, outcome uint8) *Settlement {
		t.Helper()
		if _, err := tbl.StartWithFlags(sid, seq, a, 1, mode, 2, []uint64{a}, []uint64{b}, alpha, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if ok, err := tbl.StartWithFlags(sid, seq, b, 1, mode, 2, []uint64{a}, []uint64{b}, alpha, members, snaps.snap); err != nil || !ok {
			t.Fatalf("confirm %d: (%v, %v)", seq, ok, err)
		}
		if _, _, err := tbl.Report(sid, seq, a, outcome); err != nil {
			t.Fatal(err)
		}
		s, _, err := tbl.Report(sid, seq, b, outcome)
		if err != nil || s == nil {
			t.Fatalf("settle %d: (%v, %v)", seq, s, err)
		}
		return s
	}

	// 1. Mixed Team Battle (Review Focus #3):
	// Team A wins 2 Alpha + 1 non-Alpha; Team B wins 2 non-Alpha.
	// BOTH teams must be refused ClaimRoomBonus, and next clean Team Battle must succeed.
	sidTeam := [8]byte{70}
	play(sidTeam, 1, ModeTeam, 1, 3, true, wire.MatchOutcomeTeamAWin)
	play(sidTeam, 2, ModeTeam, 1, 4, true, wire.MatchOutcomeTeamAWin)
	play(sidTeam, 3, ModeTeam, 1, 3, false, wire.MatchOutcomeTeamBWin)
	play(sidTeam, 4, ModeTeam, 2, 4, false, wire.MatchOutcomeTeamBWin)
	play(sidTeam, 5, ModeTeam, 2, 4, false, wire.MatchOutcomeTeamAWin)

	// Claim attempt by Team B first (has more non-Alpha wins 2 > 1!), then Team B teammate, then Team A.
	for _, claimant := range []uint64{3, 4, 1, 2} {
		if _, err := tbl.ClaimRoomBonus(sidTeam, claimant, 1, ModeTeam, 2, snaps.snap); !errors.Is(err, ErrBonusIneligible) {
			t.Fatalf("mixed Team Battle ClaimRoomBonus(%d) err = %v, want ErrBonusIneligible", claimant, err)
		}
	}
	// Repeat mixed Team Battle with Team A claiming first -> still refuses ALL four players.
	play(sidTeam, 10, ModeTeam, 1, 3, true, wire.MatchOutcomeTeamAWin)
	play(sidTeam, 11, ModeTeam, 1, 4, true, wire.MatchOutcomeTeamAWin)
	play(sidTeam, 12, ModeTeam, 1, 3, false, wire.MatchOutcomeTeamBWin)
	play(sidTeam, 13, ModeTeam, 2, 4, false, wire.MatchOutcomeTeamBWin)
	play(sidTeam, 14, ModeTeam, 2, 4, false, wire.MatchOutcomeTeamAWin)
	for _, claimant := range []uint64{1, 2, 3, 4} {
		if _, err := tbl.ClaimRoomBonus(sidTeam, claimant, 1, ModeTeam, 2, snaps.snap); !errors.Is(err, ErrBonusIneligible) {
			t.Fatalf("mixed Team Battle (Team A first) ClaimRoomBonus(%d) err = %v, want ErrBonusIneligible", claimant, err)
		}
	}
	// Next clean Team Battle in the same room succeeds.
	play(sidTeam, 6, ModeTeam, 1, 3, false, wire.MatchOutcomeTeamAWin)
	tbClean, err := tbl.ClaimRoomBonus(sidTeam, 1, 1, ModeTeam, 2, snaps.snap)
	if err != nil || findChange(t, tbClean, 1).GpDelta != 50 {
		t.Fatalf("next clean Team Battle claim = (%+v, %v), want +50 GP", tbClean, err)
	}

	// 2. Mixed Tournament: 4-player bracket with one Alpha semifinal taints bonus; next clean tournament succeeds.
	sidTourney := [8]byte{71}
	tbl.RecordRoomPeak(sidTourney, 4)
	play(sidTourney, 1, ModeTournament, 1, 2, false, wire.MatchOutcomeTeamAWin) // P1 semi (clean)
	play(sidTourney, 2, ModeTournament, 3, 4, true, wire.MatchOutcomeTeamAWin)  // P3 semi (Alpha!)
	play(sidTourney, 3, ModeTournament, 1, 3, false, wire.MatchOutcomeTeamAWin) // P1 final (clean)
	if _, err := tbl.ClaimRoomBonus(sidTourney, 1, 1, ModeTournament, 2, snaps.snap); !errors.Is(err, ErrBonusIneligible) {
		t.Fatalf("mixed Tournament ClaimRoomBonus err = %v, want ErrBonusIneligible", err)
	}
	// Next clean tournament in same room succeeds.
	play(sidTourney, 4, ModeTournament, 1, 2, false, wire.MatchOutcomeTeamAWin)
	play(sidTourney, 5, ModeTournament, 1, 3, false, wire.MatchOutcomeTeamAWin)
	ttClean, err := tbl.ClaimRoomBonus(sidTourney, 1, 1, ModeTournament, 2, snaps.snap)
	if err != nil || findChange(t, ttClean, 1).GpDelta != 80 {
		t.Fatalf("next clean Tournament claim = (%+v, %v), want +80 GP", ttClean, err)
	}

	// 3. Survival: Alpha win does not increment survivalWins; losing to Alpha resets survivalWins[loser]=0.
	sidSurv := [8]byte{72}
	for seq := uint32(1); seq <= 99; seq++ {
		play(sidSurv, seq, ModeSurvival, 1, 2, false, wire.MatchOutcomeTeamAWin)
	}
	// 100th match won with Alpha -> does NOT count toward Survival-100.
	play(sidSurv, 100, ModeSurvival, 1, 2, true, wire.MatchOutcomeTeamAWin)
	if _, err := tbl.ClaimRoomBonus(sidSurv, 1, 1, ModeSurvival, 2, snaps.snap); !errors.Is(err, ErrBonusIneligible) {
		t.Fatalf("Survival ClaimRoomBonus after Alpha 100th win err = %v, want ErrBonusIneligible", err)
	}
	// Player 1 loses to Alpha -> resets player 1's survivalWins to 0.
	play(sidSurv, 101, ModeSurvival, 1, 2, true, wire.MatchOutcomeTeamBWin)
	// Next clean win by player 1 is win #1 (survRound=1 -> +110 GP), not #100!
	sAfter := play(sidSurv, 102, ModeSurvival, 1, 2, false, wire.MatchOutcomeTeamAWin)
	if c := findChange(t, sAfter, 1); c.GpDelta != 110 {
		t.Fatalf("Survival win after losing to Alpha GpDelta = %d, want 110", c.GpDelta)
	}
	if _, err := tbl.ClaimRoomBonus(sidSurv, 1, 1, ModeSurvival, 2, snaps.snap); !errors.Is(err, ErrBonusIneligible) {
		t.Fatalf("Survival ClaimRoomBonus after reset err = %v, want ErrBonusIneligible", err)
	}
}

func TestUnrankedAlphaUnratedLimitsStillTaintAndReset(t *testing.T) {
	clk := newClock()
	tbl := New(clk.now)
	snaps := snapStore{
		1: {Xuid: 1, Gp: 10_000},
		2: {Xuid: 2, Gp: 10_000},
		3: {Xuid: 3, Gp: 10_000},
		4: {Xuid: 4, Gp: 10_000},
	}
	members := makeRoomMembers(1, 2, 3, 4)

	play := func(sid [8]byte, seq uint32, mode uint8, a, b uint64, alpha bool, dur time.Duration, outcome uint8) *Settlement {
		t.Helper()
		if _, err := tbl.StartWithFlags(sid, seq, a, 1, mode, 2, []uint64{a}, []uint64{b}, alpha, members, snaps.snap); err != nil {
			t.Fatal(err)
		}
		if ok, err := tbl.StartWithFlags(sid, seq, b, 1, mode, 2, []uint64{a}, []uint64{b}, alpha, members, snaps.snap); err != nil || !ok {
			t.Fatalf("confirm %d: (%v, %v)", seq, ok, err)
		}
		clk.advance(dur)
		if _, _, err := tbl.Report(sid, seq, a, outcome); err != nil {
			t.Fatal(err)
		}
		s, _, err := tbl.Report(sid, seq, b, outcome)
		if err != nil || s == nil {
			t.Fatalf("settle %d: (%v, %v)", seq, s, err)
		}
		return s
	}

	// 1. ModeTeam: tooFast Alpha-152 bout must still taint the Team Battle run.
	tbl.SetLimits(limits.MatchLimits{MinDuration: 10 * time.Second})
	sidTeam := [8]byte{80}
	sFast := play(sidTeam, 1, ModeTeam, 1, 3, true, 3*time.Second, wire.MatchOutcomeTeamAWin)
	if sFast.Unrated != UnratedTooFast || findChange(t, sFast, 1).CashBase != 0 {
		t.Fatalf("tooFast team alpha = %+v, want UnratedTooFast and CashBase=0", sFast)
	}
	// Clean bout won by Team B would otherwise let Team B claim the Team Battle bonus.
	play(sidTeam, 2, ModeTeam, 1, 3, false, 15*time.Second, wire.MatchOutcomeTeamBWin)
	for _, claimant := range []uint64{3, 1} {
		if _, err := tbl.ClaimRoomBonus(sidTeam, claimant, 1, ModeTeam, 2, snaps.snap); !errors.Is(err, ErrBonusIneligible) {
			t.Fatalf("tooFast-tainted Team Battle ClaimRoomBonus(%d) err = %v, want ErrBonusIneligible", claimant, err)
		}
	}
	// Next clean Team Battle succeeds.
	play(sidTeam, 3, ModeTeam, 1, 3, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	if _, err := tbl.ClaimRoomBonus(sidTeam, 1, 1, ModeTeam, 2, snaps.snap); err != nil {
		t.Fatalf("next clean Team Battle after tooFast taint failed: %v", err)
	}

	// 2. ModeTournament: PairPerHour-limited Alpha-152 bout must still taint the Tournament run.
	tbl.SetLimits(limits.MatchLimits{MinDuration: 10 * time.Second, PairPerHour: 1})
	sidTourney := [8]byte{81}
	tbl.RecordRoomPeak(sidTourney, 4)
	// First bout (3 vs 4) consumes the pair quota in this hour (non-Alpha warm-up in another sid).
	play([8]byte{89}, 1, ModeSingle, 3, 4, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	// Now in sidTourney: P1 wins clean semi, P3 beats P4 with Alpha hitting PairPerHour, P1 wins clean final.
	play(sidTourney, 1, ModeTournament, 1, 2, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	sPair := play(sidTourney, 2, ModeTournament, 3, 4, true, 15*time.Second, wire.MatchOutcomeTeamAWin)
	if sPair.Unrated != UnratedPairLimit || findChange(t, sPair, 3).CashBase != 0 {
		t.Fatalf("pair-limited tourney alpha = %+v, want UnratedPairLimit and CashBase=0", sPair)
	}
	play(sidTourney, 3, ModeTournament, 1, 3, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	if _, err := tbl.ClaimRoomBonus(sidTourney, 1, 1, ModeTournament, 2, snaps.snap); !errors.Is(err, ErrBonusIneligible) {
		t.Fatalf("pair-limited-tainted Tournament ClaimRoomBonus err = %v, want ErrBonusIneligible", err)
	}
	// Advance past the 1h pair window; next clean Tournament succeeds.
	clk.advance(2 * time.Hour)
	play(sidTourney, 4, ModeTournament, 1, 2, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	play(sidTourney, 5, ModeTournament, 1, 3, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	if _, err := tbl.ClaimRoomBonus(sidTourney, 1, 1, ModeTournament, 2, snaps.snap); err != nil {
		t.Fatalf("next clean Tournament after pair-limit taint failed: %v", err)
	}

	// 3. ModeSurvival: tooFast loss to Alpha-152 must still reset loser's survivalWins to 0.
	tbl.SetLimits(limits.MatchLimits{MinDuration: 10 * time.Second})
	sidSurv := [8]byte{82}
	play(sidSurv, 1, ModeSurvival, 1, 2, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	play(sidSurv, 2, ModeSurvival, 1, 2, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	// Player 1 loses quickly to Alpha-152 (< MinDuration).
	sSurvFast := play(sidSurv, 3, ModeSurvival, 1, 2, true, 2*time.Second, wire.MatchOutcomeTeamBWin)
	if sSurvFast.Unrated != UnratedTooFast || findChange(t, sSurvFast, 2).CashBase != 0 {
		t.Fatalf("tooFast survival alpha = %+v, want UnratedTooFast and CashBase=0", sSurvFast)
	}
	// Player 1's next clean Survival win must start at survRound=1 (+110 GP), not survRound=3 (+130 GP).
	sSurvNext := play(sidSurv, 4, ModeSurvival, 1, 2, false, 15*time.Second, wire.MatchOutcomeTeamAWin)
	if c := findChange(t, sSurvNext, 1); c.GpDelta != 110 {
		t.Fatalf("Survival win after tooFast Alpha loss GpDelta = %d, want 110 (reset survivalWins)", c.GpDelta)
	}
}

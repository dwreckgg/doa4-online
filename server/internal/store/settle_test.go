package store

// Settlements against a record that changed since the match began (0.4.46
// review, B2): the change is applied to what the player has now.

import (

	"testing"

	"d4ro/internal/economy"
	"d4ro/internal/matches"
	"d4ro/internal/stats"
	"d4ro/internal/wire"
)

func settleOne(t *testing.T, s *Store, status uint8, ch matches.PlayerChange) wire.MatchSettled {
	t.Helper()
	p, err := s.ApplyMatchSettlement(matches.Settlement{Sid: [8]byte{1}, MatchSeq: 9, Track: 1, Status: status,
		Changes: []matches.PlayerChange{ch}}, 100)
	if err != nil || len(p) != 1 {
		t.Fatalf("ApplyMatchSettlement = (%+v, %v)", p, err)
	}
	return p[0].Msg
}

func TestSettlementAppliesToCurrentGPAndStreak(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")
	want := func(what string, gp int64, streak uint32) {
		t.Helper()
		if got := s.MatchSnapshot(p.Xuid, 1); got.Gp != gp || got.Streak != streak {
			t.Fatalf("%s: %d GP, streak %d, want %d and %d", what, got.Gp, got.Streak, gp, streak)
		}
	}
	win := func(old, delta int64, oldStreak uint32) matches.PlayerChange {
		return matches.PlayerChange{Xuid: p.Xuid, OldGP: old, NewGP: old + delta, GpDelta: delta, NewStreak: oldStreak + 1, Won: true}
	}
	// Two matches began at 10000 GP and streak 0; both are won.
	settleOne(t, s, wire.MatchStatusSettled, win(10_000, 150, 0))
	want("first win", 10_150, 1)
	if m := settleOne(t, s, wire.MatchStatusSettled, win(10_000, 120, 0)); m.NewGp != 10_270 || m.GpDelta != 120 {
		t.Fatalf("second win's push = %+v, want 10270 GP and +120", m)
	}
	want("second win of the overlap", 10_270, 2)

	// A match that began before both and ends as a no-op changes nothing, not
	// even on disk, and its push carries the GP of now.
	saves := countSaves(s)
	m := settleOne(t, s, wire.MatchStatusTimeout, matches.PlayerChange{Xuid: p.Xuid, OldGP: 10_000, NewGP: 10_000, KeepStreak: true})
	if m.NewGp != 10_270 || m.GpDelta != 0 || m.CashDelta != 0 {
		t.Fatalf("no-op push = %+v, want 10270 GP and no change", m)
	}
	want("no-op of an older match", 10_270, 2)
	if *saves != 0 {
		t.Fatal("a no-op settlement rewrote the players file")
	}

	// A room bonus adds GP and leaves the streak.
	settleOne(t, s, wire.MatchStatusSettled, matches.PlayerChange{Xuid: p.Xuid, OldGP: 10_000, NewGP: 10_040, GpDelta: 40, KeepStreak: true, Won: true})
	want("room bonus", 10_310, 2)

	// A loss counted from an older, lower snapshot takes its own amount and ends the streak.
	if m := settleOne(t, s, wire.MatchStatusSettled, matches.PlayerChange{Xuid: p.Xuid, OldGP: 10_000, NewGP: 9_900, GpDelta: -100}); m.NewGp != 10_210 || m.GpDelta != -100 {
		t.Fatalf("loss push = %+v, want 10210 GP and -100", m)
	}
	want("loss", 10_210, 0)
	if *saves != 2 {
		t.Fatalf("%d saves for the bonus and the loss, want 2", *saves)
	}
}

// countSaves counts the saves of s from now on.
func countSaves(s *Store) *int {
	n, sync := new(int), s.syncDir
	s.syncDir = func(dir string) error { *n++; return sync(dir) }
	return n
}

// GP never goes below 0, and the push says what was really taken.
func TestSettlementLossStopsAtZero(t *testing.T) {
	s := mustOpen(t, t.TempDir())
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")
	gp := int64(60)
	if _, err := s.AdminResetPlayer(AdminResetOpts{Number: p.Number, SetGP: &gp}); err != nil {
		t.Fatal(err)
	}
	m := settleOne(t, s, wire.MatchStatusSettled, matches.PlayerChange{Xuid: p.Xuid, OldGP: 10_000, NewGP: 9_900, GpDelta: -100})
	if m.NewGp != 0 || m.GpDelta != -60 {
		t.Fatalf("push = %+v, want 0 GP and -60", m)
	}
}

// With a price list (made-up items) a purchase at another price is refused and
// changes nothing; without one the game's price is taken, as before.
func TestShopPrices(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")
	const id = 32 * 5 // word 5, lowest bit
	owned := economy.DefaultOwned()
	owned[5*4+3] |= 1
	buy := func(cost uint64) (wire.EconomyState, uint8) {
		t.Helper()
		st, status, err := s.ApplyBuy(p.Number, wire.EconomyBuy{Cost: cost, OwnedZ: mustCompress(t, owned)})
		if err != nil {
			t.Fatal(err)
		}
		return st, status
	}
	s.SetShopPrices(economy.Prices{id: 300})
	for _, cost := range []uint64{1, 299, 301} {
		if st, status := buy(cost); status != stats.StatusRefused || st.ZackCash != 10_000 {
			t.Fatalf("bought for %d: status %d, %d cash; want refused", cost, status, st.ZackCash)
		}
	}
	if st, status := buy(300); status != stats.StatusDone || st.ZackCash != 9_700 {
		t.Fatalf("bought for the price: status %d, %d cash", status, st.ZackCash)
	}
	// The free starter lobby has no price to compare.
	lobby, err := economy.GrantLobbyBit(owned, 2)
	if err != nil {
		t.Fatal(err)
	}
	s.SetShopPrices(economy.Prices{32*(economy.LobbyMaskOffset/4) + 2: 300})
	if _, status, err := s.ApplyBuy(p.Number, wire.EconomyBuy{IsFreeStarter: 1, OwnedZ: mustCompress(t, lobby)}); err != nil || status != stats.StatusDone {
		t.Fatalf("free starter lobby = (%d, %v)", status, err)
	}
	s.SetShopPrices(nil)
	owned = lobby
	owned[6*4+3] |= 1
	if st, status := buy(1); status != stats.StatusDone || st.ZackCash != 9_699 {
		t.Fatalf("no list: status %d, %d cash", status, st.ZackCash)
	}
}

func TestSettlementUnrankedAlphaCashBase(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	pa := signIn(t, s, kA, "KASUMI")
	pb := signIn(t, s, kB, "HAYATE")
	s.SetCashBonusExclusions([]uint32{pb.Number})

	// Seed both with a ranked win first so GP=10100, streak=1, cash=10100.
	settleOne(t, s, wire.MatchStatusSettled, matches.PlayerChange{Xuid: pa.Xuid, OldGP: 10_000, NewGP: 10_100, GpDelta: 100, NewStreak: 1, Won: true})
	settleOne(t, s, wire.MatchStatusSettled, matches.PlayerChange{Xuid: pb.Xuid, OldGP: 10_000, NewGP: 10_100, GpDelta: 100, NewStreak: 1, Won: true})

	// Unranked Alpha win at 200% promo rate: GP and streak untouched; A gets 200 cash, excluded B gets 100 cash.
	pushes, err := s.ApplyMatchSettlement(matches.Settlement{
		Sid:      [8]byte{9},
		MatchSeq: 4,
		Track:    1,
		Status:   wire.MatchStatusSettled,
		Changes: []matches.PlayerChange{
			{Xuid: pa.Xuid, OldGP: 10_100, NewGP: 10_100, GpDelta: 0, CashBase: 100, NewStreak: 1, KeepStreak: true, Won: true},
			{Xuid: pb.Xuid, OldGP: 10_100, NewGP: 10_100, GpDelta: 0, CashBase: 100, NewStreak: 1, KeepStreak: true, Won: true},
		},
	}, 200)
	if err != nil || len(pushes) != 2 {
		t.Fatalf("ApplyMatchSettlement alpha = (%+v, %v)", pushes, err)
	}
	if m := pushes[0].Msg; m.NewGp != 10_100 || m.GpDelta != 0 || m.CashDelta != 200 || m.NewCash != 10_300 {
		t.Fatalf("A unranked alpha push = %+v, want GP=10100 GpDelta=0 CashDelta=200 NewCash=10300", m)
	}
	if m := pushes[1].Msg; m.NewGp != 10_100 || m.GpDelta != 0 || m.CashDelta != 100 || m.NewCash != 10_200 {
		t.Fatalf("B excluded unranked alpha push = %+v, want GP=10100 GpDelta=0 CashDelta=100 NewCash=10200", m)
	}
	if snapA := s.MatchSnapshot(pa.Xuid, 1); snapA.Gp != 10_100 || snapA.Streak != 1 {
		t.Fatalf("A snapshot = %+v, want GP=10100 Streak=1", snapA)
	}
	if snapB := s.MatchSnapshot(pb.Xuid, 1); snapB.Gp != 10_100 || snapB.Streak != 1 {
		t.Fatalf("B snapshot = %+v, want GP=10100 Streak=1", snapB)
	}

	// Unranked Alpha loser (CashBase=0, GpDelta=0, KeepStreak=true) does not save to disk.
	saves := countSaves(s)
	m := settleOne(t, s, wire.MatchStatusSettled, matches.PlayerChange{
		Xuid: pa.Xuid, OldGP: 10_100, NewGP: 10_100, GpDelta: 0, CashBase: 0, NewStreak: 1, KeepStreak: true, Won: false,
	})
	if m.NewGp != 10_100 || m.GpDelta != 0 || m.CashDelta != 0 || m.NewCash != 10_300 {
		t.Fatalf("loser push = %+v", m)
	}
	if *saves != 0 {
		t.Fatalf("unranked alpha loser triggered %d saves, want 0", *saves)
	}
}

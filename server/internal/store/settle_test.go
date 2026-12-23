package store

// Settlements against a record that changed since the match began (0.4.46
// review, B2): the change is applied to what the player has now.

import (
	"os"
	"path/filepath"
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
	before := playersInfo(t, dir)
	m := settleOne(t, s, wire.MatchStatusTimeout, matches.PlayerChange{Xuid: p.Xuid, OldGP: 10_000, NewGP: 10_000, KeepStreak: true})
	if m.NewGp != 10_270 || m.GpDelta != 0 || m.CashDelta != 0 {
		t.Fatalf("no-op push = %+v, want 10270 GP and no change", m)
	}
	want("no-op of an older match", 10_270, 2)
	if !os.SameFile(before, playersInfo(t, dir)) { // a save replaces the file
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
	if os.SameFile(before, playersInfo(t, dir)) {
		t.Fatal("the bonus and the loss did not replace the players file: the check above sees nothing")
	}
}

func playersInfo(t *testing.T, dir string) os.FileInfo {
	t.Helper()
	fi, err := os.Stat(filepath.Join(dir, "players.json"))
	if err != nil {
		t.Fatal(err)
	}
	return fi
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

package promos

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"

	"d4ro/internal/economy"
	"d4ro/internal/wire"
)

func mustTime(t *testing.T, s string) time.Time {
	t.Helper()
	ts, err := time.Parse(time.RFC3339, s)
	if err != nil {
		t.Fatalf("parse time %q: %v", s, err)
	}
	return ts
}

func TestClaimKey(t *testing.T) {
	if got := ClaimKey("xmas_2026", wire.PromoStagePopup); got != "xmas_2026:popup" {
		t.Fatalf("popup ClaimKey = %q, want %q", got, "xmas_2026:popup")
	}
	if got := ClaimKey("xmas_2026", wire.PromoStageLobby); got != "xmas_2026:lobby" {
		t.Fatalf("lobby ClaimKey = %q, want %q", got, "xmas_2026:lobby")
	}
	if got := ClaimKey("xmas_2026", PromoStagePresent); got != "xmas_2026:present" {
		t.Fatalf("present ClaimKey = %q, want %q", got, "xmas_2026:present")
	}
	for _, stage := range []uint8{0, 4, 255} {
		if got := ClaimKey("xmas_2026", stage); got != "" {
			t.Fatalf("stage %d ClaimKey = %q, want empty", stage, got)
		}
	}
}

func TestNewValidation(t *testing.T) {
	validEvent := CashEvent{
		Id:          "double_cash_2026",
		StartsAt:    "2026-12-01T00:00:00Z",
		EndsAt:      "2026-12-10T00:00:00Z",
		ZackCashPct: 200,
	}
	validPromo := Promo{
		Id:                "launch_gift",
		StartsAt:          "2026-12-01T00:00:00Z",
		EndsAt:            "2026-12-10T00:00:00Z",
		ZackCash:          50000,
		LobbyId:           3,
		LobbyFallbackPick: true,
		PopupText:         "Welcome gift!",
		NikkiGrantText:    "Here is your lobby!",
		NikkiPickText:     "Pick another lobby!",
	}

	t.Run("valid boundaries", func(t *testing.T) {
		id32 := "a0123456789_bcdefghijklmno-pqrst"
		if len(id32) != wire.MaxPromoIdLen {
			t.Fatalf("test setup: len(id32) = %d", len(id32))
		}
		text512 := strings.Repeat("x", wire.MaxPromoTextLen)

		// Same ID in cash event and promo is allowed (separate namespaces).
		ev := CashEvent{
			Id:          id32,
			StartsAt:    "2026-12-01T00:00:00Z",
			EndsAt:      "2026-12-01T00:00:01Z",
			ZackCashPct: int(wire.MaxZackCashPct),
		}
		pr := Promo{
			Id:             id32,
			StartsAt:       "2026-12-01T00:00:00Z",
			EndsAt:         "2026-12-01T00:00:01Z",
			LobbyId:        wire.MaxLobbyId,
			PopupText:      text512,
			NikkiGrantText: text512,
			NikkiPickText:  text512,
		}
		if _, err := New(int(wire.MinZackCashPct), []CashEvent{ev}, []Promo{pr}); err != nil {
			t.Fatalf("unexpected error for min basePct: %v", err)
		}
		if _, err := New(int(wire.MaxZackCashPct), nil, nil); err != nil {
			t.Fatalf("unexpected error for max basePct: %v", err)
		}
	})

	cases := []struct {
		name    string
		basePct int
		events  []CashEvent
		promos  []Promo
	}{
		{name: "basePct too low", basePct: 99},
		{name: "basePct too high", basePct: 1001},
		{
			name:    "event empty id",
			basePct: 100,
			events:  []CashEvent{{Id: "", StartsAt: validEvent.StartsAt, EndsAt: validEvent.EndsAt, ZackCashPct: 200}},
		},
		{
			name:    "event id too long",
			basePct: 100,
			events:  []CashEvent{{Id: strings.Repeat("a", 33), StartsAt: validEvent.StartsAt, EndsAt: validEvent.EndsAt, ZackCashPct: 200}},
		},
		{
			name:    "event id uppercase",
			basePct: 100,
			events:  []CashEvent{{Id: "DoubleCash", StartsAt: validEvent.StartsAt, EndsAt: validEvent.EndsAt, ZackCashPct: 200}},
		},
		{
			name:    "event id invalid char",
			basePct: 100,
			events:  []CashEvent{{Id: "bad:id", StartsAt: validEvent.StartsAt, EndsAt: validEvent.EndsAt, ZackCashPct: 200}},
		},
		{
			name:    "event duplicate id",
			basePct: 100,
			events:  []CashEvent{validEvent, validEvent},
		},
		{
			name:    "event invalid starts_at",
			basePct: 100,
			events:  []CashEvent{{Id: "e1", StartsAt: "not-a-time", EndsAt: validEvent.EndsAt, ZackCashPct: 200}},
		},
		{
			name:    "event invalid ends_at",
			basePct: 100,
			events:  []CashEvent{{Id: "e1", StartsAt: validEvent.StartsAt, EndsAt: "2026-12-10", ZackCashPct: 200}},
		},
		{
			name:    "event ends_at equals starts_at",
			basePct: 100,
			events:  []CashEvent{{Id: "e1", StartsAt: validEvent.StartsAt, EndsAt: validEvent.StartsAt, ZackCashPct: 200}},
		},
		{
			name:    "event ends_at before starts_at",
			basePct: 100,
			events:  []CashEvent{{Id: "e1", StartsAt: validEvent.EndsAt, EndsAt: validEvent.StartsAt, ZackCashPct: 200}},
		},
		{
			name:    "event zack_cash_pct too low",
			basePct: 100,
			events:  []CashEvent{{Id: "e1", StartsAt: validEvent.StartsAt, EndsAt: validEvent.EndsAt, ZackCashPct: 99}},
		},
		{
			name:    "event zack_cash_pct too high",
			basePct: 100,
			events:  []CashEvent{{Id: "e1", StartsAt: validEvent.StartsAt, EndsAt: validEvent.EndsAt, ZackCashPct: 1001}},
		},
		{
			name:    "promo empty id",
			basePct: 100,
			promos:  []Promo{{Id: "", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt}},
		},
		{
			name:    "promo id too long",
			basePct: 100,
			promos:  []Promo{{Id: strings.Repeat("p", 33), StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt}},
		},
		{
			name:    "promo id invalid char",
			basePct: 100,
			promos:  []Promo{{Id: "Promo 1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt}},
		},
		{
			name:    "promo duplicate id",
			basePct: 100,
			promos:  []Promo{validPromo, validPromo},
		},
		{
			name:    "promo invalid starts_at",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: "bad", EndsAt: validPromo.EndsAt}},
		},
		{
			name:    "promo invalid ends_at",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: "bad"}},
		},
		{
			name:    "promo ends_at equals starts_at",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.StartsAt}},
		},
		{
			name:    "promo ends_at before starts_at",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.EndsAt, EndsAt: validPromo.StartsAt}},
		},
		{
			name:    "promo lobby_id too high",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt, LobbyId: 11}},
		},
		{
			name:    "promo popup_text too long",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt, PopupText: strings.Repeat("a", 513)}},
		},
		{
			name:    "promo nikki_grant_text too long",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt, NikkiGrantText: strings.Repeat("a", 513)}},
		},
		{
			name:    "promo nikki_pick_text too long",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt, NikkiPickText: strings.Repeat("a", 513)}},
		},
		{
			name:    "promo popup_text invalid utf8",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt, PopupText: string([]byte{0xff, 0xfe})}},
		},
		{
			name:    "promo nikki_grant_text invalid utf8",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt, NikkiGrantText: string([]byte{0x80})}},
		},
		{
			name:    "promo nikki_pick_text invalid utf8",
			basePct: 100,
			promos:  []Promo{{Id: "p1", StartsAt: validPromo.StartsAt, EndsAt: validPromo.EndsAt, NikkiPickText: string([]byte{0xc3, 0x28})}},
		},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			if _, err := New(tc.basePct, tc.events, tc.promos); err == nil {
				t.Fatalf("expected error for %s, got nil", tc.name)
			}
		})
	}
}

func TestEffectiveCashPct(t *testing.T) {
	eng, err := New(150, []CashEvent{
		{
			Id:          "low_event",
			StartsAt:    "2026-12-01T00:00:00Z",
			EndsAt:      "2026-12-05T00:00:00Z",
			ZackCashPct: 120,
		},
		{
			Id:          "double_weekend",
			StartsAt:    "2026-12-05T00:00:00Z",
			EndsAt:      "2026-12-08T00:00:00Z",
			ZackCashPct: 200,
		},
		{
			Id:          "triple_surge",
			StartsAt:    "2026-12-06T00:00:00Z",
			EndsAt:      "2026-12-07T00:00:00Z",
			ZackCashPct: 300,
		},
	}, nil)
	if err != nil {
		t.Fatalf("New: %v", err)
	}

	tests := []struct {
		name string
		now  string
		want uint16
	}{
		{"before all events", "2026-11-30T23:59:59Z", 150},
		{"active event lower than base", "2026-12-02T12:00:00Z", 150},
		{"exact starts_at of double", "2026-12-05T00:00:00Z", 200},
		{"overlapping double and triple picks max", "2026-12-06T12:00:00Z", 300},
		{"exact ends_at of triple falls back to double", "2026-12-07T00:00:00Z", 200},
		{"exact ends_at of double falls back to base", "2026-12-08T00:00:00Z", 150},
	}

	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			if got := eng.EffectiveCashPct(mustTime(t, tc.now)); got != tc.want {
				t.Fatalf("EffectiveCashPct(%s) = %d, want %d", tc.now, got, tc.want)
			}
		})
	}
}

func TestActiveForPlayer(t *testing.T) {
	eng, err := New(100, []CashEvent{
		{
			Id:          "weekend_2x",
			StartsAt:    "2026-12-01T00:00:00Z",
			EndsAt:      "2026-12-10T00:00:00Z",
			ZackCashPct: 250,
		},
	}, []Promo{
		{
			Id:                "both_stages",
			StartsAt:          "2026-12-01T00:00:00Z",
			EndsAt:            "2026-12-10T00:00:00Z",
			ZackCash:          10000,
			LobbyId:           5,
			LobbyFallbackPick: true,
			PopupText:         "Popup!",
			NikkiGrantText:    "Grant!",
			NikkiPickText:     "Pick!",
		},
		{
			Id:        "popup_only_cash",
			StartsAt:  "2026-12-01T00:00:00Z",
			EndsAt:    "2026-12-10T00:00:00Z",
			ZackCash:  5000,
			LobbyId:   0,
			PopupText: "",
		},
		{
			Id:        "popup_only_text",
			StartsAt:  "2026-12-01T00:00:00Z",
			EndsAt:    "2026-12-10T00:00:00Z",
			ZackCash:  0,
			LobbyId:   0,
			PopupText: "Announcement!",
		},
		{
			Id:             "lobby_only",
			StartsAt:       "2026-12-01T00:00:00Z",
			EndsAt:         "2026-12-10T00:00:00Z",
			ZackCash:       0,
			LobbyId:        7,
			NikkiGrantText: "Free lobby!",
		},
		{
			Id:        "future_promo",
			StartsAt:  "2026-12-20T00:00:00Z",
			EndsAt:    "2026-12-25T00:00:00Z",
			ZackCash:  1000,
			PopupText: "Future",
		},
	})
	if err != nil {
		t.Fatalf("New: %v", err)
	}

	activeNow := mustTime(t, "2026-12-05T00:00:00Z")
	expiredNow := mustTime(t, "2026-12-10T00:00:00Z")

	t.Run("active unclaimed returns all eligible in order", func(t *testing.T) {
		got := eng.ActiveForPlayer(activeNow, nil)
		if got.ZackCashPct != 250 {
			t.Fatalf("ZackCashPct = %d, want 250", got.ZackCashPct)
		}
		if len(got.Items) != 4 {
			t.Fatalf("len(Items) = %d, want 4: %+v", len(got.Items), got.Items)
		}

		// both_stages
		it0 := got.Items[0]
		wantFlags0 := wire.PromoFlagPopupPending | wire.PromoFlagLobbyPending | wire.PromoFlagLobbyFallbackPick
		if it0.Id != "both_stages" || it0.Flags != wantFlags0 || it0.ZackCash != 10000 || it0.LobbyId != 5 ||
			it0.PopupText != "Popup!" || it0.NikkiGrantText != "Grant!" || it0.NikkiPickText != "Pick!" {
			t.Fatalf("item 0 mismatch: %+v", it0)
		}

		// popup_only_cash
		if got.Items[1].Id != "popup_only_cash" || got.Items[1].Flags != wire.PromoFlagPopupPending {
			t.Fatalf("item 1 mismatch: %+v", got.Items[1])
		}

		// popup_only_text
		if got.Items[2].Id != "popup_only_text" || got.Items[2].Flags != wire.PromoFlagPopupPending {
			t.Fatalf("item 2 mismatch: %+v", got.Items[2])
		}

		// lobby_only
		if got.Items[3].Id != "lobby_only" || got.Items[3].Flags != wire.PromoFlagLobbyPending {
			t.Fatalf("item 3 mismatch: %+v", got.Items[3])
		}

		// Output must be wire-marshalable without panic.
		_ = got.Marshal()
	})

	t.Run("partial and full claims while active", func(t *testing.T) {
		claimed := []string{
			"both_stages:popup",
			"popup_only_cash:popup",
			"popup_only_text:popup",
			"lobby_only:lobby",
		}
		got := eng.ActiveForPlayer(activeNow, claimed)
		if len(got.Items) != 1 {
			t.Fatalf("len(Items) = %d, want 1: %+v", len(got.Items), got.Items)
		}
		wantFlags := wire.PromoFlagLobbyPending | wire.PromoFlagLobbyFallbackPick
		if got.Items[0].Id != "both_stages" || got.Items[0].Flags != wantFlags {
			t.Fatalf("item 0 = %+v, want both_stages with flags %#x", got.Items[0], wantFlags)
		}
	})

	t.Run("expired unclaimed omitted", func(t *testing.T) {
		got := eng.ActiveForPlayer(expiredNow, nil)
		if got.ZackCashPct != 100 {
			t.Fatalf("ZackCashPct = %d, want 100", got.ZackCashPct)
		}
		if len(got.Items) != 0 {
			t.Fatalf("len(Items) = %d, want 0: %+v", len(got.Items), got.Items)
		}
	})

	t.Run("expired with popup claimed still returns lobby_pending (Stage-2 grace)", func(t *testing.T) {
		claimed := []string{"both_stages:popup"}
		got := eng.ActiveForPlayer(expiredNow, claimed)
		if len(got.Items) != 1 {
			t.Fatalf("len(Items) = %d, want 1: %+v", len(got.Items), got.Items)
		}
		wantFlags := wire.PromoFlagLobbyPending | wire.PromoFlagLobbyFallbackPick
		if got.Items[0].Id != "both_stages" || got.Items[0].Flags != wantFlags {
			t.Fatalf("item 0 = %+v, want both_stages with flags %#x", got.Items[0], wantFlags)
		}
	})

	t.Run("expired with both stages claimed omitted", func(t *testing.T) {
		claimed := []string{"both_stages:popup", "both_stages:lobby"}
		got := eng.ActiveForPlayer(expiredNow, claimed)
		if len(got.Items) != 0 {
			t.Fatalf("len(Items) = %d, want 0: %+v", len(got.Items), got.Items)
		}
	})
}

func TestActiveForPlayerMaxCap(t *testing.T) {
	list := make([]Promo, 10)
	for i := range list {
		list[i] = Promo{
			Id:       fmt.Sprintf("promo_%02d", i),
			StartsAt: "2026-12-01T00:00:00Z",
			EndsAt:   "2026-12-10T00:00:00Z",
			ZackCash: uint32(1000 * (i + 1)),
		}
	}
	eng, err := New(100, nil, list)
	if err != nil {
		t.Fatalf("New: %v", err)
	}

	now := mustTime(t, "2026-12-05T00:00:00Z")
	got := eng.ActiveForPlayer(now, nil)
	if len(got.Items) != wire.MaxPromos {
		t.Fatalf("len(Items) = %d, want %d", len(got.Items), wire.MaxPromos)
	}
	for i := 0; i < wire.MaxPromos; i++ {
		wantId := fmt.Sprintf("promo_%02d", i)
		if got.Items[i].Id != wantId {
			t.Fatalf("Items[%d].Id = %q, want %q", i, got.Items[i].Id, wantId)
		}
	}

	// Claiming promo_00 and promo_01 allows promo_08 and promo_09 to appear.
	got2 := eng.ActiveForPlayer(now, []string{"promo_00:popup", "promo_01:popup"})
	if len(got2.Items) != wire.MaxPromos {
		t.Fatalf("len(Items) = %d, want %d", len(got2.Items), wire.MaxPromos)
	}
	if got2.Items[0].Id != "promo_02" || got2.Items[7].Id != "promo_09" {
		t.Fatalf("unexpected slice after claiming first two: first=%q last=%q", got2.Items[0].Id, got2.Items[7].Id)
	}
}

func TestValidateClaim(t *testing.T) {
	eng, err := New(100, nil, []Promo{
		{
			Id:       "both",
			StartsAt: "2026-12-01T00:00:00Z",
			EndsAt:   "2026-12-10T00:00:00Z",
			ZackCash: 5000,
			LobbyId:  4,
		},
		{
			Id:       "popup_only",
			StartsAt: "2026-12-01T00:00:00Z",
			EndsAt:   "2026-12-10T00:00:00Z",
			ZackCash: 5000,
		},
		{
			Id:       "lobby_only",
			StartsAt: "2026-12-01T00:00:00Z",
			EndsAt:   "2026-12-10T00:00:00Z",
			LobbyId:  2,
		},
	})
	if err != nil {
		t.Fatalf("New: %v", err)
	}

	before := mustTime(t, "2026-11-30T00:00:00Z")
	active := mustTime(t, "2026-12-05T00:00:00Z")
	expired := mustTime(t, "2026-12-10T00:00:00Z")

	cases := []struct {
		name    string
		now     time.Time
		id      string
		stage   uint8
		claimed []string
		wantKey string
		wantOk  bool
	}{
		{"active popup", active, "both", wire.PromoStagePopup, nil, "both:popup", true},
		{"active lobby", active, "both", wire.PromoStageLobby, nil, "both:lobby", true},
		{"idempotent popup while active", active, "both", wire.PromoStagePopup, []string{"both:popup"}, "both:popup", true},
		{"idempotent popup after expiry", expired, "both", wire.PromoStagePopup, []string{"both:popup"}, "both:popup", true},
		{"idempotent lobby after expiry", expired, "both", wire.PromoStageLobby, []string{"both:lobby"}, "both:lobby", true},
		{"expired stage-2 grace with popup claimed", expired, "both", wire.PromoStageLobby, []string{"both:popup"}, "both:lobby", true},
		{"expired stage-2 without popup claimed", expired, "both", wire.PromoStageLobby, nil, "", false},
		{"expired stage-2 on lobby-only promo", expired, "lobby_only", wire.PromoStageLobby, nil, "", false},
		{"expired unclaimed stage 1", expired, "both", wire.PromoStagePopup, nil, "", false},
		{"before start unclaimed stage 1", before, "both", wire.PromoStagePopup, nil, "", false},
		{"before start unclaimed stage 2", before, "both", wire.PromoStageLobby, nil, "", false},
		{"unknown id", active, "missing", wire.PromoStagePopup, nil, "", false},
		{"invalid stage 0", active, "both", 0, nil, "", false},
		{"invalid stage 3", active, "both", 3, nil, "", false},
		{"stage 2 on popup-only", active, "popup_only", wire.PromoStageLobby, nil, "", false},
		{"stage 1 on lobby-only", active, "lobby_only", wire.PromoStagePopup, nil, "", false},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			key, ok := eng.ValidateClaim(tc.now, tc.id, tc.stage, tc.claimed)
			if key != tc.wantKey || ok != tc.wantOk {
				t.Fatalf("ValidateClaim(%s, %q, %d) = (%q, %v), want (%q, %v)",
					tc.now.Format(time.RFC3339), tc.id, tc.stage, key, ok, tc.wantKey, tc.wantOk)
			}
		})
	}
}

func TestActiveClaimKeys(t *testing.T) {
	eng, err := New(100, nil, []Promo{
		{
			Id:       "both_active",
			StartsAt: "2026-12-01T00:00:00Z",
			EndsAt:   "2026-12-10T00:00:00Z",
			ZackCash: 10000,
			LobbyId:  8,
		},
		{
			Id:        "popup_active",
			StartsAt:  "2026-12-01T00:00:00Z",
			EndsAt:    "2026-12-10T00:00:00Z",
			PopupText: "Hi!",
		},
		{
			Id:       "lobby_active",
			StartsAt: "2026-12-01T00:00:00Z",
			EndsAt:   "2026-12-10T00:00:00Z",
			LobbyId:  3,
		},
		{
			Id:       "expired",
			StartsAt: "2026-11-01T00:00:00Z",
			EndsAt:   "2026-12-01T00:00:00Z",
			ZackCash: 5000,
			LobbyId:  2,
		},
		{
			Id:       "future",
			StartsAt: "2026-12-20T00:00:00Z",
			EndsAt:   "2026-12-30T00:00:00Z",
			ZackCash: 5000,
		},
	})
	if err != nil {
		t.Fatalf("New: %v", err)
	}

	got := eng.ActiveClaimKeys(mustTime(t, "2026-12-05T00:00:00Z"))
	want := []string{"both_active:popup", "both_active:lobby", "popup_active:popup", "lobby_active:lobby"}
	if !slices.Equal(got, want) {
		t.Fatalf("ActiveClaimKeys = %v, want %v", got, want)
	}

	var nilEng *Engine
	if gotNil := nilEng.ActiveClaimKeys(mustTime(t, "2026-12-05T00:00:00Z")); gotNil != nil {
		t.Fatalf("nil.ActiveClaimKeys = %v, want nil", gotNil)
	}
}

func TestResolveClaimGrant(t *testing.T) {
	eng, err := New(100, nil, []Promo{
		{
			Id:                "holiday",
			StartsAt:          "2026-12-01T00:00:00Z",
			EndsAt:            "2026-12-10T00:00:00Z",
			ZackCash:          10000,
			LobbyId:           8,
			LobbyFallbackPick: true,
		},
		{
			Id:                "no_fallback",
			StartsAt:          "2026-12-01T00:00:00Z",
			EndsAt:            "2026-12-10T00:00:00Z",
			LobbyId:           8,
			LobbyFallbackPick: false,
		},
	})
	if err != nil {
		t.Fatalf("New: %v", err)
	}

	active := mustTime(t, "2026-12-05T00:00:00Z")
	expired := mustTime(t, "2026-12-10T00:00:00Z")
	own8 := uint32(1) << 8

	cases := []struct {
		name      string
		now       time.Time
		id        string
		stage     uint8
		picked    uint8
		claimed   []string
		ownedMask uint32
		wantKey   string
		wantCash  uint32
		wantLobby uint8
		wantOk    bool
	}{
		{"popup cash grant", active, "holiday", wire.PromoStagePopup, 0, nil, 0, "holiday:popup", 10000, 0, true},
		{"popup rejects pickedLobby", active, "holiday", wire.PromoStagePopup, 3, nil, 0, "", 0, 0, false},
		{"popup idempotent re-claim", active, "holiday", wire.PromoStagePopup, 0, []string{"holiday:popup"}, 0, "holiday:popup", 0, 0, true},
		{"direct lobby grant with 0 picked", active, "holiday", wire.PromoStageLobby, 0, nil, 0, "holiday:lobby", 0, 8, true},
		{"direct lobby grant with matching picked", active, "holiday", wire.PromoStageLobby, 8, nil, 0, "holiday:lobby", 0, 8, true},
		{"direct lobby rejects mismatch picked", active, "holiday", wire.PromoStageLobby, 3, nil, 0, "", 0, 0, false},
		{"fallback pick valid unowned lobby", active, "holiday", wire.PromoStageLobby, 3, nil, own8, "holiday:lobby", 0, 3, true},
		{"fallback pick rejects 0", active, "holiday", wire.PromoStageLobby, 0, nil, own8, "", 0, 0, false},
		{"fallback pick rejects already owned 8", active, "holiday", wire.PromoStageLobby, 8, nil, own8, "", 0, 0, false},
		{"fallback pick rejects out of range 11", active, "holiday", wire.PromoStageLobby, 11, nil, own8, "", 0, 0, false},
		{"all lobbies owned silent claim", active, "holiday", wire.PromoStageLobby, 0, nil, economy.AllLobbiesMask, "holiday:lobby", 0, 0, true},
		{"all lobbies owned rejects picked", active, "holiday", wire.PromoStageLobby, 3, nil, economy.AllLobbiesMask, "", 0, 0, false},
		{"no fallback silent claim when owned", active, "no_fallback", wire.PromoStageLobby, 0, nil, own8, "no_fallback:lobby", 0, 0, true},
		{"no fallback rejects picked when owned", active, "no_fallback", wire.PromoStageLobby, 3, nil, own8, "", 0, 0, false},
		{"lobby idempotent re-claim", active, "holiday", wire.PromoStageLobby, 3, []string{"holiday:lobby"}, own8 | (1 << 3), "holiday:lobby", 0, 0, true},
		{"stage-2 grace after expiry", expired, "holiday", wire.PromoStageLobby, 4, []string{"holiday:popup"}, own8, "holiday:lobby", 0, 4, true},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			key, cash, lobby, ok := eng.ResolveClaimGrant(tc.now, tc.id, tc.stage, tc.picked, tc.claimed, tc.ownedMask)
			if key != tc.wantKey || cash != tc.wantCash || lobby != tc.wantLobby || ok != tc.wantOk {
				t.Fatalf("ResolveClaimGrant(%q, %d, %d, %#x) = (%q, %d, %d, %v), want (%q, %d, %d, %v)",
					tc.id, tc.stage, tc.picked, tc.ownedMask, key, cash, lobby, ok,
					tc.wantKey, tc.wantCash, tc.wantLobby, tc.wantOk)
			}
		})
	}
}

func TestAvatarPresentPromo(t *testing.T) {
	t.Run("validation rejects lobby+present conflict and bad nikki_present_text", func(t *testing.T) {
		badCases := []struct {
			name string
			p    Promo
		}{
			{
				name: "lobby_id and avatar_present combined",
				p: Promo{
					Id:            "conflict",
					StartsAt:      "2026-12-25T12:00:00Z",
					EndsAt:        "2026-12-27T12:00:00Z",
					LobbyId:       8,
					AvatarPresent: true,
				},
			},
			{
				name: "nikki_present_text too long",
				p: Promo{
					Id:               "long_present",
					StartsAt:         "2026-12-25T12:00:00Z",
					EndsAt:           "2026-12-27T12:00:00Z",
					AvatarPresent:    true,
					NikkiPresentText: strings.Repeat("a", wire.MaxPromoTextLen+1),
				},
			},
			{
				name: "nikki_present_text invalid utf8",
				p: Promo{
					Id:               "bad_utf8",
					StartsAt:         "2026-12-25T12:00:00Z",
					EndsAt:           "2026-12-27T12:00:00Z",
					AvatarPresent:    true,
					NikkiPresentText: string([]byte{0xff, 0xfe}),
				},
			},
		}
		for _, tc := range badCases {
			if _, err := New(100, nil, []Promo{tc.p}); err == nil {
				t.Errorf("%s: expected error, got nil", tc.name)
			}
		}
	})

	eng, err := New(200, nil, []Promo{
		{
			Id:                "holiday-2026",
			StartsAt:          "2026-12-01T00:00:00Z",
			EndsAt:            "2027-01-08T00:00:00Z",
			ZackCash:          10000,
			LobbyId:           8,
			LobbyFallbackPick: true,
			PopupText:         "Holiday 10k",
			NikkiGrantText:    "Grant WW",
			NikkiPickText:     "Pick lobby",
		},
		{
			Id:               "holiday-gift-2026",
			StartsAt:         "2026-12-25T12:00:00Z",
			EndsAt:           "2026-12-27T12:00:00Z",
			ZackCash:         30000,
			AvatarPresent:    true,
			PopupText:        "Holiday 30k + present!",
			NikkiPresentText: "Pick a present to open!",
		},
		{
			Id:               "present-only",
			StartsAt:         "2026-12-25T12:00:00Z",
			EndsAt:           "2026-12-27T12:00:00Z",
			AvatarPresent:    true,
			NikkiPresentText: "Just a present!",
		},
	})
	if err != nil {
		t.Fatalf("New: %v", err)
	}

	before := mustTime(t, "2026-12-25T11:59:59Z")
	active := mustTime(t, "2026-12-26T00:00:00Z")
	expired := mustTime(t, "2026-12-27T12:00:00Z")

	t.Run("ActiveClaimKeys includes present", func(t *testing.T) {
		got := eng.ActiveClaimKeys(active)
		want := []string{
			"holiday-2026:popup",
			"holiday-2026:lobby",
			"holiday-gift-2026:popup",
			"holiday-gift-2026:present",
			"present-only:present",
		}
		if !slices.Equal(got, want) {
			t.Fatalf("ActiveClaimKeys = %v, want %v", got, want)
		}
	})

	t.Run("pre0447 omits AvatarPresent promos while keeping holiday-2026", func(t *testing.T) {
		got := eng.ActiveForPlayerForBuild(active, nil, true)
		if len(got.Items) != 1 || got.Items[0].Id != "holiday-2026" {
			t.Fatalf("pre0447 Items = %+v, want only holiday-2026", got.Items)
		}
	})

	t.Run("0.4.47+ serves AvatarPresent with PromoFlagPresentPending and NikkiPresentText in NikkiGrantText", func(t *testing.T) {
		got := eng.ActiveForPlayerForBuild(active, nil, false)
		if len(got.Items) != 3 {
			t.Fatalf("len(Items) = %d, want 3: %+v", len(got.Items), got.Items)
		}
		it := got.Items[1]
		wantFlags := wire.PromoFlagPopupPending | wire.PromoFlagPresentPending
		if it.Id != "holiday-gift-2026" || it.Flags != wantFlags || it.ZackCash != 30000 ||
			it.LobbyId != 0 || it.PopupText != "Holiday 30k + present!" ||
			it.NikkiGrantText != "Pick a present to open!" {
			t.Fatalf("holiday-gift-2026 item = %+v", it)
		}
		// Wire marshal must accept bit 0x08 without panic.
		_ = got.Marshal()

		// ActiveForPlayer delegates to pre0447=false.
		gotDefault := eng.ActiveForPlayer(active, nil)
		if len(gotDefault.Items) != 3 {
			t.Fatalf("ActiveForPlayer len = %d, want 3", len(gotDefault.Items))
		}
	})

	t.Run("expired-after-popup grace in ActiveForPlayerForBuild and ValidatePresentClaim", func(t *testing.T) {
		// Unclaimed after expiry: omitted and rejected.
		gotNone := eng.ActiveForPlayerForBuild(expired, []string{"holiday-2026:popup", "holiday-2026:lobby"}, false)
		if len(gotNone.Items) != 0 {
			t.Fatalf("expired unclaimed Items = %+v, want empty", gotNone.Items)
		}
		if _, ok := eng.ValidatePresentClaim(expired, "holiday-gift-2026", nil); ok {
			t.Fatal("ValidatePresentClaim allowed expired unclaimed")
		}
		if _, ok := eng.ValidatePresentClaim(expired, "present-only", nil); ok {
			t.Fatal("ValidatePresentClaim allowed expired present-only")
		}

		// Popup claimed before expiry: present remains eligible after expiry!
		claimedPopup := []string{"holiday-2026:popup", "holiday-2026:lobby", "holiday-gift-2026:popup"}
		gotGrace := eng.ActiveForPlayerForBuild(expired, claimedPopup, false)
		if len(gotGrace.Items) != 1 || gotGrace.Items[0].Id != "holiday-gift-2026" ||
			gotGrace.Items[0].Flags != wire.PromoFlagPresentPending ||
			gotGrace.Items[0].NikkiGrantText != "Pick a present to open!" {
			t.Fatalf("expired grace Items = %+v", gotGrace.Items)
		}
		// pre0447 still omits even in grace window.
		if gotOld := eng.ActiveForPlayerForBuild(expired, claimedPopup, true); len(gotOld.Items) != 0 {
			t.Fatalf("pre0447 expired grace Items = %+v, want empty", gotOld.Items)
		}
		if key, ok := eng.ValidatePresentClaim(expired, "holiday-gift-2026", claimedPopup); !ok || key != "holiday-gift-2026:present" {
			t.Fatalf("ValidatePresentClaim grace = (%q, %v), want (holiday-gift-2026:present, true)", key, ok)
		}

		// Once present is claimed, omitted from list and idempotent in ValidatePresentClaim.
		claimedBoth := append(slices.Clone(claimedPopup), "holiday-gift-2026:present")
		if gotDone := eng.ActiveForPlayerForBuild(expired, claimedBoth, false); len(gotDone.Items) != 0 {
			t.Fatalf("after present claim Items = %+v, want empty", gotDone.Items)
		}
		if key, ok := eng.ValidatePresentClaim(expired, "holiday-gift-2026", claimedBoth); !ok || key != "holiday-gift-2026:present" {
			t.Fatalf("ValidatePresentClaim idempotent = (%q, %v)", key, ok)
		}
	})

	t.Run("ValidatePresentClaim boundaries", func(t *testing.T) {
		if key, ok := eng.ValidatePresentClaim(active, "holiday-gift-2026", nil); !ok || key != "holiday-gift-2026:present" {
			t.Fatalf("active ValidatePresentClaim = (%q, %v)", key, ok)
		}
		if _, ok := eng.ValidatePresentClaim(before, "holiday-gift-2026", nil); ok {
			t.Fatal("ValidatePresentClaim allowed before start")
		}
		if _, ok := eng.ValidatePresentClaim(active, "holiday-2026", nil); ok {
			t.Fatal("ValidatePresentClaim allowed non-present lobby promo")
		}
		if _, ok := eng.ValidatePresentClaim(active, "unknown", nil); ok {
			t.Fatal("ValidatePresentClaim allowed unknown promo")
		}
		var nilEng *Engine
		if _, ok := nilEng.ValidatePresentClaim(active, "holiday-gift-2026", nil); ok {
			t.Fatal("nil Engine ValidatePresentClaim returned true")
		}
	})
}

func TestDeployConfigPromos(t *testing.T) {
	b, err := os.ReadFile(filepath.Join("..", "..", "deploy", "d4ro.json"))
	if err != nil {
		t.Fatalf("read deploy/d4ro.json: %v", err)
	}
	var cfg struct {
		ZackCashBasePct int         `json:"zack_cash_base_pct"`
		CashEvents      []CashEvent `json:"cash_events"`
		Promos          []Promo     `json:"promos"`
	}
	if err := json.Unmarshal(b, &cfg); err != nil {
		t.Fatalf("unmarshal deploy/d4ro.json: %v", err)
	}
	eng, err := New(cfg.ZackCashBasePct, cfg.CashEvents, cfg.Promos)
	if err != nil {
		t.Fatalf("promos.New(deploy/d4ro.json): %v", err)
	}
	mid := mustTime(t, "2026-12-26T00:00:00Z")
	got0447 := eng.ActiveForPlayerForBuild(mid, nil, false)
	if len(got0447.Items) != 2 || got0447.Items[0].Id != "holiday-2026" || got0447.Items[1].Id != "holiday-gift-2026" {
		t.Fatalf("deploy/d4ro.json active for 0.4.47 = %+v", got0447.Items)
	}
	gift := got0447.Items[1]
	if gift.ZackCash != 30000 || gift.Flags != (wire.PromoFlagPopupPending|wire.PromoFlagPresentPending) ||
		gift.NikkiGrantText != "Happy Holidays from the DoA4 Online team!\nPick a present to open!" {
		t.Fatalf("holiday-gift-2026 item = %+v", gift)
	}
	got0446 := eng.ActiveForPlayerForBuild(mid, nil, true)
	if len(got0446.Items) != 1 || got0446.Items[0].Id != "holiday-2026" {
		t.Fatalf("deploy/d4ro.json active for 0.4.46 = %+v", got0446.Items)
	}
}

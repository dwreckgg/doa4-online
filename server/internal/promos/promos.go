package promos

import (
	"fmt"
	"slices"
	"time"
	"unicode/utf8"

	"d4ro/internal/economy"
	"d4ro/internal/wire"
)

// CashEvent is a timed Zack Cash multiplier window from config.
type CashEvent struct {
	Id          string `json:"id"`
	StartsAt    string `json:"starts_at"`
	EndsAt      string `json:"ends_at"`
	ZackCashPct int    `json:"zack_cash_pct"`
}

// PromoStagePresent is the claim stage for an avatar-present shop gift.
const PromoStagePresent uint8 = 3

// Promo is a timed promotional grant (Zack Cash pop-up and/or free Zack Shop lobby or avatar present).
type Promo struct {
	Id                string `json:"id"`
	StartsAt          string `json:"starts_at"`
	EndsAt            string `json:"ends_at"`
	ZackCash          uint32 `json:"zack_cash"`
	LobbyId           uint8  `json:"lobby_id"`
	LobbyFallbackPick bool   `json:"lobby_fallback_pick"`
	AvatarPresent     bool   `json:"avatar_present,omitempty"`
	PopupText         string `json:"popup_text"`
	NikkiGrantText    string `json:"nikki_grant_text"`
	NikkiPickText     string `json:"nikki_pick_text"`
	NikkiPresentText  string `json:"nikki_present_text,omitempty"`
}

type compiledEvent struct {
	id     string
	starts time.Time
	ends   time.Time
	pct    uint16
}

type compiledPromo struct {
	Promo
	starts     time.Time
	ends       time.Time
	hasPopup   bool
	hasLobby   bool
	hasPresent bool
}

// Engine evaluates active cash events and per-player promotional grants.
type Engine struct {
	basePct uint16
	events  []compiledEvent
	promos  []compiledPromo
	byId    map[string]int
}

// ClaimKey returns the persisted claim key for a promo stage, or "" for invalid stages.
func ClaimKey(id string, stage uint8) string {
	switch stage {
	case wire.PromoStagePopup:
		return id + ":popup"
	case wire.PromoStageLobby:
		return id + ":lobby"
	case PromoStagePresent:
		return id + ":present"
	default:
		return ""
	}
}

func validateSlug(s string) error {
	if len(s) < 1 || len(s) > wire.MaxPromoIdLen {
		return fmt.Errorf("id length %d out of range [1, %d]", len(s), wire.MaxPromoIdLen)
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
			return fmt.Errorf("id %q contains invalid byte %#02x", s, c)
		}
	}
	return nil
}

func validatePct(field string, pct int) error {
	if pct < int(wire.MinZackCashPct) || pct > int(wire.MaxZackCashPct) {
		return fmt.Errorf("%s %d out of range [%d, %d]", field, pct, wire.MinZackCashPct, wire.MaxZackCashPct)
	}
	return nil
}

func parseWindow(startsAt, endsAt string) (time.Time, time.Time, error) {
	starts, err := time.Parse(time.RFC3339, startsAt)
	if err != nil {
		return time.Time{}, time.Time{}, fmt.Errorf("starts_at: %w", err)
	}
	ends, err := time.Parse(time.RFC3339, endsAt)
	if err != nil {
		return time.Time{}, time.Time{}, fmt.Errorf("ends_at: %w", err)
	}
	if !ends.After(starts) {
		return time.Time{}, time.Time{}, fmt.Errorf("ends_at (%s) must be after starts_at (%s)", endsAt, startsAt)
	}
	return starts, ends, nil
}

func validateText(field, s string) error {
	if len(s) > wire.MaxPromoTextLen {
		return fmt.Errorf("%s length %d exceeds max %d", field, len(s), wire.MaxPromoTextLen)
	}
	if !utf8.ValidString(s) {
		return fmt.Errorf("%s is not valid UTF-8", field)
	}
	return nil
}

// New validates and compiles base cash percentage, cash events, and promos.
func New(basePct int, events []CashEvent, list []Promo) (*Engine, error) {
	if err := validatePct("zack_cash_pct", basePct); err != nil {
		return nil, err
	}

	compiledEvents := make([]compiledEvent, 0, len(events))
	seenEvents := make(map[string]struct{}, len(events))
	for i, ev := range events {
		if err := validateSlug(ev.Id); err != nil {
			return nil, fmt.Errorf("cash_events[%d]: %w", i, err)
		}
		if _, dup := seenEvents[ev.Id]; dup {
			return nil, fmt.Errorf("cash_events[%d]: duplicate id %q", i, ev.Id)
		}
		seenEvents[ev.Id] = struct{}{}

		starts, ends, err := parseWindow(ev.StartsAt, ev.EndsAt)
		if err != nil {
			return nil, fmt.Errorf("cash_events[%d] (%s): %w", i, ev.Id, err)
		}
		if err := validatePct("zack_cash_pct", ev.ZackCashPct); err != nil {
			return nil, fmt.Errorf("cash_events[%d] (%s): %w", i, ev.Id, err)
		}

		compiledEvents = append(compiledEvents, compiledEvent{
			id:     ev.Id,
			starts: starts,
			ends:   ends,
			pct:    uint16(ev.ZackCashPct),
		})
	}

	compiledPromos := make([]compiledPromo, 0, len(list))
	byId := make(map[string]int, len(list))
	for i, p := range list {
		if err := validateSlug(p.Id); err != nil {
			return nil, fmt.Errorf("promos[%d]: %w", i, err)
		}
		if _, dup := byId[p.Id]; dup {
			return nil, fmt.Errorf("promos[%d]: duplicate id %q", i, p.Id)
		}

		starts, ends, err := parseWindow(p.StartsAt, p.EndsAt)
		if err != nil {
			return nil, fmt.Errorf("promos[%d] (%s): %w", i, p.Id, err)
		}
		if p.LobbyId > wire.MaxLobbyId {
			return nil, fmt.Errorf("promos[%d] (%s): lobby_id %d exceeds max %d", i, p.Id, p.LobbyId, wire.MaxLobbyId)
		}
		if p.LobbyId > 0 && p.AvatarPresent {
			return nil, fmt.Errorf("promos[%d] (%s): cannot combine lobby_id and avatar_present", i, p.Id)
		}
		if err := validateText("popup_text", p.PopupText); err != nil {
			return nil, fmt.Errorf("promos[%d] (%s): %w", i, p.Id, err)
		}
		if err := validateText("nikki_grant_text", p.NikkiGrantText); err != nil {
			return nil, fmt.Errorf("promos[%d] (%s): %w", i, p.Id, err)
		}
		if err := validateText("nikki_pick_text", p.NikkiPickText); err != nil {
			return nil, fmt.Errorf("promos[%d] (%s): %w", i, p.Id, err)
		}
		if err := validateText("nikki_present_text", p.NikkiPresentText); err != nil {
			return nil, fmt.Errorf("promos[%d] (%s): %w", i, p.Id, err)
		}

		byId[p.Id] = len(compiledPromos)
		compiledPromos = append(compiledPromos, compiledPromo{
			Promo:      p,
			starts:     starts,
			ends:       ends,
			hasPopup:   p.ZackCash > 0 || p.PopupText != "",
			hasLobby:   p.LobbyId > 0,
			hasPresent: p.AvatarPresent,
		})
	}

	return &Engine{
		basePct: uint16(basePct),
		events:  compiledEvents,
		promos:  compiledPromos,
		byId:    byId,
	}, nil
}

// EffectiveCashPct returns the maximum of the base percentage and all active cash events at now.
func (e *Engine) EffectiveCashPct(now time.Time) uint16 {
	best := e.basePct
	for _, ev := range e.events {
		if !now.Before(ev.starts) && now.Before(ev.ends) && ev.pct > best {
			best = ev.pct
		}
	}
	return best
}

// ActiveForPlayer builds the PROMOS payload for a player given their claimed stage keys.
func (e *Engine) ActiveForPlayer(now time.Time, claimed []string) wire.Promos {
	return e.ActiveForPlayerForBuild(now, claimed, false)
}

// ActiveForPlayerForBuild builds the PROMOS payload for a player given their
// claimed stage keys and whether the client is a pre-0.4.47 build (which cannot
// handle PromoFlagPresentPending or multi-page holiday prompts).
func (e *Engine) ActiveForPlayerForBuild(now time.Time, claimed []string, pre0447 bool) wire.Promos {
	out := wire.Promos{
		ZackCashPct: e.EffectiveCashPct(now),
	}
	claimedSet := make(map[string]bool, len(claimed))
	for _, k := range claimed {
		claimedSet[k] = true
	}

	for _, p := range e.promos {
		if len(out.Items) == wire.MaxPromos {
			break
		}
		if pre0447 && p.hasPresent {
			continue
		}
		popupClaimed := claimedSet[ClaimKey(p.Id, wire.PromoStagePopup)]
		lobbyClaimed := claimedSet[ClaimKey(p.Id, wire.PromoStageLobby)]
		presentClaimed := claimedSet[ClaimKey(p.Id, PromoStagePresent)]
		popupPending := p.hasPopup && !popupClaimed
		lobbyPending := p.hasLobby && !lobbyClaimed
		presentPending := p.hasPresent && !presentClaimed

		active := !now.Before(p.starts) && now.Before(p.ends)
		expired := !now.Before(p.ends)

		eligible := (active && (popupPending || lobbyPending || presentPending)) ||
			(expired && p.hasPopup && popupClaimed && (lobbyPending || presentPending))
		if !eligible {
			continue
		}

		var flags uint8
		if popupPending && active {
			flags |= wire.PromoFlagPopupPending
		}
		if lobbyPending {
			flags |= wire.PromoFlagLobbyPending
		}
		if p.LobbyFallbackPick {
			flags |= wire.PromoFlagLobbyFallbackPick
		}
		if presentPending {
			flags |= wire.PromoFlagPresentPending
		}

		nikkiGrantText := p.NikkiGrantText
		if p.hasPresent {
			nikkiGrantText = p.NikkiPresentText
		}

		out.Items = append(out.Items, wire.PromoItem{
			Id:             p.Id,
			Flags:          flags,
			ZackCash:       p.ZackCash,
			LobbyId:        p.LobbyId,
			PopupText:      p.PopupText,
			NikkiGrantText: nikkiGrantText,
			NikkiPickText:  p.NikkiPickText,
		})
	}
	return out
}

// ValidatePresentClaim checks whether a player may claim (or idempotently re-claim)
// the avatar-present stage of promo id at now.
func (e *Engine) ValidatePresentClaim(now time.Time, id string, claimed []string) (claimKey string, ok bool) {
	if e == nil {
		return "", false
	}
	idx, found := e.byId[id]
	if !found {
		return "", false
	}
	p := &e.promos[idx]
	if !p.hasPresent {
		return "", false
	}
	key := ClaimKey(id, PromoStagePresent)
	if slices.Contains(claimed, key) {
		return key, true
	}
	active := !now.Before(p.starts) && now.Before(p.ends)
	if active {
		return key, true
	}
	expired := !now.Before(p.ends)
	if expired && p.hasPopup && slices.Contains(claimed, ClaimKey(id, wire.PromoStagePopup)) {
		return key, true
	}
	return "", false
}

// ValidateClaim checks whether a player may claim (or idempotently re-claim) a promo stage at now.
func (e *Engine) ValidateClaim(now time.Time, id string, stage uint8, claimed []string) (claimKey string, ok bool) {
	idx, found := e.byId[id]
	if !found {
		return "", false
	}
	key := ClaimKey(id, stage)
	if key == "" {
		return "", false
	}

	p := &e.promos[idx]
	active := !now.Before(p.starts) && now.Before(p.ends)
	expired := !now.Before(p.ends)

	switch stage {
	case wire.PromoStagePopup:
		if !p.hasPopup {
			return "", false
		}
		if slices.Contains(claimed, key) || active {
			return key, true
		}
		return "", false
	case wire.PromoStageLobby:
		if !p.hasLobby {
			return "", false
		}
		if slices.Contains(claimed, key) || active {
			return key, true
		}
		if expired && p.hasPopup && slices.Contains(claimed, ClaimKey(id, wire.PromoStagePopup)) {
			return key, true
		}
		return "", false
	default:
		return "", false
	}
}

// ActiveClaimKeys returns the claim keys for all stages of promos active at now.
func (e *Engine) ActiveClaimKeys(now time.Time) []string {
	if e == nil {
		return nil
	}
	var keys []string
	for _, p := range e.promos {
		if !now.Before(p.starts) && now.Before(p.ends) {
			if p.hasPopup {
				keys = append(keys, ClaimKey(p.Id, wire.PromoStagePopup))
			}
			if p.hasLobby {
				keys = append(keys, ClaimKey(p.Id, wire.PromoStageLobby))
			}
			if p.hasPresent {
				keys = append(keys, ClaimKey(p.Id, PromoStagePresent))
			}
		}
	}
	return keys
}

// ResolveClaimGrant validates a promo claim and resolves the server-authoritative
// Zack Cash or lobby grant (direct grant, fallback pick 1..10, or silent 0).
// Already-claimed stages succeed idempotently with zero additional grant.
func (e *Engine) ResolveClaimGrant(now time.Time, id string, stage uint8, pickedLobby uint8, claimed []string, ownedLobbiesMask uint32) (claimKey string, grantCash uint32, grantLobby uint8, ok bool) {
	if e == nil {
		return "", 0, 0, false
	}
	key, valid := e.ValidateClaim(now, id, stage, claimed)
	if !valid {
		return "", 0, 0, false
	}
	if stage == wire.PromoStagePopup {
		if pickedLobby != 0 {
			return "", 0, 0, false
		}
		if slices.Contains(claimed, key) {
			return key, 0, 0, true
		}
		return key, e.promos[e.byId[id]].ZackCash, 0, true
	}
	if pickedLobby > economy.MaxLobbyId {
		return "", 0, 0, false
	}
	if slices.Contains(claimed, key) {
		return key, 0, 0, true
	}
	p := &e.promos[e.byId[id]]
	owned := ownedLobbiesMask & economy.AllLobbiesMask
	if owned&(uint32(1)<<p.LobbyId) == 0 {
		if pickedLobby != 0 && pickedLobby != p.LobbyId {
			return "", 0, 0, false
		}
		return key, 0, p.LobbyId, true
	}
	if !p.LobbyFallbackPick || owned == economy.AllLobbiesMask {
		if pickedLobby != 0 {
			return "", 0, 0, false
		}
		return key, 0, 0, true
	}
	if pickedLobby < economy.MinLobbyId || owned&(uint32(1)<<pickedLobby) != 0 {
		return "", 0, 0, false
	}
	return key, 0, pickedLobby, true
}

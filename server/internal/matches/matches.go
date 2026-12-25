// Package matches implements DOA4 Online's server-authoritative rating formula
// (Function_824439F8 / 0x82C4F418), two-peer match attestation, disconnect/forfeit
// tracking, and per-room bonus claims.
package matches

import (
	"errors"
	"fmt"
	"math/bits"
	"slices"
	"sort"
	"sync"
	"time"

	"d4ro/internal/limits"
	"d4ro/internal/wire"
)

// Game mode constants (DAT_833fbf6c).
const (
	ModeSingle      uint8 = 0
	ModeTournament  uint8 = 1
	ModeTeam        uint8 = 2
	ModeSurvival    uint8 = 3
	ModeTag         uint8 = 4
	ModeWinnerStays uint8 = 5
)

// Rating formula and room bonus constants from DOA4's 0x82C4F418 table.
const (
	basePerRound      int64 = 50
	streakStep        int64 = 10
	streakCap         int64 = 200
	upsetDivWin       int64 = 50
	upsetDivLoss      int64 = 50
	dcPenalty         int64 = 300
	upsetCap          int64 = 1000
	tourneyMult       int64 = 10
	tourneyCap        int64 = 800
	survival100Reward int64 = 500
	teamMult          int64 = 50
	teamCap           int64 = 750
)

// Match lifecycle timers.
const (
	postDisconnectGrace  = 20 * time.Second // the released client signs in again 1, 3, 7 and 15 s after a loss
	tagCollectionWindow  = 2 * time.Second
	staleMatchTimeout    = 10 * time.Minute
	roomDeletedRetention = 30 * time.Second
	startSpread          = 10 * time.Second // the Starts of one match come in within this, those of the next one later
)

var (
	ErrInvalidMatch    = errors.New("matches: invalid match parameters")
	ErrMatchNotFound   = errors.New("matches: active match not found")
	ErrNotConfirmed    = errors.New("matches: match not yet confirmed by both sides")
	ErrInvalidOutcome  = errors.New("matches: invalid match outcome")
	ErrOutcomeConflict = errors.New("matches: sender already reported a different outcome")
	ErrBonusIneligible = errors.New("matches: claimant not eligible for room bonus")
)

// PlayerSnapshot holds a participant's authoritative GP and win streak on one track.
type PlayerSnapshot struct {
	Xuid   uint64
	Gp     int64
	Streak uint32
}

// PlayerChange describes one participant's settled GP, streak, and outcome.
// OldGP, NewGP and NewStreak are counted from the snapshot taken at the start;
// the player may have settled something else since. The store applies the
// change itself to what he has now: GpDelta, and unless KeepStreak is set, one
// more win (Won) or a streak of 0.
type PlayerChange struct {
	Xuid       uint64
	OldGP      int64
	NewGP      int64
	GpDelta    int64
	CashBase   int64 // when > 0, store uses CashBase (instead of GpDelta) as the unscaled Zack Cash base
	NewStreak  uint32
	KeepStreak bool // the streak is not touched: a no-op, a draw, a room bonus, or whoever stayed in a forfeit
	Won        bool
	MatchSeq   uint32
}

// Settlement describes a completed match or room bonus settlement.
//
// Unrated says why a win was settled as a no-op (UnratedTooFast,
// UnratedPairLimit); empty otherwise.
type Settlement struct {
	Unrated  string
	Sid      [8]byte
	MatchSeq uint32
	Track    uint8
	Status   uint8
	Changes  []PlayerChange
}

func nonNeg(v int64) int64 {
	if v < 0 {
		return 0
	}
	return v
}

// ComputeDelta computes DOA4's win, loss, and disconnect GP values from the
// 0x82C4F418 rule table. rounds is clamped to [1, 5].
func ComputeDelta(rounds, mode uint8, ownGP, oppGP int64, streak, survivalRound uint32) (winGP, lossGP, dcGP int64) {
	ownGP = nonNeg(ownGP)
	winDelta, lossPenalty := computeDeltas(rounds, mode, ownGP, oppGP, streak, survivalRound)
	winGP = ownGP + winDelta
	lossGP = nonNeg(ownGP - lossPenalty)
	dcGP = nonNeg(lossGP - dcPenalty)
	return winGP, lossGP, dcGP
}

func computeDeltas(rounds, mode uint8, ownTeamGP, oppTeamGP int64, streak, survivalRound uint32) (winDelta, lossPenalty int64) {
	r := int64(rounds)
	if r < 1 {
		r = 1
	} else if r > 5 {
		r = 5
	}
	if ownTeamGP < 0 {
		ownTeamGP = 0
	}
	if oppTeamGP < 0 {
		oppTeamGP = 0
	}

	base := r * basePerRound
	upsetWin := computeUpset(ownTeamGP, oppTeamGP, r, upsetDivWin)
	upsetLoss := computeUpset(oppTeamGP, ownTeamGP, r, upsetDivLoss)

	var streakBonus int64
	switch mode {
	case ModeSingle, ModeTournament, ModeTag, ModeWinnerStays:
		streakBonus = int64(streak) * streakStep
		if streakBonus > streakCap {
			streakBonus = streakCap
		}
	case ModeSurvival:
		streakBonus = int64(survivalRound) * streakStep
		if streakBonus > streakCap {
			streakBonus = streakCap
		}
	case ModeTeam:
		streakBonus = 0
	default:
		streakBonus = 0
	}

	return base + upsetWin + streakBonus, base + upsetLoss
}

func computeUpset(lowerGP, higherGP, rounds, div int64) int64 {
	if lowerGP >= higherGP {
		return 0
	}
	diff := higherGP - lowerGP
	// Avoid diff*rounds overflow before clamping at upsetCap.
	if diff >= upsetCap*div {
		return upsetCap
	}
	upset := (diff * rounds) / div
	if upset > upsetCap {
		return upsetCap
	}
	return upset
}

// matchKey names a match: the room, the rules and the players, and gen, which
// tells a rematch with all of these the same from the match before it.
type matchKey struct {
	gen    uint64
	sid    [8]byte
	lenA   uint8
	lenB   uint8
	teamA0 uint64
	teamA1 uint64
	teamB0 uint64
	teamB1 uint64
	track  uint8
	mode   uint8
	rounds uint8
}

// sameFight reports whether k and o differ in gen only.
func (k matchKey) sameFight(o matchKey) bool {
	k.gen = o.gen
	return k == o
}

func makeMatchKey(sid [8]byte, track, mode, rounds uint8, sortedA, sortedB []uint64) matchKey {
	k := matchKey{
		sid:    sid,
		lenA:   uint8(len(sortedA)),
		lenB:   uint8(len(sortedB)),
		teamA0: sortedA[0],
		teamB0: sortedB[0],
		track:  track,
		mode:   mode,
		rounds: rounds,
	}
	if len(sortedA) == 2 {
		k.teamA1 = sortedA[1]
	}
	if len(sortedB) == 2 {
		k.teamB1 = sortedB[1]
	}
	return k
}

type activeMatch struct {
	key           matchKey
	sid           [8]byte
	matchSeq      uint32
	track         uint8
	mode          uint8
	rounds        uint8
	teamA         []uint64
	teamB         []uint64
	createdAt     time.Time
	timeoutAt     time.Time
	confirmed     bool
	confirmAt     time.Time
	unrankedAlpha bool              // sticky OR: true if either peer attested Alpha-152 in an Alpha-enabled room
	tooFast       bool              // a win was reported sooner than lim.MinDuration after createdAt
	superseded    bool              // its fight is known to be over: ends on the next tick (or with a pending grace)
	oldSeq        map[uint64]uint32 // the participants' numbers in the matches this one superseded
	snaps         map[uint64]PlayerSnapshot
	startedA      map[uint64]bool
	startedB      map[uint64]bool
	seqByUser     map[uint64]uint32
	reports       map[uint64]uint8
	resultAt      map[uint64]time.Time // when each finished result came in
	departed      map[uint64]departure
	excused       map[uint64]bool // went after the fight: he had claimed first, or reported long before
	cutOff        map[uint64]bool // lost the connection at some time in the match, and with it perhaps a report
	wasOut        map[uint64]bool // was out of the room at some time in the match: his next Start is for another one
	backAt        map[uint64]time.Time
	hasTagWin     bool
	tagAt         time.Time
	agreedOut     uint8
	hasRmDead     bool
	rmDeadline    time.Time
}

// departure is a participant who is not in the room now. Coming back
// (OnMemberReturned) deletes it.
type departure struct {
	at    time.Time // when he went; postDisconnectGrace runs from here
	heard time.Time // when he was last heard: at, or earlier for a connection that had fallen silent
	left  bool      // he left the room himself; false: his connection or his seat was lost
}

// pays reports whether x is gone and is charged for it, by what is known now.
// An opponent who reports that the other one left settles it. Without that:
//   - a lost connection proves nothing, the fight runs between the players;
//   - anybody's result says that the fight had ended before x went;
//   - silence counts against someone who left the room himself only when an
//     opponent was connected all the time and could have spoken.
//
// Someone who himself reported that the other one left, and only then left the
// room, is never charged. Nor is one who went more than 20 seconds after his
// own result: a claim against him then is false.
func (m *activeMatch) pays(x uint64) bool {
	d, gone := m.departed[x]
	if !gone || m.excused[x] {
		return false
	}
	if m.claimedGone(x) {
		return true
	}
	if !d.left {
		return false
	}
	for _, o := range m.reports {
		if o != wire.MatchOutcomeForfeitByOther {
			return false
		}
	}
	return slices.ContainsFunc(m.opponents(x), func(y uint64) bool { return !m.cutOff[y] })
}

// claimedGone reports whether an opponent of x reported that the other side left.
func (m *activeMatch) claimedGone(x uint64) bool {
	return slices.ContainsFunc(m.opponents(x), func(y uint64) bool { return m.reports[y] == wire.MatchOutcomeForfeitByOther })
}

func (m *activeMatch) opponents(x uint64) []uint64 {
	if slices.Contains(m.teamA, x) {
		return m.teamB
	}
	return m.teamA
}

// leavers are the participants who left the room themselves and are charged.
func (m *activeMatch) leavers() map[uint64]bool {
	out := make(map[uint64]bool)
	for x, d := range m.departed {
		if d.left && m.pays(x) {
			out[x] = true
		}
	}
	return out
}

// judge looks at the departures at now. payers are charged: their grace is
// over. pending tells that somebody's grace still runs who may have to pay
// then, free that somebody's is over who left and does not. A lost connection
// is neither after its grace: the match stays open for an opponent's word or
// the player's return.
func (m *activeMatch) judge(now time.Time) (payers map[uint64]bool, pending, free bool) {
	payers = make(map[uint64]bool)
	for x, d := range m.departed {
		switch {
		case now.Before(d.at.Add(postDisconnectGrace)):
			pending = pending || !m.excused[x]
		case m.pays(x):
			payers[x] = true
		default:
			free = free || d.left || m.excused[x]
		}
	}
	return payers, pending, free
}

// agreedWithout looks for a player who vanished around the KO: he is gone, never
// reported, and went before his opponents' last finished result or within 20
// seconds after it. Once nobody's grace runs, the match settles by that result.
// One who went later only left the lobby. Every report held must say the same,
// and every opponent who is still there must have reported. wait tells that
// somebody who is still there has not: he has 20 seconds from the last result to
// say something else.
func (m *activeMatch) agreedWithout(now time.Time) (outcome uint8, ok, wait bool) {
	for _, o := range m.reports {
		if o > wire.MatchOutcomeDraw || (outcome != 0 && o != outcome) {
			return 0, false, false
		}
		outcome = o
	}
	all := slices.Concat(m.teamA, m.teamB)
	for x, d := range m.departed {
		if _, reported := m.reports[x]; reported {
			continue
		}
		opponents := m.opponents(x)
		last := m.lastResult(opponents)
		if last.IsZero() || d.heard.After(last.Add(postDisconnectGrace)) {
			continue
		}
		if !slices.ContainsFunc(opponents, m.silentHere) {
			wait = slices.ContainsFunc(all, m.silentHere) && now.Before(m.lastResult(all).Add(postDisconnectGrace))
			return outcome, !wait, wait
		}
	}
	return 0, false, false
}

// silentHere reports whether x is in the room and has not reported.
func (m *activeMatch) silentHere(x uint64) bool {
	_, reported := m.reports[x]
	_, gone := m.departed[x]
	return !reported && !gone
}

// lastResult is the time of the last finished result of a player in team, zero
// for none.
func (m *activeMatch) lastResult(team []uint64) (last time.Time) {
	for _, x := range team {
		if at := m.resultAt[x]; at.After(last) {
			last = at
		}
	}
	return last
}

// contradicted reports whether the reports held can never agree: both sides
// say the other one left, or one says so and another reports a result.
func (m *activeMatch) contradicted() bool {
	sideForfeit := func(team []uint64) (forfeit, result bool) {
		for _, x := range team {
			if o, ok := m.reports[x]; ok {
				forfeit = forfeit || o == wire.MatchOutcomeForfeitByOther
				result = result || o != wire.MatchOutcomeForfeitByOther
			}
		}
		return forfeit, result
	}
	fa, ra := sideForfeit(m.teamA)
	fb, rb := sideForfeit(m.teamB)
	return (fa && fb) || ((fa || fb) && (ra || rb))
}

func (m *activeMatch) hasParticipant(xuid uint64) bool {
	return slices.Contains(m.teamA, xuid) || slices.Contains(m.teamB, xuid)
}

func (m *activeMatch) seqFor(xuid uint64) uint32 {
	if s, ok := m.seqByUser[xuid]; ok {
		return s
	}
	return m.matchSeq
}

func (m *activeMatch) anyReported(team []uint64) bool {
	for _, x := range team {
		if _, ok := m.reports[x]; ok {
			return true
		}
	}
	return false
}

type roomRun struct {
	currentMembers  int
	peakEntrants    int
	hasExplicitPeak bool

	tourneyWins       map[uint64]int
	tourneyLastWinner uint64
	tourneyRounds     uint8
	tourneyTainted    bool

	teamAWins    int
	teamBWins    int
	teamAMembers map[uint64]bool
	teamBMembers map[uint64]bool
	teamClaimed  map[uint64]bool
	teamTainted  bool

	survivalWins map[uint64]uint32

	removed        bool
	removeDeadline time.Time
}

func newRoomRun() *roomRun {
	return &roomRun{
		tourneyWins:  make(map[uint64]int),
		teamAMembers: make(map[uint64]bool),
		teamBMembers: make(map[uint64]bool),
		teamClaimed:  make(map[uint64]bool),
		survivalWins: make(map[uint64]uint32),
	}
}

// Table coordinates active matches and per-room bonus state.
type Table struct {
	mu       sync.Mutex
	now      func() time.Time
	lim      limits.MatchLimits
	pairs    *limits.Pairs
	gen      uint64 // matches made so far (matchKey.gen)
	matches  map[matchKey]*activeMatch
	bySid    map[[8]byte]map[matchKey]*activeMatch
	roomRuns map[[8]byte]*roomRun
}

// New creates a match settlement table using now as its clock.
func New(now func() time.Time) *Table {
	if now == nil {
		now = time.Now
	}
	return &Table{
		now:      now,
		pairs:    limits.NewPairs(),
		matches:  make(map[matchKey]*activeMatch),
		bySid:    make(map[[8]byte]map[matchKey]*activeMatch),
		roomRuns: make(map[[8]byte]*roomRun),
	}
}

// Why a win stays unrated (Settlement.Unrated).
const (
	UnratedTooFast   = "too_fast"
	UnratedPairLimit = "pair_limit"
)

// SetLimits sets the limits on rated wins; a new table has none.
func (t *Table) SetLimits(l limits.MatchLimits) {
	t.mu.Lock()
	t.lim = l
	t.mu.Unlock()
}

// RoomCount returns the members and the peak last recorded for sid (tests).
func (t *Table) RoomCount(sid [8]byte) (members, peak int) {
	t.mu.Lock()
	defer t.mu.Unlock()
	if run := t.roomRuns[sid]; run != nil {
		return run.currentMembers, run.peakEntrants
	}
	return 0, 0
}

// Limits returns the limits on rated wins in use (tests).
func (t *Table) Limits() limits.MatchLimits {
	t.mu.Lock()
	defer t.mu.Unlock()
	return t.lim
}

func (t *Table) ensureRoomRunLocked(sid [8]byte) *roomRun {
	run := t.roomRuns[sid]
	if run == nil {
		run = newRoomRun()
		t.roomRuns[sid] = run
	}
	return run
}

func canonicalSortedTeam(team []uint64) ([]uint64, error) {
	if len(team) < 1 || len(team) > wire.MaxTeamPlayers {
		return nil, fmt.Errorf("%w: team size %d out of range [1, %d]", ErrInvalidMatch, len(team), wire.MaxTeamPlayers)
	}
	out := slices.Clone(team)
	if len(out) == 2 {
		if out[0] == out[1] {
			return nil, fmt.Errorf("%w: duplicate xuid %d within team", ErrInvalidMatch, out[0])
		}
		if out[0] > out[1] {
			out[0], out[1] = out[1], out[0]
		}
	}
	return out, nil
}

// Start registers a peer's MATCH_START attestation. A match becomes confirmed once
// at least one participant from each side sends a matching Start, snapshotting
// every participant's GP and streak at confirmation time.
//
// A player fights one match at a time, so a confirmed match ends every older
// confirmed match in the room that has one of its players (a result was lost,
// or the two sides never agreed): as a no-op on the next Tick. It is not ended
// by the first side's Start already: each player's requests arrive in order, so
// until the other side starts as well, that side's last result may still be on
// its way.
func (t *Table) Start(
	sid [8]byte,
	matchSeq uint32,
	sender uint64,
	track, mode, rounds uint8,
	teamA, teamB []uint64,
	roomMembers map[uint64]bool,
	snap func(xuid uint64, track uint8) PlayerSnapshot,
) (confirmed bool, err error) {
	return t.StartWithFlags(sid, matchSeq, sender, track, mode, rounds, teamA, teamB, false, roomMembers, snap)
}

// StartWithFlags registers a peer's MATCH_START or MATCH_START_EX attestation.
// unrankedAlpha is OR'd onto the active match so that if either peer attests
// Alpha-152 usage, the match settles as unranked (cash only, no GP/streak).
func (t *Table) StartWithFlags(
	sid [8]byte,
	matchSeq uint32,
	sender uint64,
	track, mode, rounds uint8,
	teamA, teamB []uint64,
	unrankedAlpha bool,
	roomMembers map[uint64]bool,
	snap func(xuid uint64, track uint8) PlayerSnapshot,
) (confirmed bool, err error) {
	if track > 1 {
		return false, fmt.Errorf("%w: track %d", ErrInvalidMatch, track)
	}
	if mode > ModeWinnerStays {
		return false, fmt.Errorf("%w: mode %d", ErrInvalidMatch, mode)
	}
	if rounds < 1 || rounds > 5 {
		return false, fmt.Errorf("%w: rounds %d", ErrInvalidMatch, rounds)
	}
	if snap == nil {
		return false, fmt.Errorf("%w: nil snapshot callback", ErrInvalidMatch)
	}

	sortedA, err := canonicalSortedTeam(teamA)
	if err != nil {
		return false, err
	}
	sortedB, err := canonicalSortedTeam(teamB)
	if err != nil {
		return false, err
	}

	senderOnA := slices.Contains(sortedA, sender)
	senderOnB := slices.Contains(sortedB, sender)
	if !senderOnA && !senderOnB {
		return false, fmt.Errorf("%w: sender %d not on teamA or teamB", ErrInvalidMatch, sender)
	}

	for _, x := range sortedA {
		if slices.Contains(sortedB, x) {
			return false, fmt.Errorf("%w: xuid %d on both teams", ErrInvalidMatch, x)
		}
		if !roomMembers[x] {
			return false, fmt.Errorf("%w: xuid %d not in room", ErrInvalidMatch, x)
		}
	}
	for _, x := range sortedB {
		if !roomMembers[x] {
			return false, fmt.Errorf("%w: xuid %d not in room", ErrInvalidMatch, x)
		}
	}

	key := makeMatchKey(sid, track, mode, rounds, sortedA, sortedB)

	t.mu.Lock()
	defer t.mu.Unlock()

	now := t.now()
	run := t.ensureRoomRunLocked(sid)
	run.removed = false
	if len(roomMembers) > run.peakEntrants {
		run.peakEntrants = len(roomMembers)
	}
	if !run.hasExplicitPeak && len(roomMembers) > run.currentMembers {
		run.currentMembers = len(roomMembers)
	}

	m := t.matchForStartLocked(key, sender, matchSeq)
	if m == nil {
		t.gen++
		key.gen = t.gen
		m = &activeMatch{
			key:       key,
			sid:       sid,
			matchSeq:  matchSeq,
			track:     track,
			mode:      mode,
			rounds:    rounds,
			teamA:     sortedA,
			teamB:     sortedB,
			createdAt: now,
			timeoutAt: now.Add(staleMatchTimeout),
			startedA:  make(map[uint64]bool),
			startedB:  make(map[uint64]bool),
			seqByUser: make(map[uint64]uint32),
			reports:   make(map[uint64]uint8),
			resultAt:  make(map[uint64]time.Time),
			departed:  make(map[uint64]departure),
			excused:   make(map[uint64]bool),
			cutOff:    make(map[uint64]bool),
			wasOut:    make(map[uint64]bool),
			backAt:    make(map[uint64]time.Time),
		}
		t.matches[key] = m
		if t.bySid[sid] == nil {
			t.bySid[sid] = make(map[matchKey]*activeMatch)
		}
		t.bySid[sid][key] = m
	}
	t.forgetUnansweredLocked(m, sender)

	m.unrankedAlpha = m.unrankedAlpha || unrankedAlpha
	m.seqByUser[sender] = matchSeq
	if senderOnA {
		m.startedA[sender] = true
	} else {
		m.startedB[sender] = true
	}

	if !m.confirmed && len(m.startedA) > 0 && len(m.startedB) > 0 {
		m.confirmed = true
		m.confirmAt = now
		m.timeoutAt = now.Add(staleMatchTimeout)
		m.snaps = make(map[uint64]PlayerSnapshot, len(m.teamA)+len(m.teamB))
		for _, x := range m.teamA {
			ps := snap(x, track)
			ps.Xuid = x
			m.snaps[x] = ps
		}
		for _, x := range m.teamB {
			ps := snap(x, track)
			ps.Xuid = x
			m.snaps[x] = ps
		}
		t.supersedeLocked(m)
	}

	return m.confirmed, nil
}

// matchForStartLocked finds the open match a Start belongs to: the one sender
// started under this number, else one still waiting for the other side, else a
// confirmed one his teammate started. When an opponent has only just confirmed
// one by answering sender's Start of an earlier fight (the opponent's own for
// that was lost), sender's new Start belongs to it, too. nil: a new match. A
// confirmed match that went on while sender was out of the room is never it: his
// game may have been started again, and counts its matches from 1 then.
func (t *Table) matchForStartLocked(key matchKey, sender uint64, matchSeq uint32) *activeMatch {
	var waiting, teammates *activeMatch
	for _, m := range t.bySid[key.sid] {
		if m.superseded || m.wasOut[sender] || !m.key.sameFight(key) {
			continue
		}
		seq, started := m.seqByUser[sender]
		switch {
		case started && seq == matchSeq:
			return m
		case !m.confirmed:
			waiting = m
		case !started:
			teammates = m
		case len(m.reports) == 0 && t.now().Before(m.confirmAt.Add(startSpread)):
			return m
		}
	}
	if waiting != nil {
		return waiting
	}
	return teammates
}

// forgetUnansweredLocked takes back sender's earlier Starts that no opponent
// answered, now that he starts m.
func (t *Table) forgetUnansweredLocked(m *activeMatch, sender uint64) {
	var drop []*activeMatch
	for _, o := range t.bySid[m.sid] {
		if o == m || o.confirmed {
			continue
		}
		if _, started := o.seqByUser[sender]; !started {
			continue
		}
		delete(o.seqByUser, sender)
		delete(o.startedA, sender)
		delete(o.startedB, sender)
		if len(o.seqByUser) == 0 {
			drop = append(drop, o)
		}
	}
	for _, o := range drop {
		t.removeMatchLocked(o)
	}
}

// supersedeLocked marks every other confirmed match in m's room that has one of
// m's players as over, and remembers its players' numbers so a late report of
// it is not taken for m's.
func (t *Table) supersedeLocked(m *activeMatch) {
	for _, o := range t.bySid[m.sid] {
		if o == m || !o.confirmed || !(slices.ContainsFunc(m.teamA, o.hasParticipant) || slices.ContainsFunc(m.teamB, o.hasParticipant)) {
			continue
		}
		o.superseded = true
		if m.oldSeq == nil {
			m.oldSeq = make(map[uint64]uint32)
		}
		for x, seq := range o.seqByUser {
			m.oldSeq[x] = seq
		}
	}
}

// Report records a participant's MATCH_RESULT. It returns a non-nil *Settlement
// when the match settles immediately, and conflict=true when participants disagree.
func (t *Table) Report(sid [8]byte, matchSeq uint32, sender uint64, outcome uint8) (*Settlement, bool, error) {
	if outcome < wire.MatchOutcomeTeamAWin || outcome > wire.MatchOutcomeForfeitBySelf {
		return nil, false, fmt.Errorf("%w: %d", ErrInvalidOutcome, outcome)
	}

	t.mu.Lock()
	defer t.mu.Unlock()

	m, err := t.findMatchForReportLocked(sid, matchSeq, sender)
	if err != nil {
		return nil, false, err
	}
	if !m.confirmed {
		return nil, false, ErrNotConfirmed
	}

	if prev, ok := m.reports[sender]; ok {
		if prev != outcome {
			return nil, false, ErrOutcomeConflict
		}
		if outcome == wire.MatchOutcomeForfeitByOther {
			s, conflict := t.forfeitClaimLocked(m, sender)
			return s, conflict, nil
		}
		return nil, false, nil
	}

	if outcome == wire.MatchOutcomeForfeitBySelf {
		m.reports[sender] = outcome
		payers := m.leavers()
		payers[sender] = true
		s := t.settleForfeitLocked(m, payers)
		t.removeMatchLocked(m)
		return &s, false, nil
	}

	if outcome == wire.MatchOutcomeForfeitByOther {
		m.reports[sender] = outcome
		if !m.departed[sender].left {
			m.excused[sender] = true
		}
		s, conflict := t.forfeitClaimLocked(m, sender)
		return s, conflict, nil
	}

	// Normal outcomes: TeamAWin, TeamBWin, Draw.
	m.reports[sender] = outcome
	m.resultAt[sender] = t.now()
	if outcome != wire.MatchOutcomeDraw && t.now().Sub(m.createdAt) < t.lim.MinDuration {
		m.tooFast = true
	}
	for _, prev := range m.reports {
		if prev != outcome {
			s := t.settleNoOpLocked(m, wire.MatchStatusConflict)
			t.removeMatchLocked(m)
			return &s, true, nil
		}
	}

	if !m.anyReported(m.teamA) || !m.anyReported(m.teamB) {
		return nil, false, nil
	}

	totalPlayers := len(m.teamA) + len(m.teamB)
	if len(m.reports) == totalPlayers {
		s := t.settleNormalLocked(m, outcome)
		t.removeMatchLocked(m)
		return &s, false, nil
	}

	// 2v1 / 2v2 tag match with at least one report from each side: wait 2s for teammates.
	m.agreedOut = outcome
	if !m.hasTagWin {
		m.hasTagWin = true
		m.tagAt = t.now().Add(tagCollectionWindow)
	}
	return nil, false, nil
}

// forfeitClaimLocked acts on sender's forfeit_by_other. It settles at once
// against a participant the server saw leave the room himself. One whose
// connection was lost keeps his grace: he may be back before it is over, and
// Tick charges him if he is not. For one who came back less than 20 seconds ago
// the claim comes from that absence: the fight is over, and he pays only if he
// is gone again already. With nobody to charge, reports that can never agree
// end the match as a no-op.
func (t *Table) forfeitClaimLocked(m *activeMatch, sender uint64) (*Settlement, bool) {
	if _, gone := m.departed[sender]; !gone {
		if payers := m.leavers(); len(payers) > 0 {
			s := t.settleForfeitLocked(m, payers)
			t.removeMatchLocked(m)
			return &s, false
		}
	}
	for _, x := range m.opponents(sender) {
		if at, back := m.backAt[x]; back && t.now().Before(at.Add(postDisconnectGrace)) {
			m.superseded = true
		}
	}
	if payers, pending, _ := m.judge(t.now()); len(payers) == 0 && !pending && m.contradicted() {
		s := t.settleNoOpLocked(m, wire.MatchStatusConflict)
		t.removeMatchLocked(m)
		return &s, true
	}
	return nil, false
}

func (t *Table) findMatchForReportLocked(sid [8]byte, matchSeq uint32, sender uint64) (*activeMatch, error) {
	sidMatches := t.bySid[sid]
	if len(sidMatches) == 0 {
		return nil, ErrMatchNotFound
	}

	var unconfirmedCandidate, supersededCandidate, fallbackCandidate *activeMatch
	for _, m := range sidMatches {
		if !m.hasParticipant(sender) {
			continue
		}
		if seq, ok := m.seqByUser[sender]; ok {
			if seq == matchSeq {
				switch {
				case m.superseded:
					supersededCandidate = m
				case m.confirmed:
					return m, nil
				default:
					unconfirmedCandidate = m
				}
			}
			continue
		}
		if old, ok := m.oldSeq[sender]; m.superseded || (ok && old == matchSeq) {
			continue
		}
		// Teammate in 2v1/2v2 who did not individually call Start (prefer oldest match deterministically).
		if m.confirmed && (fallbackCandidate == nil || m.createdAt.Before(fallbackCandidate.createdAt)) {
			fallbackCandidate = m
		}
	}
	if supersededCandidate != nil {
		return supersededCandidate, nil
	}
	if fallbackCandidate != nil {
		fallbackCandidate.seqByUser[sender] = matchSeq
		return fallbackCandidate, nil
	}
	if unconfirmedCandidate != nil {
		return unconfirmedCandidate, nil
	}
	return nil, ErrMatchNotFound
}

// OnMemberLeft records that xuid left room sid by his own request (ROOM_LEAVE,
// ROOM_DELETE): a confirmed match with him gives him 20 seconds to come back,
// and an opponent's forfeit_by_other settles it before that. Unconfirmed
// matches with him are dropped.
func (t *Table) OnMemberLeft(sid [8]byte, xuid uint64) { t.memberGone(sid, xuid, true, t.now()) }

// OnMemberLost records that xuid's connection to the server, or his seat in
// room sid, was lost. He pays only when an opponent reports forfeit_by_other
// (the released game does 6 to 20 s after the other side fell silent), and not
// if he is back in the room (OnMemberReturned) within 20 seconds from the first
// loss: the fight runs between the players and may go on without the server.
func (t *Table) OnMemberLost(sid [8]byte, xuid uint64) { t.memberGone(sid, xuid, false, t.now()) }

// OnMemberSilent is OnMemberLost for a connection given up because nothing came
// from it after heard. The 20 seconds to come back run from now all the same.
func (t *Table) OnMemberSilent(sid [8]byte, xuid uint64, heard time.Time) {
	t.memberGone(sid, xuid, false, heard)
}

func (t *Table) memberGone(sid [8]byte, xuid uint64, left bool, heard time.Time) {
	t.mu.Lock()
	defer t.mu.Unlock()

	sidMatches := t.bySid[sid]
	if len(sidMatches) == 0 {
		return
	}
	now := t.now()
	var drop []*activeMatch
	for _, m := range sidMatches {
		if !m.hasParticipant(xuid) {
			continue
		}
		if !m.confirmed {
			drop = append(drop, m)
			continue
		}
		m.wasOut[xuid] = true
		if !left {
			m.cutOff[xuid] = true
		}
		d, gone := m.departed[xuid]
		if !gone {
			if m.superseded { // the fight was over before he went
				continue
			}
			d.at, d.heard = now, heard
			if at, ok := m.resultAt[xuid]; ok && now.After(at.Add(postDisconnectGrace)) {
				m.excused[xuid] = true
			}
		}
		d.left = d.left || left
		m.departed[xuid] = d
	}
	for _, m := range drop {
		t.removeMatchLocked(m)
	}
}

// OnMemberReturned records that xuid is connected and in room sid again: his
// departure is forgotten, and the match settles by its results. When an
// opponent has claimed that he left, the fight is over: the match ends without
// him paying, whatever he does next. A match that was waiting to end with its
// removed room (the host made it again) goes on.
func (t *Table) OnMemberReturned(sid [8]byte, xuid uint64) {
	t.mu.Lock()
	defer t.mu.Unlock()
	for _, m := range t.bySid[sid] {
		if !m.hasParticipant(xuid) {
			continue
		}
		m.hasRmDead = false
		if _, gone := m.departed[xuid]; gone {
			delete(m.departed, xuid)
			m.backAt[xuid] = t.now()
			m.superseded = m.superseded || m.claimedGone(xuid)
		}
	}
}

// OnRoomRemoved marks room sid as removed while preserving confirmed matches
// for 30 seconds so joiners' MATCH_RESULT(forfeit_by_other) can settle against
// a departed host. It does not mark memberXuids as departed on its own.
func (t *Table) OnRoomRemoved(sid [8]byte, memberXuids []uint64) {
	_ = memberXuids
	t.mu.Lock()
	defer t.mu.Unlock()

	now := t.now()
	deadline := now.Add(roomDeletedRetention)
	if run := t.roomRuns[sid]; run != nil {
		run.removed = true
		run.removeDeadline = deadline
	}

	sidMatches := t.bySid[sid]
	if len(sidMatches) == 0 {
		return
	}
	var drop []*activeMatch
	for _, m := range sidMatches {
		if !m.confirmed {
			drop = append(drop, m)
			continue
		}
		if !m.hasRmDead {
			m.hasRmDead = true
			m.rmDeadline = deadline
		}
	}
	for _, m := range drop {
		t.removeMatchLocked(m)
	}
}

// Tick settles elapsed 20s post-disconnect grace windows (charging only players
// whose own window is over), 2s 2v2 tag collection windows, matches one player
// is gone from without a report while the others agree, and aborts matches
// that can no longer settle: contradicting reports, a newer match of the same
// players, 30s after the room's removal, or the 10m stale timeout.
func (t *Table) Tick(now time.Time) []Settlement {
	t.mu.Lock()
	defer t.mu.Unlock()

	ordered := make([]*activeMatch, 0, len(t.matches))
	for _, m := range t.matches {
		ordered = append(ordered, m)
	}
	sort.Slice(ordered, func(i, j int) bool {
		if !ordered[i].createdAt.Equal(ordered[j].createdAt) {
			return ordered[i].createdAt.Before(ordered[j].createdAt)
		}
		if ordered[i].matchSeq != ordered[j].matchSeq {
			return ordered[i].matchSeq < ordered[j].matchSeq
		}
		return string(ordered[i].sid[:]) < string(ordered[j].sid[:])
	})

	var out []Settlement
	for _, m := range ordered {
		if !m.confirmed {
			if !now.Before(m.timeoutAt) {
				t.removeMatchLocked(m)
			}
			continue
		}

		payers, pending, free := m.judge(now)
		outcome, agreed, wait := m.agreedWithout(now)
		pending = pending || wait
		switch {
		case len(payers) > 0:
			out = append(out, t.settleForfeitLocked(m, payers))
			t.removeMatchLocked(m)
		case m.hasTagWin && !now.Before(m.tagAt):
			out = append(out, t.settleNormalLocked(m, m.agreedOut))
			t.removeMatchLocked(m)
		case agreed && !pending:
			// Nobody of the other side vouches for the time: it counts from his START.
			for _, at := range m.resultAt {
				m.tooFast = m.tooFast || at.Sub(m.confirmAt) < t.lim.MinDuration
			}
			out = append(out, t.settleNormalLocked(m, outcome))
			t.removeMatchLocked(m)
		case !pending && m.contradicted():
			out = append(out, t.settleNoOpLocked(m, wire.MatchStatusConflict))
			t.removeMatchLocked(m)
		case (free || m.superseded && !m.hasTagWin) && !pending, // an agreed tag win ends by its own 2 s
			m.hasRmDead && !now.Before(m.rmDeadline),
			!now.Before(m.timeoutAt):
			out = append(out, t.settleNoOpLocked(m, wire.MatchStatusTimeout))
			t.removeMatchLocked(m)
		}
	}

	for sid, run := range t.roomRuns {
		if run.removed && !now.Before(run.removeDeadline) && len(t.bySid[sid]) == 0 {
			delete(t.roomRuns, sid)
		}
	}
	t.pairs.Sweep(now)

	return out
}

// RecordRoomPeak updates the current and peak member count seen in room sid.
func (t *Table) RecordRoomPeak(sid [8]byte, memberCount int) {
	if memberCount < 0 {
		memberCount = 0
	}
	t.mu.Lock()
	defer t.mu.Unlock()

	run := t.ensureRoomRunLocked(sid)
	run.removed = false
	run.currentMembers = memberCount
	run.hasExplicitPeak = true
	if memberCount > run.peakEntrants {
		run.peakEntrants = memberCount
	}
}

// ClaimRoomBonus validates and awards a Tournament (mode 1), Team Battle (mode 2),
// or Survival 100 (mode 3) completion bonus for claimant in room sid, resetting
// that room's run counters once claimed.
func (t *Table) ClaimRoomBonus(
	sid [8]byte,
	claimant uint64,
	track, mode, rounds uint8,
	snap func(uint64, uint8) PlayerSnapshot,
) (*Settlement, error) {
	if track > 1 {
		return nil, fmt.Errorf("%w: invalid track %d", ErrInvalidMatch, track)
	}
	if rounds < 1 || rounds > 5 {
		return nil, fmt.Errorf("%w: invalid rounds %d", ErrInvalidMatch, rounds)
	}
	if snap == nil {
		return nil, fmt.Errorf("%w: nil snapshot callback", ErrInvalidMatch)
	}

	t.mu.Lock()
	defer t.mu.Unlock()

	run := t.roomRuns[sid]
	if run == nil {
		return nil, ErrBonusIneligible
	}

	var bonus int64
	switch mode {
	case ModeTournament:
		if run.tourneyTainted {
			clear(run.tourneyWins)
			run.tourneyLastWinner = 0
			run.tourneyRounds = 0
			run.tourneyTainted = false
			run.peakEntrants = run.currentMembers
			return nil, ErrBonusIneligible
		}
		if run.peakEntrants < 2 || run.tourneyLastWinner != claimant {
			return nil, ErrBonusIneligible
		}
		needWins := bits.Len(uint(run.peakEntrants - 1))
		if run.tourneyWins[claimant] < needWins {
			return nil, ErrBonusIneligible
		}
		effectiveRounds := rounds
		if run.tourneyRounds > 0 && effectiveRounds > run.tourneyRounds {
			effectiveRounds = run.tourneyRounds
		}
		bonus = int64(effectiveRounds) * int64(run.peakEntrants) * tourneyMult
		if bonus > tourneyCap {
			bonus = tourneyCap
		}
		clear(run.tourneyWins)
		run.tourneyLastWinner = 0
		run.tourneyRounds = 0
		run.tourneyTainted = false
		run.peakEntrants = run.currentMembers

	case ModeTeam:
		if run.teamTainted {
			resetTeamRun(run)
			return nil, ErrBonusIneligible
		}
		if run.teamClaimed[claimant] || run.teamAWins == run.teamBWins {
			return nil, ErrBonusIneligible
		}
		var winMembers, loseMembers map[uint64]bool
		if run.teamAWins > run.teamBWins {
			winMembers, loseMembers = run.teamAMembers, run.teamBMembers
		} else {
			winMembers, loseMembers = run.teamBMembers, run.teamAMembers
		}
		if !winMembers[claimant] || len(winMembers) == 0 || len(loseMembers) == 0 {
			return nil, ErrBonusIneligible
		}
		bonus = (int64(len(loseMembers)) * teamMult) / int64(len(winMembers))
		if bonus > teamCap {
			bonus = teamCap
		}
		run.teamClaimed[claimant] = true
		if len(run.teamClaimed) >= len(winMembers) {
			resetTeamRun(run)
		}

	case ModeSurvival:
		if run.survivalWins[claimant] < 100 {
			return nil, ErrBonusIneligible
		}
		bonus = survival100Reward
		clear(run.survivalWins)

	default:
		return nil, ErrBonusIneligible
	}

	ps := snap(claimant, track)
	newGP := nonNeg(ps.Gp) + bonus

	return &Settlement{
		Sid:      sid,
		MatchSeq: 0,
		Track:    track,
		Status:   wire.MatchStatusSettled,
		Changes: []PlayerChange{{
			Xuid:       claimant,
			OldGP:      ps.Gp,
			NewGP:      newGP,
			GpDelta:    newGP - ps.Gp,
			NewStreak:  ps.Streak,
			KeepStreak: true,
			Won:        true,
			MatchSeq:   0,
		}},
	}, nil
}

func resetTeamRun(run *roomRun) {
	run.teamAWins = 0
	run.teamBWins = 0
	run.teamTainted = false
	clear(run.teamAMembers)
	clear(run.teamBMembers)
	clear(run.teamClaimed)
}

func (t *Table) removeMatchLocked(m *activeMatch) {
	delete(t.matches, m.key)
	if sidMap := t.bySid[m.sid]; sidMap != nil {
		delete(sidMap, m.key)
		if len(sidMap) == 0 {
			delete(t.bySid, m.sid)
		}
	}
}

func maxTeamGP(team []uint64, snaps map[uint64]PlayerSnapshot) int64 {
	var best int64
	for _, x := range team {
		if g := snaps[x].Gp; g > best {
			best = g
		}
	}
	return best
}

// settleNormalLocked settles the outcome both sides reported. A win over one of
// the limits is a no-op with Unrated set: it moves no GP and counts for no
// streak and no room bonus.
func (t *Table) settleNormalLocked(m *activeMatch, outcome uint8) Settlement {
	if outcome == wire.MatchOutcomeDraw {
		return t.settleNoOpLocked(m, wire.MatchStatusSettled)
	}
	unrated := ""
	if m.tooFast {
		unrated = UnratedTooFast
	} else if t.lim.PairPerHour > 0 && !t.pairs.Take(m.teamA, m.teamB, t.lim.PairPerHour, t.now()) {
		unrated = UnratedPairLimit
	}
	if unrated != "" {
		if m.unrankedAlpha {
			t.recordRoomWinLocked(m, t.ensureRoomRunLocked(m.sid), outcome == wire.MatchOutcomeTeamAWin)
		}
		s := t.settleNoOpLocked(m, wire.MatchStatusTimeout)
		s.Unrated = unrated
		return s
	}

	teamAWon := outcome == wire.MatchOutcomeTeamAWin
	teamAGP := maxTeamGP(m.teamA, m.snaps)
	teamBGP := maxTeamGP(m.teamB, m.snaps)
	run := t.ensureRoomRunLocked(m.sid)

	changes := make([]PlayerChange, 0, len(m.teamA)+len(m.teamB))
	appendTeam := func(team []uint64, ownTeamGP, oppTeamGP int64, won bool) {
		for _, x := range team {
			ps := m.snaps[x]
			baseGP := nonNeg(ps.Gp)
			var survRound uint32
			if won && m.mode == ModeSurvival {
				survRound = run.survivalWins[x] + 1
			}
			winDelta, lossPenalty := computeDeltas(m.rounds, m.mode, ownTeamGP, oppTeamGP, ps.Streak, survRound)
			if m.unrankedAlpha {
				var cashBase int64
				if won {
					cashBase = winDelta
				}
				changes = append(changes, PlayerChange{
					Xuid:       x,
					OldGP:      ps.Gp,
					NewGP:      ps.Gp,
					GpDelta:    0,
					CashBase:   cashBase,
					NewStreak:  ps.Streak,
					KeepStreak: true,
					Won:        won,
					MatchSeq:   m.seqFor(x),
				})
				continue
			}
			var newGP int64
			var newStreak uint32
			if won {
				newGP = baseGP + winDelta
				newStreak = ps.Streak + 1
			} else {
				newGP = nonNeg(baseGP - lossPenalty)
				newStreak = 0
			}
			changes = append(changes, PlayerChange{
				Xuid:      x,
				OldGP:     ps.Gp,
				NewGP:     newGP,
				GpDelta:   newGP - ps.Gp,
				NewStreak: newStreak,
				Won:       won,
				MatchSeq:  m.seqFor(x),
			})
		}
	}

	appendTeam(m.teamA, teamAGP, teamBGP, teamAWon)
	appendTeam(m.teamB, teamBGP, teamAGP, !teamAWon)

	t.recordRoomWinLocked(m, run, teamAWon)

	return Settlement{
		Sid:      m.sid,
		MatchSeq: m.matchSeq,
		Track:    m.track,
		Status:   wire.MatchStatusSettled,
		Changes:  changes,
	}
}

func (t *Table) recordRoomWinLocked(m *activeMatch, run *roomRun, teamAWon bool) {
	winners, losers := m.teamB, m.teamA
	if teamAWon {
		winners, losers = m.teamA, m.teamB
	}

	switch m.mode {
	case ModeTournament:
		if m.unrankedAlpha {
			run.tourneyTainted = true
			return
		}
		for _, w := range winners {
			run.tourneyWins[w]++
			run.tourneyLastWinner = w
		}
		if run.tourneyRounds == 0 || m.rounds < run.tourneyRounds {
			run.tourneyRounds = m.rounds
		}
	case ModeTeam:
		if len(run.teamClaimed) > 0 {
			resetTeamRun(run)
		}
		if m.unrankedAlpha {
			run.teamTainted = true
			return
		}
		for _, x := range m.teamA {
			delete(run.teamBMembers, x)
			run.teamAMembers[x] = true
		}
		for _, x := range m.teamB {
			delete(run.teamAMembers, x)
			run.teamBMembers[x] = true
		}
		if teamAWon {
			run.teamAWins++
		} else {
			run.teamBWins++
		}
	case ModeSurvival:
		if !m.unrankedAlpha {
			for _, w := range winners {
				run.survivalWins[w]++
			}
		}
		for _, l := range losers {
			run.survivalWins[l] = 0
		}
	}
}

func unchangedChange(ps PlayerSnapshot, matchSeq uint32) PlayerChange {
	return PlayerChange{
		Xuid:       ps.Xuid,
		OldGP:      ps.Gp,
		NewGP:      ps.Gp,
		GpDelta:    0,
		NewStreak:  ps.Streak,
		KeepStreak: true,
		Won:        false,
		MatchSeq:   matchSeq,
	}
}

// settleForfeitLocked charges payers the loss and the disconnect penalty; every
// other participant keeps his GP and streak.
func (t *Table) settleForfeitLocked(m *activeMatch, payers map[uint64]bool) Settlement {
	if m.unrankedAlpha {
		if run := t.roomRuns[m.sid]; run != nil {
			switch m.mode {
			case ModeSurvival:
				for x := range payers {
					run.survivalWins[x] = 0
				}
			case ModeTournament:
				run.tourneyTainted = true
			case ModeTeam:
				if len(run.teamClaimed) > 0 {
					resetTeamRun(run)
				}
				run.teamTainted = true
			}
		}
		return t.settleNoOpLocked(m, wire.MatchStatusForfeit)
	}
	teamAGP := maxTeamGP(m.teamA, m.snaps)
	teamBGP := maxTeamGP(m.teamB, m.snaps)
	run := t.roomRuns[m.sid]

	changes := make([]PlayerChange, 0, len(m.teamA)+len(m.teamB))
	appendTeam := func(team []uint64, ownTeamGP, oppTeamGP int64) {
		for _, x := range team {
			ps := m.snaps[x]
			if !payers[x] {
				changes = append(changes, unchangedChange(ps, m.seqFor(x)))
				continue
			}

			baseGP := nonNeg(ps.Gp)
			_, lossPenalty := computeDeltas(m.rounds, m.mode, ownTeamGP, oppTeamGP, ps.Streak, 0)
			lossGP := nonNeg(baseGP - lossPenalty)
			dcGP := nonNeg(lossGP - dcPenalty)
			if m.mode == ModeSurvival && run != nil {
				run.survivalWins[x] = 0
			}
			changes = append(changes, PlayerChange{
				Xuid:      x,
				OldGP:     ps.Gp,
				NewGP:     dcGP,
				GpDelta:   dcGP - ps.Gp,
				NewStreak: 0,
				Won:       false,
				MatchSeq:  m.seqFor(x),
			})
		}
	}

	appendTeam(m.teamA, teamAGP, teamBGP)
	appendTeam(m.teamB, teamBGP, teamAGP)

	return Settlement{
		Sid:      m.sid,
		MatchSeq: m.matchSeq,
		Track:    m.track,
		Status:   wire.MatchStatusForfeit,
		Changes:  changes,
	}
}

func (t *Table) settleNoOpLocked(m *activeMatch, status uint8) Settlement {
	changes := make([]PlayerChange, 0, len(m.teamA)+len(m.teamB))
	for _, team := range [][]uint64{m.teamA, m.teamB} {
		for _, x := range team {
			changes = append(changes, unchangedChange(m.snaps[x], m.seqFor(x)))
		}
	}
	return Settlement{
		Sid:      m.sid,
		MatchSeq: m.matchSeq,
		Track:    m.track,
		Status:   status,
		Changes:  changes,
	}
}

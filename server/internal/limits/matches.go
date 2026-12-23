package limits

import "time"

// MatchLimits keep two accounts of one person from winning rated matches
// against each other all day. A match over a limit stays unrated, nothing
// else happens. A zero field is off.
type MatchLimits struct {
	MinDuration time.Duration // a win reported sooner than this after the match's start is unrated
	PairPerHour int           // rated wins between the same two players in any 60 minutes
}

// PairWindow is the rolling window of PairPerHour.
const PairWindow = time.Hour

type pair struct{ lo, hi uint64 }

// Pairs counts the rated matches of every two opponents over the last
// PairWindow. Not safe for concurrent use: the match table calls it under its
// own lock.
type Pairs struct {
	at map[pair][]time.Time // oldest first
}

// NewPairs returns an empty count.
func NewPairs() *Pairs { return &Pairs{at: map[pair][]time.Time{}} }

func eachPair(teamA, teamB []uint64, f func(pair)) {
	for _, a := range teamA {
		for _, b := range teamB {
			f(pair{min(a, b), max(a, b)})
		}
	}
}

// Take counts one match of teamA against teamB at now and returns true, or
// returns false and counts nothing when two opponents in it are at perHour
// already. Every opposing two count: in a tag match of 2 against 2 that is 4.
func (p *Pairs) Take(teamA, teamB []uint64, perHour int, now time.Time) bool {
	full := false
	eachPair(teamA, teamB, func(k pair) {
		p.prune(k, now)
		full = full || len(p.at[k]) >= perHour
	})
	if full {
		return false
	}
	eachPair(teamA, teamB, func(k pair) { p.at[k] = append(p.at[k], now) })
	return true
}

func (p *Pairs) prune(k pair, now time.Time) {
	ts := p.at[k]
	n := 0
	for n < len(ts) && now.Sub(ts[n]) >= PairWindow {
		n++
	}
	if n == len(ts) {
		delete(p.at, k)
	} else {
		p.at[k] = ts[n:]
	}
}

// Sweep forgets every match older than PairWindow.
func (p *Pairs) Sweep(now time.Time) {
	for k := range p.at {
		p.prune(k, now)
	}
}

// Len is the number of pairs remembered (tests).
func (p *Pairs) Len() int { return len(p.at) }

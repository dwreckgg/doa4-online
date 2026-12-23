package reqside

// The relay's path must not wait for a save (0.4.46 review, B5): the UDP
// goroutine takes s.mu in EndpointChanged, so nobody may hold s.mu while he
// waits for the match table, which a match start keeps until the store answers.

import (
	"sync"
	"testing"

	"d4ro/internal/matches"
	"d4ro/internal/rooms"
)

// stickMatches keeps the match table locked, as a match start does that waits
// for the store, until release is called.
func stickMatches(t *testing.T, s *Server) (release func()) {
	t.Helper()
	in, out, done := make(chan struct{}), make(chan struct{}), make(chan struct{})
	first := true
	snap := func(x uint64, track uint8) matches.PlayerSnapshot {
		if first {
			first = false
			close(in)
			<-out
		}
		return matches.PlayerSnapshot{Xuid: x}
	}
	go func() {
		defer close(done)
		sid, room := [8]byte{0xEE}, map[uint64]bool{71: true, 72: true}
		for _, x := range []uint64{71, 72} {
			if _, err := s.matches.Start(sid, 1, x, 1, matches.ModeSingle, 1, []uint64{71}, []uint64{72}, room, snap); err != nil {
				t.Errorf("Start: %v", err)
			}
		}
	}()
	<-in
	var once sync.Once
	release = func() { once.Do(func() { close(out); <-done }) }
	t.Cleanup(release) // before the environment's own, which needs the locks
	return release
}

// changeRoom hands onSnapshot a made-up change of sid's members and returns
// once it is accepted; the channel closes when onSnapshot has returned.
func changeRoom(se *senv, sid [8]byte, ver uint64, n int) chan struct{} {
	se.t.Helper()
	s, done := se.srv, make(chan struct{})
	go func() {
		defer close(done)
		s.onSnapshot(rooms.Snapshot{Sid: sid, Version: ver, Members: make([]rooms.RoomMember, n)})
	}()
	se.waitFor("the change is accepted", func() bool {
		if !s.mu.TryLock() {
			return false
		}
		defer s.mu.Unlock()
		return s.sent[sid] != nil && s.sent[sid].ver == ver
	})
	return done
}

func TestSlowSaveDoesNotReachTheRelay(t *testing.T) {
	se := newServeEnv(t, nil)
	a := se.signIn("KASUMI", 0x10, signOpt{})
	a.create(sidA)
	release := stickMatches(t, se.srv)
	done := make(chan struct{})
	go func() {
		defer close(done)
		se.srv.onSnapshot(rooms.Snapshot{Sid: [8]byte{'O'}, Version: 1000, Members: make([]rooms.RoomMember, 2)})
	}()
	stuck := within(func() { <-done })
	ok := within(func() { se.srv.EndpointChanged(a.w.Number) })
	release()
	<-done
	if stuck {
		t.Fatal("the change did not wait for the match table: this test shows nothing")
	}
	if !ok {
		t.Fatal("EndpointChanged waits for the match table")
	}
}

// Changes that pile up while the match table is busy are recorded in the order
// they were accepted, and each before its caller goes on.
func TestRoomCountsKeepTheirOrder(t *testing.T) {
	se := newServeEnv(t, nil)
	sid := [8]byte{'O', 'R', 'D'}
	release := stickMatches(t, se.srv)
	var all []chan struct{}
	for i, n := range []int{1, 2, 5, 3, 4} {
		all = append(all, changeRoom(se, sid, uint64(1000+i), n))
	}
	release()
	for _, d := range all {
		<-d
	}
	if n, peak := se.srv.matches.RoomCount(sid); n != 4 || peak != 5 {
		t.Fatalf("recorded %d members, peak %d; want the last change's 4 and 5", n, peak)
	}
	<-changeRoom(se, sid, 1010, 3)
	if n, _ := se.srv.matches.RoomCount(sid); n != 3 {
		t.Fatalf("recorded %d members when the change returned, want 3", n)
	}
}

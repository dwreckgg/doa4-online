package reqside

// One client that reads slowly (0.4.46 review, B4): it must hold up nobody else.

import (
	"testing"
	"time"

	"d4ro/internal/rooms"
	"d4ro/internal/wire"
)

// holdMembers makes c's connection hold every MEMBERS write until the returned
// func is called: its queue stands still, as with a client that reads slowly.
func holdMembers(c *sclient) (release func()) {
	gate := make(chan struct{})
	hold := func(typ uint8) {
		if typ == wire.TypeMembers {
			<-gate
		}
	}
	c.srvEnd.hold.Store(&hold)
	return func() { close(gate) }
}

// within runs f on its own goroutine and reports whether it returned in 2 s of
// real time.
func within(f func()) bool {
	done := make(chan struct{})
	go func() { defer close(done); f() }()
	select {
	case <-done:
		return true
	case <-time.After(2 * time.Second):
		return false
	}
}

// The expiry tick evicts a silent host from a room with a slow member. The
// tick must come back, arm the next one, and serve the next room in the same run.
func TestExpiryTickDoesNotWaitForASlowClient(t *testing.T) {
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 3
		c.Rooms.Expiry = 15 * time.Second
		c.Tcp.WriteStall = time.Hour // the stall watch must not be what frees the tick
	})
	host := se.signIn("KASUMI", 0x10, signOpt{})
	slow := se.signIn("HAYATE", 0x20, signOpt{})
	third := se.signIn("AYANE", 0x30, signOpt{})
	other := se.signIn("HITOMI", 0x40, signOpt{})
	host.create(sidA)
	slow.join(sidA)
	members(t, host.next())
	third.join(sidA)
	members(t, host.next())
	members(t, slow.next())
	sidB := [8]byte{'S', 'I', 'D', 'B', 9}
	other.create(sidB)

	release := holdMembers(slow)
	defer release()
	se.settle(0)
	if !within(func() { se.clk.Advance(15 * time.Second) }) { // both rooms are silent for 15 s now
		t.Fatal("the expiry tick is waiting for the slow client's queue")
	}
	// The members who read are told at once, and each connection's own order holds.
	if m := members(t, third.next()); len(m.Members) != 2 {
		t.Fatalf("the third player's MEMBERS holds %d, want 2", len(m.Members))
	}
	if g, err := wire.UnmarshalRoomGone(nextType(host, wire.TypeRoomGone).Body); err != nil || g.Sid != sidA || g.Reason != rooms.ReasonExpired {
		t.Fatalf("the evicted host's ROOM_GONE = (%+v, %v)", g, err)
	}
	if g, err := wire.UnmarshalRoomGone(nextType(other, wire.TypeRoomGone).Body); err != nil || g.Sid != sidB {
		t.Fatalf("the other room's ROOM_GONE = (%+v, %v)", g, err)
	}
	// The next tick is armed and runs while the slow client is still held.
	ticks := se.clk.Now().Add(DefaultExpireEvery)
	se.clk.waitTimer(t, ticks)
}

// A join waits for the other members' MEMBERS (they know the new player before
// he is told that he is in), but no longer than MembersWait for all of them.
func TestJoinWaitsForASlowMemberAtMost2s(t *testing.T) {
	if MembersWait != 2*time.Second {
		t.Fatalf("MembersWait = %v, want 2s", MembersWait)
	}
	se := newServeEnv(t, func(c *ServeConfig) {
		c.Rooms.Cap = 4
		c.Tcp.WriteStall = time.Hour
	})
	host := se.signIn("KASUMI", 0x10, signOpt{})
	slow := se.signIn("HAYATE", 0x20, signOpt{})
	joiner := se.signIn("AYANE", 0x30, signOpt{})
	host.create(sidA)
	slow.join(sidA)
	members(t, host.next())
	releaseHost, releaseSlow := holdMembers(host), holdMembers(slow)
	defer releaseHost()
	defer releaseSlow()
	se.settle(0)

	req := joiner.send(wire.TypeRoomJoin, wire.RoomJoin{Sid: sidA}.Marshal())
	if m := members(t, joiner.next()); len(m.Members) != 3 { // his own MEMBERS comes first, always
		t.Fatalf("the joiner's MEMBERS holds %d, want 3", len(m.Members))
	}
	se.clk.waitTimer(t, se.clk.Now().Add(MembersWait))
	se.settle(2) // the two held writes
	se.clk.Advance(MembersWait - time.Millisecond)
	select {
	case f := <-joiner.frames:
		t.Fatalf("type %d before the wait was over", f.Type)
	case <-time.After(50 * time.Millisecond):
	}
	se.clk.Advance(time.Millisecond)
	rj, err := wire.UnmarshalRoomJoined(joiner.expect(wire.TypeRoomJoined).Body)
	if err != nil || rj.Req != req || rj.Status != 0 {
		t.Fatalf("ROOM_JOINED = (%+v, %v)", rj, err)
	}
	if n := se.log.get("members_wait_capped"); n != 1 {
		t.Fatalf("members_wait_capped = %d, want 1 (one wait for all members)", n)
	}
}

package reqside

// ROOM_PROBE_REQ rules of the 0.4.46 review: whose address it gives away (B6).

import (
	"net/netip"
	"testing"

	"d4ro/internal/rooms"
	"d4ro/internal/wire"
)

// probeEnv is a server where every player has an address, with the host's room
// of the given Max Ping (0: none).
type probeEnv struct {
	se   *senv
	ps   *fakeProbeStore
	host *sclient
	ep   netip.AddrPort
}

func newProbeEnv(t *testing.T, maxPing string) *probeEnv {
	t.Helper()
	e := &probeEnv{ps: newFakeProbeStore(), ep: netip.MustParseAddrPort("203.0.113.10:40123")}
	e.se = newServeEnv(t, func(c *ServeConfig) { c.Rooms.Cap = 4 })
	e.se.srv.SetPreProbeStore(e.ps)
	e.host = e.se.signIn("KASUMI", 0x10, signOpt{})
	e.se.srv.SetEndpoint(func(n uint32) (netip.AddrPort, bool) { return e.ep, true })
	rec := map[string]string{}
	if maxPing != "" {
		rec["rpo_max_ping"] = maxPing
	}
	e.host.send(wire.TypeRoomCreate, wire.RoomCreate{Sid: sidA, PublicSlots: 4, Record: encodeTestRecord(t, rec)}.Marshal())
	if rc, err := wire.UnmarshalRoomCreated(nextType(e.host, wire.TypeRoomCreated).Body); err != nil || rc.Status != StatusOk {
		t.Fatalf("ROOM_CREATED = (%+v, %v)", rc, err)
	}
	return e
}

func (e *probeEnv) probe(c *sclient, sid [8]byte) wire.RoomProbeGrant {
	c.t.Helper()
	req := c.send(wire.TypeRoomProbeReq, wire.RoomProbeReq{Sid: sid}.Marshal())
	g, err := wire.UnmarshalRoomProbeGrant(nextType(c, wire.TypeRoomProbeGrant).Body)
	if err != nil || g.Req != req {
		c.t.Fatalf("ROOM_PROBE_GRANT = (%+v, %v)", g, err)
	}
	return g
}

// A room without Max Ping needs no probe, so the answer names no address. The
// game joins such a room at once and never reads the two fields.
func TestProbeBypassNamesNoAddress(t *testing.T) {
	e := newProbeEnv(t, "")
	b := e.se.signIn("HAYATE", 0x20, signOpt{})
	want := wire.RoomProbeGrant{Status: StatusOk, HostNumber: e.host.w.Number}
	g := e.probe(b, sidA)
	want.Req = g.Req
	if g != want {
		t.Fatalf("uncapped room: grant = %+v, want %+v", g, want)
	}

	capped := newProbeEnv(t, "100")
	c := capped.se.signIn("AYANE", 0x30, signOpt{})
	if g := capped.probe(c, sidA); g.HostIp != capped.ep.Addr().As4() || g.HostPort != capped.ep.Port() || g.MaxPingMs != 100 {
		t.Fatalf("capped room: grant = %+v, want the host's address", g)
	}
	// An invited friend skips the probe there, and the address with it.
	if _, st := capped.se.srv.rooms.Invite(capped.host.w.Number, "KASUMI", c.w.Number, sidA); st != rooms.StatusDone {
		t.Fatalf("Invite status %d", st)
	}
	if g := capped.probe(c, sidA); g.Status != StatusOk || g.MaxPingMs != 0 || g.HostIp != ([4]byte{}) || g.HostPort != 0 {
		t.Fatalf("invited friend: grant = %+v, want a bypass without an address", g)
	}
}

package wire

import (
	"bytes"
	"crypto/ecdh"
	"crypto/ed25519"
	"crypto/sha512"
	"encoding/hex"
	"encoding/json"
	"flag"
	"os"
	"reflect"
	"strings"
	"testing"
)

// The vector file is the oracle the game's C++ codec (src/retail/rpo_wire.*) is
// tested against. Regenerate it with
//
//	go test ./internal/wire -run TestVectors -update
//
// Without -update the test compares the file with what the code produces now,
// and decodes every entry of the file back into its message.
var update = flag.Bool("update", false, "rewrite testdata/wire_vectors.json")

const vectorPath = "../../testdata/wire_vectors.json"

type vecEntry struct {
	Name   string          `json:"name"`
	Side   string          `json:"side"`
	Type   uint8           `json:"type"`
	Hex    string          `json:"hex"`
	Fields json.RawMessage `json:"fields"`
	Extra  json.RawMessage `json:"extra,omitempty"`
}

// omap is a JSON object that keeps its keys in wire order.
type kv struct {
	k string
	v any
}
type omap []kv

func (m omap) MarshalJSON() ([]byte, error) {
	var buf bytes.Buffer
	buf.WriteByte('{')
	for i, e := range m {
		if i > 0 {
			buf.WriteByte(',')
		}
		kb, err := json.Marshal(e.k)
		if err != nil {
			return nil, err
		}
		vb, err := json.Marshal(e.v)
		if err != nil {
			return nil, err
		}
		buf.Write(kb)
		buf.WriteByte(':')
		buf.Write(vb)
	}
	buf.WriteByte('}')
	return buf.Bytes(), nil
}

// toFields turns a message into its vector "fields": byte arrays and blobs as
// lower-case hex, strings as strings, integers as numbers, lists as arrays.
// Field names come from the `wire` tags (WIRE.md's names).
func toFields(t testing.TB, v reflect.Value) any {
	t.Helper()
	switch v.Kind() {
	case reflect.Pointer:
		if v.IsNil() {
			return nil
		}
		return toFields(t, v.Elem())
	case reflect.Struct:
		m := omap{}
		for i := 0; i < v.NumField(); i++ {
			f := v.Type().Field(i)
			n := f.Tag.Get("wire")
			if n == "" {
				t.Fatalf("%s.%s has no wire tag", v.Type().Name(), f.Name)
			}
			m = append(m, kv{n, toFields(t, v.Field(i))})
		}
		return m
	case reflect.Array, reflect.Slice:
		if v.Type().Elem().Kind() == reflect.Uint8 {
			b := make([]byte, v.Len())
			for i := range b {
				b[i] = byte(v.Index(i).Uint())
			}
			return hex.EncodeToString(b)
		}
		out := []any{}
		for i := 0; i < v.Len(); i++ {
			out = append(out, toFields(t, v.Index(i)))
		}
		return out
	case reflect.String:
		return v.String()
	case reflect.Uint8, reflect.Uint16, reflect.Uint32:
		return v.Uint()
	case reflect.Int64:
		if v.Int() <= -(1<<53) || v.Int() >= 1<<53 {
			t.Fatalf("i64 %d does not survive a JSON number; pick a smaller sample", v.Int())
		}
		return v.Int()
	case reflect.Uint64:
		if v.Uint() >= 1<<53 {
			t.Fatalf("u64 %#x does not survive a JSON number; pick a smaller sample", v.Uint())
		}
		return v.Uint()
	}
	t.Fatalf("toFields: unhandled kind %s", v.Kind())
	return nil
}

func rawJSON(t testing.TB, v any) json.RawMessage {
	t.Helper()
	b, err := json.Marshal(v)
	if err != nil {
		t.Fatal(err)
	}
	return b
}

// ---- the handshake vector ------------------------------------------------------

// Fixed inputs. Ed25519 seeds are RFC 8032 section 7.1 tests 1 (server) and 2
// (player); the X25519 secrets are RFC 7748 section 6.1 (client = Alice,
// server = Bob), so the public keys and the shared secret are pinned by the
// RFCs, not by this code.
const (
	hsServerSeed   = "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
	hsServerPublic = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"
	hsPlayerSeed   = "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"
	hsPlayerPublic = "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c"
	hsBuildId      = "d4ro-m1-vector-build"
	hsName         = "Player1"
)

var (
	hsClientNonce = a16(0xC0)
	hsServerNonce = a16(0xD0)
)

func x25519Public(t testing.TB, secret []byte) [32]byte {
	t.Helper()
	k, err := ecdh.X25519().NewPrivateKey(secret)
	if err != nil {
		t.Fatal(err)
	}
	var p [32]byte
	copy(p[:], k.PublicKey().Bytes())
	return p
}

func handshakeEntry(t testing.TB) vecEntry {
	t.Helper()
	clientSecret, serverSecret := mustHex(t, rfcAliceSecret), mustHex(t, rfcBobSecret)
	clientEph, serverEph := x25519Public(t, clientSecret), x25519Public(t, serverSecret)
	if hex.EncodeToString(clientEph[:]) != rfcAlicePublic || hex.EncodeToString(serverEph[:]) != rfcBobPublic {
		t.Fatalf("X25519 public keys differ from RFC 7748")
	}
	serverKey := ed25519.NewKeyFromSeed(mustHex(t, hsServerSeed))
	playerKey := ed25519.NewKeyFromSeed(mustHex(t, hsPlayerSeed))
	serverPub, playerPub := serverKey.Public().(ed25519.PublicKey), playerKey.Public().(ed25519.PublicKey)
	if hex.EncodeToString(serverPub) != hsServerPublic || hex.EncodeToString(playerPub) != hsPlayerPublic {
		t.Fatalf("Ed25519 public keys differ from RFC 8032")
	}

	helloBody := Hello{Proto: Proto, BuildId: hsBuildId, ClientEph: clientEph, ClientNonce: hsClientNonce}.Marshal()
	var csig [64]byte
	copy(csig[:], ed25519.Sign(serverKey, ChallengeSignMsg(helloBody, serverEph, hsServerNonce)))
	chalBody := Challenge{ServerEph: serverEph, ServerNonce: hsServerNonce, Sig: csig}.Marshal()

	kC, tC, err := SessionKey(clientSecret, serverEph[:], helloBody, chalBody)
	if err != nil {
		t.Fatal(err)
	}
	kS, tS, err := SessionKey(serverSecret, clientEph[:], helloBody, chalBody)
	if err != nil {
		t.Fatal(err)
	}
	if kC != kS || tC != tS {
		t.Fatalf("client and server derive different keys")
	}

	var ssig [64]byte
	copy(ssig[:], ed25519.Sign(playerKey, SigninSignMsg(tC)))
	var ppub [32]byte
	copy(ppub[:], playerPub)
	signinBody := Signin{Pubkey: ppub, Name: hsName, HasFp: 0, Sig: ssig}.Marshal()

	var pf, hf bytes.Buffer
	if err := WriteFrame(&pf, kC[:], DirClient, Frame{Type: TypePing, Seq: 1}); err != nil {
		t.Fatal(err)
	}
	if err := WriteFrame(&hf, nil, DirClient, Frame{Type: TypeHello, Seq: 1, Body: helloBody}); err != nil {
		t.Fatal(err)
	}
	ping := pf.Bytes()

	// Checks from outside the code under test.
	if !ed25519.Verify(serverPub, append(append(append([]byte("D4RO-srv-v1"), helloBody...), serverEph[:]...), hsServerNonce[:]...), csig[:]) {
		t.Fatalf("CHALLENGE sig does not verify over the WIRE.md message")
	}
	if !ed25519.Verify(playerPub, append([]byte("D4RO-cli-v1"), tC[:]...), ssig[:]) {
		t.Fatalf("SIGNIN sig does not verify over the WIRE.md message")
	}
	wantT := sha512.Sum512(append(append([]byte{}, helloBody...), chalBody...))
	wantK := sha512.Sum512(append(mustHex(t, rfcShared), wantT[:]...))
	if tC != wantT || !bytes.Equal(kC[:], wantK[:32]) {
		t.Fatalf("T or K differ from WIRE.md's formula")
	}
	wantMac := hm(kC[:], []byte{0x43, 1, 0, 0, 0, 41})
	if !bytes.Equal(ping, append(mustHex(t, "15000000"+"29"+"01000000"), wantMac[:]...)) {
		t.Fatalf("framed PING %x", ping)
	}

	h := func(b []byte) string { return hex.EncodeToString(b) }
	fields := omap{
		{"build_id", hsBuildId},
		{"server_key_seed", hsServerSeed},
		{"server_pubkey", h(serverPub)},
		{"player_key_seed", hsPlayerSeed},
		{"player_pubkey", h(playerPub)},
		{"client_eph_secret", rfcAliceSecret},
		{"client_eph", h(clientEph[:])},
		{"server_eph_secret", rfcBobSecret},
		{"server_eph", h(serverEph[:])},
		{"client_nonce", h(hsClientNonce[:])},
		{"server_nonce", h(hsServerNonce[:])},
		{"x25519_shared", rfcShared},
		{"hello_body", h(helloBody)},
		{"hello_frame", h(hf.Bytes())},
		{"challenge_sig", h(csig[:])},
		{"challenge_body", h(chalBody)},
		{"T", h(tC[:])},
		{"K", h(kC[:])},
		{"name", hsName},
		{"has_fp", 0},
		{"signin_sig", h(ssig[:])},
		{"signin_body", h(signinBody)},
		{"ping_dir", int(DirClient)},
		{"ping_seq", 1},
		{"ping_frame", h(ping)},
		{"ping_mac", h(ping[len(ping)-16:])},
	}
	return vecEntry{Name: "handshake", Side: "tcp", Type: TypePing, Hex: h(ping), Fields: rawJSON(t, fields)}
}

func buildVectors(t testing.TB) []vecEntry {
	t.Helper()
	var out []vecEntry
	for _, s := range samples() {
		e := vecEntry{Name: s.name, Side: s.side, Type: s.typ, Hex: hex.EncodeToString(marshal(t, s.msg)),
			Fields: rawJSON(t, toFields(t, reflect.ValueOf(s.msg)))}
		if len(s.extra) > 0 {
			x := omap{}
			for _, p := range s.extra {
				x = append(x, kv{p[0], p[1]})
			}
			e.Extra = rawJSON(t, x)
		}
		out = append(out, e)
	}
	return append(out, handshakeEntry(t))
}

func sameJSON(t testing.TB, a, b json.RawMessage) bool {
	t.Helper()
	if len(a) == 0 || len(b) == 0 {
		return len(a) == len(b)
	}
	var x, y any
	if json.Unmarshal(a, &x) != nil || json.Unmarshal(b, &y) != nil {
		return false
	}
	return reflect.DeepEqual(x, y)
}

func TestVectors(t *testing.T) {
	want := buildVectors(t)
	if *update {
		b, err := json.MarshalIndent(want, "", "  ")
		if err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(vectorPath, append(b, '\n'), 0o644); err != nil {
			t.Fatal(err)
		}
		t.Logf("wrote %d entries to %s", len(want), vectorPath)
	}
	raw, err := os.ReadFile(vectorPath)
	if err != nil {
		t.Fatalf("read vectors: %v (run with -update to create them)", err)
	}
	var got []vecEntry
	if err := json.Unmarshal(raw, &got); err != nil {
		t.Fatalf("parse vectors: %v", err)
	}
	if len(got) != len(want) {
		t.Fatalf("vector file has %d entries, the code makes %d", len(got), len(want))
	}
	byName := map[string]sample{}
	for _, s := range samples() {
		byName[s.name] = s
	}
	for i := range want {
		g, w := got[i], want[i]
		if g.Name != w.Name || g.Side != w.Side || g.Type != w.Type {
			t.Errorf("entry %d: file %s/%s/%d, code %s/%s/%d", i, g.Name, g.Side, g.Type, w.Name, w.Side, w.Type)
			continue
		}
		if g.Hex != w.Hex {
			t.Errorf("%s: bytes differ\n file %s\n code %s", w.Name, g.Hex, w.Hex)
		}
		if !sameJSON(t, g.Fields, w.Fields) || !sameJSON(t, g.Extra, w.Extra) {
			t.Errorf("%s: fields differ\n file %s\n code %s", w.Name, g.Fields, w.Fields)
		}
		// The file's bytes decode to the sample message.
		if s, ok := byName[g.Name]; ok {
			b, err := hex.DecodeString(g.Hex)
			if err != nil {
				t.Errorf("%s: bad hex in file", g.Name)
				continue
			}
			m, err := s.decode(b)
			if err != nil || !reflect.DeepEqual(m, any(s.msg)) {
				t.Errorf("%s: file bytes decode to %#v (%v)", g.Name, m, err)
			}
		}
	}
}

// The hand checks of the brief's Step 3, as code: WIRE.md's magic bytes.
func TestVectorMagicPrefixes(t *testing.T) {
	for _, e := range buildVectors(t) {
		switch {
		case e.Name == "hello":
			if !strings.HasPrefix(e.Hex, "4434524f0300") {
				t.Errorf("hello starts %s", e.Hex[:12])
			}
		case e.Side == "udp":
			if want := "4434524d01" + hex.EncodeToString([]byte{e.Type}); !strings.HasPrefix(e.Hex, want) {
				t.Errorf("%s starts %s, want %s", e.Name, e.Hex[:12], want)
			}
		}
	}
}

func TestHandshakeFrameReads(t *testing.T) {
	e := handshakeEntry(t)
	var f map[string]any
	if err := json.Unmarshal(e.Fields, &f); err != nil {
		t.Fatal(err)
	}
	k := mustHex(t, f["K"].(string))
	fr, err := ReadFrame(bytes.NewReader(mustHex(t, f["ping_frame"].(string))), k, DirClient, 1)
	if err != nil || fr.Type != TypePing || fr.Seq != 1 || len(fr.Body) != 0 {
		t.Errorf("ping frame reads as %#v %v", fr, err)
	}
	fr, err = ReadFrame(bytes.NewReader(mustHex(t, f["hello_frame"].(string))), nil, DirClient, 1)
	if err != nil || fr.Type != TypeHello || !bytes.Equal(fr.Body, mustHex(t, f["hello_body"].(string))) {
		t.Errorf("hello frame reads as %#v %v", fr, err)
	}
	if _, err := UnmarshalSignin(mustHex(t, f["signin_body"].(string))); err != nil {
		t.Errorf("signin body: %v", err)
	}
	if _, err := UnmarshalChallenge(mustHex(t, f["challenge_body"].(string))); err != nil {
		t.Errorf("challenge body: %v", err)
	}
}

func TestLobbyUxVectorsPresent(t *testing.T) {
	raw, err := os.ReadFile(vectorPath)
	if err != nil {
		t.Fatalf("read vectors: %v", err)
	}
	var got []vecEntry
	if err := json.Unmarshal(raw, &got); err != nil {
		t.Fatalf("parse vectors: %v", err)
	}
	byName := map[string]vecEntry{}
	for _, e := range got {
		byName[e.Name] = e
	}
	wantNames := []string{
		"members_conn_flags",
		"conn_type_set",
		"room_probe_req",
		"room_probe_grant",
		"room_join_ping",
		"room_rejoin",
		"udp_pre_probe",
		"udp_pre_pong",
	}
	for _, name := range wantNames {
		if _, ok := byName[name]; !ok {
			t.Errorf("vector file missing %q", name)
		}
	}
	if e, ok := byName["members_conn_flags"]; ok {
		b, err := hex.DecodeString(e.Hex)
		if err != nil {
			t.Fatalf("members_conn_flags bad hex: %v", err)
		}
		m, err := UnmarshalMembers(b)
		if err != nil || len(m.Members) == 0 || m.Members[0].Flags != (0x01|(2<<1)) {
			t.Errorf("members_conn_flags decoded %#v (%v), want member[0].Flags == 0x05", m, err)
		}
	}
}

func TestPromoPresentAndMatchStartExVectorsPresent(t *testing.T) {
	raw, err := os.ReadFile(vectorPath)
	if err != nil {
		t.Fatalf("read vectors: %v", err)
	}
	var got []vecEntry
	if err := json.Unmarshal(raw, &got); err != nil {
		t.Fatalf("parse vectors: %v", err)
	}
	byName := map[string]vecEntry{}
	for _, e := range got {
		byName[e.Name] = e
	}
	if e, ok := byName["promo_present_claim"]; !ok {
		t.Errorf("vector file missing %q", "promo_present_claim")
	} else {
		if e.Side != "tcp" || e.Type != TypePromoPresentClaim {
			t.Errorf("promo_present_claim header = %s/%d, want tcp/%d", e.Side, e.Type, TypePromoPresentClaim)
		}
		b, err := hex.DecodeString(e.Hex)
		if err != nil {
			t.Fatalf("promo_present_claim bad hex: %v", err)
		}
		m, err := UnmarshalPromoPresentClaim(b)
		if err != nil || m.Id == "" {
			t.Errorf("promo_present_claim decoded %#v (%v)", m, err)
		}
	}
	if e, ok := byName["match_start_ex"]; !ok {
		t.Errorf("vector file missing %q", "match_start_ex")
	} else {
		if e.Side != "tcp" || e.Type != TypeMatchStartEx {
			t.Errorf("match_start_ex header = %s/%d, want tcp/%d", e.Side, e.Type, TypeMatchStartEx)
		}
		b, err := hex.DecodeString(e.Hex)
		if err != nil {
			t.Fatalf("match_start_ex bad hex: %v", err)
		}
		m, err := UnmarshalMatchStartEx(b)
		if err != nil || m.Flags != MatchStartFlagUnrankedAlpha {
			t.Errorf("match_start_ex decoded %#v (%v), want Flags == %#x", m, err, MatchStartFlagUnrankedAlpha)
		}
	}
}

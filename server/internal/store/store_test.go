package store

import (
	"bytes"
	"encoding/base64"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"sync"
	"testing"
	"time"

	"d4ro/internal/economy"
	"d4ro/internal/matches"
	"d4ro/internal/stats"
	"d4ro/internal/wire"
)

func fixedNow() time.Time { return time.Date(2026, 11, 24, 12, 0, 0, 0, time.UTC) }

// key returns a public key whose hex holds the letters a-f, so a writer that
// used upper-case hex differs from the rule (64 lower-case hex characters).
func key(start byte) (k [32]byte) {
	for i := range k {
		k[i] = start + byte(i)
	}
	return
}

var (
	kA = key(0xA0)
	kB = key(0xB0)
	kC = key(0xC0)
	kD = key(0xD0)
)

func hexOf(k [32]byte) string { return hex.EncodeToString(k[:]) }

func mustOpen(t *testing.T, dir string) *Store {
	t.Helper()
	s, err := Open(dir, fixedNow)
	if err != nil {
		t.Fatalf("Open(%s): %v", dir, err)
	}
	return s
}

func signIn(t *testing.T, s *Store, k [32]byte, name string) Player {
	t.Helper()
	p, err := s.SignIn(k, name)
	if err != nil {
		t.Fatalf("SignIn(%s.., %q): %v", hexOf(k)[:8], name, err)
	}
	return p
}

func wantPlayer(t *testing.T, got Player, number uint32, name string) {
	t.Helper()
	want := Player{Number: number, Xuid: 0x0009000000000000 + uint64(number), Name: name}
	if got != want {
		t.Errorf("player = %+v, want %+v", got, want)
	}
}

// readFile decodes players.json with numbers kept exact.
func readFile(t *testing.T, dir string) map[string]any {
	t.Helper()
	b, err := os.ReadFile(filepath.Join(dir, "players.json"))
	if err != nil {
		t.Fatalf("read players.json: %v", err)
	}
	d := json.NewDecoder(bytes.NewReader(b))
	d.UseNumber()
	var m map[string]any
	if err := d.Decode(&m); err != nil {
		t.Fatalf("players.json is not JSON: %v\n%s", err, b)
	}
	return m
}

func writeJSON(t *testing.T, path string, v any) {
	t.Helper()
	// Indented and unsorted-looking on purpose: the reader must not depend on
	// the writer's own layout.
	b, err := json.MarshalIndent(v, "", "    ")
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, b, 0o600); err != nil {
		t.Fatal(err)
	}
}

// Three hops: open, change, reopen, change, reopen, compare. Every save after
// the first renames over an existing players.json (on Windows too).
func TestSignInNumbersAndReopen(t *testing.T) {
	dir := t.TempDir()

	s := mustOpen(t, dir)
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 1, "KASUMI")
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 2, "HAYATE")
	wantPlayer(t, signIn(t, s, kA, "AYANE"), 1, "AYANE") // known key: 1, not 3; the name updated
	if err := s.Close(); err != nil {
		t.Fatalf("Close: %v", err)
	}
	if _, err := s.SignIn(kC, "X"); !errors.Is(err, ErrClosed) {
		t.Errorf("SignIn after Close = %v, want ErrClosed", err)
	}

	s = mustOpen(t, dir)
	wantPlayer(t, signIn(t, s, kA, "AYANE"), 1, "AYANE")
	wantPlayer(t, signIn(t, s, kC, "HITOMI"), 3, "HITOMI")
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}

	s = mustOpen(t, dir)
	defer s.Close()
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 2, "HAYATE")
	wantPlayer(t, signIn(t, s, kC, "HITOMI"), 3, "HITOMI")
	wantPlayer(t, signIn(t, s, kA, "AYANE"), 1, "AYANE")
	wantPlayer(t, signIn(t, s, kD, "LEI"), 4, "LEI")

	if _, err := os.Stat(filepath.Join(dir, "players.json.tmp")); !os.IsNotExist(err) {
		t.Errorf("players.json.tmp left behind after a save: %v", err)
	}
}

func TestFileHoldsTwoTablesAndNoKeyInRecords(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	signIn(t, s, kA, "KASUMI")
	signIn(t, s, kB, "HAYATE")
	signIn(t, s, kA, "AYANE")
	s.Close()

	m := readFile(t, dir)
	keys, ok := m["keys"].(map[string]any)
	if !ok {
		t.Fatalf("players.json has no \"keys\" table: %v", m)
	}
	players, ok := m["players"].(map[string]any)
	if !ok {
		t.Fatalf("players.json has no \"players\" table: %v", m)
	}
	if len(keys) != 2 || len(players) != 2 {
		t.Errorf("tables hold %d keys and %d players, want 2 and 2", len(keys), len(players))
	}
	if got := keys[hexOf(kA)]; got != json.Number("1") {
		t.Errorf("keys[A] = %v, want 1 (keys: %v)", got, keys)
	}
	if got := keys[hexOf(kB)]; got != json.Number("2") {
		t.Errorf("keys[B] = %v, want 2", got)
	}
	rec, ok := players["1"].(map[string]any)
	if !ok {
		t.Fatalf("players[\"1\"] missing: %v", players)
	}
	if rec["number"] != json.Number("1") || rec["xuid"] != json.Number("2533274790395905") || rec["name"] != "AYANE" {
		t.Errorf("players[\"1\"] = %v, want number 1, xuid 2533274790395905 (0x0009000000000001), name AYANE", rec)
	}
	// No record holds a key, in any field, in either case.
	for num, r := range players {
		b, _ := json.Marshal(r)
		low := strings.ToLower(string(b))
		for _, k := range [][32]byte{kA, kB} {
			if strings.Contains(low, hexOf(k)) {
				t.Errorf("record %s holds a public key: %s", num, b)
			}
		}
		for _, f := range []string{"key", "pub", "pubkey"} {
			if _, has := r.(map[string]any)[f]; has {
				t.Errorf("record %s has a field %q", num, f)
			}
		}
	}
}

// The sign-in resolves through "keys": an edited entry moves the key.
func TestKeysTableDecidesTheNumber(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	signIn(t, s, kA, "KASUMI")
	signIn(t, s, kB, "HAYATE")
	s.Close()

	m := readFile(t, dir)
	m["keys"].(map[string]any)[hexOf(kA)] = 2
	writeJSON(t, filepath.Join(dir, "players.json"), m)

	s = mustOpen(t, dir)
	defer s.Close()
	wantPlayer(t, signIn(t, s, kA, "HAYATE"), 2, "HAYATE")
	wantPlayer(t, signIn(t, s, kC, "HITOMI"), 3, "HITOMI")
}

// Numbers whose low byte is 0 or 255 are never issued (WIRE.md W3).
func TestNumbersSkipLowByte0And255(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	for i := 1; i <= 254; i++ {
		var k [32]byte
		k[0], k[1] = byte(i), byte(i>>8)
		if p := signIn(t, s, k, fmt.Sprintf("P%d", i)); p.Number != uint32(i) {
			t.Fatalf("sign-in %d got number %d, want %d", i, p.Number, i)
		}
	}
	if p := signIn(t, s, kA, "KASUMI"); p.Number != 257 {
		t.Errorf("after 254 the next number is %d, want 257 (255 and 256 skipped)", p.Number)
	}
	if p := signIn(t, s, kB, "HAYATE"); p.Number != 258 {
		t.Errorf("after 257 the next number is %d, want 258", p.Number)
	}
}

// Numbers is how many numbers validNumber admits, counted over 0 to
// MaxNumber+1 (ruling SL-T8c).
func TestNumbersCountsValidNumbers(t *testing.T) {
	n := 0
	for v := uint32(0); v <= MaxNumber+1; v++ {
		if validNumber(v) {
			n++
		}
	}
	if n != Numbers {
		t.Errorf("validNumber admits %d numbers, Numbers is %d", n, Numbers)
	}
}

// The second skip window, and "never reissued": the file's last number counts,
// not the highest record (a removed record never frees its number).
func TestNumbersNeverReissuedAndSecondSkip(t *testing.T) {
	dir := t.TempDir()
	writeJSON(t, filepath.Join(dir, "players.json"), map[string]any{
		"last_number": 510,
		"keys":        map[string]any{hexOf(kA): 2},
		"players": map[string]any{
			"2": map[string]any{"number": 2, "xuid": 0x0009000000000002, "name": "KASUMI"},
		},
	})
	s := mustOpen(t, dir)
	defer s.Close()
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 513, "HAYATE") // 511 (0x1FF) and 512 (0x200) skipped
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 2, "KASUMI")
}

func TestOpenRefusesABrokenFileAndLeavesIt(t *testing.T) {
	cases := []struct {
		name    string
		content string
		needle  string // the field the error must name
	}{
		{"brace", "{", "players.json"},
		{"key to no record", `{"last_number":1,"keys":{"` + hexOf(kA) + `":2},"players":{"1":{"number":1,"xuid":2533274790395905,"name":"A"}}}`, "keys"},
		{"upper-case key", `{"last_number":1,"keys":{"` + strings.ToUpper(hexOf(kA)) + `":1},"players":{"1":{"number":1,"xuid":2533274790395905,"name":"A"}}}`, "keys"},
		{"record under another number", `{"last_number":2,"keys":{},"players":{"1":{"number":2,"xuid":2533274790395906,"name":"A"}}}`, "players"},
		{"wrong xuid", `{"last_number":1,"keys":{},"players":{"1":{"number":1,"xuid":5,"name":"A"}}}`, "xuid"},
		{"last below a record", `{"last_number":1,"keys":{},"players":{"2":{"number":2,"xuid":2533274790395906,"name":"A"}}}`, "last_number"},
		{"name too long", `{"last_number":1,"keys":{},"players":{"1":{"number":1,"xuid":2533274790395905,"name":"ABCDEFGHIJKLMNOP"}}}`, "name"},
		{"number with low byte 255", `{"last_number":255,"keys":{},"players":{"255":{"number":255,"xuid":2533274790396159,"name":"A"}}}`, "number"},
		{"two JSON values", `{"last_number":0,"keys":{},"players":{}}{}`, "more than one"},
		{"null record", `{"last_number":1,"keys":{},"players":{"1":null}}`, "null"},
		{"last above the limit", `{"last_number":16777215,"keys":{},"players":{}}`, "last_number"},
		// Task 5's fields: stats and applied write ids.
		{"stats view with no props", rec1(`"stats":{"16":{}}`), "no props"},
		{"stats view null", rec1(`"stats":{"16":null}`), "no props"},
		{"stats prop type 4", rec1(`"stats":{"16":{"3":{"type":4,"raw":"0500000000000000"}}}`), "type 4"},
		{"stats prop type 0", rec1(`"stats":{"16":{"3":{"type":0,"raw":"0500000000000000"}}}`), "type 0"},
		{"stats int32 high bytes", rec1(`"stats":{"16":{"3":{"type":1,"raw":"0500000001000000"}}}`), "high bytes"},
		{"stats raw upper-case", rec1(`"stats":{"16":{"3":{"type":2,"raw":"0A00000000000000"}}}`), "raw"},
		{"stats raw short", rec1(`"stats":{"16":{"3":{"type":2,"raw":"0a000000000000"}}}`), "raw"},
		{"stats view id not a number", rec1(`"stats":{"x":{"3":{"type":2,"raw":"0a00000000000000"}}}`), "players.json"},
		{"stats prop id above u16", rec1(`"stats":{"16":{"65536":{"type":2,"raw":"0a00000000000000"}}}`), "players.json"},
		{"stats view of 65 props", rec1(`"stats":{"16":` + propsJSON(65) + `}`), "65 props"},
		{"stats of 256 views", rec1(`"stats":` + viewsJSON(256)), "256 views"},
		{"stats of 5351 props", rec1(`"stats":` + manyPropsJSON(5351)), "5351 props"},
		{"applied id not hex", rec1(`"applied":["zz` + strings.Repeat("0", 30) + `"]`), "applied"},
		{"applied id upper-case", rec1(`"applied":["AA` + strings.Repeat("0", 30) + `"]`), "applied"},
		{"applied id of 15 bytes", rec1(`"applied":["` + strings.Repeat("0", 30) + `"]`), "applied"},
		{"applied ids repeated", rec1(`"applied":["` + appliedHex(1) + `","` + appliedHex(1) + `"]`), "applied"},
		{"applied 513 ids", rec1(`"applied":` + appliedJSON(513)), "applied"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			dir := t.TempDir()
			path := filepath.Join(dir, "players.json")
			if err := os.WriteFile(path, []byte(c.content), 0o600); err != nil {
				t.Fatal(err)
			}
			s, err := Open(dir, fixedNow)
			if err == nil {
				s.Close()
				t.Fatalf("Open accepted %s", c.content)
			}
			if !errors.Is(err, ErrCorrupt) || !strings.Contains(err.Error(), c.needle) {
				t.Errorf("Open error = %v, want ErrCorrupt naming %q", err, c.needle)
			}
			b, _ := os.ReadFile(path)
			if string(b) != c.content {
				t.Errorf("players.json changed to %q", b)
			}
			if _, err := os.Stat(path + ".tmp"); !os.IsNotExist(err) {
				t.Errorf("Open wrote players.json.tmp: %v", err)
			}
		})
	}
}

// rec1 is a valid file of one player whose record also holds extra.
func rec1(extra string) string {
	return `{"last_number":1,"keys":{},"players":{"1":{"number":1,"xuid":2533274790395905,"name":"A",` + extra + `}}}`
}

func propsJSON(n int) string {
	var b strings.Builder
	b.WriteString("{")
	for i := 1; i <= n; i++ {
		if i > 1 {
			b.WriteString(",")
		}
		fmt.Fprintf(&b, `"%d":{"type":2,"raw":"0100000000000000"}`, i)
	}
	return b.String() + "}"
}

func viewsJSON(n int) string {
	var b strings.Builder
	b.WriteString("{")
	for i := 1; i <= n; i++ {
		if i > 1 {
			b.WriteString(",")
		}
		fmt.Fprintf(&b, `"%d":{"1":{"type":2,"raw":"0100000000000000"}}`, i)
	}
	return b.String() + "}"
}

// manyPropsJSON is views of 64 props (the last one fewer) holding total props.
func manyPropsJSON(total int) string {
	var b strings.Builder
	b.WriteString("{")
	for v := 1; total > 0; v++ {
		n := min(total, 64)
		total -= n
		if v > 1 {
			b.WriteString(",")
		}
		fmt.Fprintf(&b, `"%d":%s`, v, propsJSON(n))
	}
	return b.String() + "}"
}

func appliedHex(i int) string { return fmt.Sprintf("%032x", i) }

func appliedJSON(n int) string {
	var b strings.Builder
	b.WriteString("[")
	for i := 1; i <= n; i++ {
		if i > 1 {
			b.WriteString(",")
		}
		b.WriteString(`"` + appliedHex(i) + `"`)
	}
	return b.String() + "]"
}

// The accept edges of the new rules: 64 props, 255 views, 512 ids, and a file
// holding all of them opens.
func TestOpenAcceptsStatsAtTheirLimits(t *testing.T) {
	for _, c := range []string{
		rec1(`"stats":{"16":` + propsJSON(64) + `}`),
		rec1(`"stats":` + viewsJSON(255)),
		rec1(`"applied":` + appliedJSON(512)),
		rec1(`"stats":` + manyPropsJSON(5350)),
		rec1(`"stats":{"16":{"3":{"type":1,"raw":"fbffffff00000000"},"4":{"type":3,"raw":"000000000000f8ff"}}},"applied":[]`),
	} {
		dir := t.TempDir()
		if err := os.WriteFile(filepath.Join(dir, "players.json"), []byte(c), 0o600); err != nil {
			t.Fatal(err)
		}
		s, err := Open(dir, fixedNow)
		if err != nil {
			t.Errorf("Open refused a file at the limits: %v\n%.200s", err, c)
			continue
		}
		s.Close()
	}
}

func i64Prop(pid uint16, op uint8, v int64) wire.Prop {
	p := wire.Prop{PropId: pid, Op: op, Type: 2}
	binary.LittleEndian.PutUint64(p.Raw[:], uint64(v))
	return p
}

// A file written by Task 3's code (testdata/task3_players.json, made by
// signing in kA then kB with the code at 993af1c) loads, takes stats, and
// reopens with them.
func TestTask3FileLoads(t *testing.T) {
	src, err := os.ReadFile(filepath.Join("testdata", "task3_players.json"))
	if err != nil {
		t.Fatal(err)
	}
	if bytes.Contains(src, []byte("stats")) || bytes.Contains(src, []byte("applied")) {
		t.Fatalf("the fixture already holds the new fields: it is not Task 3's format")
	}
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "players.json"), src, 0o600); err != nil {
		t.Fatal(err)
	}
	s := mustOpen(t, dir)
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 1, "KASUMI")
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 2, "HAYATE")
	if vs, err := s.AllViews(XuidBase + 1); len(vs) != 0 || err != nil {
		t.Errorf("a Task 3 record has views (%+v, %v)", vs, err)
	}
	w := wire.StatsWrite{WriteId: [16]byte{1}, Xuid: XuidBase + 2, Views: []wire.View{{ViewId: 16, Props: []wire.Prop{i64Prop(3, 1, 10)}}}}
	if st, err := s.ApplyWrite(2, w); st != 0 || err != nil {
		t.Fatalf("ApplyWrite on a Task 3 record: (%d, %v)", st, err)
	}
	s.Close()

	s = mustOpen(t, dir)
	defer s.Close()
	want := []wire.View{{ViewId: 16, Props: []wire.Prop{i64Prop(3, 0, 10)}}}
	if got, err := s.AllViews(XuidBase + 2); !reflect.DeepEqual(got, want) || err != nil {
		t.Errorf("after reopen AllViews(2) = (%+v, %v), want %+v", got, err, want)
	}
	if st, err := s.ApplyWrite(2, w); st != 1 || err != nil {
		t.Errorf("the id after reopen: (%d, %v), want 1", st, err)
	}
	wantPlayer(t, signIn(t, s, kC, "HITOMI"), 3, "HITOMI") // last_number kept
	// The record of player 1 (no stats) keeps Task 3's fields only.
	rec := readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any)
	if _, has := rec["stats"]; has {
		t.Errorf("a record without stats writes \"stats\": %v", rec)
	}
	if _, has := rec["applied"]; has {
		t.Errorf("a record without writes writes \"applied\": %v", rec)
	}
}

// The file form of the new fields: stats as view -> prop -> {type, raw hex},
// applied as lower-case hex ids, oldest first.
func TestStatsFileForm(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	signIn(t, s, kA, "KASUMI")
	for i, v := range []int64{-2, 12} {
		w := wire.StatsWrite{WriteId: [16]byte{0xAB, byte(i)}, Xuid: XuidBase + 1, Views: []wire.View{{ViewId: 16, Props: []wire.Prop{i64Prop(3, 1, v)}}}}
		if st, err := s.ApplyWrite(1, w); st != 0 || err != nil {
			t.Fatalf("write %d: (%d, %v)", i, st, err)
		}
	}
	s.Close()
	rec := readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any)
	b, _ := json.Marshal(rec["stats"])
	if got, want := string(b), `{"16":{"3":{"raw":"0a00000000000000","type":2}}}`; got != want {
		t.Errorf("stats = %s, want %s", got, want)
	}
	b, _ = json.Marshal(rec["applied"])
	if got, want := string(b), `["ab000000000000000000000000000000","ab010000000000000000000000000000"]`; got != want {
		t.Errorf("applied = %s, want %s", got, want)
	}
}

// A leftover players.json.tmp from a killed writer is never read.
func TestLeftoverTmpIgnored(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	signIn(t, s, kA, "KASUMI")
	s.Close()
	good, _ := os.ReadFile(filepath.Join(dir, "players.json"))

	// 1. A truncated tmp (the killed writer's half file).
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.WriteFile(tmp, good[:len(good)/2], 0o600); err != nil {
		t.Fatal(err)
	}
	s = mustOpen(t, dir)
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 1, "KASUMI")
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 2, "HAYATE")
	s.Close()

	// 2. A complete, valid tmp from another store: reading it instead of
	// players.json would make A unknown (a new number) and C known.
	other := t.TempDir()
	o := mustOpen(t, other)
	signIn(t, o, kC, "HITOMI")
	signIn(t, o, kD, "LEI")
	signIn(t, o, key(0x10), "BASS")
	o.Close()
	ob, _ := os.ReadFile(filepath.Join(other, "players.json"))
	if err := os.WriteFile(tmp, ob, 0o600); err != nil {
		t.Fatal(err)
	}
	s = mustOpen(t, dir)
	defer s.Close()
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 1, "KASUMI")
	wantPlayer(t, signIn(t, s, kC, "HITOMI"), 3, "HITOMI")
	if _, err := os.Stat(tmp); !os.IsNotExist(err) {
		t.Errorf("the save did not replace the leftover tmp: %v", err)
	}
}

// A failed save changes nothing in memory: no key is learned, no number is used.
func TestFailedSaveRollsBack(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	signIn(t, s, kA, "KASUMI")
	before, _ := os.ReadFile(filepath.Join(dir, "players.json"))

	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil { // the temp file cannot be created
		t.Fatal(err)
	}
	if _, err := s.SignIn(kB, "HAYATE"); err == nil {
		t.Fatalf("SignIn saved through a directory")
	}
	if _, err := s.SignIn(kA, "AYANE"); err == nil {
		t.Fatalf("a name change saved through a directory")
	}
	after, _ := os.ReadFile(filepath.Join(dir, "players.json"))
	if !bytes.Equal(before, after) {
		t.Errorf("players.json changed by a failed save")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	wantPlayer(t, signIn(t, s, kC, "HITOMI"), 2, "HITOMI") // 2 was not used up by the failure
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 3, "HAYATE") // B was not learned
	m := readFile(t, dir)
	if got := m["players"].(map[string]any)["1"].(map[string]any)["name"]; got != "KASUMI" {
		t.Errorf("record 1 name = %v, want KASUMI (the failed rename rolled back)", got)
	}
}

// A failure after the rename (the directory sync) is committed: memory keeps
// the change the file already holds, the call succeeds, the error is counted.
func TestSyncFailureAfterRenameIsCommitted(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	signIn(t, s, kA, "KASUMI")
	calls := 0
	s.syncDir = func(string) error { calls++; return errors.New("injected sync failure") }

	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 2, "HAYATE") // new key
	wantPlayer(t, signIn(t, s, kA, "AYANE"), 1, "AYANE")   // name change
	if n, err := s.SyncErrors(); n != 2 || calls != 2 || err == nil || !strings.Contains(err.Error(), "injected") {
		t.Errorf("SyncErrors = (%d, %v) after %d calls, want 2 and the injected error", n, err, calls)
	}
	// Memory agrees with the file: B is known (2, not a new 3), C gets 3.
	s.syncDir = func(string) error { return nil }
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 2, "HAYATE")
	wantPlayer(t, signIn(t, s, kC, "HITOMI"), 3, "HITOMI")
	s.Close()
	s = mustOpen(t, dir)
	defer s.Close()
	wantPlayer(t, signIn(t, s, kA, "AYANE"), 1, "AYANE")
	wantPlayer(t, signIn(t, s, kB, "HAYATE"), 2, "HAYATE")
	wantPlayer(t, signIn(t, s, kD, "LEI"), 4, "LEI")
	if rec := readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any); rec["name"] != "AYANE" {
		t.Errorf("record 1 name = %v, want AYANE", rec["name"])
	}
}

// Several goroutines signing in distinct keys get distinct numbers 1..N, and
// the file holds all of them.
func TestConcurrentSignIn(t *testing.T) {
	const workers, each = 8, 12
	dir := t.TempDir()
	s := mustOpen(t, dir)
	type got struct {
		k   [32]byte
		p   Player
		err error
	}
	out := make(chan got, workers*each)
	var wg sync.WaitGroup
	for w := 0; w < workers; w++ {
		wg.Add(1)
		go func(w int) {
			defer wg.Done()
			for i := 0; i < each; i++ {
				var k [32]byte
				k[0], k[1], k[2] = 0x5C, byte(w), byte(i)
				p, err := s.SignIn(k, fmt.Sprintf("P%dW%d", w, i))
				out <- got{k, p, err}
			}
		}(w)
	}
	wg.Wait()
	close(out)
	seen := map[uint32][32]byte{}
	byKey := map[[32]byte]uint32{}
	for g := range out {
		if g.err != nil {
			t.Fatalf("SignIn: %v", g.err)
		}
		if other, dup := seen[g.p.Number]; dup {
			t.Fatalf("number %d issued to two keys (%x.., %x..)", g.p.Number, other[:3], g.k[:3])
		}
		seen[g.p.Number] = g.k
		byKey[g.k] = g.p.Number
	}
	for n := uint32(1); n <= workers*each; n++ {
		if _, ok := seen[n]; !ok {
			t.Errorf("number %d not issued (want exactly 1..%d)", n, workers*each)
		}
	}
	s.Close()
	s = mustOpen(t, dir)
	defer s.Close()
	for k, n := range byKey {
		if p := signIn(t, s, k, fmt.Sprintf("P%dW%d", k[1], k[2])); p.Number != n {
			t.Fatalf("after reopen key %x.. is %d, want %d", k[:3], p.Number, n)
		}
	}
	keys := readFile(t, dir)["keys"].(map[string]any)
	if len(keys) != workers*each {
		t.Errorf("file holds %d keys, want %d", len(keys), workers*each)
	}
}

// W4: players stored, default 100000; a new key past the limit is ErrFull,
// a known key still signs in.
func TestStoreFull(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	if got := s.MaxPlayers(); got != 100000 {
		t.Errorf("default MaxPlayers = %d, want 100000 (WIRE.md W4)", got)
	}
	s.SetMaxPlayers(2)
	signIn(t, s, kA, "KASUMI")
	signIn(t, s, kB, "HAYATE")
	if _, err := s.SignIn(kC, "HITOMI"); !errors.Is(err, ErrFull) {
		t.Errorf("third key with MaxPlayers 2: %v, want ErrFull", err)
	}
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 1, "KASUMI")
}

// The last number (16,777,214, WIRE.md W3) is issued; after it a new key is
// ErrFull and a known key still signs in.
func TestNumbersRunOut(t *testing.T) {
	dir := t.TempDir()
	writeJSON(t, filepath.Join(dir, "players.json"), map[string]any{
		"last_number": 16777213,
		"keys":        map[string]any{},
		"players":     map[string]any{},
	})
	s := mustOpen(t, dir)
	defer s.Close()
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 16777214, "KASUMI")
	if _, err := s.SignIn(kB, "HAYATE"); !errors.Is(err, ErrFull) {
		t.Errorf("a new key after 16777214: %v, want ErrFull", err)
	}
	wantPlayer(t, signIn(t, s, kA, "KASUMI"), 16777214, "KASUMI")
}

func TestSignInRefusesANameTheWireCannotCarry(t *testing.T) {
	s := mustOpen(t, t.TempDir())
	defer s.Close()
	for _, n := range []string{"", "ABCDEFGHIJKLMNOP"} {
		if _, err := s.SignIn(kA, n); !errors.Is(err, ErrName) {
			t.Errorf("SignIn name %q: %v, want ErrName", n, err)
		}
	}
	wantPlayer(t, signIn(t, s, kA, "ABCDEFGHIJKLMNO"), 1, "ABCDEFGHIJKLMNO")
}

// The record's created time comes from the injected clock.
func TestCreatedFromInjectedClock(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	signIn(t, s, kA, "KASUMI")
	s.Close()
	rec := readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any)
	if rec["created"] != "2026-11-24T12:00:00Z" {
		t.Errorf("created = %v, want 2026-11-24T12:00:00Z", rec["created"])
	}
}

// Known says whether a key already has a player (the keys table SignIn reads,
// ruling SL-T3a); Players counts the records. A key whose SignIn made no
// player (store full, failed save) is not Known. A closed store: Known false,
// Players the count it held (SL-T3b).
func TestKnownAndPlayers(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	if s.Known(kA) {
		t.Errorf("new store: Known(kA) = true, want false")
	}
	if got := s.Players(); got != 0 {
		t.Errorf("new store: Players = %d, want 0", got)
	}

	signIn(t, s, kA, "A")
	if !s.Known(kA) {
		t.Errorf("after SignIn(kA): Known(kA) = false, want true")
	}
	if s.Known(kB) {
		t.Errorf("after SignIn(kA): Known(kB) = true, want false")
	}
	if got := s.Players(); got != 1 {
		t.Errorf("after SignIn(kA): Players = %d, want 1", got)
	}

	// A renaming sign-in of a known key makes no new player.
	wantPlayer(t, signIn(t, s, kA, "AA"), 1, "AA")
	if !s.Known(kA) {
		t.Errorf("after renaming kA: Known(kA) = false, want true")
	}
	if got := s.Players(); got != 1 {
		t.Errorf("after renaming kA: Players = %d, want 1", got)
	}

	// Store full: kB's SignIn makes no player, so kB is not Known.
	s.SetMaxPlayers(1)
	if _, err := s.SignIn(kB, "B"); !errors.Is(err, ErrFull) {
		t.Fatalf("SignIn(kB) with MaxPlayers 1 holding kA: %v, want ErrFull", err)
	}
	if s.Known(kB) {
		t.Errorf("after ErrFull: Known(kB) = true, want false")
	}
	if got := s.Players(); got != 1 {
		t.Errorf("after ErrFull: Players = %d, want 1", got)
	}
	s.SetMaxPlayers(DefaultMaxPlayers)

	// A failed save: kC's SignIn makes no player, so kC is not Known.
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil { // the temp file cannot be created
		t.Fatal(err)
	}
	if _, err := s.SignIn(kC, "C"); err == nil {
		t.Fatalf("SignIn(kC) saved through a directory")
	}
	if s.Known(kC) {
		t.Errorf("after a failed save: Known(kC) = true, want false")
	}
	if got := s.Players(); got != 1 {
		t.Errorf("after a failed save: Players = %d, want 1", got)
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}

	// Closed: Known false, Players the count it held.
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	if s.Known(kA) {
		t.Errorf("closed store: Known(kA) = true, want false")
	}
	if got := s.Players(); got != 1 {
		t.Errorf("closed store: Players = %d, want 1", got)
	}

	// Reopened from its folder: the file holds kA's player.
	s = mustOpen(t, dir)
	defer s.Close()
	if !s.Known(kA) {
		t.Errorf("reopened: Known(kA) = false, want true")
	}
	if s.Known(kB) {
		t.Errorf("reopened: Known(kB) = true, want false")
	}
	if got := s.Players(); got != 1 {
		t.Errorf("reopened: Players = %d, want 1", got)
	}
}

func TestClaimedPromosLegacyFileLoadsCleanly(t *testing.T) {
	src, err := os.ReadFile(filepath.Join("testdata", "task3_players.json"))
	if err != nil {
		t.Fatal(err)
	}
	if bytes.Contains(src, []byte("claimed_promos")) {
		t.Fatalf("fixture already holds claimed_promos")
	}
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "players.json"), src, 0o600); err != nil {
		t.Fatal(err)
	}
	s := mustOpen(t, dir)
	defer s.Close()

	got, err := s.ClaimedPromos(1)
	if err != nil {
		t.Fatalf("ClaimedPromos(1): %v", err)
	}
	if len(got) != 0 {
		t.Errorf("ClaimedPromos(1) = %v, want empty", got)
	}
}

func TestClaimPromoPersistsAcrossReopen(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	p := signIn(t, s, kA, "KASUMI")

	// Empty claimed_promos is omitted from players.json.
	rec := readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any)
	if _, has := rec["claimed_promos"]; has {
		t.Errorf("record without claims wrote \"claimed_promos\": %v", rec)
	}

	if err := s.ClaimPromo(p.Number, "holiday-2026:popup"); err != nil {
		t.Fatalf("ClaimPromo: %v", err)
	}
	got, err := s.ClaimedPromos(p.Number)
	if err != nil {
		t.Fatalf("ClaimedPromos: %v", err)
	}
	want := []string{"holiday-2026:popup"}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("ClaimedPromos = %v, want %v", got, want)
	}
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}

	rec = readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any)
	b, _ := json.Marshal(rec["claimed_promos"])
	if string(b) != `["holiday-2026:popup"]` {
		t.Errorf("players.json claimed_promos = %s, want [\"holiday-2026:popup\"]", b)
	}

	s = mustOpen(t, dir)
	defer s.Close()
	got, err = s.ClaimedPromos(p.Number)
	if err != nil {
		t.Fatalf("ClaimedPromos after reopen: %v", err)
	}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("ClaimedPromos after reopen = %v, want %v", got, want)
	}
}

func TestClaimPromoIdempotentAndNoDiskWrite(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")

	if err := s.ClaimPromo(p.Number, "holiday-2026:popup"); err != nil {
		t.Fatalf("first ClaimPromo: %v", err)
	}

	// Block any disk write by occupying players.json.tmp with a directory and
	// counting syncDir calls.
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	defer os.Remove(tmp)
	syncCalls := 0
	s.syncDir = func(string) error { syncCalls++; return nil }

	if err := s.ClaimPromo(p.Number, "holiday-2026:popup"); err != nil {
		t.Fatalf("duplicate ClaimPromo returned error: %v", err)
	}
	if syncCalls != 0 {
		t.Errorf("duplicate ClaimPromo wrote to disk (%d sync calls)", syncCalls)
	}
	got, err := s.ClaimedPromos(p.Number)
	if err != nil {
		t.Fatalf("ClaimedPromos: %v", err)
	}
	want := []string{"holiday-2026:popup"}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("ClaimedPromos = %v, want %v", got, want)
	}
}

func TestClaimedPromosReturnsDefensiveCopy(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")

	if err := s.ClaimPromo(p.Number, "holiday-2026:popup"); err != nil {
		t.Fatalf("ClaimPromo: %v", err)
	}
	got, err := s.ClaimedPromos(p.Number)
	if err != nil {
		t.Fatalf("ClaimedPromos: %v", err)
	}
	got[0] = "mutated"
	_ = append(got, "extra")

	got2, err := s.ClaimedPromos(p.Number)
	if err != nil {
		t.Fatalf("ClaimedPromos second call: %v", err)
	}
	want := []string{"holiday-2026:popup"}
	if !reflect.DeepEqual(got2, want) {
		t.Errorf("store state mutated through returned slice: got %v, want %v", got2, want)
	}
}

func TestClaimedPromosAndClaimPromoErrors(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	p := signIn(t, s, kA, "KASUMI")

	if _, err := s.ClaimedPromos(999); !errors.Is(err, ErrNotFound) {
		t.Errorf("ClaimedPromos(999) = %v, want ErrNotFound", err)
	}
	if err := s.ClaimPromo(999, "holiday-2026:popup"); !errors.Is(err, ErrNotFound) {
		t.Errorf("ClaimPromo(999, key) = %v, want ErrNotFound", err)
	}
	if err := s.ClaimPromo(p.Number, ""); !errors.Is(err, ErrPromoKey) {
		t.Errorf("ClaimPromo(p, \"\") = %v, want ErrPromoKey", err)
	}

	// Failed save rolls back in-memory state.
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := s.ClaimPromo(p.Number, "rollback-me"); err == nil {
		t.Fatalf("ClaimPromo saved through a directory")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	if got, err := s.ClaimedPromos(p.Number); err != nil || len(got) != 0 {
		t.Errorf("after failed save ClaimedPromos = (%v, %v), want empty", got, err)
	}

	// Closed store returns ErrClosed.
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	if _, err := s.ClaimedPromos(p.Number); !errors.Is(err, ErrClosed) {
		t.Errorf("ClaimedPromos after Close = %v, want ErrClosed", err)
	}
	if err := s.ClaimPromo(p.Number, "holiday-2026:popup"); !errors.Is(err, ErrClosed) {
		t.Errorf("ClaimPromo after Close = %v, want ErrClosed", err)
	}
}

func TestBoardExclusionsAndBlockedNames(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	p1 := signIn(t, s, kA, "Tears")
	p2 := signIn(t, s, kB, "MoistHoleFaggot")
	p3 := signIn(t, s, kC, "KASUMI")
	p4 := signIn(t, s, kD, "HAYATE")

	writeRating := func(p Player, wid byte, rating int64) {
		t.Helper()
		w := wire.StatsWrite{
			WriteId: [16]byte{wid},
			Xuid:    p.Xuid,
			Views:   []wire.View{{ViewId: 16, Props: []wire.Prop{i64Prop(3, 0, rating)}}},
		}
		if st, err := s.ApplyWrite(p.Number, w); st != 0 || err != nil {
			t.Fatalf("ApplyWrite(%s): (%d, %v)", p.Name, st, err)
		}
	}
	writeRating(p1, 1, 9999)
	writeRating(p2, 2, 5000)
	writeRating(p3, 3, 2000)
	writeRating(p4, 4, 1000)

	// Blocked names are automatically omitted from Board even with no explicit exclusions.
	page, err := s.Board(16, 3, 0, 1, 0, 10)
	if err != nil {
		t.Fatalf("Board: %v", err)
	}
	if page.Total != 3 || len(page.Rows) != 3 {
		t.Fatalf("auto-filter blocked name: total=%d rows=%d, want 3", page.Total, len(page.Rows))
	}
	if page.Rows[0].Name != "Tears" || page.Rows[1].Name != "KASUMI" || page.Rows[2].Name != "HAYATE" {
		t.Fatalf("auto-filter order = %+v", page.Rows)
	}

	// Excluding by name (case-insensitive) removes Tears and keeps ranks contiguous.
	s.SetBoardExclusions(nil, []string{"tears"})
	page, err = s.Board(16, 3, 0, 1, 0, 10)
	if err != nil {
		t.Fatalf("Board after name exclusion: %v", err)
	}
	if page.Total != 2 || len(page.Rows) != 2 ||
		page.Rows[0].Rank != 1 || page.Rows[0].Name != "KASUMI" ||
		page.Rows[1].Rank != 2 || page.Rows[1].Name != "HAYATE" {
		t.Fatalf("after name exclusion: total=%d rows=%+v", page.Total, page.Rows)
	}
	// Mode 1 (around own xuid) for an excluded player returns empty rows with total=2.
	ownPage, err := s.Board(16, 3, 1, 0, p1.Xuid, 10)
	if err != nil {
		t.Fatalf("Board mode 1 excluded: %v", err)
	}
	if ownPage.Total != 2 || len(ownPage.Rows) != 0 {
		t.Errorf("mode 1 for excluded player = total %d rows %d, want total 2 rows 0", ownPage.Total, len(ownPage.Rows))
	}

	// Excluding by player number survives a gamertag rename.
	s.SetBoardExclusions([]uint32{p1.Number}, nil)
	signIn(t, s, kA, "RenamedTears")
	page, err = s.Board(16, 3, 0, 1, 0, 10)
	if err != nil {
		t.Fatalf("Board after number exclusion + rename: %v", err)
	}
	if page.Total != 2 || len(page.Rows) != 2 || page.Rows[0].Name != "KASUMI" || page.Rows[1].Name != "HAYATE" {
		t.Fatalf("after number exclusion + rename: total=%d rows=%+v", page.Total, page.Rows)
	}
}

func mustCompress(t *testing.T, raw []byte) []byte {
	t.Helper()
	z, err := economy.Compress(raw)
	if err != nil {
		t.Fatalf("economy.Compress: %v", err)
	}
	return z
}

func mustDecompress(t *testing.T, z []byte, wantLen int) []byte {
	t.Helper()
	raw, err := economy.DecompressExact(z, wantLen)
	if err != nil {
		t.Fatalf("economy.DecompressExact(%d): %v", wantLen, err)
	}
	return raw
}

func TestSignInNewPlayerInitializesMigratedEconomy(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	p := signIn(t, s, kA, "KASUMI")
	st, err := s.GetEconomy(p.Number)
	if err != nil {
		t.Fatalf("GetEconomy: %v", err)
	}
	if st.Flags&wire.EconomyFlagMigrated == 0 {
		t.Errorf("Flags = %#02x, want EconomyFlagMigrated set", st.Flags)
	}
	if st.Flags&wire.EconomyFlagMigrationEligible != 0 {
		t.Errorf("Flags = %#02x, want EconomyFlagMigrationEligible unset for brand-new player", st.Flags)
	}
	if st.Flags&wire.EconomyFlagForceClearNewBadges != 0 {
		t.Errorf("Flags = %#02x, want ForceClearNewBadges unset", st.Flags)
	}
	if st.ZackCash != economy.DefaultNewCash {
		t.Errorf("ZackCash = %d, want %d", st.ZackCash, economy.DefaultNewCash)
	}
	if st.Gp0e != 10000 || st.Gp0f != 10000 {
		t.Errorf("GP = (%d, %d), want (10000, 10000)", st.Gp0e, st.Gp0f)
	}
	if st.PlaytimeSec != 0 || st.MilestoneSec != 0 || st.ResetEpoch != 0 {
		t.Errorf("counters = (%d, %d, %d), want all 0", st.PlaytimeSec, st.MilestoneSec, st.ResetEpoch)
	}
	if got := mustDecompress(t, st.OwnedZ, economy.OwnedSize); !bytes.Equal(got, economy.DefaultOwned()) {
		t.Errorf("OwnedZ did not decompress to DefaultOwned()")
	}
	if got := mustDecompress(t, st.EquipZ, economy.EquipSize); !bytes.Equal(got, economy.DefaultEquip()) {
		t.Errorf("EquipZ did not decompress to DefaultEquip()")
	}

	// Persists across reopen with JSON fields matching Spec 5.2.
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	rec := readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any)
	econ, ok := rec["economy"].(map[string]any)
	if !ok {
		t.Fatalf("players.json missing economy object: %v", rec)
	}
	if econ["migrated"] != true || econ["zack_cash"] != json.Number("10000") {
		t.Errorf("persisted economy = %v, want migrated=true, zack_cash=10000", econ)
	}

	s2 := mustOpen(t, dir)
	defer s2.Close()
	st2, err := s2.GetEconomy(p.Number)
	if err != nil {
		t.Fatalf("GetEconomy after reopen: %v", err)
	}
	if !reflect.DeepEqual(st2, st) {
		t.Errorf("GetEconomy after reopen = %+v, want %+v", st2, st)
	}
}

func TestPreRolloutPlayerMigrationAndCap(t *testing.T) {
	dir := t.TempDir()
	// Legacy players.json with no "economy" field, 10 wins in view 0x0C prop 0x2009,
	// and 24000 GP in view 0x0F prop 0x2018.
	var winsRaw [8]byte
	binary.LittleEndian.PutUint64(winsRaw[:], 10)
	var gpRaw [8]byte
	binary.LittleEndian.PutUint64(gpRaw[:], 24000)

	writeJSON(t, filepath.Join(dir, "players.json"), map[string]any{
		"last_number": 1,
		"keys":        map[string]any{hexOf(kA): 1},
		"players": map[string]any{
			"1": map[string]any{
				"number": 1,
				"xuid":   XuidBase + 1,
				"name":   "LEGACY",
				"stats": map[string]any{
					"12": map[string]any{
						"8201": map[string]any{"type": 2, "raw": hex.EncodeToString(winsRaw[:])},
					},
					"15": map[string]any{
						"8216": map[string]any{"type": 2, "raw": hex.EncodeToString(gpRaw[:])},
					},
				},
			},
		},
	})

	s := mustOpen(t, dir)
	defer s.Close()

	// Re-signing in known legacy player must not initialize Economy prematurely.
	signIn(t, s, kA, "LEGACY")

	pre, err := s.GetEconomy(1)
	if err != nil {
		t.Fatalf("GetEconomy pre-migration: %v", err)
	}
	if pre.Flags != wire.EconomyFlagMigrationEligible {
		t.Errorf("pre.Flags = %#02x, want EconomyFlagMigrationEligible", pre.Flags)
	}
	if pre.Gp0e != 10000 || pre.Gp0f != 24000 {
		t.Errorf("pre GP = (%d, %d), want (10000, 24000)", pre.Gp0e, pre.Gp0f)
	}

	customOwned := economy.DefaultOwned()
	customOwned[0x0100] = 0x55
	customOwned, err = economy.GrantLobbyBit(customOwned, 3)
	if err != nil {
		t.Fatal(err)
	}
	customEquip := economy.DefaultEquip()
	binary.BigEndian.PutUint16(customEquip[0:2], 0x0007)

	// Invalid compressed payload must be refused without consuming migration eligibility.
	if _, status, err := s.MigrateEconomy(1, wire.EconomyMigrate{
		ZackCash: 5000,
		OwnedZ:   []byte("not-zlib"),
		EquipZ:   mustCompress(t, customEquip),
	}); err != nil || status != stats.StatusRefused {
		t.Fatalf("bad MigrateEconomy = (%d, %v), want (StatusRefused, nil)", status, err)
	}

	mig := wire.EconomyMigrate{
		ZackCash:     999999,
		PlaytimeSec:  999999,
		MilestoneSec: 250000,
		OwnedZ:       mustCompress(t, customOwned),
		EquipZ:       mustCompress(t, customEquip),
	}
	got, status, err := s.MigrateEconomy(1, mig)
	if err != nil || status != stats.StatusDone {
		t.Fatalf("MigrateEconomy = (%d, %v), want (StatusDone, nil)", status, err)
	}
	// Cap for 10 wins = 25000 + 10*2000 = 45000; playtime capped at 180000; milestone clamped to playtime.
	if got.Flags != wire.EconomyFlagMigrated {
		t.Errorf("post.Flags = %#02x, want EconomyFlagMigrated", got.Flags)
	}
	if got.ZackCash != 45000 {
		t.Errorf("post.ZackCash = %d, want 45000", got.ZackCash)
	}
	if got.PlaytimeSec != 180000 || got.MilestoneSec != 180000 {
		t.Errorf("post playtime/milestone = (%d, %d), want (180000, 180000)", got.PlaytimeSec, got.MilestoneSec)
	}
	if got.Gp0f != 24000 {
		t.Errorf("post.Gp0f = %d, want 24000", got.Gp0f)
	}
	if !bytes.Equal(mustDecompress(t, got.OwnedZ, economy.OwnedSize), customOwned) {
		t.Errorf("post.OwnedZ mismatch")
	}
	if !bytes.Equal(mustDecompress(t, got.EquipZ, economy.EquipSize), customEquip) {
		t.Errorf("post.EquipZ mismatch")
	}

	// Second migration attempt returns StatusAlready without modifying state.
	got2, status2, err := s.MigrateEconomy(1, wire.EconomyMigrate{
		ZackCash: 1,
		OwnedZ:   mustCompress(t, economy.DefaultOwned()),
		EquipZ:   mustCompress(t, economy.DefaultEquip()),
	})
	if err != nil || status2 != stats.StatusAlready {
		t.Fatalf("second MigrateEconomy = (%d, %v), want (StatusAlready, nil)", status2, err)
	}
	if got2.ZackCash != 45000 {
		t.Errorf("second MigrateEconomy altered cash to %d", got2.ZackCash)
	}

	// Reopen preserves migrated state and clears migration_eligible.
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	s2 := mustOpen(t, dir)
	defer s2.Close()
	afterReopen, err := s2.GetEconomy(1)
	if err != nil {
		t.Fatal(err)
	}
	if afterReopen.Flags != wire.EconomyFlagMigrated || afterReopen.ZackCash != 45000 {
		t.Errorf("after reopen GetEconomy = %+v, want migrated cash 45000", afterReopen)
	}
}

func TestApplyWriteStrips0x2018OnViews0EAnd0F(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")

	// Seed legitimate GP on 0x0F via AdminResetPlayer to verify it remains untouched.
	gpInit := int64(12345)
	if _, err := s.AdminResetPlayer(AdminResetOpts{Number: p.Number, SetGP: &gpInit}); err != nil {
		t.Fatalf("AdminResetPlayer seed GP: %v", err)
	}

	// Case 1: mixed write containing 0x0F (0x2018=200000, 0x0005=14), 0x0E (0x2018=300000),
	// 0x0C (0x2009=1), and 0x10 (0x2018=777, NOT stripped because view != 0x0E/0x0F).
	w1 := wire.StatsWrite{
		WriteId: [16]byte{0x11},
		Xuid:    p.Xuid,
		Views: []wire.View{
			{ViewId: 0x0F, Props: []wire.Prop{i64Prop(0x2018, 0, 200000), i64Prop(0x0005, 0, 14)}},
			{ViewId: 0x0E, Props: []wire.Prop{i64Prop(0x2018, 0, 300000)}},
			{ViewId: 0x0C, Props: []wire.Prop{i64Prop(0x2009, 1, 1)}},
			{ViewId: 0x10, Props: []wire.Prop{i64Prop(0x2018, 0, 777)}},
		},
	}
	if st, err := s.ApplyWrite(p.Number, w1); st != stats.StatusDone || err != nil {
		t.Fatalf("ApplyWrite w1 = (%d, %v), want (StatusDone, nil)", st, err)
	}

	vs, err := s.AllViews(p.Xuid)
	if err != nil {
		t.Fatalf("AllViews: %v", err)
	}
	want := []wire.View{
		{ViewId: 0x0C, Props: []wire.Prop{i64Prop(0x2009, 0, 1)}},
		{ViewId: 0x0F, Props: []wire.Prop{i64Prop(0x0005, 0, 14), i64Prop(0x2018, 0, 12345)}},
		{ViewId: 0x10, Props: []wire.Prop{i64Prop(0x2018, 0, 777)}},
	}
	if !reflect.DeepEqual(vs, want) {
		t.Errorf("AllViews after stripped write =\n got  %+v\n want %+v", vs, want)
	}

	// Case 2: write whose ONLY props are 0x2018 on 0x0E and 0x0F still drains write_id cleanly.
	w2 := wire.StatsWrite{
		WriteId: [16]byte{0x22},
		Xuid:    p.Xuid,
		Views: []wire.View{
			{ViewId: 0x0E, Props: []wire.Prop{i64Prop(0x2018, 0, 999999)}},
			{ViewId: 0x0F, Props: []wire.Prop{i64Prop(0x2018, 0, 999999)}},
		},
	}
	if st, err := s.ApplyWrite(p.Number, w2); st != stats.StatusDone || err != nil {
		t.Fatalf("ApplyWrite w2 = (%d, %v), want (StatusDone, nil)", st, err)
	}
	if st, err := s.ApplyWrite(p.Number, w2); st != stats.StatusAlready || err != nil {
		t.Fatalf("repeat ApplyWrite w2 = (%d, %v), want (StatusAlready, nil)", st, err)
	}
	ec, err := s.GetEconomy(p.Number)
	if err != nil {
		t.Fatal(err)
	}
	if ec.Gp0e != 10000 || ec.Gp0f != 12345 {
		t.Errorf("GP after stripped writes = (%d, %d), want (10000, 12345)", ec.Gp0e, ec.Gp0f)
	}
}

func TestApplyMatchSettlementUpdatesGPStreakAndCash(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	p1 := signIn(t, s, kA, "KASUMI")
	p2 := signIn(t, s, kB, "HAYATE")

	// Initial MatchSnapshot defaults to 10000 GP, 0 streak.
	snap1 := s.MatchSnapshot(p1.Xuid, 1)
	if snap1 != (matches.PlayerSnapshot{Xuid: p1.Xuid, Gp: 10000, Streak: 0}) {
		t.Fatalf("initial MatchSnapshot = %+v", snap1)
	}

	sid := [8]byte{1, 2, 3, 4, 5, 6, 7, 8}
	settlement := matches.Settlement{
		Sid:      sid,
		MatchSeq: 42,
		Track:    1,
		Status:   wire.MatchStatusSettled,
		Changes: []matches.PlayerChange{
			{Xuid: p1.Xuid, OldGP: 10000, NewGP: 10150, GpDelta: 150, NewStreak: 1, Won: true, MatchSeq: 7},
			{Xuid: p2.Xuid, OldGP: 10000, NewGP: 9850, GpDelta: -150, NewStreak: 0, Won: false, MatchSeq: 19},
		},
	}

	// zackCashPct=200 -> winner cash delta = 150*200/100 = 300; new cash = 10000 + 300 = 10300.
	pushes, err := s.ApplyMatchSettlement(settlement, 200)
	if err != nil {
		t.Fatalf("ApplyMatchSettlement: %v", err)
	}
	wantPushes := []SettledPush{
		{
			Number: p1.Number,
			Xuid:   p1.Xuid,
			Msg: wire.MatchSettled{
				Sid: sid, MatchSeq: 7, Track: 1, Status: wire.MatchStatusSettled,
				NewGp: 10150, GpDelta: 150, NewCash: 10300, CashDelta: 300,
			},
		},
		{
			Number: p2.Number,
			Xuid:   p2.Xuid,
			Msg: wire.MatchSettled{
				Sid: sid, MatchSeq: 19, Track: 1, Status: wire.MatchStatusSettled,
				NewGp: 9850, GpDelta: -150, NewCash: 10000, CashDelta: 0,
			},
		},
	}
	if !reflect.DeepEqual(pushes, wantPushes) {
		t.Fatalf("pushes =\n got  %+v\n want %+v", pushes, wantPushes)
	}

	// MatchSnapshot and Board reflect updated GP & streak; track 0x0E remains untouched.
	if got := s.MatchSnapshot(p1.Xuid, 1); got != (matches.PlayerSnapshot{Xuid: p1.Xuid, Gp: 10150, Streak: 1}) {
		t.Errorf("post-match p1 snapshot = %+v", got)
	}
	if got := s.MatchSnapshot(p1.Xuid, 0); got != (matches.PlayerSnapshot{Xuid: p1.Xuid, Gp: 10000, Streak: 0}) {
		t.Errorf("post-match p1 track 0 snapshot = %+v", got)
	}
	board, err := s.Board(0x0F, 0x2018, stats.ModeFromRank, 1, p1.Xuid, 10)
	if err != nil {
		t.Fatalf("Board(0x0F, 0x2018): %v", err)
	}
	if board.Total != 2 || len(board.Rows) != 2 || board.Rows[0].Xuid != p1.Xuid || board.Rows[1].Xuid != p2.Xuid {
		t.Errorf("Board = %+v, want p1 rank 1 and p2 rank 2", board)
	}

	// Room bonus settlement uses MatchSeq=0 and respects cash clamping at MaxZackCash.
	maxCash := uint64(economy.MaxZackCash - 100)
	if _, err := s.AdminResetPlayer(AdminResetOpts{Number: p1.Number, SetCash: &maxCash}); err != nil {
		t.Fatal(err)
	}
	bonus := matches.Settlement{
		Sid:      sid,
		MatchSeq: 0,
		Track:    0,
		Status:   wire.MatchStatusSettled,
		Changes: []matches.PlayerChange{
			{Xuid: p1.Xuid, OldGP: 10000, NewGP: 10500, GpDelta: 500, NewStreak: 0, Won: true, MatchSeq: 0},
		},
	}
	bPushes, err := s.ApplyMatchSettlement(bonus, 150)
	if err != nil {
		t.Fatalf("ApplyMatchSettlement bonus: %v", err)
	}
	if len(bPushes) != 1 || bPushes[0].Msg.MatchSeq != 0 || bPushes[0].Msg.Track != 0 ||
		bPushes[0].Msg.NewCash != economy.MaxZackCash || bPushes[0].Msg.CashDelta != 100 {
		t.Errorf("bonus push = %+v, want MatchSeq=0 Track=0 NewCash=%d CashDelta=100", bPushes, economy.MaxZackCash)
	}

	// Failed save rolls back ALL participants atomically.
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if _, err := s.ApplyMatchSettlement(matches.Settlement{
		Sid: sid, MatchSeq: 43, Track: 1, Status: wire.MatchStatusSettled,
		Changes: []matches.PlayerChange{
			{Xuid: p1.Xuid, OldGP: 10150, NewGP: 10250, GpDelta: 100, NewStreak: 2, Won: true, MatchSeq: 8},
			{Xuid: p2.Xuid, OldGP: 9850, NewGP: 9750, GpDelta: -100, NewStreak: 0, Won: false, MatchSeq: 20},
		},
	}, 100); err == nil {
		t.Fatalf("ApplyMatchSettlement succeeded through directory tmp")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	if got := s.MatchSnapshot(p1.Xuid, 1); got.Gp != 10150 || got.Streak != 1 {
		t.Errorf("p1 after failed save = %+v, want GP 10150 streak 1", got)
	}
	if got := s.MatchSnapshot(p2.Xuid, 1); got.Gp != 9850 {
		t.Errorf("p2 after failed save = %+v, want GP 9850", got)
	}
	ec1, _ := s.GetEconomy(p1.Number)
	if ec1.ZackCash != economy.MaxZackCash || ec1.Gp0e != 10500 || ec1.Gp0f != 10150 {
		t.Errorf("ec1 after rollback check = %+v", ec1)
	}
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	sReopen := mustOpen(t, dir)
	defer sReopen.Close()
	ec1Reopen, err := sReopen.GetEconomy(p1.Number)
	if err != nil || !reflect.DeepEqual(ec1Reopen, ec1) {
		t.Errorf("ec1 after reopen = (%+v, %v), want %+v", ec1Reopen, err, ec1)
	}
}

func TestClaimPromoWithEconomy(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")

	// Stage 1 popup cash claim (+10000 cash -> 20000 total).
	st, newlyClaimed, err := s.ClaimPromoWithEconomy(p.Number, "holiday-2026:popup", 10000, 0)
	if err != nil || !newlyClaimed {
		t.Fatalf("popup ClaimPromoWithEconomy = (%v, %v), want newlyClaimed=true, err=nil", newlyClaimed, err)
	}
	if st.ZackCash != 20000 {
		t.Errorf("ZackCash after popup claim = %d, want 20000", st.ZackCash)
	}

	// Stage 2 lobby claim sets Winter Wonderland bit 8.
	st, newlyClaimed, err = s.ClaimPromoWithEconomy(p.Number, "holiday-2026:lobby", 0, 8)
	if err != nil || !newlyClaimed {
		t.Fatalf("lobby ClaimPromoWithEconomy = (%v, %v), want newlyClaimed=true, err=nil", newlyClaimed, err)
	}
	mask, err := s.OwnedLobbiesMask(p.Number)
	if err != nil {
		t.Fatalf("OwnedLobbiesMask: %v", err)
	}
	if mask != 1<<8 {
		t.Errorf("OwnedLobbiesMask = %#x, want %#x", mask, uint32(1<<8))
	}
	owned := mustDecompress(t, st.OwnedZ, economy.OwnedSize)
	if gotMask, err := economy.LobbyMask(owned); err != nil || gotMask != 1<<8 {
		t.Errorf("returned OwnedZ LobbyMask = (%#x, %v), want %#x", gotMask, err, uint32(1<<8))
	}

	// Repeat claim is idempotent and does not write to disk or double-credit.
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	st2, newlyClaimed2, err := s.ClaimPromoWithEconomy(p.Number, "holiday-2026:popup", 10000, 0)
	if err != nil || newlyClaimed2 {
		t.Fatalf("repeat ClaimPromoWithEconomy = (%v, %v), want (false, nil)", newlyClaimed2, err)
	}
	if st2.ZackCash != 20000 {
		t.Errorf("repeat claim altered ZackCash to %d", st2.ZackCash)
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}

	claimed, err := s.ClaimedPromos(p.Number)
	if err != nil || !reflect.DeepEqual(claimed, []string{"holiday-2026:popup", "holiday-2026:lobby"}) {
		t.Errorf("ClaimedPromos = (%v, %v)", claimed, err)
	}
}

func TestAdminResetPlayerWipesShopAndBlocksActivePromos(t *testing.T) {
	dir := t.TempDir()
	// Seed player #431 with 164078 GP on 0x0F, 15000 GP on 0x0E, 500000 cash, win streaks,
	// unlocked lobbies/items, and an earlier claimed promo.
	owned := economy.DefaultOwned()
	owned, _ = economy.GrantLobbyBit(owned, 8)
	owned[0x0100] = 0xFF
	equip := economy.DefaultEquip()
	binary.BigEndian.PutUint16(equip[0:2], 0x0003)

	var gp0eRaw, gp0fRaw [8]byte
	binary.LittleEndian.PutUint64(gp0eRaw[:], 15000)
	binary.LittleEndian.PutUint64(gp0fRaw[:], 164078)

	writeJSON(t, filepath.Join(dir, "players.json"), map[string]any{
		"last_number": 431,
		"keys":        map[string]any{hexOf(kA): 431},
		"players": map[string]any{
			"431": map[string]any{
				"number":         431,
				"xuid":           XuidBase + 431,
				"name":           "Tears",
				"claimed_promos": []string{"launch-2025:popup", "holiday-2026:popup"},
				"stats": map[string]any{
					"14": map[string]any{
						"8216": map[string]any{"type": 2, "raw": hex.EncodeToString(gp0eRaw[:])},
					},
					"15": map[string]any{
						"8216": map[string]any{"type": 2, "raw": hex.EncodeToString(gp0fRaw[:])},
						"5":    map[string]any{"type": 1, "raw": "0300000000000000"},
					},
				},
				"economy": map[string]any{
					"migrated":      true,
					"reset_epoch":   0,
					"zack_cash":     500000,
					"playtime_sec":  72000,
					"milestone_sec": 36000,
					"win_streak_0e": 4,
					"win_streak_0f": 9,
					"owned_z":       base64.StdEncoding.EncodeToString(mustCompress(t, owned)),
					"equip_z":       base64.StdEncoding.EncodeToString(mustCompress(t, equip)),
				},
			},
		},
	})

	s := mustOpen(t, dir)
	defer s.Close()

	gpReset := int64(10000)
	cashReset := uint64(0)
	res, err := s.AdminResetPlayer(AdminResetOpts{
		Number:               431,
		SetGP:                &gpReset,
		SetCash:              &cashReset,
		WipeShop:             true,
		ActivePromoClaimKeys: []string{"holiday-2026:popup", "holiday-2026:lobby"},
	})
	if err != nil {
		t.Fatalf("AdminResetPlayer: %v", err)
	}
	if res.Gp0f != 10000 || res.Gp0e != 10000 {
		t.Errorf("InspectResult GP = (%d, %d), want (10000, 10000)", res.Gp0e, res.Gp0f)
	}
	if res.ZackCash != 0 || !res.Migrated || res.ResetEpoch != 1 || !res.ForceClearNewBadges {
		t.Errorf("InspectResult economy = %+v", res)
	}
	if res.PlaytimeSec != 0 || res.MilestoneSec != 0 || res.WinStreak0e != 0 || res.WinStreak0f != 0 || res.OwnedLobbiesMask != 0 {
		t.Errorf("InspectResult counters = %+v, want all zero", res)
	}
	wantPromos := []string{"launch-2025:popup", "holiday-2026:popup", "holiday-2026:lobby"}
	if !reflect.DeepEqual(res.ClaimedPromos, wantPromos) {
		t.Errorf("ClaimedPromos = %v, want %v", res.ClaimedPromos, wantPromos)
	}

	// InspectPlayer matches and economy state carries default blobs + ForceClearNewBadges.
	insp, err := s.InspectPlayer(431)
	if err != nil {
		t.Fatalf("InspectPlayer: %v", err)
	}
	if !reflect.DeepEqual(insp, res) {
		t.Errorf("InspectPlayer = %+v, want %+v", insp, res)
	}
	ec, err := s.GetEconomy(431)
	if err != nil {
		t.Fatal(err)
	}
	wantFlags := uint8(wire.EconomyFlagMigrated | wire.EconomyFlagForceClearNewBadges)
	if ec.Flags != wantFlags || ec.ResetEpoch != 1 {
		t.Errorf("GetEconomy flags/epoch = (%#02x, %d), want (%#02x, 1)", ec.Flags, ec.ResetEpoch, wantFlags)
	}
	if !bytes.Equal(mustDecompress(t, ec.OwnedZ, economy.OwnedSize), economy.DefaultOwned()) {
		t.Errorf("reset OwnedZ did not revert to DefaultOwned()")
	}
	if !bytes.Equal(mustDecompress(t, ec.EquipZ, economy.EquipSize), economy.DefaultEquip()) {
		t.Errorf("reset EquipZ did not revert to DefaultEquip()")
	}

	// Unrelated stats on view 0x0F (prop 5) are preserved.
	views, err := s.ReadViews(XuidBase+431, []uint32{0x0F})
	if err != nil || len(views) != 1 || len(views[0].Props) != 2 {
		t.Errorf("ReadViews(0x0F) = (%+v, %v), want prop 5 + prop 0x2018", views, err)
	}

	// Performing a subsequent economy action clears ForceClearNewBadges while keeping ResetEpoch monotonic.
	starterOwned, err := economy.GrantLobbyBit(economy.DefaultOwned(), 1)
	if err != nil {
		t.Fatal(err)
	}
	afterBuy, stBuy, err := s.ApplyBuy(431, wire.EconomyBuy{Cost: 0, IsFreeStarter: 1, OwnedZ: mustCompress(t, starterOwned)})
	if err != nil || stBuy != stats.StatusDone {
		t.Fatalf("ApplyBuy starter after reset = (%d, %v)", stBuy, err)
	}
	if afterBuy.Flags != wire.EconomyFlagMigrated || afterBuy.ResetEpoch != 1 {
		t.Errorf("after starter buy flags/epoch = (%#02x, %d), want (%#02x, 1)", afterBuy.Flags, afterBuy.ResetEpoch, wire.EconomyFlagMigrated)
	}

	// Reopening players.json verifies all reset fields pass validate(&d).
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	sReopen := mustOpen(t, dir)
	defer sReopen.Close()
	inspReopen, err := sReopen.InspectPlayer(431)
	if err != nil || inspReopen.ResetEpoch != 1 || inspReopen.OwnedLobbiesMask != 1<<1 || !reflect.DeepEqual(inspReopen.ClaimedPromos, wantPromos) {
		t.Errorf("InspectPlayer after reopen = (%+v, %v)", inspReopen, err)
	}
}

func TestEconomyBuyMilestoneEquipAndPlaytime(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")

	// Buy normal item (-4000 cash -> 6000 left).
	owned1 := economy.DefaultOwned()
	owned1[0x0100] |= 0x03
	st, status, err := s.ApplyBuy(p.Number, wire.EconomyBuy{
		Cost:   4000,
		OwnedZ: mustCompress(t, owned1),
	})
	if err != nil || status != stats.StatusDone || st.ZackCash != 6000 {
		t.Fatalf("ApplyBuy normal = (%+v, %d, %v), want cash 6000", st, status, err)
	}

	// Overspend is refused and leaves balance/owned intact.
	ownedBad := append([]byte(nil), owned1...)
	ownedBad[0x0100] |= 0x04
	if _, status, err := s.ApplyBuy(p.Number, wire.EconomyBuy{
		Cost:   6001,
		OwnedZ: mustCompress(t, ownedBad),
	}); err != nil || status != stats.StatusRefused {
		t.Fatalf("ApplyBuy overspend = (%d, %v), want StatusRefused", status, err)
	}

	// Playtime accumulation and milestone claim.
	if err := s.AddPlaytime(p.Number, 4000); err != nil {
		t.Fatalf("AddPlaytime: %v", err)
	}
	ownedMs := append([]byte(nil), owned1...)
	ownedMs[0x0200] |= 0x01
	thresholds := []uint64{3600, 10800}
	st, status, err = s.ApplyMilestone(p.Number, wire.EconomyMilestone{OwnedZ: mustCompress(t, ownedMs)}, thresholds)
	if err != nil || status != stats.StatusDone || st.MilestoneSec != 3600 || st.PlaytimeSec != 4000 {
		t.Fatalf("ApplyMilestone = (%+v, %d, %v)", st, status, err)
	}
	// Repeat milestone before crossing 10800 is refused.
	if _, status, err := s.ApplyMilestone(p.Number, wire.EconomyMilestone{OwnedZ: mustCompress(t, ownedMs)}, thresholds); err != nil || status != stats.StatusRefused {
		t.Fatalf("repeat ApplyMilestone = (%d, %v), want StatusRefused", status, err)
	}

	// UpdateEquip persists custom equip blob and rejects bad zlib.
	customEquip := economy.DefaultEquip()
	binary.BigEndian.PutUint16(customEquip[0:2], 0x0012)
	if status, err := s.UpdateEquip(p.Number, mustCompress(t, customEquip)); err != nil || status != stats.StatusDone {
		t.Fatalf("UpdateEquip = (%d, %v), want StatusDone", status, err)
	}
	if status, err := s.UpdateEquip(p.Number, []byte("bad")); err != nil || status != stats.StatusRefused {
		t.Fatalf("bad UpdateEquip = (%d, %v), want StatusRefused", status, err)
	}
	ec, err := s.GetEconomy(p.Number)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(mustDecompress(t, ec.EquipZ, economy.EquipSize), customEquip) {
		t.Errorf("EquipZ not updated")
	}

	// Rollback on failed save for ApplyBuy / UpdateEquip; AddPlaytime saves nothing itself.
	ownedRollback := append([]byte(nil), ownedMs...)
	ownedRollback[0x0100] |= 0x04
	equipRollback := economy.DefaultEquip()
	binary.BigEndian.PutUint16(equipRollback[0:2], 0x0015)

	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if _, _, err := s.ApplyBuy(p.Number, wire.EconomyBuy{Cost: 1000, OwnedZ: mustCompress(t, ownedRollback)}); err == nil {
		t.Fatal("ApplyBuy succeeded through dir tmp")
	}
	if _, err := s.UpdateEquip(p.Number, mustCompress(t, equipRollback)); err == nil {
		t.Fatal("UpdateEquip succeeded through dir tmp")
	}
	if err := s.AddPlaytime(p.Number, 500); err != nil {
		t.Fatalf("AddPlaytime through dir tmp: %v", err)
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	ecAfter, _ := s.GetEconomy(p.Number)
	if ecAfter.ZackCash != 6000 || ecAfter.PlaytimeSec != 4500 {
		t.Errorf("state changed after failed save: %+v", ecAfter)
	}
	if !bytes.Equal(mustDecompress(t, ecAfter.EquipZ, economy.EquipSize), customEquip) {
		t.Errorf("EquipZ mutated after failed save")
	}
}

func TestEdgeCasesPreRolloutClosedAndRollback(t *testing.T) {
	dir := t.TempDir()
	writeJSON(t, filepath.Join(dir, "players.json"), map[string]any{
		"last_number": 2,
		"keys":        map[string]any{hexOf(kA): 1, hexOf(kB): 2},
		"players": map[string]any{
			"1": map[string]any{"number": 1, "xuid": XuidBase + 1, "name": "PRE1"},
			"2": map[string]any{"number": 2, "xuid": XuidBase + 2, "name": "PRE2"},
		},
	})
	s := mustOpen(t, dir)

	// Pre-rollout player: MatchSettlement updates GP while preserving MigrationEligible and cash=0.
	pushes, err := s.ApplyMatchSettlement(matches.Settlement{
		Sid: [8]byte{9}, MatchSeq: 5, Track: 1, Status: wire.MatchStatusSettled,
		Changes: []matches.PlayerChange{
			{Xuid: XuidBase + 1, OldGP: 10000, NewGP: 10100, GpDelta: 100, NewStreak: 1, Won: true},
			{Xuid: XuidBase + 2, OldGP: 10000, NewGP: 9900, GpDelta: -100, NewStreak: 0, Won: false},
		},
	}, 200)
	if err != nil {
		t.Fatalf("ApplyMatchSettlement pre-rollout: %v", err)
	}
	if pushes[0].Msg.NewGp != 10100 || pushes[0].Msg.NewCash != 0 || pushes[0].Msg.CashDelta != 0 || pushes[0].Msg.MatchSeq != 5 {
		t.Errorf("pre-rollout push = %+v", pushes[0])
	}
	ec1, err := s.GetEconomy(1)
	if err != nil || ec1.Flags != wire.EconomyFlagMigrationEligible || ec1.Gp0f != 10100 {
		t.Errorf("GetEconomy pre-rollout after match = (%+v, %v)", ec1, err)
	}

	// Pre-rollout ClaimPromoWithEconomy refuses cash/lobby grant with ErrEconomyNotReady without marking claimed.
	if _, _, err := s.ClaimPromoWithEconomy(1, "holiday-2026:popup", 10000, 0); !errors.Is(err, ErrEconomyNotReady) {
		t.Errorf("ClaimPromoWithEconomy on nil economy = %v, want ErrEconomyNotReady", err)
	}
	if claimed, _ := s.ClaimedPromos(1); len(claimed) != 0 {
		t.Errorf("ClaimedPromos mutated on ErrEconomyNotReady: %v", claimed)
	}

	// AdminResetPlayer -gp only on pre-rollout player keeps MigrationEligible and does not create 0x0E.
	gp10k := int64(10000)
	insp, err := s.AdminResetPlayer(AdminResetOpts{Number: 1, SetGP: &gp10k})
	if err != nil {
		t.Fatalf("AdminResetPlayer gp-only: %v", err)
	}
	if insp.HasEconomy || insp.Gp0f != 10000 || insp.Gp0e != 10000 {
		t.Errorf("InspectResult gp-only = %+v", insp)
	}

	// ClaimPromoWithEconomy rollback on save failure reverts both ClaimedPromos and cash/lobby.
	if _, status, err := s.MigrateEconomy(1, wire.EconomyMigrate{
		ZackCash: 5000,
		OwnedZ:   mustCompress(t, economy.DefaultOwned()),
		EquipZ:   mustCompress(t, economy.DefaultEquip()),
	}); err != nil || status != stats.StatusDone {
		t.Fatalf("MigrateEconomy: (%d, %v)", status, err)
	}
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if _, _, err := s.ClaimPromoWithEconomy(1, "rollback:promo", 10000, 8); err == nil {
		t.Fatal("ClaimPromoWithEconomy succeeded through dir tmp")
	}
	if _, err := s.AdminResetPlayer(AdminResetOpts{Number: 1, SetGP: &gp10k, WipeShop: true, ActivePromoClaimKeys: []string{"k"}}); err == nil {
		t.Fatal("AdminResetPlayer succeeded through dir tmp")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	if claimed, _ := s.ClaimedPromos(1); len(claimed) != 0 {
		t.Errorf("ClaimedPromos changed on rollback: %v", claimed)
	}
	if mask, _ := s.OwnedLobbiesMask(1); mask != 0 {
		t.Errorf("OwnedLobbiesMask changed on rollback: %#x", mask)
	}
	if ec, _ := s.GetEconomy(1); ec.ZackCash != 5000 || ec.ResetEpoch != 0 {
		t.Errorf("Economy changed on rollback: %+v", ec)
	}

	// Closed store errors on all new methods.
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	if _, err := s.GetEconomy(1); !errors.Is(err, ErrClosed) {
		t.Errorf("GetEconomy after Close = %v", err)
	}
	if _, _, err := s.MigrateEconomy(1, wire.EconomyMigrate{}); !errors.Is(err, ErrClosed) {
		t.Errorf("MigrateEconomy after Close = %v", err)
	}
	if _, err := s.ApplyMatchSettlement(matches.Settlement{}, 100); !errors.Is(err, ErrClosed) {
		t.Errorf("ApplyMatchSettlement after Close = %v", err)
	}
	if _, _, err := s.ApplyBuy(1, wire.EconomyBuy{}); !errors.Is(err, ErrClosed) {
		t.Errorf("ApplyBuy after Close = %v", err)
	}
	if _, _, err := s.ApplyMilestone(1, wire.EconomyMilestone{}, nil); !errors.Is(err, ErrClosed) {
		t.Errorf("ApplyMilestone after Close = %v", err)
	}
	if _, err := s.UpdateEquip(1, nil); !errors.Is(err, ErrClosed) {
		t.Errorf("UpdateEquip after Close = %v", err)
	}
	if err := s.AddPlaytime(1, 10); !errors.Is(err, ErrClosed) {
		t.Errorf("AddPlaytime after Close = %v", err)
	}
	if _, err := s.OwnedLobbiesMask(1); !errors.Is(err, ErrClosed) {
		t.Errorf("OwnedLobbiesMask after Close = %v", err)
	}
	if _, _, err := s.ClaimPromoWithEconomy(1, "k", 0, 0); !errors.Is(err, ErrClosed) {
		t.Errorf("ClaimPromoWithEconomy after Close = %v", err)
	}
	if _, err := s.AdminResetPlayer(AdminResetOpts{Number: 1}); !errors.Is(err, ErrClosed) {
		t.Errorf("AdminResetPlayer after Close = %v", err)
	}
	if _, err := s.InspectPlayer(1); !errors.Is(err, ErrClosed) {
		t.Errorf("InspectPlayer after Close = %v", err)
	}
}

func TestOpenRejectsCorruptEconomyRecords(t *testing.T) {
	validOwned := base64.StdEncoding.EncodeToString(mustCompress(t, economy.DefaultOwned()))
	validEquip := base64.StdEncoding.EncodeToString(mustCompress(t, economy.DefaultEquip()))
	bomb := base64.StdEncoding.EncodeToString(mustCompress(t, make([]byte, 1<<20)))
	shortOwned := base64.StdEncoding.EncodeToString(mustCompress(t, make([]byte, economy.OwnedSize-1)))

	cases := []struct {
		name   string
		econ   string
		needle string
	}{
		{"cash above max", fmt.Sprintf(`{"migrated":true,"zack_cash":%d,"owned_z":%q,"equip_z":%q}`, economy.MaxZackCash+1, validOwned, validEquip), "zack_cash"},
		{"owned_z bad base64", fmt.Sprintf(`{"migrated":true,"zack_cash":0,"owned_z":"!!!","equip_z":%q}`, validEquip), "owned_z"},
		{"owned_z bomb", fmt.Sprintf(`{"migrated":true,"zack_cash":0,"owned_z":%q,"equip_z":%q}`, bomb, validEquip), "owned_z"},
		{"owned_z wrong len", fmt.Sprintf(`{"migrated":true,"zack_cash":0,"owned_z":%q,"equip_z":%q}`, shortOwned, validEquip), "owned_z"},
		{"equip_z bad zlib", fmt.Sprintf(`{"migrated":true,"zack_cash":0,"owned_z":%q,"equip_z":"AAAA"}`, validOwned), "equip_z"},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			dir := t.TempDir()
			path := filepath.Join(dir, "players.json")
			content := rec1(`"economy":` + tc.econ)
			if err := os.WriteFile(path, []byte(content), 0o600); err != nil {
				t.Fatal(err)
			}
			s, err := Open(dir, fixedNow)
			if err == nil {
				s.Close()
				t.Fatalf("Open accepted corrupt economy %s", tc.name)
			}
			if !errors.Is(err, ErrCorrupt) || !strings.Contains(err.Error(), tc.needle) {
				t.Errorf("Open error = %v, want ErrCorrupt naming %q", err, tc.needle)
			}
		})
	}
}

func TestApplyMigrationBlocks(t *testing.T) {
	dir := t.TempDir()
	// Seed two pre-rollout players with no "economy" field (matching pre-0.4.24 players.json).
	path := filepath.Join(dir, "players.json")
	seed := `{
  "last_number": 2,
  "keys": {
    "` + hex.EncodeToString(kA[:]) + `": 1,
    "` + hex.EncodeToString(kB[:]) + `": 2
  },
  "players": {
    "1": {
      "number": 1,
      "xuid": 2533274790395905,
      "name": "Tears",
      "stats": {
        "14": {"8216": {"type": 2, "raw": "92b6020000000000"}},
        "15": {"8216": {"type": 2, "raw": "92b6020000000000"}}
      }
    },
    "2": {
      "number": 2,
      "xuid": 2533274790395906,
      "name": "KASUMI",
      "stats": {
        "15": {"8216": {"type": 2, "raw": "50c3000000000000"}}
      }
    }
  }
}`
	if err := os.WriteFile(path, []byte(seed), 0o600); err != nil {
		t.Fatal(err)
	}

	s := mustOpen(t, dir)
	defer s.Close()

	// Blocking player 1 (and unknown player 999) initializes only player 1 with 0 cash,
	// default shop/equip, DefaultGP (10,000), reset_epoch=1, force_clear_new_badges=true,
	// and claims active promos.
	if err := s.ApplyMigrationBlocks([]uint32{1, 999, 1}, []string{"holiday-2026:popup", "holiday-2026:lobby"}); err != nil {
		t.Fatalf("ApplyMigrationBlocks: %v", err)
	}

	st1, err := s.GetEconomy(1)
	if err != nil {
		t.Fatalf("GetEconomy(1): %v", err)
	}
	wantFlags := wire.EconomyFlagMigrated | wire.EconomyFlagForceClearNewBadges
	if st1.Flags != wantFlags || st1.ResetEpoch != 1 || st1.ZackCash != 0 || st1.PlaytimeSec != 0 || st1.MilestoneSec != 0 ||
		st1.Gp0e != DefaultGP || st1.Gp0f != DefaultGP {
		t.Fatalf("blocked player 1 state = %+v, want flags=%#x epoch=1 cash=0 gp=%d", st1, wantFlags, DefaultGP)
	}
	owned1, err := economy.DecompressExact(st1.OwnedZ, economy.OwnedSize)
	if err != nil || !bytes.Equal(owned1, economy.DefaultOwned()) {
		t.Fatalf("blocked player 1 owned != DefaultOwned (err=%v)", err)
	}
	equip1, err := economy.DecompressExact(st1.EquipZ, economy.EquipSize)
	if err != nil || !bytes.Equal(equip1, economy.DefaultEquip()) {
		t.Fatalf("blocked player 1 equip != DefaultEquip (err=%v)", err)
	}
	claimed1, err := s.ClaimedPromos(1)
	if err != nil || len(claimed1) != 2 || claimed1[0] != "holiday-2026:popup" || claimed1[1] != "holiday-2026:lobby" {
		t.Fatalf("blocked player 1 claimed_promos = %v (err=%v)", claimed1, err)
	}

	// Attempting to migrate player 1's local save is rejected as already migrated and keeps cash=0.
	cheatedOwned := economy.DefaultOwned()
	cheatedOwned[0x10] = 0xFF
	stMig, status, err := s.MigrateEconomy(1, wire.EconomyMigrate{
		ZackCash:    999_999,
		PlaytimeSec: 50000,
		OwnedZ:      mustCompress(t, cheatedOwned),
		EquipZ:      mustCompress(t, economy.DefaultEquip()),
	})
	if err != nil || status != stats.StatusAlready || stMig.ZackCash != 0 {
		t.Fatalf("MigrateEconomy(1) = (%+v, status=%d, err=%v), want StatusAlready & cash=0", stMig, status, err)
	}

	// Player 2 (not blocked) remains eligible to migrate normally.
	st2, err := s.GetEconomy(2)
	if err != nil || st2.Flags != wire.EconomyFlagMigrationEligible {
		t.Fatalf("unblocked player 2 state = (%+v, %v), want MigrationEligible", st2, err)
	}

	// Legitimate post-rollout cash and GP earned by player 1 are NOT re-wiped on a subsequent startup.
	earned := uint64(4200)
	earnedGP := int64(14500)
	if _, err := s.AdminResetPlayer(AdminResetOpts{Number: 1, SetCash: &earned, SetGP: &earnedGP}); err != nil {
		t.Fatal(err)
	}
	if err := s.ApplyMigrationBlocks([]uint32{1}, []string{"later-promo:popup"}); err != nil {
		t.Fatalf("second ApplyMigrationBlocks: %v", err)
	}
	if st1After, err := s.GetEconomy(1); err != nil || st1After.ZackCash != 4200 || st1After.Gp0f != 14500 || st1After.ResetEpoch != 1 {
		t.Fatalf("re-running ApplyMigrationBlocks altered migrated player: %+v (%v)", st1After, err)
	}
	if claimedAfter, _ := s.ClaimedPromos(1); len(claimedAfter) != 2 {
		t.Fatalf("re-running ApplyMigrationBlocks added promos to already-migrated player: %v", claimedAfter)
	}

	// Reopening from disk preserves player 1's blocked/migrated state.
	s.Close()
	if err := s.ApplyMigrationBlocks([]uint32{2}, nil); !errors.Is(err, ErrClosed) {
		t.Fatalf("ApplyMigrationBlocks after Close = %v, want ErrClosed", err)
	}
	s2 := mustOpen(t, dir)
	defer s2.Close()

	// Save failure rolls back in-memory state cleanly.
	tmp := filepath.Join(dir, tmpName)
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := s2.ApplyMigrationBlocks([]uint32{2}, []string{"p:popup"}); err == nil {
		t.Fatal("ApplyMigrationBlocks succeeded through dir tmp")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	if st2After, err := s2.GetEconomy(2); err != nil || st2After.Flags != wire.EconomyFlagMigrationEligible || st2After.Gp0f != 50000 {
		t.Fatalf("player 2 state changed after rollback: %+v (%v)", st2After, err)
	}
	if claimed2, _ := s2.ClaimedPromos(2); len(claimed2) != 0 {
		t.Fatalf("player 2 claimed_promos changed after rollback: %v", claimed2)
	}
}

func TestCashBonusExclusions(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	p1 := signIn(t, s, kA, "Tears")
	p2 := signIn(t, s, kB, "KASUMI")

	s.SetCashBonusExclusions([]uint32{p1.Number})
	if !s.CashBonusExcluded(p1.Number) || s.CashBonusExcluded(p2.Number) {
		t.Fatalf("CashBonusExcluded = (p1=%v, p2=%v), want (true, false)", s.CashBonusExcluded(p1.Number), s.CashBonusExcluded(p2.Number))
	}

	// Both players gain +1000 GP under a 200% (2x) cash promo:
	// excluded p1 gets 1x (+1000 cash), non-excluded p2 gets 2x (+2000 cash).
	pushes, err := s.ApplyMatchSettlement(matches.Settlement{
		Sid:      [8]byte{1},
		MatchSeq: 1,
		Track:    1,
		Status:   wire.MatchStatusSettled,
		Changes: []matches.PlayerChange{
			{Xuid: p1.Xuid, OldGP: DefaultGP, NewGP: DefaultGP + 1000, GpDelta: 1000, NewStreak: 1, Won: true, MatchSeq: 1},
			{Xuid: p2.Xuid, OldGP: DefaultGP, NewGP: DefaultGP + 1000, GpDelta: 1000, NewStreak: 1, Won: true, MatchSeq: 1},
		},
	}, 200)
	if err != nil {
		t.Fatalf("ApplyMatchSettlement: %v", err)
	}
	if len(pushes) != 2 {
		t.Fatalf("len(pushes) = %d, want 2", len(pushes))
	}
	if pushes[0].Msg.CashDelta != 1000 || pushes[0].Msg.NewCash != economy.DefaultNewCash+1000 {
		t.Errorf("excluded player 1 cash push = %+v, want CashDelta=1000 NewCash=%d", pushes[0].Msg, economy.DefaultNewCash+1000)
	}
	if pushes[1].Msg.CashDelta != 2000 || pushes[1].Msg.NewCash != economy.DefaultNewCash+2000 {
		t.Errorf("non-excluded player 2 cash push = %+v, want CashDelta=2000 NewCash=%d", pushes[1].Msg, economy.DefaultNewCash+2000)
	}
}

func TestBoardAggregateWorldRankings(t *testing.T) {
	dir := t.TempDir()
	fixedNow := time.Date(2026, 12, 11, 15, 30, 0, 0, time.UTC)
	s, err := Open(dir, func() time.Time { return fixedNow })
	if err != nil {
		t.Fatalf("Open: %v", err)
	}
	defer s.Close()

	wantFT := fixedNow.Unix()*10_000_000 + fileTimeEpochOffset

	propOf := func(props []wire.Prop, pid uint16) (int64, bool) {
		for _, p := range props {
			if p.PropId == pid && p.Type == stats.Int64 {
				return int64(binary.LittleEndian.Uint64(p.Raw[:])), true
			}
		}
		return 0, false
	}

	// Empty store: still returns Total=1, Rank=1, all 46 character columns 0, and rating=FILETIME.
	emptyPage, err := s.Board(0x12, 0x2047, stats.ModeAround, 0, XuidBase+1, 10)
	if err != nil {
		t.Fatalf("Board empty 0x12: %v", err)
	}
	if emptyPage.ViewId != 0x12 || emptyPage.RatingProp != 0x2047 || emptyPage.Total != 1 || len(emptyPage.Rows) != 1 {
		t.Fatalf("empty 0x12 page = %+v, want Total=1 len(Rows)=1", emptyPage)
	}
	if emptyPage.Rows[0].Rank != 1 || len(emptyPage.Rows[0].Props) != 47 {
		t.Fatalf("empty 0x12 row = rank %d props %d, want rank 1 props 47", emptyPage.Rows[0].Rank, len(emptyPage.Rows[0].Props))
	}
	if gotFT, ok := propOf(emptyPage.Rows[0].Props, 0x2047); !ok || gotFT != wantFT {
		t.Fatalf("empty 0x12 FILETIME = (%d, %v), want (%d, true)", gotFT, ok, wantFT)
	}
	if v, ok := propOf(emptyPage.Rows[0].Props, 0x2019); !ok || v != 0 {
		t.Fatalf("empty 0x12 prop 0x2019 = (%d, %v), want (0, true)", v, ok)
	}

	// Sign in three players: p1 (active), p2 (active), p3 (hidden from boards).
	p1 := signIn(t, s, kA, "KASUMI")
	p2 := signIn(t, s, kB, "RYU")
	p3 := signIn(t, s, kC, "HIDDEN")
	s.SetBoardExclusions([]uint32{p3.Number}, nil)

	i64Prop := func(pid uint16, op uint8, v int64) wire.Prop {
		var raw [8]byte
		binary.LittleEndian.PutUint64(raw[:], uint64(v))
		return wire.Prop{PropId: pid, Op: op, Type: stats.Int64, Raw: raw}
	}

	// Write per-player character stats to all 4 source views (0x18 World, 0x16 JP, 0x17 NA, 0x19 EU).
	// Include 0x2047 (player XUID) as the retail game does, to verify it is NOT summed.
	write := func(num uint32, xuid uint64, id byte, views ...wire.View) {
		t.Helper()
		var wid [16]byte
		wid[0] = id
		st, err := s.ApplyWrite(num, wire.StatsWrite{WriteId: wid, Xuid: xuid, Views: views})
		if err != nil || st != stats.StatusDone {
			t.Fatalf("ApplyWrite(%d): status=%d err=%v", num, st, err)
		}
	}
	write(p1.Number, p1.Xuid, 1,
		wire.View{ViewId: 0x18, Props: []wire.Prop{
			i64Prop(0x2019, stats.OpSum, 10),
			i64Prop(0x201A, stats.OpSum, 7),
			i64Prop(0x2046, stats.OpSum, 3),
			i64Prop(0x2047, stats.OpSet, int64(p1.Xuid)),
		}},
		wire.View{ViewId: 0x17, Props: []wire.Prop{
			i64Prop(0x2019, stats.OpSum, 10),
			i64Prop(0x201A, stats.OpSum, 7),
			i64Prop(0x2047, stats.OpSet, int64(p1.Xuid)),
		}},
	)
	write(p2.Number, p2.Xuid, 2,
		wire.View{ViewId: 0x18, Props: []wire.Prop{
			i64Prop(0x2019, stats.OpSum, 5),
			i64Prop(0x201A, stats.OpSum, 2),
			i64Prop(0x2047, stats.OpSet, int64(p2.Xuid)),
		}},
		wire.View{ViewId: 0x16, Props: []wire.Prop{
			i64Prop(0x2019, stats.OpSum, 4),
			i64Prop(0x2047, stats.OpSet, int64(p2.Xuid)),
		}},
		wire.View{ViewId: 0x19, Props: []wire.Prop{
			i64Prop(0x2046, stats.OpSum, 9),
			i64Prop(0x2047, stats.OpSet, int64(p2.Xuid)),
		}},
	)
	// Hidden player p3 writes huge numbers that must be excluded.
	write(p3.Number, p3.Xuid, 3,
		wire.View{ViewId: 0x18, Props: []wire.Prop{
			i64Prop(0x2019, stats.OpSum, 99999),
			i64Prop(0x2047, stats.OpSet, int64(p3.Xuid)),
		}},
	)

	// Verify all 4 aggregate mappings: 0x12<-0x18, 0x13<-0x16, 0x14<-0x17, 0x15<-0x19.
	cases := []struct {
		view uint32
		mode uint8
		rank uint32
		want map[uint16]int64
	}{
		{0x12, stats.ModeAround, 0, map[uint16]int64{0x2019: 15, 0x201A: 9, 0x2046: 3, 0x2047: wantFT}},
		{0x12, stats.ModeFromRank, 1, map[uint16]int64{0x2019: 15, 0x201A: 9, 0x2046: 3, 0x2047: wantFT}},
		{0x13, stats.ModeFromRank, 0, map[uint16]int64{0x2019: 4, 0x201A: 0, 0x2047: wantFT}},
		{0x14, stats.ModeAround, 0, map[uint16]int64{0x2019: 10, 0x201A: 7, 0x2047: wantFT}},
		{0x15, stats.ModeAround, 0, map[uint16]int64{0x2046: 9, 0x2019: 0, 0x2047: wantFT}},
	}
	for _, tc := range cases {
		pg, err := s.Board(tc.view, 0x2047, tc.mode, tc.rank, p1.Xuid, 10)
		if err != nil {
			t.Fatalf("Board(0x%02x): %v", tc.view, err)
		}
		if pg.Total != 1 || len(pg.Rows) != 1 || pg.Rows[0].Rank != 1 {
			t.Fatalf("Board(0x%02x) = Total %d Rows %d", tc.view, pg.Total, len(pg.Rows))
		}
		for pid, want := range tc.want {
			if got, ok := propOf(pg.Rows[0].Props, pid); !ok || got != want {
				t.Errorf("Board(0x%02x) prop 0x%04x = (%d, %v), want (%d, true)", tc.view, pid, got, ok, want)
			}
		}
	}

	// Past end (startRank > 1) and invalid rows/mode return Total=1 with empty rows.
	if pg, err := s.Board(0x12, 0x2047, stats.ModeFromRank, 2, 0, 10); err != nil || pg.Total != 1 || len(pg.Rows) != 0 {
		t.Errorf("startRank 2 = (%+v, %v), want Total=1 empty rows", pg, err)
	}
	if pg, err := s.Board(0x12, 0x2047, stats.ModeFromRank, 1, 0, 0); err != nil || pg.Total != 1 || len(pg.Rows) != 0 {
		t.Errorf("rows 0 = (%+v, %v), want Total=1 empty rows", pg, err)
	}
	// Wrong rating prop does not aggregate.
	if pg, err := s.Board(0x12, 0x2018, stats.ModeFromRank, 1, 0, 10); err != nil || pg.Total != 0 || len(pg.Rows) != 0 {
		t.Errorf("wrong rating = (%+v, %v), want Total=0 empty rows", pg, err)
	}
}

func makeKeyN(n int) (k [32]byte) {
	k[0] = 0x77
	k[1] = byte(n)
	k[2] = byte(n >> 8)
	k[3] = byte(n >> 16)
	return
}

func TestUniqueGamertagsCaseInsensitive(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	p1 := signIn(t, s, kA, "Kasumi")
	// Lookup helpers
	if got, ok := s.PlayerByNumber(p1.Number); !ok || got != p1 {
		t.Fatalf("PlayerByNumber(%d) = (%+v, %v), want (%+v, true)", p1.Number, got, ok, p1)
	}
	if got, ok := s.PlayerByKey(kA); !ok || got != p1 {
		t.Fatalf("PlayerByKey(kA) = (%+v, %v), want (%+v, true)", got, ok, p1)
	}
	if got, ok := s.PlayerByName("KASUMI"); !ok || got != p1 {
		t.Fatalf("PlayerByName(KASUMI) = (%+v, %v), want (%+v, true)", got, ok, p1)
	}
	if _, ok := s.PlayerByKey(kB); ok {
		t.Errorf("PlayerByKey(kB) = true for unknown key, want false")
	}

	// Different key cannot claim same name in any casing or with surrounding spaces.
	for _, dup := range []string{"Kasumi", "KASUMI", "kasumi", "  kAsUmI  "} {
		if _, err := s.SignIn(kB, dup); !errors.Is(err, ErrNameTaken) {
			t.Errorf("SignIn(kB, %q) = %v, want ErrNameTaken", dup, err)
		}
	}
	if s.Known(kB) || s.Players() != 1 {
		t.Errorf("refused duplicate mutated store: Known(kB)=%v Players=%d", s.Known(kB), s.Players())
	}

	// Owner can change casing of their own gamertag.
	p1Upper := signIn(t, s, kA, "KASUMI")
	if p1Upper.Number != p1.Number || p1Upper.Name != "KASUMI" {
		t.Fatalf("owner recase = %+v, want number %d KASUMI", p1Upper, p1.Number)
	}

	// Existing player kB cannot rename onto kA's gamertag.
	p2 := signIn(t, s, kB, "Hayate")
	if _, err := s.SignIn(kB, "kasumi"); !errors.Is(err, ErrNameTaken) {
		t.Errorf("existing key rename to taken name = %v, want ErrNameTaken", err)
	}
	if got, ok := s.PlayerByNumber(p2.Number); !ok || got.Name != "Hayate" {
		t.Errorf("refused rename changed kB record: (%+v, %v)", got, ok)
	}

	// Failed save on rename rolls back nameOwners as well as record.Name.
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if _, err := s.SignIn(kA, "Ayane"); err == nil {
		t.Fatalf("rename saved through directory")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	if got, ok := s.PlayerByName("KASUMI"); !ok || got.Number != p1.Number {
		t.Errorf("after failed rename, KASUMI owner = (%+v, %v), want p1", got, ok)
	}
	if _, ok := s.PlayerByName("AYANE"); ok {
		t.Errorf("after failed rename, AYANE was claimed")
	}
}

func TestDuplicateUpgradeMigrationOldestWins(t *testing.T) {
	dir := t.TempDir()
	// Pre-rollout players.json with three accounts sharing "Kasumi" in different cases.
	// Player 1 is oldest (lowest Number), players 2 and 5 are newer duplicates.
	// Player 3 has a blocked name (fails names.Check), player 4 has same normalized name? No, separate valid name.
	writeJSON(t, filepath.Join(dir, "players.json"), map[string]any{
		"last_number": 5,
		"keys": map[string]any{
			hexOf(kA): 5,
			hexOf(kB): 1,
			hexOf(kC): 2,
		},
		"players": map[string]any{
			"1": map[string]any{"number": 1, "xuid": XuidBase + 1, "name": "Kasumi"},
			"2": map[string]any{"number": 2, "xuid": XuidBase + 2, "name": "KASUMI"},
			"5": map[string]any{"number": 5, "xuid": XuidBase + 5, "name": "kasumi"},
		},
	})

	s := mustOpen(t, dir)
	defer s.Close()

	// Lowest Number (1) owns "kasumi".
	if got, ok := s.PlayerByName("kasumi"); !ok || got.Number != 1 {
		t.Fatalf("PlayerByName(kasumi) = (%+v, %v), want number 1", got, ok)
	}
	// Newer duplicates keep their stored Name untouched on disk/memory until they rename.
	if got, ok := s.PlayerByNumber(2); !ok || got.Name != "KASUMI" {
		t.Fatalf("PlayerByNumber(2) = (%+v, %v), want KASUMI untouched", got, ok)
	}
	if got, ok := s.PlayerByNumber(5); !ok || got.Name != "kasumi" {
		t.Fatalf("PlayerByNumber(5) = (%+v, %v), want kasumi untouched", got, ok)
	}

	// Oldest (kB -> 1) signs in cleanly with "Kasumi" or "KASUMI".
	wantPlayer(t, signIn(t, s, kB, "KASUMI"), 1, "KASUMI")

	// Newer duplicates (kC -> 2, kA -> 5) are refused with ErrNameTaken when using "kasumi".
	if _, err := s.SignIn(kC, "KASUMI"); !errors.Is(err, ErrNameTaken) {
		t.Errorf("newer duplicate #2 SignIn(KASUMI) = %v, want ErrNameTaken", err)
	}
	if _, err := s.SignIn(kA, "kasumi"); !errors.Is(err, ErrNameTaken) {
		t.Errorf("newer duplicate #5 SignIn(kasumi) = %v, want ErrNameTaken", err)
	}

	// Newer duplicate #2 picks a new name; oldest #1 MUST keep ownership of "kasumi".
	wantPlayer(t, signIn(t, s, kC, "Hayate"), 2, "Hayate")
	if got, ok := s.PlayerByName("kasumi"); !ok || got.Number != 1 {
		t.Fatalf("after duplicate #2 renamed, PlayerByName(kasumi) = (%+v, %v), want 1", got, ok)
	}
	if got, ok := s.PlayerByName("hayate"); !ok || got.Number != 2 {
		t.Fatalf("PlayerByName(hayate) = (%+v, %v), want 2", got, ok)
	}

	// Once #1 renames away, #5 can now claim "kasumi".
	wantPlayer(t, signIn(t, s, kB, "Ayane"), 1, "Ayane")
	wantPlayer(t, signIn(t, s, kA, "kasumi"), 5, "kasumi")
	if got, ok := s.PlayerByName("kasumi"); !ok || got.Number != 5 {
		t.Fatalf("after #1 released and #5 signed in, PlayerByName(kasumi) = (%+v, %v), want 5", got, ok)
	}
}

func TestProbeExemptFromUniquenessAndSearch(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)

	p1 := signIn(t, s, kA, "PROBE")
	p2 := signIn(t, s, kB, "probe")
	p3 := signIn(t, s, kC, "Probe")
	p4 := signIn(t, s, kD, "ProGamer")

	if p1.Number == p2.Number || p2.Number == p3.Number {
		t.Fatalf("PROBE keys collided: %d, %d, %d", p1.Number, p2.Number, p3.Number)
	}
	if _, ok := s.PlayerByName("PROBE"); ok {
		t.Errorf("PlayerByName(PROBE) = true, want false")
	}
	if out, err := s.SendFriendRequestByName(p4.Number, "PROBE"); err != nil || out.Status != wire.FriendActionStatusNotFound {
		t.Errorf("SendFriendRequestByName(PROBE) = (%+v, %v), want StatusNotFound", out, err)
	}
	hits := s.SearchPlayers(p4.Number, "Pro", nil)
	for _, h := range hits {
		if strings.EqualFold(h.Name, ProbeName) {
			t.Errorf("SearchPlayers returned PROBE account: %+v", h)
		}
	}

	// Reopen preserves PROBE exemption.
	s.Close()
	s = mustOpen(t, dir)
	defer s.Close()
	p5 := signIn(t, s, makeKeyN(99), "PROBE")
	if p5.Number == 0 {
		t.Fatalf("PROBE sign-in after reopen failed")
	}
	if _, ok := s.PlayerByName("probe"); ok {
		t.Errorf("after reopen PlayerByName(probe) = true, want false")
	}
}

func TestFriendsGraphLifecycleAndCaps(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)

	pA := signIn(t, s, kA, "Alpha")
	pB := signIn(t, s, kB, "Bravo")
	pC := signIn(t, s, kC, "Charlie")

	// Self / NotFound checks
	if out, err := s.SendFriendRequest(pA.Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusSelf {
		t.Fatalf("self request = (%+v, %v), want StatusSelf", out, err)
	}
	if out, err := s.SendFriendRequest(pA.Number, 9999); err != nil || out.Status != wire.FriendActionStatusNotFound {
		t.Fatalf("missing target request = (%+v, %v), want StatusNotFound", out, err)
	}
	if out, err := s.SendFriendRequestByName(pA.Number, "NoSuchPlayer"); err != nil || out.Status != wire.FriendActionStatusNotFound {
		t.Fatalf("missing name request = (%+v, %v), want StatusNotFound", out, err)
	}

	// Send by name (case-insensitive)
	out, err := s.SendFriendRequestByName(pA.Number, "bravo")
	if err != nil || out.Status != wire.FriendActionStatusOk || out.TargetNumber != pB.Number || out.TargetName != "Bravo" || out.PeerEvent != wire.FriendEventReqReceived {
		t.Fatalf("SendFriendRequestByName = (%+v, %v)", out, err)
	}
	// Duplicate outgoing returns AlreadyRequested
	if out, err := s.SendFriendRequest(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusAlreadyRequested {
		t.Fatalf("duplicate request = (%+v, %v), want AlreadyRequested", out, err)
	}

	// Cancel request
	if out, err := s.CancelFriendRequest(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusOk || out.PeerEvent != wire.FriendEventReqCancelled {
		t.Fatalf("CancelFriendRequest = (%+v, %v)", out, err)
	}
	if out, err := s.CancelFriendRequest(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusGone {
		t.Fatalf("second CancelFriendRequest = (%+v, %v), want Gone", out, err)
	}

	// Send again & Decline
	if out, err := s.SendFriendRequest(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusOk {
		t.Fatalf("re-send = (%+v, %v)", out, err)
	}
	if out, err := s.DeclineFriendRequest(pB.Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusOk || out.PeerEvent != wire.FriendEventReqDeclined {
		t.Fatalf("DeclineFriendRequest = (%+v, %v)", out, err)
	}
	if out, err := s.DeclineFriendRequest(pB.Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusGone {
		t.Fatalf("second DeclineFriendRequest = (%+v, %v), want Gone", out, err)
	}

	// Send & Accept
	if out, err := s.SendFriendRequest(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusOk {
		t.Fatalf("send for accept = (%+v, %v)", out, err)
	}
	if out, err := s.AcceptFriendRequest(pB.Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusOk || out.PeerEvent != wire.FriendEventReqAccepted {
		t.Fatalf("AcceptFriendRequest = (%+v, %v)", out, err)
	}
	if out, err := s.AcceptFriendRequest(pB.Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusGone {
		t.Fatalf("second AcceptFriendRequest = (%+v, %v), want Gone", out, err)
	}
	if out, err := s.SendFriendRequest(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusAlreadyFriend {
		t.Fatalf("request to existing friend = (%+v, %v), want AlreadyFriend", out, err)
	}

	// Verify FriendsOf & FriendNumbers
	frA, inA, outA, _, ok := s.FriendsOf(pA.Number)
	if !ok || len(frA) != 1 || frA[0] != pB || len(inA) != 0 || len(outA) != 0 {
		t.Fatalf("FriendsOf(A) = (%+v, %+v, %+v, %v)", frA, inA, outA, ok)
	}
	numsA := s.FriendNumbers(pA.Number)
	if !reflect.DeepEqual(numsA, []uint32{pB.Number}) {
		t.Fatalf("FriendNumbers(A) = %v, want [%d]", numsA, pB.Number)
	}

	// DeclineAllRequests
	if out, err := s.SendFriendRequest(pC.Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusOk {
		t.Fatalf("C->A send = (%+v, %v)", out, err)
	}
	declined, err := s.DeclineAllRequests(pA.Number)
	if err != nil || !reflect.DeepEqual(declined, []uint32{pC.Number}) {
		t.Fatalf("DeclineAllRequests = (%v, %v), want [%d]", declined, err, pC.Number)
	}
	if _, _, outC, _, _ := s.FriendsOf(pC.Number); len(outC) != 0 {
		t.Fatalf("C outgoing not cleared after DeclineAll: %+v", outC)
	}

	// RemoveFriend
	if out, err := s.RemoveFriend(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusOk || out.PeerEvent != wire.FriendEventFriendRemoved {
		t.Fatalf("RemoveFriend = (%+v, %v)", out, err)
	}
	if out, err := s.RemoveFriend(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusGone {
		t.Fatalf("second RemoveFriend = (%+v, %v), want Gone", out, err)
	}

	// Caps: MaxPendingRequests = 50 (outgoing cap on pA, incoming cap on pB)
	var pool []Player
	for i := 0; i < 110; i++ {
		pool = append(pool, signIn(t, s, makeKeyN(1000+i), fmt.Sprintf("User%03d", i)))
	}
	for i := 0; i < MaxPendingRequests; i++ {
		if out, err := s.SendFriendRequest(pA.Number, pool[i].Number); err != nil || out.Status != wire.FriendActionStatusOk {
			t.Fatalf("outgoing #%d = (%+v, %v)", i, out, err)
		}
	}
	if out, err := s.SendFriendRequest(pA.Number, pool[MaxPendingRequests].Number); err != nil || out.Status != wire.FriendActionStatusTooManyPending {
		t.Fatalf("51st outgoing = (%+v, %v), want TooManyPending", out, err)
	}
	// Cancel all 50 outgoing from pA
	for i := 0; i < MaxPendingRequests; i++ {
		if out, err := s.CancelFriendRequest(pA.Number, pool[i].Number); err != nil || out.Status != wire.FriendActionStatusOk {
			t.Fatalf("cancel #%d = (%+v, %v)", i, out, err)
		}
	}
	// Target incoming cap = 50 on pB
	for i := 0; i < MaxPendingRequests; i++ {
		if out, err := s.SendFriendRequest(pool[i].Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusOk {
			t.Fatalf("incoming to B #%d = (%+v, %v)", i, out, err)
		}
	}
	if out, err := s.SendFriendRequest(pool[MaxPendingRequests].Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusTooManyPending {
		t.Fatalf("51st incoming to B = (%+v, %v), want TooManyPending", out, err)
	}
	if declined, err := s.DeclineAllRequests(pB.Number); err != nil || len(declined) != MaxPendingRequests {
		t.Fatalf("DeclineAllRequests(B) = (%d, %v), want %d", len(declined), err, MaxPendingRequests)
	}

	// Fill pA to 98 friends, then send 5 incoming requests (pool[98..102]) and call AcceptAllRequests -> accepts 2, remaining 3.
	for i := 0; i < MaxFriends-2; i++ {
		if out, err := s.SendFriendRequest(pool[i].Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusOk {
			t.Fatalf("req %d->A = (%+v, %v)", i, out, err)
		}
		if out, err := s.AcceptFriendRequest(pA.Number, pool[i].Number); err != nil || out.Status != wire.FriendActionStatusOk {
			t.Fatalf("accept %d = (%+v, %v)", i, out, err)
		}
	}
	for i := MaxFriends - 2; i < MaxFriends+3; i++ {
		if out, err := s.SendFriendRequest(pool[i].Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusOk {
			t.Fatalf("extra req %d->A = (%+v, %v)", i, out, err)
		}
	}
	accepted, remaining, err := s.AcceptAllRequests(pA.Number)
	if err != nil {
		t.Fatalf("AcceptAllRequests: %v", err)
	}
	if len(accepted) != 2 || remaining != 3 {
		t.Fatalf("AcceptAllRequests = (accepted=%d, remaining=%d), want (2, 3)", len(accepted), remaining)
	}
	if len(s.FriendNumbers(pA.Number)) != MaxFriends {
		t.Fatalf("A friend count = %d, want %d", len(s.FriendNumbers(pA.Number)), MaxFriends)
	}
	// ListFull on sender pA, TargetFull when someone sends to full pA.
	if out, err := s.SendFriendRequest(pA.Number, pC.Number); err != nil || out.Status != wire.FriendActionStatusListFull {
		t.Fatalf("full sender request = (%+v, %v), want ListFull", out, err)
	}
	if out, err := s.SendFriendRequest(pC.Number, pA.Number); err != nil || out.Status != wire.FriendActionStatusTargetFull {
		t.Fatalf("request to full target = (%+v, %v), want TargetFull", out, err)
	}

	// Persistence across Close + Open
	s.Close()
	s = mustOpen(t, dir)
	if len(s.FriendNumbers(pA.Number)) != MaxFriends {
		t.Fatalf("after reopen A friend count = %d, want %d", len(s.FriendNumbers(pA.Number)), MaxFriends)
	}
	_, inAfter, _, _, ok := s.FriendsOf(pA.Number)
	if !ok || len(inAfter) != 3 {
		t.Fatalf("after reopen A incoming = %d, want 3", len(inAfter))
	}
	s.Close()

	// Repair on Open: inject dangling player number, duplicate entries, self-ref, asymmetric friend, asymmetric request, and RoomJoinPolicy > 1.
	m := readFile(t, dir)
	players := m["players"].(map[string]any)
	recB := players[fmt.Sprint(pB.Number)].(map[string]any)
	recC := players[fmt.Sprint(pC.Number)].(map[string]any)
	// pB claims dangling 999999, self, and unilateral friend pC (pC does NOT list pB), plus duplicate.
	recB["friends"] = []any{999999, pB.Number, pC.Number, pC.Number}
	recB["outgoing_requests"] = []any{999999, pB.Number, pC.Number} // pC has no matching incoming
	recB["room_join_policy"] = 7                                    // out of range -> clamped to 0
	recC["friends"] = []any{}
	recC["incoming_requests"] = []any{}
	writeJSON(t, filepath.Join(dir, "players.json"), m)

	s = mustOpen(t, dir)
	defer s.Close()
	frB, inB, outB, privB, ok := s.FriendsOf(pB.Number)
	if !ok {
		t.Fatalf("FriendsOf(B) ok=false after repair")
	}
	if len(frB) != 0 || len(inB) != 0 || len(outB) != 0 {
		t.Errorf("repaired B graph not clean: friends=%+v in=%+v out=%+v", frB, inB, outB)
	}
	if privB.RoomJoinPolicy != 0 {
		t.Errorf("repaired B RoomJoinPolicy = %d, want 0", privB.RoomJoinPolicy)
	}
}

func TestMutualRequestAutoAccepts(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	pA := signIn(t, s, kA, "Kasumi")
	pB := signIn(t, s, kB, "Ayane")

	if out, err := s.SendFriendRequest(pA.Number, pB.Number); err != nil || out.Status != wire.FriendActionStatusOk || out.PeerEvent != wire.FriendEventReqReceived {
		t.Fatalf("A->B send = (%+v, %v)", out, err)
	}
	// B sends request to A -> auto-accepts!
	out, err := s.SendFriendRequest(pB.Number, pA.Number)
	if err != nil {
		t.Fatalf("B->A mutual send err: %v", err)
	}
	if out.Status != wire.FriendActionStatusAutoAccepted || out.TargetNumber != pA.Number || out.TargetName != "Kasumi" || out.PeerEvent != wire.FriendEventReqAccepted {
		t.Fatalf("B->A mutual send = %+v, want StatusAutoAccepted + FriendEventReqAccepted", out)
	}

	frA, inA, outA, _, _ := s.FriendsOf(pA.Number)
	frB, inB, outB, _, _ := s.FriendsOf(pB.Number)
	if len(frA) != 1 || frA[0] != pB || len(inA) != 0 || len(outA) != 0 {
		t.Errorf("A after mutual auto-accept = (%+v, %+v, %+v)", frA, inA, outA)
	}
	if len(frB) != 1 || frB[0] != pA || len(inB) != 0 || len(outB) != 0 {
		t.Errorf("B after mutual auto-accept = (%+v, %+v, %+v)", frB, inB, outB)
	}
}

func TestRenameUpdatesOwnerAndKeepsFriends(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	pA := signIn(t, s, kA, "Kasumi")
	pB := signIn(t, s, kB, "Hayate")

	if _, err := s.SendFriendRequest(pA.Number, pB.Number); err != nil {
		t.Fatal(err)
	}
	if _, err := s.AcceptFriendRequest(pB.Number, pA.Number); err != nil {
		t.Fatal(err)
	}

	// Rename pA from Kasumi -> Kokoro
	pARenamed := signIn(t, s, kA, "Kokoro")
	if pARenamed.Number != pA.Number || pARenamed.Name != "Kokoro" {
		t.Fatalf("renamed = %+v", pARenamed)
	}
	if _, ok := s.PlayerByName("Kasumi"); ok {
		t.Errorf("old name Kasumi still owned after rename")
	}
	if got, ok := s.PlayerByName("kokoro"); !ok || got.Number != pA.Number {
		t.Errorf("new name kokoro = (%+v, %v), want pA", got, ok)
	}

	// New player kC can now claim "Kasumi"
	pC := signIn(t, s, kC, "Kasumi")
	if got, ok := s.PlayerByName("Kasumi"); !ok || got.Number != pC.Number {
		t.Errorf("reclaimed Kasumi = (%+v, %v), want pC", got, ok)
	}

	// pB's friends list still points to pA (by Number), with updated Name "Kokoro"
	frB, _, _, _, ok := s.FriendsOf(pB.Number)
	if !ok || len(frB) != 1 || frB[0].Number != pA.Number || frB[0].Name != "Kokoro" {
		t.Errorf("B's friends after A renamed = %+v, want [pA Kokoro]", frB)
	}
}

func TestSearchPlayersPrefixAndRelations(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()

	self := signIn(t, s, kA, "KaSelf")
	exact := signIn(t, s, kB, "Ka")
	frOnline := signIn(t, s, kC, "Kasumi")
	outOffline := signIn(t, s, kD, "Kage")
	inOnline := signIn(t, s, makeKeyN(10), "Kana")
	noneOnline := signIn(t, s, makeKeyN(11), "Kaito")
	noneOffline := signIn(t, s, makeKeyN(12), "Kairi")
	// Blocked name must be excluded from SearchPlayers
	_ = signIn(t, s, makeKeyN(13), "KaFgtTest")

	// Set up relations with self:
	// frOnline -> Friend
	_, _ = s.SendFriendRequest(self.Number, frOnline.Number)
	_, _ = s.AcceptFriendRequest(frOnline.Number, self.Number)
	// outOffline -> Outgoing
	_, _ = s.SendFriendRequest(self.Number, outOffline.Number)
	// inOnline -> Incoming
	_, _ = s.SendFriendRequest(inOnline.Number, self.Number)

	// Empty / whitespace prefix returns empty
	if hits := s.SearchPlayers(self.Number, "   ", nil); len(hits) != 0 {
		t.Fatalf("empty prefix hits = %+v, want empty", hits)
	}

	onlineSet := map[uint32]bool{
		frOnline.Number:   true,
		inOnline.Number:   true,
		noneOnline.Number: true,
	}
	hits := s.SearchPlayers(self.Number, "  kA ", func(n uint32) bool { return onlineSet[n] })

	// Expected order:
	// 1. exact match ("Ka", offline, None)
	// 2..4. online alphabetical: "Kaito" (None), "Kana" (Incoming), "Kasumi" (Friend)
	// 5..6. offline alphabetical: "Kage" (Outgoing), "Kairi" (None)
	want := []SearchHit{
		{Number: exact.Number, Name: "Ka", Relation: wire.FriendRelationNone},
		{Number: noneOnline.Number, Name: "Kaito", Relation: wire.FriendRelationNone},
		{Number: inOnline.Number, Name: "Kana", Relation: wire.FriendRelationIncoming},
		{Number: frOnline.Number, Name: "Kasumi", Relation: wire.FriendRelationFriend},
		{Number: outOffline.Number, Name: "Kage", Relation: wire.FriendRelationOutgoing},
		{Number: noneOffline.Number, Name: "Kairi", Relation: wire.FriendRelationNone},
	}
	if !reflect.DeepEqual(hits, want) {
		t.Fatalf("SearchPlayers(kA) =\n%+v\nwant:\n%+v", hits, want)
	}

	// Cap at MaxSearchResults = 20
	for i := 0; i < 25; i++ {
		signIn(t, s, makeKeyN(500+i), fmt.Sprintf("Zeta%02d", i))
	}
	zHits := s.SearchPlayers(self.Number, "zeta", nil)
	if len(zHits) != MaxSearchResults {
		t.Fatalf("SearchPlayers(zeta) returned %d hits, want %d", len(zHits), MaxSearchResults)
	}
}

func TestPrivacyPersistence(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	p := signIn(t, s, kA, "Kasumi")

	// Default privacy is open & visible, and omitted from players.json
	got, ok := s.Privacy(p.Number)
	if !ok || got != (PrivacyOptions{AppearOffline: false, RoomJoinPolicy: 0}) {
		t.Fatalf("default Privacy = (%+v, %v)", got, ok)
	}
	rec := readFile(t, dir)["players"].(map[string]any)["1"].(map[string]any)
	for _, field := range []string{"friends", "incoming_requests", "outgoing_requests", "appear_offline", "room_join_policy"} {
		if _, has := rec[field]; has {
			t.Errorf("default record wrote omitempty field %q: %v", field, rec)
		}
	}

	// Invalid RoomJoinPolicy > 1 is rejected
	if err := s.SetPrivacy(p.Number, PrivacyOptions{AppearOffline: true, RoomJoinPolicy: 2}); err == nil {
		t.Fatalf("SetPrivacy accepted RoomJoinPolicy=2")
	}

	// Set valid privacy options
	want := PrivacyOptions{AppearOffline: true, RoomJoinPolicy: 1}
	if err := s.SetPrivacy(p.Number, want); err != nil {
		t.Fatalf("SetPrivacy: %v", err)
	}
	if got, ok := s.Privacy(p.Number); !ok || got != want {
		t.Fatalf("Privacy after set = (%+v, %v), want (%+v, true)", got, ok, want)
	}

	// Persist across Close + Open
	s.Close()
	s = mustOpen(t, dir)
	defer s.Close()
	if got, ok := s.Privacy(p.Number); !ok || got != want {
		t.Fatalf("Privacy after reopen = (%+v, %v), want (%+v, true)", got, ok, want)
	}
	_, _, _, priv, ok := s.FriendsOf(p.Number)
	if !ok || priv != want {
		t.Fatalf("FriendsOf privacy after reopen = (%+v, %v), want (%+v, true)", priv, ok, want)
	}
}

func TestClaimPromoPresent(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	p := signIn(t, s, kA, "KASUMI")
	pSilent := signIn(t, s, kB, "AYANE")

	// 1. Invalid lobby bit diff rejected with ErrInvalidEconomy without mutating state.
	badOwned, err := economy.GrantLobbyBit(economy.DefaultOwned(), 8)
	if err != nil {
		t.Fatal(err)
	}
	badOwned[0x0050] |= 0x01
	badZ := mustCompress(t, badOwned)
	if _, _, err := s.ClaimPromoPresent(p.Number, "holiday-gift-2026:present", badZ); !errors.Is(err, ErrInvalidEconomy) {
		t.Fatalf("ClaimPromoPresent(lobby bit) = %v, want ErrInvalidEconomy", err)
	}
	if claimed, _ := s.ClaimedPromos(p.Number); len(claimed) != 0 {
		t.Fatalf("failed ClaimPromoPresent recorded claim: %v", claimed)
	}

	// Corrupt zlib and oversize blob rejected with ErrInvalidEconomy.
	if _, _, err := s.ClaimPromoPresent(p.Number, "holiday-gift-2026:present", []byte("not-zlib")); !errors.Is(err, ErrInvalidEconomy) {
		t.Fatalf("ClaimPromoPresent(bad zlib) = %v, want ErrInvalidEconomy", err)
	}
	if _, _, err := s.ClaimPromoPresent(p.Number, "holiday-gift-2026:present", make([]byte, wire.MaxEconomyBlob+1)); !errors.Is(err, ErrInvalidEconomy) {
		t.Fatalf("ClaimPromoPresent(oversize) = %v, want ErrInvalidEconomy", err)
	}

	// 2. Valid avatar diff commits OwnedZ + claimKey atomically.
	goodOwned := economy.DefaultOwned()
	goodOwned[0x0003] |= 1 << 2 // first human avatar bit
	goodOwned[0x0060] |= 0x01   // variant bit
	goodOwned[0x1022] |= 0x0F   // starter clothing bits
	goodZ := mustCompress(t, goodOwned)

	st, newlyClaimed, err := s.ClaimPromoPresent(p.Number, "holiday-gift-2026:present", goodZ)
	if err != nil || !newlyClaimed {
		t.Fatalf("ClaimPromoPresent(valid) = (newly=%v, err=%v), want (true, nil)", newlyClaimed, err)
	}
	gotOwned := mustDecompress(t, st.OwnedZ, economy.OwnedSize)
	if !bytes.Equal(gotOwned, goodOwned) {
		t.Fatal("ClaimPromoPresent returned OwnedZ does not match committed diff")
	}

	// 3. Idempotent re-claim does not touch disk or re-validate.
	tmp := filepath.Join(dir, "players.json.tmp")
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	st2, newlyClaimed2, err := s.ClaimPromoPresent(p.Number, "holiday-gift-2026:present", badZ)
	if err != nil || newlyClaimed2 {
		t.Fatalf("repeat ClaimPromoPresent = (newly=%v, err=%v), want (false, nil)", newlyClaimed2, err)
	}
	if !bytes.Equal(mustDecompress(t, st2.OwnedZ, economy.OwnedSize), goodOwned) {
		t.Fatal("repeat ClaimPromoPresent mutated OwnedZ")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}

	// 4. Silent claim (empty ownedZ) records claimKey without mutating OwnedZ.
	origSilent, err := s.GetEconomy(pSilent.Number)
	if err != nil {
		t.Fatal(err)
	}
	// Verify save failure rolls back both ClaimedPromos and Economy.OwnedZ.
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if _, _, err := s.ClaimPromoPresent(pSilent.Number, "holiday-gift-2026:present", goodZ); err == nil {
		t.Fatal("ClaimPromoPresent succeeded despite players.json.tmp directory")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	if claimed, _ := s.ClaimedPromos(pSilent.Number); len(claimed) != 0 {
		t.Fatalf("rollback failed: ClaimedPromos = %v, want empty", claimed)
	}
	afterRollback, err := s.GetEconomy(pSilent.Number)
	if err != nil || !bytes.Equal(afterRollback.OwnedZ, origSilent.OwnedZ) {
		t.Fatalf("rollback failed: OwnedZ mutated (err=%v)", err)
	}

	stSilent, newlySilent, err := s.ClaimPromoPresent(pSilent.Number, "holiday-gift-2026:present", nil)
	if err != nil || !newlySilent {
		t.Fatalf("silent ClaimPromoPresent = (newly=%v, err=%v), want (true, nil)", newlySilent, err)
	}
	if !bytes.Equal(stSilent.OwnedZ, origSilent.OwnedZ) {
		t.Fatal("silent ClaimPromoPresent altered OwnedZ")
	}
	if claimed, _ := s.ClaimedPromos(pSilent.Number); !reflect.DeepEqual(claimed, []string{"holiday-gift-2026:present"}) {
		t.Fatalf("silent ClaimedPromos = %v", claimed)
	}

	// 5. Errors: empty key, unknown player.
	if _, _, err := s.ClaimPromoPresent(p.Number, "", nil); !errors.Is(err, ErrPromoKey) {
		t.Fatalf("ClaimPromoPresent(empty key) = %v, want ErrPromoKey", err)
	}
	if _, _, err := s.ClaimPromoPresent(999, "holiday-gift-2026:present", nil); !errors.Is(err, ErrNotFound) {
		t.Fatalf("ClaimPromoPresent(unknown) = %v, want ErrNotFound", err)
	}

	// 6. Unready economy (pre-rollout nil Economy) rejected with ErrEconomyNotReady.
	dirLegacy := t.TempDir()
	writeJSON(t, filepath.Join(dirLegacy, "players.json"), map[string]any{
		"last_number": 1,
		"keys":        map[string]any{hexOf(kA): 1},
		"players": map[string]any{
			"1": map[string]any{
				"number": 1,
				"xuid":   XuidBase + 1,
				"name":   "LEGACY",
			},
		},
	})
	sLegacy := mustOpen(t, dirLegacy)
	defer sLegacy.Close()
	if _, _, err := sLegacy.ClaimPromoPresent(1, "holiday-gift-2026:present", goodZ); !errors.Is(err, ErrEconomyNotReady) {
		t.Fatalf("ClaimPromoPresent(nil economy) = %v, want ErrEconomyNotReady", err)
	}
	if _, _, err := sLegacy.ClaimPromoPresent(1, "holiday-gift-2026:present", nil); !errors.Is(err, ErrEconomyNotReady) {
		t.Fatalf("ClaimPromoPresent(nil economy, silent) = %v, want ErrEconomyNotReady", err)
	}
	if claimed, _ := sLegacy.ClaimedPromos(1); len(claimed) != 0 {
		t.Fatalf("nil-economy ClaimPromoPresent recorded claim: %v", claimed)
	}

	// 7. Closed store returns ErrClosed.
	sLegacy.Close()
	if _, _, err := sLegacy.ClaimPromoPresent(1, "holiday-gift-2026:present", nil); !errors.Is(err, ErrClosed) {
		t.Fatalf("ClaimPromoPresent(closed) = %v, want ErrClosed", err)
	}
}

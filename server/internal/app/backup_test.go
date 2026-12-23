package app

import (
	"bytes"
	"encoding/json"
	"errors"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"

	"d4ro/internal/store"
)

// The program keeps a backup at start, before it changes anything itself, and
// asks for the daily one every minute; without players.json it starts only
// when it is new or told to.
func TestBackupsAtStartAndTick(t *testing.T) {
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	st := Defaults()
	st.ListenTcp, st.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	st.DataDir, st.KeyFile = filepath.Join(dir, "data"), filepath.Join(dir, "server.key")
	players := filepath.Join(st.DataDir, "players.json")
	count := func() int {
		t.Helper()
		es, err := os.ReadDir(filepath.Join(st.DataDir, "backups"))
		if err != nil && !errors.Is(err, os.ErrNotExist) {
			t.Fatal(err)
		}
		return len(es)
	}
	start := func() *Running {
		t.Helper()
		var log bytes.Buffer
		r, err := Start(st, &log)
		if err != nil {
			t.Fatal(err)
		}
		t.Cleanup(r.Close)
		if strings.Contains(log.String(), "error ") {
			t.Fatalf("log:\n%s", log.String())
		}
		return r
	}

	r := start()
	p, err := r.st.SignIn([32]byte{7}, "KASUMI")
	if err != nil {
		t.Fatal(err)
	}
	if n := count(); n != 0 {
		t.Fatalf("%d backups on a new server, want 0", n)
	}
	r.tick()
	if n := count(); n != 1 {
		t.Fatalf("%d backups after the first tick with a player, want 1", n)
	}
	r.Close()

	// The start keeps the file as the last run left it, not as its own first
	// change makes it. A name holds the second, so this one starts a second later.
	if _, err := os.Stat(players); err != nil {
		t.Fatal(err)
	}
	dropEconomy(t, players, p.Number)
	before, err := os.ReadFile(players)
	if err != nil {
		t.Fatal(err)
	}
	time.Sleep(1100 * time.Millisecond)
	st.MigrationBlockedPlayers = []uint32{p.Number} // the start gives this record a new economy
	start().Close()
	if after, err := os.ReadFile(players); err != nil || bytes.Equal(after, before) {
		t.Fatalf("the start changed nothing (%v): this test shows nothing", err)
	}
	es, err := os.ReadDir(filepath.Join(st.DataDir, "backups"))
	if err != nil || len(es) != 2 {
		t.Fatalf("%d backups after the second start (%v), want 2", len(es), err)
	}
	if b, err := os.ReadFile(filepath.Join(st.DataDir, "backups", es[1].Name())); err != nil || !bytes.Equal(b, before) {
		t.Fatalf("the backup of the start is not the file it found (%v)", err)
	}

	if err := os.Rename(players, filepath.Join(dir, "elsewhere")); err != nil {
		t.Fatal(err)
	}
	if _, err := Start(st, &bytes.Buffer{}); !errors.Is(err, store.ErrMissing) {
		t.Fatalf("Start without players.json = %v, want ErrMissing", err)
	}
	st.AllowMissingPlayers, st.BackupKeep = true, 1
	r = start()
	if n := r.st.Players(); n != 0 {
		t.Fatalf("%d players, want 0", n)
	}
	if n := count(); n != 2 {
		t.Fatalf("%d backups after the start without players, want the 2 kept", n)
	}

	// backup_keep 1: the next backup is the only one left.
	if _, err := r.st.SignIn([32]byte{9}, "AYANE"); err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 30 && count() != 1; i++ { // its second may be the last backup's
		r.tick()
		time.Sleep(100 * time.Millisecond)
	}
	left, err := os.ReadDir(filepath.Join(st.DataDir, "backups"))
	if err != nil || len(left) != 1 || left[0].Name() <= es[1].Name() {
		t.Fatalf("left with backup_keep 1: %v (%v), want one newer than %s", left, err, es[1].Name())
	}
}

// A backup that cannot be made is logged, at start and again every minute, and
// keeps nobody out.
func TestFailedBackupDoesNotStopTheStart(t *testing.T) {
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	st := Defaults()
	st.ListenTcp, st.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	st.DataDir, st.KeyFile = filepath.Join(dir, "data"), filepath.Join(dir, "server.key")
	s, err := store.Open(st.DataDir, time.Now)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := s.SignIn([32]byte{7}, "KASUMI"); err != nil {
		t.Fatal(err)
	}
	s.Close()
	if err := os.WriteFile(filepath.Join(st.DataDir, "backups"), nil, 0o600); err != nil { // a file where the folder goes
		t.Fatal(err)
	}
	var log bytes.Buffer
	r, err := Start(st, &log)
	if err != nil {
		t.Fatalf("the start failed with the backup: %v", err)
	}
	defer r.Close()
	if n := r.st.Players(); n != 1 {
		t.Fatalf("%d players, want 1", n)
	}
	if n := strings.Count(log.String(), " error backup: "); n != 1 {
		t.Fatalf("%d log lines about the backup after the start, want 1:%s", n, log.String())
	}
	r.tick()
	if n := strings.Count(log.String(), " error backup: "); n != 2 {
		t.Fatalf("%d log lines about the backup after a tick, want 2:%s", n, log.String())
	}
}

// dropEconomy makes a player's record one from before the server kept economies.
func dropEconomy(t *testing.T, path string, number uint32) {
	t.Helper()
	b, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	var file map[string]any
	if err := json.Unmarshal(b, &file); err != nil {
		t.Fatal(err)
	}
	delete(file["players"].(map[string]any)[strconv.FormatUint(uint64(number), 10)].(map[string]any), "economy")
	if b, err = json.Marshal(file); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, b, 0o600); err != nil {
		t.Fatal(err)
	}
}

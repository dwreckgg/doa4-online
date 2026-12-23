package store

// Dated copies of players.json, and the start without it (0.4.46 review, idea 2).

import (
	"bytes"
	"errors"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"
)

type backupRig struct {
	t   *testing.T
	dir string
	now time.Time
	s   *Store
}

func newBackupRig(t *testing.T) *backupRig {
	r := &backupRig{t: t, dir: t.TempDir(), now: time.Date(2026, 12, 23, 14, 5, 1, 0, time.UTC)}
	r.open()
	t.Cleanup(func() { r.s.Close() })
	return r
}

func (r *backupRig) open() {
	r.t.Helper()
	s, err := Open(r.dir, func() time.Time { return r.now })
	if err != nil {
		r.t.Fatal(err)
	}
	r.s = s
}

func (r *backupRig) backup(keep int) {
	r.t.Helper()
	if err := r.s.BackupDaily(keep); err != nil {
		r.t.Fatal(err)
	}
}

func (r *backupRig) file() []byte {
	r.t.Helper()
	b, err := os.ReadFile(filepath.Join(r.dir, fileName))
	if err != nil {
		r.t.Fatal(err)
	}
	return b
}

// want checks the names in the backup folder, oldest first.
func (r *backupRig) want(names ...string) {
	r.t.Helper()
	es, err := os.ReadDir(filepath.Join(r.dir, backupDir))
	if err != nil && !errors.Is(err, os.ErrNotExist) {
		r.t.Fatal(err)
	}
	var got []string
	for _, e := range es {
		got = append(got, e.Name())
	}
	if !slices.Equal(got, names) {
		r.t.Fatalf("backups %v, want %v", got, names)
	}
}

func (r *backupRig) holds(name string, want []byte) {
	r.t.Helper()
	b, err := os.ReadFile(filepath.Join(r.dir, backupDir, name))
	if err != nil || !bytes.Equal(b, want) {
		r.t.Fatalf("%s holds %d bytes (%v), want the %d of that time", name, len(b), err, len(want))
	}
}

const (
	b23 = "players-20261223T140501Z.json"
	b24 = "players-20261224T000000Z.json"
	b25 = "players-20261225T000000Z.json"
)

func testDailyBackups(t *testing.T, r *backupRig) {
	r.backup(0) // a new server: nothing to keep yet
	r.want()
	signIn(t, r.s, kA, "KASUMI")
	first := r.file()
	r.backup(0)
	r.want(b23)

	// Later changes do not reach the copy, and one a day is enough.
	signIn(t, r.s, kB, "HAYATE")
	second := r.file()
	r.now = time.Date(2026, 12, 23, 23, 59, 59, 0, time.UTC)
	r.backup(0)
	r.want(b23)
	r.holds(b23, first)

	r.now = r.now.Add(time.Second)
	r.backup(0)
	r.want(b23, b24)
	r.holds(b24, second)
	r.holds(b23, first)

	// A day without a change keeps no second copy of the same file.
	r.now = r.now.Add(24 * time.Hour)
	r.backup(0)
	r.want(b23, b24)
}

func TestDailyBackupByHardLink(t *testing.T) {
	r := newBackupRig(t)
	linked := 0
	r.s.link = func(from, to string) error { linked++; return os.Link(from, to) }
	testDailyBackups(t, r)
	if linked != 2 {
		t.Fatalf("%d hard links for 2 backups", linked)
	}
}

// Somebody who edits players.json in place, or copies a file over it, must not
// change the backup with it: the two are one file only until the save that
// BackupDaily ends with, and a later call makes up for one that failed.
func TestBackupIsNotTheLiveFile(t *testing.T) {
	r := newBackupRig(t)
	signIn(t, r.s, kA, "KASUMI")
	kept := r.file()
	tmp := filepath.Join(r.dir, tmpName)
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := r.s.BackupDaily(0); err == nil {
		t.Fatal("BackupDaily succeeded through dir tmp")
	}
	r.want(b23)
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	r.now = r.now.Add(time.Minute)
	r.backup(0)
	r.want(b23)
	if err := os.WriteFile(filepath.Join(r.dir, fileName), []byte("edited in place"), 0o600); err != nil {
		t.Fatal(err)
	}
	r.holds(b23, kept)
}

func TestDailyBackupByCopy(t *testing.T) {
	r := newBackupRig(t)
	calls := 0
	r.s.link = func(string, string) error { calls++; return errors.New("no hard links here") }
	testDailyBackups(t, r)
	if calls == 0 {
		t.Fatal("no hard link was tried")
	}
}

// The backup's name is made durable (its folder synced) before the save puts a
// new players.json in place. What a sync does on the disk cannot be seen here,
// and on Windows there is none.
func TestBackupFolderIsSynced(t *testing.T) {
	r := newBackupRig(t)
	signIn(t, r.s, kA, "KASUMI")
	var synced []string
	r.s.syncDir = func(dir string) error { synced = append(synced, dir); return nil }
	r.backup(0)
	if want := []string{filepath.Join(r.dir, backupDir), r.dir}; !slices.Equal(synced, want) {
		t.Fatalf("synced %q, want %q", synced, want)
	}

	// A sync that fails is a backup that failed: it is reported.
	r.now = r.now.Add(24 * time.Hour)
	signIn(t, r.s, kB, "HAYATE")
	bad := errors.New("no sync")
	r.s.syncDir = func(dir string) error {
		if dir != r.dir {
			return bad
		}
		return nil
	}
	if err := r.s.BackupDaily(0); !errors.Is(err, bad) {
		t.Fatalf("BackupDaily = %v, want the sync's error", err)
	}
}

// Every start keeps the file as it found it, unless that is the newest backup.
func TestBackupAtStart(t *testing.T) {
	r := newBackupRig(t)
	signIn(t, r.s, kA, "KASUMI")
	restart := func() {
		r.s.Close()
		r.now = r.now.Add(time.Second)
		r.open()
		r.backup(0)
	}
	restart()
	r.want("players-20261223T140502Z.json")
	restart()
	r.want("players-20261223T140502Z.json")
	signIn(t, r.s, kB, "HAYATE")
	restart()
	r.want("players-20261223T140502Z.json", "players-20261223T140504Z.json")
}

// keep above 0 removes the oldest backups, and only backups.
func TestBackupKeep(t *testing.T) {
	r := newBackupRig(t)
	signIn(t, r.s, kA, "KASUMI")
	r.backup(2)
	mine := filepath.Join(r.dir, backupDir, "players-before-the-wipe.json")
	if err := os.WriteFile(mine, []byte("mine"), 0o600); err != nil {
		t.Fatal(err)
	}
	day := func(n int, name string, key [32]byte) {
		r.now = time.Date(2026, 12, n, 0, 0, 0, 0, time.UTC)
		signIn(t, r.s, key, name)
		r.backup(2)
	}
	day(24, "HAYATE", kB)
	r.want(b23, b24, "players-before-the-wipe.json")
	day(25, "AYANE", [32]byte{0xC7})
	r.want(b24, b25, "players-before-the-wipe.json")
}

func TestMissingPlayersFile(t *testing.T) {
	r := newBackupRig(t) // a new server starts without one
	signIn(t, r.s, kA, "KASUMI")
	r.backup(0)
	r.s.Close()
	if err := os.Rename(filepath.Join(r.dir, fileName), filepath.Join(r.dir, "elsewhere")); err != nil {
		t.Fatal(err)
	}

	now := func() time.Time { return r.now }
	_, err := Open(r.dir, now)
	if !errors.Is(err, ErrMissing) {
		t.Fatalf("Open = %v, want ErrMissing", err)
	}
	// The command keeps the file's owner: a copy made by root would be root's,
	// and the service could not read it.
	restore := "cp -p " + filepath.Join(r.dir, backupDir, b23) + " " + filepath.Join(r.dir, fileName)
	for _, needle := range []string{b23, backupDir, "allow_missing_players", restore, "owner"} {
		if !strings.Contains(err.Error(), needle) {
			t.Errorf("the message %q does not name %s", err, needle)
		}
	}
	if _, err := os.Stat(filepath.Join(r.dir, fileName)); !errors.Is(err, os.ErrNotExist) {
		t.Fatalf("the refused start made a file: %v", err)
	}

	s, err := OpenAllowMissing(r.dir, now)
	if err != nil || s.Players() != 0 {
		t.Fatalf("OpenAllowMissing = %v", err)
	}
	s.Close()
	r.want(b23)

	// Putting the backup back is all it takes.
	b, err := os.ReadFile(filepath.Join(r.dir, backupDir, b23))
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(r.dir, fileName), b, 0o600); err != nil {
		t.Fatal(err)
	}
	r.open()
	if n := r.s.Players(); n != 1 {
		t.Fatalf("%d players after putting the backup back, want 1", n)
	}
}

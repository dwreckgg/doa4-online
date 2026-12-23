package store

// Playtime alone is not worth a save (0.4.46 review, B5): it stays in memory
// until something else is saved, SavePending runs, or the store is closed.

import (
	"bytes"
	"os"
	"path/filepath"
	"testing"

	"d4ro/internal/economy"
)

// savedPlaytime is what a server started now on dir would know.
func savedPlaytime(t *testing.T, dir string, number uint32) uint64 {
	t.Helper()
	s := mustOpen(t, dir)
	ec, err := s.GetEconomy(number)
	if err != nil {
		t.Fatal(err)
	}
	s.Close()
	return ec.PlaytimeSec
}

func TestPlaytimeWaitsForTheNextSave(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	p := signIn(t, s, kA, "KASUMI")
	add := func(sec, want uint64) {
		t.Helper()
		if err := s.AddPlaytime(p.Number, sec); err != nil {
			t.Fatal(err)
		}
		if ec, err := s.GetEconomy(p.Number); err != nil || ec.PlaytimeSec != want {
			t.Fatalf("playtime in memory = (%d, %v), want %d", ec.PlaytimeSec, err, want)
		}
	}
	saved := func(when string, want uint64) {
		t.Helper()
		if got := savedPlaytime(t, dir, p.Number); got != want {
			t.Fatalf("%s: %d s in the file, want %d", when, got, want)
		}
	}
	saves := countSaves(s)
	add(100, 100)
	add(20, 120)
	if *saves != 0 {
		t.Fatal("playtime alone rewrote the players file")
	}
	saved("a crash now", 0)

	equip := economy.DefaultEquip()
	equip[1] = 0x15
	if _, err := s.UpdateEquip(p.Number, mustCompress(t, equip)); err != nil {
		t.Fatal(err)
	}
	saved("after another change", 120)

	if err := s.SavePending(); err != nil || *saves != 1 {
		t.Fatalf("SavePending with nothing pending: %v, %d saves so far, want 1", err, *saves)
	}
	add(5, 125)

	// A save that fails keeps the playtime for the next one.
	tmp := filepath.Join(dir, tmpName)
	if err := os.Mkdir(tmp, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := s.SavePending(); err == nil {
		t.Fatal("SavePending succeeded through dir tmp")
	}
	if err := os.Remove(tmp); err != nil {
		t.Fatal(err)
	}
	saved("after a failed save", 120)
	if err := s.SavePending(); err != nil {
		t.Fatal(err)
	}
	saved("after SavePending", 125)

	add(7, 132)
	if err := s.Close(); err != nil {
		t.Fatal(err)
	}
	saved("after Close", 132)
	if err := s.SavePending(); err != ErrClosed {
		t.Fatalf("SavePending after Close = %v, want ErrClosed", err)
	}
}

// The file is one line of JSON: every reader of it is a JSON decoder.
func TestPlayersFileIsNotIndented(t *testing.T) {
	dir := t.TempDir()
	s := mustOpen(t, dir)
	defer s.Close()
	signIn(t, s, kA, "KASUMI")
	b, err := os.ReadFile(filepath.Join(dir, fileName))
	if err != nil {
		t.Fatal(err)
	}
	if n := bytes.Count(b, []byte("\n")); n != 1 || b[len(b)-1] != '\n' || bytes.Contains(b, []byte(": ")) {
		t.Fatalf("%d line breaks in %d bytes, want one line of plain JSON", n, len(b))
	}
}

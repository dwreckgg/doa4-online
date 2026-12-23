package app

import (
	"bytes"
	"path/filepath"
	"testing"
	"time"

	"d4ro/internal/store"
)

// The minute tick and a regular stop write playtime that nothing else saved.
func TestPlaytimeIsSavedByTickAndClose(t *testing.T) {
	dir := t.TempDir()
	if _, err := Keygen(dir); err != nil {
		t.Fatal(err)
	}
	st := Defaults()
	st.ListenTcp, st.ListenUdp = "127.0.0.1:0", "127.0.0.1:0"
	st.DataDir, st.KeyFile = filepath.Join(dir, "data"), filepath.Join(dir, "server.key")
	var log bytes.Buffer
	r, err := Start(st, &log)
	if err != nil {
		t.Fatal(err)
	}
	defer r.Close()
	p, err := r.st.SignIn([32]byte{7}, "KASUMI")
	if err != nil {
		t.Fatal(err)
	}
	saved := func() uint64 {
		t.Helper()
		s, err := store.Open(st.DataDir, time.Now)
		if err != nil {
			t.Fatal(err)
		}
		defer s.Close()
		ec, err := s.GetEconomy(p.Number)
		if err != nil {
			t.Fatal(err)
		}
		return ec.PlaytimeSec
	}
	r.tick() // makes the day's backup, which saves too: the next tick does not
	if err := r.st.AddPlaytime(p.Number, 60); err != nil {
		t.Fatal(err)
	}
	if n := saved(); n != 0 {
		t.Fatalf("%d s saved at once: this test shows nothing", n)
	}
	r.tick()
	if n := saved(); n != 60 {
		t.Fatalf("%d s saved after the tick, want 60", n)
	}
	if err := r.st.AddPlaytime(p.Number, 5); err != nil {
		t.Fatal(err)
	}
	r.Close()
	if n := saved(); n != 65 {
		t.Fatalf("%d s saved after Close, want 65", n)
	}
}

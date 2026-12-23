package store

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"time"
)

// backupDir, inside the store's folder, holds dated copies of players.json:
// players-<UTC date>T<time>Z.json, so their names sort by age.
const backupDir = "backups"

var backupName = regexp.MustCompile(`^players-[0-9]{8}T[0-9]{6}Z\.json$`)

// ErrMissing: players.json is not there, but backups of it are.
var ErrMissing = errors.New("store: players.json is missing")

// backups returns the names of dir's backups, oldest first.
func backups(dir string) ([]string, error) {
	es, err := os.ReadDir(filepath.Join(dir, backupDir)) // sorted by name
	if errors.Is(err, os.ErrNotExist) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	var names []string
	for _, e := range es {
		if backupName.MatchString(e.Name()) {
			names = append(names, e.Name())
		}
	}
	return names, nil
}

// checkMissing decides about a start without players.json: right for a new
// server, wrong for one that has backups.
func checkMissing(dir string) error {
	names, err := backups(dir)
	if err != nil {
		return err
	}
	if len(names) == 0 {
		return nil
	}
	folder, newest := filepath.Join(dir, backupDir), names[len(names)-1]
	return fmt.Errorf("%w from %s, but %s holds %d backups, the newest %s: put back the one to go on with and keep its "+
		"owner, or the server cannot read it (cp -p %s %s), or set allow_missing_players to true to start with no players",
		ErrMissing, dir, folder, len(names), newest, filepath.Join(folder, newest), filepath.Join(dir, fileName))
}

// BackupDaily keeps a dated copy of players.json as it is now: at its first
// call, and at the first one of every UTC day. The file itself becomes the
// backup, by a hard link, and a save puts a new one in its place at once, so
// that an edit of players.json in place cannot reach the backup; where links
// do not work the file is copied. When the newest backup holds the same
// already, no other is made. keep above 0 removes the oldest backups beyond
// that many; 0 removes none, ever.
func (s *Store) BackupDaily(keep int) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return ErrClosed
	}
	now := s.now().UTC()
	day := now.Format("20060102")
	if s.backupDay == day {
		return nil
	}
	src := filepath.Join(s.dir, fileName)
	if _, err := os.Stat(src); errors.Is(err, os.ErrNotExist) {
		return nil // a new server: asked again at the next call
	} else if err != nil {
		return err
	}
	folder := filepath.Join(s.dir, backupDir)
	if err := os.MkdirAll(folder, 0o700); err != nil {
		return err
	}
	names, err := backups(s.dir)
	if err != nil {
		return err
	}
	if len(names) > 0 {
		linked, same, err := compareFiles(src, filepath.Join(folder, names[len(names)-1]))
		if err != nil {
			return err
		}
		if linked { // the save after that backup did not happen
			if err := s.save(); err != nil {
				return err
			}
		}
		if linked || same {
			s.backupDay = day
			return nil
		}
	}
	name := "players-" + now.Format("20060102T150405Z") + ".json"
	dst := filepath.Join(folder, name)
	if _, err := os.Lstat(dst); err == nil {
		return nil // made in this very second: the next call finds a free name
	} else if !errors.Is(err, os.ErrNotExist) {
		return err
	}
	linkErr := s.link(src, dst)
	if linkErr != nil {
		if err := copyFile(src, dst); err != nil {
			return err
		}
	}
	if err := s.syncDir(folder); err != nil {
		return err
	}
	if linkErr == nil {
		if err := s.save(); err != nil {
			return err
		}
	}
	s.backupDay = day
	if keep > 0 {
		for names = append(names, name); len(names) > keep; names = names[1:] {
			if err := os.Remove(filepath.Join(folder, names[0])); err != nil {
				return err
			}
		}
	}
	return nil
}

// compareFiles reports whether a and b are one file (hard links of it), and
// whether two files hold the same.
func compareFiles(a, b string) (linked, same bool, err error) {
	fa, err := os.Stat(a)
	if err != nil {
		return false, false, err
	}
	fb, err := os.Stat(b)
	if err != nil {
		return false, false, err
	}
	if os.SameFile(fa, fb) {
		return true, true, nil
	}
	if fa.Size() != fb.Size() {
		return false, false, nil
	}
	ba, err := os.ReadFile(a)
	if err != nil {
		return false, false, err
	}
	bb, err := os.ReadFile(b)
	if err != nil {
		return false, false, err
	}
	return false, bytes.Equal(ba, bb), nil
}

// copyFile copies src to dst, which appears only when it is complete.
func copyFile(src, dst string) error {
	in, err := os.Open(src)
	if err != nil {
		return err
	}
	defer in.Close()
	tmp := dst + ".tmp"
	out, err := os.OpenFile(tmp, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o600)
	if err != nil {
		return err
	}
	_, err = io.Copy(out, in)
	if err == nil {
		err = out.Sync()
	}
	if cerr := out.Close(); err == nil {
		err = cerr
	}
	if err != nil {
		os.Remove(tmp)
		return err
	}
	return os.Rename(tmp, dst)
}

// OpenAllowMissing is Open that starts with no players when players.json is
// missing, backups or not (setting allow_missing_players).
func OpenAllowMissing(dir string, now func() time.Time) (*Store, error) { return open(dir, now, true) }

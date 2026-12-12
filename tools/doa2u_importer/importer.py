"""The DOA2U import run (DOA2U phase 2 plan, Task 13; ledger Q13.7-Q13.12, Q13c.1-Q13c.9, s5_check B1-N10). Standard
library only; our code (MIT).

run_import() ties the conversion driver (convert.py), the plans (split.py) and the library writer (library.py) together
for one player, in this order; every refusal is an ImportRefused and nothing is swapped (plan :528-537):
  1. inputs: user data is an existing folder; sources.check_doa4(game); sources.check_doa2u(doa2u, work_dir=<ud>/
     costumes_work/doa2u-xbe) gives the xbe (the restored copy lands in that folder when one is needed);
  2. refuse when DOA4 runs (checked once, at the start: tasklist on Windows, ps elsewhere; a check that cannot run
     refuses);
  2b. take the import lock <ud>/costumes_work/doa2u.lock without waiting (msvcrt / fcntl; the OS drops it when the run
     ends or crashes; the file is never deleted): a second run for the same user data is refused;
  3. leftover states of an earlier run (N = costumes_work/doa2u.new, M = costumes_work/doa2u.ready holding the SHA-1 of
     N/manifest.txt, C = costumes/doa2u), by the Q13c.2 table: M without N is removed; N without a matching M, or with
     C beside it, goes to costumes_old/doa2u.new-<stamp>[-n]; N + matching M with no C is renamed to C (an interrupted
     swap is completed, then the run imports afresh). Our own doa2u.ready.tmp* files are removed; a non-folder N or C
     or a folder M refuses by name and moves nothing; costumes/ and costumes_old/ are created when absent;
  4. when C exists, the rename round trip C -> costumes_old/doa2u.rename-check-<stamp>[-n] -> C: a failure refuses
     "close DOA4 first"; when the way back fails the text says where C now is and nothing else moves. The round trip
     is a guard on Windows only, and only while some process holds a file inside C: there any open handle inside C
     makes a folder rename fail with PermissionError 13 / winerror 5, whatever its share mode (measured on this PC by
     the Task 13c S5 checker, np_runs/d2u2/t13/c/s5/held_rename_probe.py). On POSIX a held file never blocks a
     rename, so there the process check of step 2 is the only guard (the report's `guards` field says so);
  5. pivots first: for each PIVOT_CHARACTERS character with a recipe, split.xbe_pivots(xbe, c) then split.eyes_file;
     ValueError, struct.error or IndexError marks the character "no eyes" (its default route becomes editor, exactly
     as split._Planner decides); then for each NECK_CHARACTERS character with a recipe, split.xbe_neck then
     split.neck_file (fix 4): the same errors mark it "no neck" (no neck file, a report line, the import goes on);
  6. recipes = convert.build_recipes(<engine>/_internal/data); editor call = every recipe of a character whose default
     route is editor, plus split.editor_sources(table) (each asset once), into <cache>/editor; pivot call = every
     recipe of the other pivot characters into <cache>/pivot; `expected` passed to both, and
     alternate_assets=convert.load_alternate_assets() (fix 2b P5/P6: loaded once before either call; a refused list
     stops the run there) and solid_assets=convert.load_solid_assets() (fix 3 P3/P4: the same; a solid-listed
     recipe in the pivot call is refused before either call); the cache defaults to <ud>/costumes_work/doa2u-cache
     and nothing in it is deleted;
  7. per character the converted recipes {(asset, route): {tpr, cat bytes, files, cos}} from the ok / ok-differs
     entries;
  8. plans: characters of data/head_sets.json through split.plan_character, every other character with an ok
     conversion through split.plan_whole; split.write_plan into <cache>/plans/<stamp>[-n]/<c>/;
  9. library.build(plans, N); 0 outfits written is a failure (N is left for the next run's step 3);
  10. the swap: M (SHA-1 hex of N/manifest.txt + LF, temp + rename); C (if any) -> costumes_old/doa2u-<stamp>[-n];
     N -> C; M removed. A failure part-way leaves a state step 3 completes (N, N + M + C, N + M, or C + M);
  11. the report <ud>/costumes_work/doa2u-import-<stamp>[-n].json and a stdout summary.
Failed or skipped conversions and left-out outfits never stop the run; they are listed by name. costumes_old/ and
costumes_work/ lie beside costumes/, outside the game's library walk (doa4_library.cpp:767-801); nothing under
costumes_old/ is ever deleted.

from_game (the --from-game mode, run by DOA4 itself; one-pick spec 4.3 and 11, plan-check B2-B3, S4-S5, S13, N7-N8):
  - step 2 is skipped (the game is this run's parent, so the check would always refuse) and so is step 4's round trip;
  - step 3's row "N + matching M, no C" is superseded like the others (N to costumes_old/doa2u.new-<stamp>, M removed):
    this mode never renames anything into or out of C except a rename-check folder put back, since the running game
    holds C open (doa4_library.h:63-67); the game's next start puts N in place;
  - after step 3 the nine templates are derived into <engine>/_internal/data (templates.derive_templates);
  - convert runs convert.slot_count(cores, free RAM, WORKER_PEAK) jobs at once (cap convert.MAX_SLOTS); a reading
    that is None or raises gives 1 slot and one plain line;
  - step 10 is replaced by: N/doa2u-import.json = data/version.json's two numbers, then M (SHA-1 hex of
    N/manifest.txt + LF), each temp + rename, in that order; then the plans folder of this run is removed; the report's
    result is READY. Exit 0 then means "ready": N + M are in place;
  - conversion reuse (one-pick Task 2, reuse.py): the key inputs are read once (reuse_context; one unreadable input
    turns reuse off for the run), both convert calls get reuse=, so a conversion whose key has a verified entry in
    <ud>/costumes_work/doa2u-reuse is not run again, and each stored attempt is cleaned to its outputs; after the plans
    folder, sweep() empties the conversion cache but for each route's conversion-report.json and prunes the store to
    this run's keys (fix round 1, I3). The report gains reuse (the store, or "off: <why>"), reused (the count served
    from the store) and swept ({removed, failed}).
progress (the --progress flag passes emit): a callable given one `@` line at a time (UTF-8, one line each):
  @phase <checking|templates|converting|planning|writing|ready>
  @progress <done> <total>         total = the jobs of both convert calls (editor + pivot); done rises 0..total
  @result <ready|failed> <report path, or - when no report was written>
  @refused <code> <text>           code = ImportRefused.code (REFUSAL_CODES); always followed by @result failed
Fields are separated by one space; the text runs to the end of the line. Every other stdout line is plain text.
"""
import datetime
import errno
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

from . import (DATA_DIR, LOCKED, NO_SPACE, NO_WRITE, OTHER, READ_ERROR, ImportRefused, convert, library, load_data, reuse,
               sources, split, templates)

_DEFAULT_CONVERT = convert.convert

GAME_IMAGE = "dead_or_alive_4.exe"          # release_stage.py:34; tasklist's image name
POSIX_NAME = "dead_or_alive_4"              # CMakeLists.txt:133-135 (native Linux); Wine's comm cuts the .exe too
CHECK_TIMEOUT = 30
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)
DEFAULT_EXPECTED = os.path.join(DATA_DIR, "expected_outputs.json")
CANNOT_TELL = "cannot tell whether DOA4 is running"
CLOSE_FIRST = "close DOA4 first"
HELD = "DOA4 or another program has a file in it open"
_PROCESS_CFG_POLICY = 7  # ProcessControlFlowGuardPolicy (winnt.h)
CFG_REFUSAL = (
    "Windows Control Flow Guard (CFG) is enabled for this Python process, which conflicts with the importer's "
    "emulator (0xC0000409); turn CFG off for this python.exe in Windows Security "
    "(Exploit protection -> Program settings)"
)
XBE_ERRORS = (ValueError, struct.error, IndexError)
RENAME_CHECK = re.compile(r"doa2u\.rename-check-(\d{8}-\d{6})(?:-(\d+))?\Z")
GUARDS = {"nt": "the DOA4 process check (tasklist) and the rename round trip of costumes/doa2u (any open handle "
                "inside it blocks a folder rename on Windows)",
          "posix": "the DOA4 process check (ps) only: a held file never blocks a rename on POSIX",
          "from_game": "none needed: run by DOA4 itself, this mode never renames costumes/doa2u (the game's next start "
                       "puts the new library in place)"}
READY = "ready"
VERSION_FILE = "doa2u-import.json"    # inside N: the two version numbers (plan-check B2); the library walk ignores it
REUSE_DIR = "doa2u-reuse"             # <ud>/costumes_work/doa2u-reuse: the conversion reuse store (one-pick Task 2)
_EMIT_LOCK = threading.Lock()


def emit(line):
    """Write one whole stdout line and flush it, under one lock (plan-check S5: print() writes the text and the newline
    separately, and the progress callback runs on convert's worker threads). The bytes are UTF-8 whatever the stream's
    own encoding (the game reads the log as UTF-8, Review Focus 2); a stream without a byte layer gets the text."""
    data = line + "\n"
    with _EMIT_LOCK:
        out = sys.stdout
        raw = getattr(out, "buffer", None)
        if raw is None:
            out.write(data)
            out.flush()
        else:
            out.flush()
            raw.write(data.encode("utf-8"))
            raw.flush()


def _one_line(text):
    return " ".join(str(text).splitlines())


def _disk_full(e):
    """R6 amendment (fix round 1): ENOSPC, or Windows ERROR_DISK_FULL (winerror 112; CPython also maps it to ENOSPC)."""
    return getattr(e, "errno", None) == errno.ENOSPC or getattr(e, "winerror", None) == 112


def _inside(path, root):
    if not path:
        return False
    path, root = os.path.normcase(os.path.abspath(path)), os.path.normcase(os.path.abspath(root))
    return path == root or path.startswith(root.rstrip(os.sep) + os.sep)


# --------------------------------------------------------------------------------------------- the process check
def default_game_running(system=None) -> bool:
    """True when DOA4 runs: Windows `tasklist /FI "IMAGENAME eq dead_or_alive_4.exe" /NH` without a window, a
    lower-cased substring test (tools/pgo_recipe.py:222-225); elsewhere `ps -A -o comm=`, any line containing
    dead_or_alive_4. OSError, a 30 s timeout or a non-zero exit refuses "cannot tell whether DOA4 is running"."""
    system = os.name if system is None else system
    if system == "nt":
        argv, needle, extra = ["tasklist", "/FI", "IMAGENAME eq %s" % GAME_IMAGE, "/NH"], GAME_IMAGE, \
            {"creationflags": NO_WINDOW}
    else:
        argv, needle, extra = ["ps", "-A", "-o", "comm="], POSIX_NAME, {}
    try:
        p = subprocess.run(argv, capture_output=True, text=True, timeout=CHECK_TIMEOUT, stdin=subprocess.DEVNULL,
                           **extra)
    except (OSError, subprocess.TimeoutExpired) as e:
        raise ImportRefused(CANNOT_TELL, str(e))
    if p.returncode != 0:
        raise ImportRefused(CANNOT_TELL, "exit %d" % p.returncode)
    return any(needle in line for line in (p.stdout or "").lower().splitlines())


def default_cfg_enabled(system=None) -> bool:
    """True when Windows Control Flow Guard (CFG) is active on the current process (issue #57).
    Unicorn's non-unwinding setjmp/longjmp fast-fails with 0xC0000409 when CFG is forced on."""
    if (os.name if system is None else system) != "nt":
        return False
    try:
        import ctypes
        from ctypes import wintypes

        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.GetCurrentProcess.restype = wintypes.HANDLE
        k32.GetProcessMitigationPolicy.argtypes = [
            wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, ctypes.c_size_t
        ]
        k32.GetProcessMitigationPolicy.restype = wintypes.BOOL
        flags = wintypes.DWORD(0)
        if not k32.GetProcessMitigationPolicy(
            k32.GetCurrentProcess(), _PROCESS_CFG_POLICY, ctypes.byref(flags), ctypes.sizeof(flags)
        ):
            return False
        return bool(flags.value & 1)
    except (AttributeError, OSError):
        return False


# --------------------------------------------------------------------------------------------- file system seams
RENAME_TRIES, RENAME_WAIT = 20, 0.25


def _rename(src, dst):
    """Every move of the run (a test seam: faults are injected here). Never replaces: the destination must not exist.
    On Windows a PermissionError is tried again for about 5 s (RENAME_TRIES x RENAME_WAIT): a scanner or indexer that
    opens a file just written holds it briefly (seen on this PC in the Task 13c mutant round: the N -> C rename right
    after library.build refused once with WinError 5); a handle that stays (DOA4, a viewer) still refuses after that."""
    if os.path.lexists(dst):
        raise FileExistsError(17, "already exists", dst)
    for attempt in range(RENAME_TRIES):
        try:
            os.rename(src, dst)
            return
        except PermissionError:
            if os.name != "nt" or attempt == RENAME_TRIES - 1:
                raise
            time.sleep(RENAME_WAIT)


def _remove(path):
    """Every file removal of the run (a test seam). Only our own marker and temp files are ever removed."""
    os.remove(path)


def free_name(folder, base, ext=""):
    """<folder>/<base><ext>, or the first of <base>-1<ext>, <base>-2<ext>, ... that does not exist (Q13c.6)."""
    path, n = os.path.join(folder, base + ext), 0
    while os.path.lexists(path):
        n += 1
        path = os.path.join(folder, "%s-%d%s" % (base, n, ext))
    return path


def _sha1_file(path):
    with open(path, "rb") as f:
        return hashlib.sha1(f.read()).hexdigest()


def _write_new(path, data):
    """Write a file that must not exist yet: <path>.tmp<pid>, then _rename. Any OSError refuses no-write naming the
    path; the temp file never stays behind."""
    temp = path + ".tmp%d" % os.getpid()
    try:
        try:
            with open(temp, "wb") as f:
                f.write(data)
            _rename(temp, path)
        finally:
            if os.path.lexists(temp):
                _remove(temp)
    except OSError as e:
        raise ImportRefused(path, "could not be written (%s)" % e, code=NO_SPACE if _disk_full(e) else NO_WRITE)


class _Lock:
    """The import lock (s5_check S5): one byte of <ud>/costumes_work/doa2u.lock locked without waiting."""

    def __init__(self, path):
        self.path, self.fd = path, None

    def __enter__(self):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        fd = os.open(self.path, os.O_RDWR | os.O_CREAT)
        try:
            if os.name == "nt":
                import msvcrt
                os.lseek(fd, 0, 0)
                msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            os.close(fd)
            raise ImportRefused(self.path, "another DOA2U import is running for this user data", code=LOCKED)
        self.fd = fd
        return self

    def __exit__(self, *exc):
        try:
            if os.name == "nt":
                import msvcrt
                os.lseek(self.fd, 0, 0)
                msvcrt.locking(self.fd, msvcrt.LK_UNLCK, 1)
        except OSError:
            pass   # closing the descriptor releases it as well
        os.close(self.fd)
        return False


# ----------------------------------------------------------------------------------------------------- the run
class _Run:
    def __init__(self, user_data, engine_dir, game_dir, doa2u_dir, cache, expected, clock, game_running, convert_fn,
                 from_game=False, progress=None, machine=None):
        self.from_game, self.progress = from_game, progress
        self.machine = machine or convert.machine
        self.fail_path, self.versions, self.plans_removed = None, None, None
        self.reuse_state, self.swept = None, None
        self.ud = os.path.abspath(user_data)
        self.engine, self.game, self.doa2u = engine_dir, game_dir, doa2u_dir
        self.work = os.path.join(self.ud, "costumes_work")
        self.old = os.path.join(self.ud, "costumes_old")
        self.costumes = os.path.join(self.ud, "costumes")
        self.N = os.path.join(self.work, "doa2u.new")
        self.M = os.path.join(self.work, "doa2u.ready")
        self.C = os.path.join(self.costumes, "doa2u")
        self.cache = os.path.abspath(cache) if cache else os.path.join(self.work, "doa2u-cache")
        self.expected = DEFAULT_EXPECTED if expected is None else expected
        self.stamp = (clock or datetime.datetime.now)().strftime("%Y%m%d-%H%M%S")
        self.game_running = game_running or default_game_running
        self.convert_fn = convert_fn or convert.convert
        self.actions = []
        self.started = time.monotonic()
        # what a failure report can name at any step (fix round 1, m4)
        self.step, self.locked, self.xbe, self.archived = "starting", False, None, None
        self.reports, self.failed, self.skipped, self.no_eyes = {}, [], [], {}
        self.no_neck = {}
        self.sources_missing, self.plan_failures, self.rename_check_left = [], [], []

    def say(self, text):
        emit(text)

    def at(self, kind, *fields):
        """One `@` line to the progress callable (none without one)."""
        if self.progress is not None:
            self.progress("@%s %s" % (kind, " ".join(_one_line(f) for f in fields)))

    def code_of(self, e):
        """The refusal code of an OSError the run turns into a refusal: no-write when it names a path inside N (the
        library.build write, plan-check S4), else other; a full disk is no-space whatever the path names (R6
        amendment: a buffered write's ENOSPC carries no filename). The text stays the step's text."""
        if _disk_full(e):
            return NO_SPACE
        names = (getattr(e, "filename", None), getattr(e, "filename2", None))
        return NO_WRITE if any(_inside(n, self.N) for n in names if isinstance(n, str)) else OTHER

    def act(self, text):
        self.actions.append(text)
        self.say(text)

    # 1
    def inputs(self):
        if not os.path.lexists(self.ud):
            raise ImportRefused(self.ud, "not found (choose the DOA4 user data folder)")
        if not os.path.isdir(self.ud):
            raise ImportRefused(self.ud, "is not a folder (choose the DOA4 user data folder)")
        sources.check_doa4(self.game)
        self.xbe = sources.check_doa2u(self.doa2u, os.path.join(self.work, "doa2u-xbe"))

    # 2
    def process_check(self):
        if self.game_running():
            raise ImportRefused(CLOSE_FIRST, "%s is running" % GAME_IMAGE)

    def cfg_check(self):
        if default_cfg_enabled():
            raise ImportRefused(sys.executable, CFG_REFUSAL)

    # 3
    def leftovers(self):
        for path, want in ((self.N, "folder"), (self.C, "folder"), (self.M, "file")):
            if not os.path.lexists(path):
                continue
            if want == "folder" and not os.path.isdir(path):
                raise ImportRefused(path, "is not a folder; move it away and run again")
            if want == "file" and os.path.isdir(path):
                raise ImportRefused(path, "is a folder, not the marker file; move it away and run again")
        for d in (self.costumes, self.old):
            os.makedirs(d, exist_ok=True)
        for name in sorted(os.listdir(self.work)):
            ours = name.startswith("doa2u.ready.tmp") or (name.startswith("doa2u-import-") and ".json.tmp" in name)
            if ours and os.path.isfile(os.path.join(self.work, name)):
                _remove(os.path.join(self.work, name))
                self.act("%s removed (a temporary file of an earlier run)" % os.path.join(self.work, name))
        self.rename_checks()
        n, m, c = os.path.isdir(self.N), os.path.isfile(self.M), os.path.isdir(self.C)
        if not n:
            if m:
                _remove(self.M)
                self.act("%s removed (no unfinished import beside it)" % self.M)
            return
        matches = False
        if m:
            manifest = os.path.join(self.N, "manifest.txt")
            with open(self.M, "rb") as f:
                first = f.read(200).split(b"\n")[0].decode("ascii", "replace")
            matches = os.path.isfile(manifest) and first == _sha1_file(manifest)
        if m and matches and not c and not self.from_game:
            _rename(self.N, self.C)
            self.act("%s renamed to %s (completing the swap of an interrupted import)" % (self.N, self.C))
            _remove(self.M)
            self.act("%s removed" % self.M)
            return
        dest = free_name(self.old, "doa2u.new-" + self.stamp)
        _rename(self.N, dest)
        if m and matches and self.from_game:   # S13: a ready state the game has not put in place yet, C or no C
            self.act("%s moved to %s (an earlier import's library that was not put in place yet; this import replaces "
                     "it)" % (self.N, dest))
            _remove(self.M)
            self.act("%s removed" % self.M)
        elif m and matches:
            self.act("%s moved to %s (the swap had not started: %s was kept)" % (self.N, dest, self.C))
            _remove(self.M)
            self.act("%s removed" % self.M)
        else:
            self.act("%s moved to %s (an unfinished import)" % (self.N, dest))
            if m:
                _remove(self.M)
                self.act("%s removed (it does not match %s)" % (self.M, self.N))

    def rename_checks(self):
        """Fix round 1 (m2): a run killed inside the round trip leaves C in costumes_old/doa2u.rename-check-<stamp>[-n].
        With no C the newest such folder is renamed back to C; every other one (all of them when C exists) is left
        where it is and named (printed and in the report's rename_check_left)."""
        found = []
        for name in os.listdir(self.old):
            m = RENAME_CHECK.match(name)
            if m and os.path.isdir(os.path.join(self.old, name)):
                found.append(((m.group(1), int(m.group(2) or 0)), os.path.join(self.old, name)))
        found.sort()
        if found and not os.path.lexists(self.C):
            _, newest = found.pop()
            _rename(newest, self.C)
            self.act("%s renamed back to %s (an interrupted rename check)" % (newest, self.C))
        self.rename_check_left = [path for _, path in found]
        for path in self.rename_check_left:
            self.say("left alone: %s (an interrupted rename check)" % path)

    # 4
    def round_trip(self):
        if not os.path.isdir(self.C):
            return
        probe = free_name(self.old, "doa2u.rename-check-" + self.stamp)
        try:
            _rename(self.C, probe)
        except OSError as e:
            raise ImportRefused(CLOSE_FIRST, "costumes/doa2u cannot be renamed (%s); %s" % (e, HELD))
        try:
            _rename(probe, self.C)
        except OSError as e:
            raise ImportRefused(self.C, "was moved to %s by the rename check and could not be moved back (%s); the "
                                        "next run moves it back (or move it back by hand); nothing else was moved"
                                % (probe, e))

    # 5
    def pivots(self, recipes):
        try:
            with open(self.xbe, "rb") as f:
                raw = f.read()
        except OSError as e:
            raise ImportRefused(self.xbe, "could not be read (%s)" % e, code=READ_ERROR)
        self.pivot_rows, self.no_eyes = {}, {}
        for c in sorted({s["source"]["character"] for s in recipes} & set(split.PIVOT_CHARACTERS)):
            try:
                rows = split.xbe_pivots(raw, c)
                split.eyes_file(c, *rows)
            except XBE_ERRORS as e:
                self.no_eyes[c] = "%s: %s" % (type(e).__name__, e)
                self.say("character %d: no eyes file (%s): its bodies use the editor-route conversions"
                         % (c, self.no_eyes[c]))
                continue
            self.pivot_rows[c] = rows
        self.neck_rows, self.no_neck = {}, {}
        for c in sorted({s["source"]["character"] for s in recipes} & set(split.NECK_CHARACTERS)):
            try:
                row = split.xbe_neck(raw, c)
                split.neck_file(c, row)
            except XBE_ERRORS as e:
                self.no_neck[c] = "%s: %s" % (type(e).__name__, e)
                self.say("character %d: no neck file (%s): its head is drawn at DOA4's height" % (c, self.no_neck[c]))
                continue
            self.neck_rows[c] = row

    # 6
    def conversions(self, recipes, left_out, table, alternates, solids):
        """The two convert calls (editor, then pivot route); `alternates` (convert.load_alternate_assets) goes to both
        (fix 2b P6), and `solids` (convert.load_solid_assets) too (fix 3 P4). A solid-listed recipe in the pivot call
        is ImportRefused before EITHER call (convert refuses it too, but only in the pivot call, after the editor call
        ran to completion)."""
        def route_of(c):
            return "pivot" if c in self.pivot_rows else "editor"
        wanted = split.editor_sources(table)
        editor, pivot, listed = [], [], set()
        for s in recipes:
            asset, c = s["source"]["asset"], s["source"]["character"]
            if (route_of(c) == "editor" or asset in wanted) and asset not in listed:
                editor.append(s)
                listed.add(asset)
            if route_of(c) == "pivot":
                pivot.append(s)
        for s in pivot:
            if s["source"]["asset"] in solids:
                raise ImportRefused(s["source"]["asset"], "is on %s, but its route is pivot (solid_worker.py converts "
                                                          "on the editor route only)" % convert.SOLID_LIST)
        self.sources_missing = sorted(wanted - {s["source"]["asset"] for s in recipes})
        for a in self.sources_missing:
            self.say("editor source %s: no recipe (its part is left out by the planner)" % a)
        self.reports = {}
        extra = {}   # only the keywords today's callers already pass when neither mode is on (spec 4.3)
        if self.progress is not None:
            total, done, lock = len(editor) + len(pivot), [0], threading.Lock()
            self.at("progress", 0, total)

            def one_done(entry):
                with lock:     # convert's worker threads: the count and its line go out in order
                    done[0] += 1
                    self.at("progress", done[0], total)
            extra["progress"] = one_done
        if self.from_game:
            extra.update(max_parallel=self.slots(), slot_cap=convert.MAX_SLOTS)
            context = self.reuse_context()
            if context is not None:
                extra["reuse"] = context
        if self.convert_fn is _DEFAULT_CONVERT and self.convert_fn is convert.convert:
            for route, chosen in (("editor", editor), ("pivot", pivot)):
                self.say("converting %d recipes (%s route) into %s"
                         % (len(chosen), route, os.path.join(self.cache, route)))
            self.reports = convert.convert_routes(
                {"editor": editor, "pivot": pivot}, engine_dir=self.engine, cache_root=self.cache,
                game_dir=self.game, doa2u_dir=self.doa2u, source_executable=self.xbe, expected=self.expected,
                left_out=left_out, alternate_assets=alternates, solid_assets=solids, **extra)
        else:
            for route, chosen in (("editor", editor), ("pivot", pivot)):
                self.say("converting %d recipes (%s route) into %s"
                         % (len(chosen), route, os.path.join(self.cache, route)))
                self.reports[route] = self.convert_fn(
                    chosen, engine_dir=self.engine, cache_dir=os.path.join(self.cache, route), game_dir=self.game,
                    doa2u_dir=self.doa2u, source_executable=self.xbe, expected=self.expected, left_out=left_out,
                    route=route, alternate_assets=alternates, solid_assets=solids, **extra)

    def reuse_context(self):
        """One-pick Task 2 (R1, R2), --from-game only: the key inputs, read once for the run and shared by both convert
        calls (so each pinned file is hashed once per run), and the store at <ud>/costumes_work/doa2u-reuse. An input
        that cannot be read turns reuse off for this run, with one plain line (cost: a slower import, never a wrong
        one); None then."""
        root = os.path.join(self.work, REUSE_DIR)
        try:
            version = int(load_data("version.json")["conversion_version"])
            engine = {"_internal": reuse.engine_fingerprint(self.engine)}   # after the templates are derived
            pins = reuse.input_pins(self.xbe, self.game, sources.resolve_doa2u_folder(self.doa2u))
        except (OSError, ValueError, KeyError, TypeError, ImportRefused) as e:
            why = "%s: %s" % (e.filename, e.strerror) if isinstance(e, OSError) and e.filename else str(e)
            self.reuse_state = "off: " + _one_line(why)
            self.say("conversion reuse: off for this run (%s)" % _one_line(why))
            return None
        self.reuse_state = root
        self.say("conversion reuse: %s" % root)
        return dict(store=reuse.Store(root), conversion_version=version, engine_hashes=engine, input_pins=pins)

    def slots(self):
        """convert.slot_count over the machine's readings; a reading that is None or raises gives 1 slot (cost: a
        slower import, never a wrong one; ruling R1)."""
        try:
            cores, free = self.machine()
            if cores is None or free is None:
                raise ValueError("cores %r, free RAM %r" % (cores, free))
            n = convert.slot_count(cores, free, convert.WORKER_PEAK)
        except Exception as e:   # any failure of the two readings (ctypes missing, no windll, a failed call)
            self.say("conversion slots: 1 (the core count or the free RAM could not be read: %s)" % e)
            return 1
        self.say("conversion slots: %d (%d cores, %d MB free RAM)" % (n, cores, free // (1024 * 1024)))
        return n

    # 7
    def converted(self, recipes):
        cos = {s["source"]["asset"]: s["source"].get("menu_costume") for s in recipes}
        out, self.failed, self.skipped = {}, [], []
        for route in ("editor", "pivot"):
            for e in self.reports[route]["recipes"]:
                if e["status"] in ("ok", "ok-differs"):
                    files = e["outputs"]
                    with open(files["runtime/%s.cat" % e["target"]], "rb") as f:
                        cat = f.read()
                    out.setdefault(e["character"], {})[(e["asset"], e["route"])] = {
                        "tpr": files["runtime/%s.tpr" % e["target"]], "cat": cat, "files": files,
                        "cos": cos.get(e["asset"])}
                elif e["status"] in ("failed", "skipped"):
                    item = {"asset": e["asset"], "route": e["route"], "reason": e["reason"]}
                    (self.failed if e["status"] == "failed" else self.skipped).append(item)
                    self.say("%s: %s (%s): %s" % (e["status"], e["asset"], e["route"], e["reason"]))
        return out

    # 8
    def plans(self, recipes, by_character, table):
        marks = split.load_marks()
        try:   # the only loader of data/layer_cuts.json (fix 2 P6): unusable -> today's look, never a lost costume
            layer_cuts = split.load_layer_cuts()
        except (OSError, ValueError) as e:
            self.say("hair layer table unusable (%s): no hair layer rows cut" % e)
            layer_cuts = split.EMPTY_LAYER_CUTS
        in_table = {int(c) for c in table.get("outfits", {})} | {e.get("character")
                                                                 for e in table.get("recipes", {}).values()}
        with_recipes = {s["source"]["character"] for s in recipes}
        folder = free_name(os.path.join(self.cache, "plans"), self.stamp)
        plans, self.plan_reports, self.plan_failures = [], {}, []
        for c in sorted((in_table & with_recipes) | set(by_character)):
            out = os.path.join(folder, str(c))
            try:
                if c in in_table:
                    plan, blobs = split.plan_character(table, c, by_character.get(c, {}), marks,
                                                       self.pivot_rows.get(c), out_dir=out, layer_cuts=layer_cuts,
                                                       neck_row=self.neck_rows.get(c))
                else:
                    plan, blobs = split.plan_whole(c, by_character[c], self.pivot_rows.get(c), out_dir=out,
                                                   layer_cuts=layer_cuts, neck_row=self.neck_rows.get(c))
            except ValueError as e:
                self.plan_failures.append({"character": c, "reason": str(e)})
                self.say("character %d: not planned (%s)" % (c, e))
                continue
            path = split.write_plan(plan, blobs, out)
            with open(path, encoding="utf-8") as f:
                plans.append(json.load(f))
            self.plan_reports[c] = {"plan": path, "report": plan["report"]}
        self.plans_folder = folder
        return plans

    # 10
    def swap(self):
        """M, C out, N in, M removed; a failure leaves a state step 3 completes (s5_check S3), and its text says what the
        next run does there (fix round 1, m3; a failed rename says "close DOA4 first": DOA4 may have been started during
        the run, after the round trip passed)."""
        temp = self.M + ".tmp%d" % os.getpid()
        try:
            with open(temp, "wb") as f:
                f.write((_sha1_file(os.path.join(self.N, "manifest.txt")) + "\n").encode("ascii"))
            try:
                _rename(temp, self.M)
            finally:
                if os.path.lexists(temp):
                    _remove(temp)
        except OSError as e:          # state: N only
            raise ImportRefused(CLOSE_FIRST, "%s could not be written (%s); the new library was not installed and stays "
                                             "in %s; the next run moves it to costumes_old and imports again"
                                % (self.M, e, self.N))
        if os.path.isdir(self.C):
            dest = free_name(self.old, "doa2u-" + self.stamp)
            try:
                _rename(self.C, dest)
            except OSError as e:      # state: N + M + C
                raise ImportRefused(CLOSE_FIRST, "costumes/doa2u could not be moved to %s (%s); the old library stays "
                                                 "in costumes/doa2u and the new one in %s; the next run moves the new "
                                                 "one to costumes_old and imports again" % (dest, e, self.N))
            self.archived = dest
            self.act("%s moved to %s (the previous library)" % (self.C, dest))
        try:
            _rename(self.N, self.C)
        except OSError as e:          # state: N + M, C archived
            raise ImportRefused(CLOSE_FIRST, "%s could not be renamed to costumes/doa2u (%s); the previous library is "
                                             "in %s; the next run renames the new one in first, then imports again"
                                % (self.N, e, self.archived))
        self.act("%s renamed to %s" % (self.N, self.C))
        try:
            _remove(self.M)
        except OSError as e:          # state: C + M
            raise ImportRefused(self.M, "could not be removed (%s); the new library IS installed in costumes/doa2u; "
                                        "the next run removes the marker, then imports again" % e)

    def cache_bytes(self):
        total = 0
        for folder, _, files in os.walk(self.cache):
            for name in files:
                try:
                    total += os.path.getsize(os.path.join(folder, name))
                except OSError:
                    pass
        return total

    def run(self):
        """The steps, then the end lines: a refusal is `@refused <code> <text>` and `@result failed <report or ->`."""
        try:
            return self.steps()
        except ImportRefused as e:
            self.at("refused", e.code, e)
            self.at("result", "failed", self.fail_path or "-")
            raise

    def steps(self):
        """An OSError outside the swap becomes an ImportRefused naming the step (fix round 1, m1), and a refusal once
        the lock is held leaves a failure report (m4)."""
        try:
            self.at("phase", "checking")
            self.step = "checking the inputs"
            self.inputs()
            if not self.from_game:
                self.step = "checking whether DOA4 is running"
                self.process_check()
            self.step = "taking the import lock"
            with _Lock(os.path.join(self.work, "doa2u.lock")):
                self.locked = True
                try:
                    return self.locked_steps()
                except OSError as e:
                    refusal = ImportRefused(self.ud, "the import stopped while %s (%s)" % (self.step, e),
                                            code=self.code_of(e))
                    self.fail_report(refusal)
                    raise refusal from e
                except ImportRefused as e:
                    self.fail_report(e)
                    raise
        except OSError as e:
            raise ImportRefused(self.ud, "the import stopped while %s (%s)" % (self.step, e)) from e

    def locked_steps(self):
        self.step = "checking Windows Control Flow Guard (CFG)"
        self.cfg_check()
        self.step = "handling the leftover states"
        self.leftovers()
        if self.from_game:
            self.at("phase", "templates")
            self.step = "deriving the template files"
            templates.derive_templates(self.game, os.path.join(self.engine, "_internal", "data"))
        else:
            self.step = "checking that costumes/doa2u can be renamed"
            self.round_trip()
        self.step = "reading the recipes"
        recipes, left_out = convert.build_recipes(os.path.join(self.engine, "_internal", "data"))
        table = split.load_table()
        self.step = "reading the eye pivots"
        self.pivots(recipes)
        self.step = "reading the alternate-binding list"
        alternates = convert.load_alternate_assets()   # fix 2b P5: a broken list stops the run before converting
        self.step = "reading the solid-material list"
        solids = convert.load_solid_assets()           # fix 3 P3: the same
        self.step = "converting"
        self.at("phase", "converting")
        self.conversions(recipes, left_out, table, alternates, solids)
        self.step = "reading the conversions"
        by_character = self.converted(recipes)
        self.step = "planning"
        self.at("phase", "planning")
        plans = self.plans(recipes, by_character, table)
        self.step = "writing the library"
        self.at("phase", "writing")
        lib = library.build(plans, self.N)
        if lib["outfits"] == 0:
            raise ImportRefused(self.N, "no outfit survived: the old costumes/doa2u is kept")
        if self.from_game:
            self.step = "writing the ready marker"
            self.write_ready()
            self.step = "removing the plans folder"
            self.remove_plans()
            self.step = "sweeping the conversion cache and the reuse store"
            self.sweep()
        else:
            self.step = "swapping the library in"
            self.swap()
        self.step = "writing the report"
        return self.finish(recipes, left_out, lib)

    # 10, --from-game
    def write_ready(self):
        """B2: N/doa2u-import.json with both version numbers first, then M; a failure before M leaves N only, which the
        next run supersedes and the game's start leaves alone."""
        numbers = load_data("version.json")
        self.versions = {k: int(numbers[k]) for k in ("conversion_version", "library_version")}
        _write_new(os.path.join(self.N, VERSION_FILE), (json.dumps(self.versions) + "\n").encode("ascii"))
        _write_new(self.M, (_sha1_file(os.path.join(self.N, "manifest.txt")) + "\n").encode("ascii"))
        self.act("%s written (the new library in %s is put in place when the game next starts)" % (self.M, self.N))

    def remove_plans(self):
        """N8: this run's plans folder; library.build copied every file it names into N. A failure is a warning."""
        try:
            shutil.rmtree(self.plans_folder)
            self.plans_removed = True
        except OSError as e:
            self.plans_removed = False
            self.say("warning: the plans folder %s could not be removed (%s)" % (self.plans_folder, e))

    def sweep(self):
        """Spec 4.7c, fix round 1's I3 ruling (amends R3) and fix round 2's rulings; run only at the end of a ready
        --from-game run (after M):
        - the conversion cache: the only root is <ud>/costumes_work/doa2u-cache (round 2, Open 1). Everything in it
          goes except each route folder's conversion-report.json, this run's failed attempts and earlier runs'
          leftovers included (the import report keeps each failure's reason). A --cache that resolves to that folder
          or lies strictly under it is swept as part of it; any other --cache is not swept (one plain line);
        - the reuse store: every .tmp-* folder, and, when reuse was on this run, every entry whose key this run neither
          used nor created (the store holds only the current set; with reuse off nothing there is judged stale);
        - no junction or symbolic link is followed (round 2, Minor 6): a root, route folder or store that is one is not
          entered; a child that is one is left in place; one plain line each. Deeper down, shutil.rmtree does not
          follow junctions on Windows either (Python 3.8+);
        - a listing that fails (round 2, Minor 3) or a removal that still fails after reuse.remove_path's retries is
          one plain warning line and never fails the run."""
        default = os.path.join(self.work, "doa2u-cache")
        real_default = os.path.normcase(os.path.realpath(default))
        real_cache = os.path.normcase(os.path.realpath(self.cache))
        if real_cache != real_default and not real_cache.startswith(real_default.rstrip(os.sep) + os.sep):
            self.say("the conversion cache %s is not swept (the sweep's only root is %s)" % (self.cache, default))
        targets = []

        def children(folder, keep=()):
            for name in self._sweep_list(folder):
                path = os.path.join(folder, name)
                if name in keep:
                    continue
                if reuse.is_link_or_junction(path):
                    self.say("left in place: %s is a junction or link (never followed)" % path)
                    continue
                yield name, path
        if reuse.is_link_or_junction(default):
            self.say("the conversion cache %s is a junction or link: not entered or emptied" % default)
        elif os.path.isdir(default):
            for name, path in children(default):
                if name in split.ROUTES and os.path.isdir(path):
                    targets += [child for _, child in children(path, keep=("conversion-report.json",))]
                else:
                    targets.append(path)
        store = os.path.join(self.work, REUSE_DIR)
        if reuse.is_link_or_junction(store):
            self.say("the reuse store %s is a junction or link: not entered or emptied" % store)
        elif os.path.isdir(store):
            used = {e["key"] for r in self.reports.values() for e in r["recipes"] if e.get("reused") or e.get("stored")}
            reuse_on = self.reuse_state == store
            targets += [path for name, path in children(store)
                        if name.startswith(".tmp-") or (reuse_on and name not in used)]
        removed = failed = 0
        for path in targets:
            try:
                reuse.remove_path(path)
                removed += 1
            except OSError as x:
                failed += 1
                self.say("warning: %s could not be removed (%s)" % (path, x))
        self.swept = {"removed": removed, "failed": failed}

    def _sweep_list(self, folder):
        """The sorted names in `folder`, or none with one warning line when it cannot be listed (never a refusal)."""
        try:
            return sorted(os.listdir(folder))
        except OSError as e:
            self.say("warning: %s could not be listed (%s)" % (folder, e))
            return []

    def reused_count(self):
        return sum(1 for r in self.reports.values() for e in r["recipes"] if e.get("reused"))

    def common(self):
        return {"format": 1, "stamp": self.stamp,
                "inputs": {"user_data": self.ud, "engine": os.path.abspath(self.engine),
                           "game": os.path.abspath(self.game), "doa2u": os.path.abspath(self.doa2u), "xbe": self.xbe,
                           "cache": self.cache, "expected": self.expected},
                "guards": GUARDS["from_game" if self.from_game else "nt" if os.name == "nt" else "posix"],
                "state_actions": [a for a in self.actions if not a.startswith(self.C + " moved to")
                                  and a != "%s renamed to %s" % (self.N, self.C)],
                "swap_actions": [a for a in self.actions if a.startswith(self.C + " moved to")
                                 or a == "%s renamed to %s" % (self.N, self.C)],
                "rename_check_left": self.rename_check_left,
                "no_eyes": self.no_eyes, "no_neck": self.no_neck, "editor_sources_missing": self.sources_missing,
                "conversions": {route: {"report": os.path.join(self.cache, route, "conversion-report.json"),
                                        "totals": self.reports[route]["totals"]} for route in sorted(self.reports)},
                "failed": self.failed, "skipped": self.skipped, "plan_failures": self.plan_failures,
                "archived_previous": self.archived, "seconds": round(time.monotonic() - self.started, 1)}

    def write_report(self, report):
        """Write the report to <ud>/costumes_work/doa2u-import-<stamp>[-n].json (temp + rename); (path, None) or
        (None, error text). The temp file never stays behind; a later run's step 3 also sweeps one a kill left."""
        path = free_name(self.work, "doa2u-import-" + self.stamp, ".json")
        temp = path + ".tmp%d" % os.getpid()
        report["report_path"] = path
        try:
            with open(temp, "w", encoding="utf-8") as f:
                json.dump(report, f, indent=1, sort_keys=True, default=str)
                f.write("\n")
            os.replace(temp, path)
            return path, None
        except OSError as e:
            report["report_path"] = None
            try:
                if os.path.lexists(temp):
                    os.remove(temp)
            except OSError:
                pass
            return None, "%s could not be written (%s)" % (path, e)

    def fail_report(self, refusal):
        """m4: a short report of a refused or failed run (after the lock), at the same path pattern."""
        report = dict(self.common(), result="refused", refusal=str(refusal), step=self.step)
        if self.from_game:
            report.update(from_game=True, refusal_code=refusal.code)
        path, error = self.write_report(report)
        self.fail_path = path
        self.say("report: %s" % path if path else "warning: %s" % error)

    def finish(self, recipes, left_out, lib):
        report = dict(self.common(), result="done", recipes=len(recipes), left_out_recipes=list(left_out),
                      plans_folder=self.plans_folder, plans=self.plan_reports, library=lib, folder=self.C,
                      cache_bytes=self.cache_bytes())
        if self.from_game:
            report.update(result=READY, from_game=True, folder=self.N, ready_marker=self.M, versions=self.versions,
                          plans_removed=self.plans_removed, reuse=self.reuse_state, reused=self.reused_count(),
                          swept=self.swept)
        report["seconds"] = round(time.monotonic() - self.started, 1)
        path, error = self.write_report(report)
        report["report_write_error"] = error
        self.summary(report)
        if error and self.from_game:   # N + M are in place: a warning, and the run is still ready
            self.say("warning: the new library IS ready in %s; the report %s" % (self.N, error))
        elif error:   # m1: the swap is done, so this is a warning and the run still succeeds
            self.say("warning: the new library IS installed in %s; the report %s" % (self.C, error))
        if self.from_game:
            self.at("phase", READY)
            self.at("result", READY, path or "-")
        return report

    def summary(self, report):
        lib = report["library"]
        self.say("outfits per character: " + ", ".join("%s: %d" % (c, v["outfits"])
                                                       for c, v in sorted(lib["per_character"].items())))
        self.say("outfits written: %d, parts %d, files %d" % (lib["outfits"], lib["parts"], lib["files"]))
        for o in lib["left_out"]:
            self.say("left out: %s/%s: %s" % (o["character"], o["label"], o["reason"]))
        for e in report["failed"] + report["skipped"]:
            self.say("not converted: %s (%s): %s" % (e["asset"], e["route"], e["reason"]))
        if report["archived_previous"]:
            self.say("previous library: %s" % report["archived_previous"])
        self.say("cache: %s (%d bytes)" % (self.cache, report["cache_bytes"]))
        if self.from_game:
            self.say("new library: %s (put in place when the game next starts)" % self.N)
        else:
            self.say("costumes/doa2u: %s" % self.C)
        self.say("report: %s" % report["report_path"])


def run_import(user_data, *, engine_dir, game_dir, doa2u_dir, cache=None, expected=None, clock=None,
               game_running=None, convert_fn=None, from_game=False, progress=None, machine=None) -> dict:
    """Import every DOA2U costume into <user_data>/costumes/doa2u (the steps in the module docstring) and return the
    report (also written to <ud>/costumes_work/doa2u-import-<stamp>.json). cache: default <ud>/costumes_work/
    doa2u-cache; expected: the expected-hash list (default the package's data/expected_outputs.json; absent = no
    known copy). Test seams: clock() -> datetime (default local time), game_running() -> bool (default the tasklist /
    ps check), convert_fn (default convert.convert). Raises ImportRefused on every refusal or failure.
    from_game: the --from-game mode (module docstring); progress: a callable taking one `@` line str (emit prints
    them); machine() -> (cores, free RAM bytes), the slot rule's readings (default convert.machine)."""
    return _Run(user_data, engine_dir, game_dir, doa2u_dir, cache, expected, clock, game_running, convert_fn,
                from_game=from_game, progress=progress, machine=machine).run()

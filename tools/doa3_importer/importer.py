"""End-to-end DOA3 costume importer orchestrator.

Stdlib only. Validates DOA4 + DOA3 inputs, derives engine templates on `--from-game`, converts all 91 recipes across
editor and pivot routes with reuse caching, plans outfits with DOA3 eye/neck offsets, builds the Format 2 library into
`<user_data>/costumes_work/doa3.new`, and either writes `doa3-import.json` + `costumes_work/doa3.ready` (`--from-game`)
or swaps into `<user_data>/costumes/doa3` (standalone).
"""
import datetime
import errno
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time

from . import DATA_DIR, ImportRefused, LOCKED, NO_SPACE, NO_WRITE, OTHER, READ_ERROR, REFUSAL_CODES, convert, library, load_data, reuse, sources, split

if __package__ and "." in __package__:
    from .. import doa2u_importer as _doa2u
    from ..doa2u_importer import importer as _doa2u_importer
    from ..doa2u_importer import templates
else:
    import doa2u_importer as _doa2u
    from doa2u_importer import importer as _doa2u_importer
    from doa2u_importer import templates

default_cfg_enabled = _doa2u_importer.default_cfg_enabled
CFG_REFUSAL = _doa2u_importer.CFG_REFUSAL

DEFAULT_EXPECTED = os.path.join(DATA_DIR, "expected_outputs.json")
GAME_IMAGE = "dead_or_alive_4.exe"
POSIX_NAME = "dead_or_alive_4"
CANNOT_TELL = "cannot tell whether DOA4 is running"
CLOSE_FIRST = "close DOA4 first"
HELD = "if DOA4 is running, close it first"
REUSE_DIR = "doa3-reuse"
VERSION_FILE = "doa3-import.json"
READY = "ready"
CHECK_TIMEOUT = 30
RENAME_TRIES, RENAME_WAIT = 20, 0.25
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)
RENAME_CHECK = re.compile(r"^doa3\.rename-check-(\d{8}-\d{6})(?:-(\d+))?$")
_EMIT_LOCK = threading.Lock()
_DEFAULT_CONVERT = object()
_DISK_FULL_ERRNOS = tuple(
    getattr(errno, name)
    for name in ("ENOSPC", "EDQUOT", "ERROR_DISK_FULL", "ERROR_HANDLE_DISK_FULL")
    if hasattr(errno, name)
)
_DISK_FULL_WINERRORS = (39, 112)


def emit(line: str):
    """Write one UTF-8 line and flush stdout under a lock for worker-thread progress safety."""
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


class _Lock:
    """Non-blocking single-byte advisory lock at `<ud>/costumes_work/doa3.lock`."""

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
            raise ImportRefused(self.path, "another DOA3 import is running for this user data", code=LOCKED)
        self.fd = fd
        return self

    def __exit__(self, *exc):
        try:
            if os.name == "nt":
                import msvcrt

                os.lseek(self.fd, 0, 0)
                msvcrt.locking(self.fd, msvcrt.LK_UNLCK, 1)
        except OSError:
            pass
        os.close(self.fd)
        return False


def default_game_running(system=None) -> bool:
    """Return True if `dead_or_alive_4.exe` is running."""
    system = os.name if system is None else system
    if system == "nt":
        argv = ["tasklist", "/FI", f"IMAGENAME eq {GAME_IMAGE}", "/NH"]
        needle = GAME_IMAGE
        extra = {"creationflags": NO_WINDOW}
    else:
        argv = ["ps", "-A", "-o", "comm="]
        needle = POSIX_NAME
        extra = {}
    try:
        p = subprocess.run(argv, capture_output=True, text=True, timeout=CHECK_TIMEOUT, stdin=subprocess.DEVNULL, **extra)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise ImportRefused(CANNOT_TELL, str(exc)) from exc
    if p.returncode != 0:
        raise ImportRefused(CANNOT_TELL, f"exit {p.returncode}")
    return any(needle in line for line in (p.stdout or "").lower().splitlines())


def free_name(folder, base, ext=""):
    """Return `<folder>/<base><ext>`, adding `-1`, `-2`, ... if occupied."""
    path, n = os.path.join(folder, base + ext), 0
    while os.path.lexists(path):
        n += 1
        path = os.path.join(folder, f"{base}-{n}{ext}")
    return path


def _sha1_file(path):
    h = hashlib.sha1()
    with open(path, "rb") as fh:
        while True:
            chunk = fh.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def _write_new(path, data):
    temp = path + f".tmp{os.getpid()}"
    try:
        try:
            with open(temp, "wb") as fh:
                fh.write(data)
            _rename(temp, path)
        finally:
            if os.path.lexists(temp):
                _remove(temp)
    except OSError as exc:
        raise ImportRefused(
            path,
            f"could not be written ({exc})",
            code=NO_SPACE if _disk_full(exc) else NO_WRITE,
        ) from exc


def _rename(src, dst):
    if os.path.lexists(dst):
        raise FileExistsError(errno.EEXIST, "already exists", dst)
    for attempt in range(RENAME_TRIES):
        try:
            os.rename(src, dst)
            return
        except PermissionError:
            if os.name != "nt" or attempt == RENAME_TRIES - 1:
                raise
            time.sleep(RENAME_WAIT)


def _remove(path):
    os.remove(path)


def _one_line(text):
    return " ".join(str(text).split())


def _disk_full(exc):
    return getattr(exc, "errno", None) in _DISK_FULL_ERRNOS or getattr(exc, "winerror", None) in _DISK_FULL_WINERRORS


def _inside(path, root):
    try:
        p = os.path.normcase(os.path.abspath(path))
        r = os.path.normcase(os.path.abspath(root))
        return p == r or p.startswith(r.rstrip(os.sep) + os.sep)
    except (OSError, ValueError):
        return False


def _call_doa2u(fn, *args, **kwargs):
    """Run a `doa2u_importer` helper and convert `_doa2u.ImportRefused` to `doa3_importer.ImportRefused`."""
    try:
        return fn(*args, **kwargs)
    except _doa2u.ImportRefused as exc:
        code = exc.code if exc.code in REFUSAL_CODES else OTHER
        raise ImportRefused(exc.path, getattr(exc, "reason", str(exc)), code=code) from exc


class _Run:
    def __init__(self, user_data, engine_dir, game_dir, doa3_dir, cache, expected, clock, game_running, convert_fn,
                 *, from_game=False, progress=None, machine=None):
        self.from_game = from_game
        self.progress = progress
        self.machine = machine or convert.machine
        self.fail_path = None
        self.versions = None
        self.plans_removed = None
        self.reuse_state = None
        self.swept = None
        self.ud = os.path.abspath(user_data)
        self.engine, self.game, self.doa3 = engine_dir, game_dir, doa3_dir
        self.work = os.path.join(self.ud, "costumes_work")
        self.old = os.path.join(self.ud, "costumes_old")
        self.costumes = os.path.join(self.ud, "costumes")
        self.N = os.path.join(self.work, "doa3.new")
        self.M = os.path.join(self.work, "doa3.ready")
        self.C = os.path.join(self.costumes, "doa3")
        self.cache = os.path.abspath(cache) if cache else os.path.join(self.work, "doa3-cache")
        if expected == "-":
            self.expected = None
        elif expected is None:
            self.expected = DEFAULT_EXPECTED if os.path.isfile(DEFAULT_EXPECTED) else None
        else:
            self.expected = expected
        self.stamp = (clock or datetime.datetime.now)().strftime("%Y%m%d-%H%M%S")
        self.game_running = game_running or default_game_running
        self.convert_fn = _DEFAULT_CONVERT if convert_fn is None else convert_fn
        self.actions = []
        self.started = time.monotonic()
        self.step = "starting"
        self.locked = False
        self.xbe = None
        self.afs_folder = None
        self.archived = None
        self.reports = {}
        self.failed = []
        self.skipped = []
        self.no_eyes = {}
        self.no_neck = {}
        self.pivot_rows = {}
        self.neck_rows = {}
        self.sources_missing = []
        self.plan_failures = []
        self.rename_check_left = []
        self.plans_folder = None
        self.plan_reports = {}

    def say(self, text):
        emit(f"doa3_importer: {text}")

    def act(self, text):
        self.actions.append(text)
        self.say(text)

    def at(self, *fields):
        if self.progress is not None:
            self.progress("@" + " ".join(_one_line(x) for x in fields))

    def run(self):
        try:
            return self.steps()
        except ImportRefused as exc:
            self.at("refused", exc.code, exc)
            self.at("result", "failed", self.fail_path or "-")
            raise

    def steps(self):
        try:
            self.at("phase", "checking")
            self.step = "checking the inputs"
            self.inputs()
            if not self.from_game:
                self.step = "checking whether DOA4 is running"
                self.process_check()
            self.step = "taking the import lock"
            with _Lock(os.path.join(self.work, "doa3.lock")):
                self.locked = True
                try:
                    return self.locked_steps()
                except OSError as exc:
                    refusal = ImportRefused(self.ud, f"the import stopped while {self.step} ({exc})", code=self.code_of(exc))
                    self.fail_report(refusal)
                    raise refusal from exc
                except ImportRefused as exc:
                    self.fail_report(exc)
                    raise
        except OSError as exc:
            raise ImportRefused(self.ud, f"the import stopped while {self.step} ({exc})") from exc

    def inputs(self):
        if not os.path.lexists(self.ud):
            raise ImportRefused(self.ud, "not found (choose the DOA4 user data folder)")
        if not os.path.isdir(self.ud):
            raise ImportRefused(self.ud, "is not a folder (choose the DOA4 user data folder)")
        _call_doa2u(sources.check_doa4, self.game)
        info = sources.check_doa3(self.doa3, os.path.join(self.work, "doa3-xbe"))
        if isinstance(info, dict):
            self.xbe = info["xbe"]
            self.afs_folder = info.get("afs_folder") or sources.resolve_doa3_folder(self.doa3)
        else:
            self.xbe = info
            self.afs_folder = sources.resolve_doa3_folder(self.doa3)

    def process_check(self):
        if self.game_running():
            raise ImportRefused(CLOSE_FIRST, f"{GAME_IMAGE} is running")

    def cfg_check(self):
        if default_cfg_enabled():
            raise ImportRefused(sys.executable, CFG_REFUSAL)

    def locked_steps(self):
        self.step = "checking Windows Control Flow Guard (CFG)"
        self.cfg_check()
        self.step = "handling the leftover states"
        self.leftovers()
        if self.from_game:
            self.at("phase", "templates")
            self.step = "deriving the template files"
            _call_doa2u(templates.derive_templates, self.game, os.path.join(self.engine, "_internal", "data"))
        else:
            self.step = "checking that costumes/doa3 can be renamed"
            self.round_trip()
        self.step = "reading the recipes"
        recipes, left_out = convert.build_recipes(DATA_DIR)
        table = split.load_table()
        self.step = "reading the eye pivots"
        self.pivots(recipes)
        self.step = "converting"
        self.at("phase", "converting")
        self.conversions(recipes, left_out, table)
        self.step = "reading the conversions"
        by_character = self.converted(recipes)
        self.step = "planning"
        self.at("phase", "planning")
        plans = self.plans(recipes, by_character, table)
        self.step = "writing the library"
        self.at("phase", "writing")
        lib = library.build(plans, self.N)
        if lib["outfits"] == 0:
            raise ImportRefused(self.N, "no outfit survived: the old costumes/doa3 is kept")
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

    def rename_checks(self):
        found = []
        for name in os.listdir(self.old):
            m = RENAME_CHECK.match(name)
            if m and os.path.isdir(os.path.join(self.old, name)):
                found.append(((m.group(1), int(m.group(2) or 0)), os.path.join(self.old, name)))
        found.sort()
        if found and not os.path.lexists(self.C):
            _, newest = found.pop()
            _rename(newest, self.C)
            self.act(f"{newest} renamed back to {self.C} (an interrupted rename check)")
        self.rename_check_left = [path for _, path in found]
        for path in self.rename_check_left:
            self.say(f"left alone: {path} (an interrupted rename check)")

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
            ours = name.startswith("doa3.ready.tmp") or (name.startswith("doa3-import-") and ".json.tmp" in name)
            if ours and os.path.isfile(os.path.join(self.work, name)):
                _remove(os.path.join(self.work, name))
                self.act(f"{os.path.join(self.work, name)} removed (a temporary file of an earlier run)")
        self.rename_checks()
        n, m, c = os.path.isdir(self.N), os.path.isfile(self.M), os.path.isdir(self.C)
        if not n:
            if m:
                _remove(self.M)
                self.act(f"{self.M} removed (no unfinished import beside it)")
            return
        matches = False
        if m:
            manifest = os.path.join(self.N, "manifest.txt")
            with open(self.M, "rb") as fh:
                first = fh.read(200).split(b"\n")[0].decode("ascii", "replace")
            matches = os.path.isfile(manifest) and first == _sha1_file(manifest)
        if m and matches and not c and not self.from_game:
            _rename(self.N, self.C)
            self.act(f"{self.N} renamed to {self.C} (completing the swap of an interrupted import)")
            _remove(self.M)
            self.act(f"{self.M} removed")
            return
        dest = free_name(self.old, "doa3.new-" + self.stamp)
        _rename(self.N, dest)
        if m and matches and self.from_game:
            self.act(f"{self.N} moved to {dest} (previous ready library superseded)")
        elif m and matches:
            self.act(f"{self.N} moved to {dest} (its swap stalled; the old costumes/doa3 was kept)")
        else:
            self.act(f"{self.N} moved to {dest} (an incomplete import)")
        if m:
            _remove(self.M)
            self.act(f"{self.M} removed")

    def round_trip(self):
        if not os.path.isdir(self.C):
            return
        probe = free_name(self.old, "doa3.rename-check-" + self.stamp)
        try:
            _rename(self.C, probe)
        except OSError as exc:
            raise ImportRefused(CLOSE_FIRST, f"costumes/doa3 cannot be renamed ({exc}); {HELD}") from exc
        try:
            _rename(probe, self.C)
        except OSError as exc:
            raise ImportRefused(
                self.C,
                f"was moved to {probe} by the rename check and could not be moved back ({exc}); "
                "the next run moves it back (or move it back by hand); nothing else was moved",
            ) from exc

    def pivots(self, recipes):
        try:
            with open(self.xbe, "rb") as fh:
                raw = fh.read()
        except OSError as exc:
            raise ImportRefused(self.xbe, f"could not be read ({exc})", code=READ_ERROR) from exc
        self.pivot_rows, self.no_eyes = {}, {}
        for c in sorted({s["source"]["character"] for s in recipes} & set(split.PIVOT_CHARACTERS)):
            try:
                rows = split.xbe_pivots(raw, c)
                split.eyes_file(c, *rows)
            except (ValueError, IndexError) as exc:
                self.no_eyes[c] = f"{type(exc).__name__}: {exc}"
                self.say(f"character {c}: no eyes file ({self.no_eyes[c]}): its bodies use the editor-route conversions")
                continue
            self.pivot_rows[c] = rows
        self.neck_rows, self.no_neck = {}, {}
        for c in sorted({s["source"]["character"] for s in recipes} & set(split.NECK_CHARACTERS)):
            try:
                row = split.xbe_neck(raw, c)
                split.neck_file(c, row)
            except (ValueError, IndexError) as exc:
                self.no_neck[c] = f"{type(exc).__name__}: {exc}"
                self.say(f"character {c}: no neck file ({self.no_neck[c]}): its head is drawn at DOA4's height")
                continue
            self.neck_rows[c] = row

    def slots(self):
        try:
            cores, free = self.machine()
            if cores is None or free is None:
                raise ValueError(f"cores {cores!r}, free RAM {free!r}")
            n = convert.slot_count(cores, free, convert.WORKER_PEAK)
        except Exception as exc:
            self.say(f"conversion slots: 1 (the core count or free RAM could not be read: {exc})")
            return 1
        self.say(f"conversion slots: {n} ({cores} cores, {free // (1024 * 1024)} MB free RAM)")
        return n

    def reuse_context(self):
        root = os.path.join(self.work, REUSE_DIR)
        try:
            version = int(load_data("version.json")["conversion_version"])
            engine = reuse.engine_fingerprint(self.engine)
            pins = reuse.input_pins(self.xbe, self.game, self.afs_folder)
        except (OSError, ValueError, KeyError, TypeError, ImportRefused) as exc:
            why = f"{exc.filename}: {exc.strerror}" if isinstance(exc, OSError) and exc.filename else str(exc)
            self.reuse_state = "off: " + _one_line(why)
            self.say("conversion reuse: off for this run (%s)" % _one_line(why))
            return None
        self.reuse_state = root
        self.say(f"conversion reuse: {root}")
        return dict(store=reuse.Store(root), conversion_version=version, engine_hashes=engine, input_pins=pins)

    def conversions(self, recipes, left_out, table):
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
        self.sources_missing = sorted(wanted - {s["source"]["asset"] for s in recipes})
        for a in self.sources_missing:
            self.say(f"editor source {a}: no recipe (its part is left out by the planner)")
        self.reports = {}
        extra = {}
        if self.progress is not None:
            total, done, lock = len(editor) + len(pivot), [0], threading.Lock()
            self.at("progress", 0, total)

            def one_done(_entry):
                with lock:
                    done[0] += 1
                    self.at("progress", done[0], total)

            extra["progress"] = one_done
        if self.from_game:
            extra.update(max_parallel=self.slots(), slot_cap=convert.MAX_SLOTS)
            context = self.reuse_context()
            if context is not None:
                extra["reuse"] = context
        for route, chosen in (("editor", editor), ("pivot", pivot)):
            self.say(f"converting {len(chosen)} recipes ({route} route) into {os.path.join(self.cache, route)}")
        if self.convert_fn is _DEFAULT_CONVERT:
            self.reports = convert.convert_routes(
                {"editor": editor, "pivot": pivot},
                engine_dir=self.engine,
                cache_root=self.cache,
                game_dir=self.game,
                doa3_dir=self.doa3,
                source_executable=self.xbe,
                expected=self.expected,
                left_out=left_out,
                **extra,
            )
        else:
            for route, chosen in (("editor", editor), ("pivot", pivot)):
                self.reports[route] = self.convert_fn(
                    chosen,
                    engine_dir=self.engine,
                    cache_dir=os.path.join(self.cache, route),
                    game_dir=self.game,
                    doa3_dir=self.doa3,
                    source_executable=self.xbe,
                    expected=self.expected,
                    left_out=left_out,
                    route=route,
                    **extra,
                )

    def converted(self, recipes):
        cos = {s["source"]["asset"]: s["source"].get("menu_costume") for s in recipes}
        out, self.failed, self.skipped = {}, [], []
        for route in ("editor", "pivot"):
            for e in self.reports[route]["recipes"]:
                if e["status"] in ("ok", "ok-differs"):
                    files = e["outputs"]
                    with open(files[f"runtime/{e['target']}.cat"], "rb") as fh:
                        cat = fh.read()
                    out.setdefault(e["character"], {})[(e["asset"], e["route"])] = {
                        "tpr": files[f"runtime/{e['target']}.tpr"],
                        "cat": cat,
                        "files": files,
                        "cos": cos.get(e["asset"]),
                    }
                elif e["status"] in ("failed", "skipped"):
                    item = {"asset": e["asset"], "route": e["route"], "reason": e["reason"]}
                    (self.failed if e["status"] == "failed" else self.skipped).append(item)
                    self.say(f"{e['status']}: {e['asset']} ({e['route']}): {e['reason']}")
        return out

    def plans(self, recipes, by_character, table):
        marks = split.load_marks()
        try:
            layer_cuts = split.load_layer_cuts()
        except (OSError, ValueError) as exc:
            self.say(f"hair layer table unusable ({exc}): no hair layer rows cut")
            layer_cuts = split.EMPTY_LAYER_CUTS
        in_table = {int(c) for c in table.get("outfits", {})} | {
            e.get("character") for e in table.get("recipes", {}).values()
        }
        with_recipes = {s["source"]["character"] for s in recipes}
        folder = free_name(os.path.join(self.cache, "plans"), self.stamp)
        plans, self.plan_reports, self.plan_failures = [], {}, []
        for c in sorted((in_table & with_recipes) | set(by_character)):
            out = os.path.join(folder, str(c))
            try:
                if c in in_table:
                    plan, blobs = split.plan_character(
                        table, c, by_character.get(c, {}), marks, self.pivot_rows.get(c),
                        out_dir=out, layer_cuts=layer_cuts, neck_row=self.neck_rows.get(c),
                    )
                else:
                    plan, blobs = split.plan_whole(
                        c, by_character[c], self.pivot_rows.get(c),
                        out_dir=out, layer_cuts=layer_cuts, neck_row=self.neck_rows.get(c),
                    )
            except ValueError as exc:
                self.plan_failures.append({"character": c, "reason": str(exc)})
                self.say(f"character {c}: not planned ({exc})")
                continue
            path = split.write_plan(plan, blobs, out)
            with open(path, encoding="utf-8") as fh:
                plans.append(json.load(fh))
            self.plan_reports[c] = {"plan": path, "report": plan["report"]}
        self.plans_folder = folder
        return plans

    def write_ready(self):
        numbers = load_data("version.json")
        self.versions = {k: int(numbers[k]) for k in ("conversion_version", "library_version")}
        _write_new(os.path.join(self.N, VERSION_FILE), (json.dumps(self.versions) + "\n").encode("ascii"))
        _write_new(self.M, (_sha1_file(os.path.join(self.N, "manifest.txt")) + "\n").encode("ascii"))
        self.act(f"{self.M} written (the new library in {self.N} is put in place when the game next starts)")

    def swap(self):
        temp = self.M + f".tmp{os.getpid()}"
        try:
            with open(temp, "wb") as fh:
                fh.write((_sha1_file(os.path.join(self.N, "manifest.txt")) + "\n").encode("ascii"))
            try:
                _rename(temp, self.M)
            finally:
                if os.path.lexists(temp):
                    _remove(temp)
        except OSError as exc:
            raise ImportRefused(
                CLOSE_FIRST,
                f"{self.M} could not be written ({exc}); the new library stays in {self.N}",
            ) from exc
        if os.path.isdir(self.C):
            dest = free_name(self.old, "doa3-" + self.stamp)
            try:
                _rename(self.C, dest)
            except OSError as exc:
                raise ImportRefused(
                    CLOSE_FIRST,
                    f"costumes/doa3 could not be moved to {dest} ({exc}); the old library stays in costumes/doa3",
                ) from exc
            self.archived = dest
            self.act(f"{self.C} moved to {dest} (the previous library)")
        try:
            _rename(self.N, self.C)
        except OSError as exc:
            raise ImportRefused(CLOSE_FIRST, f"{self.N} could not be renamed to costumes/doa3 ({exc})") from exc
        self.act(f"{self.N} renamed to {self.C}")
        try:
            _remove(self.M)
        except OSError as exc:
            raise ImportRefused(
                self.M,
                f"could not be removed ({exc}); the new library IS installed in costumes/doa3",
            ) from exc

    def remove_plans(self):
        try:
            shutil.rmtree(self.plans_folder)
            self.plans_removed = True
        except OSError as exc:
            self.plans_removed = False
            self.say(f"warning: the plans folder {self.plans_folder} could not be removed ({exc})")

    def _sweep_list(self, folder):
        try:
            return sorted(os.listdir(folder))
        except OSError as exc:
            self.say(f"warning: {folder} could not be listed during sweep ({exc})")
            return []

    def sweep(self):
        default = os.path.join(self.work, "doa3-cache")
        real_default = os.path.normcase(os.path.realpath(default))
        real_cache = os.path.normcase(os.path.realpath(self.cache))
        if real_cache != real_default and not real_cache.startswith(real_default.rstrip(os.sep) + os.sep):
            self.say(f"the conversion cache {self.cache} is not swept (the sweep's only root is {default})")
        targets = []

        def children(folder, keep=()):
            for name in self._sweep_list(folder):
                path = os.path.join(folder, name)
                if name in keep:
                    continue
                if reuse.is_link_or_junction(path):
                    self.say(f"left in place: {path} is a junction or link (never followed)")
                    continue
                yield name, path

        if reuse.is_link_or_junction(default):
            self.say(f"the conversion cache {default} is a junction or link: not entered or emptied")
        elif os.path.isdir(default):
            for name, path in children(default):
                if name in split.ROUTES and os.path.isdir(path):
                    targets.extend(child for _, child in children(path, keep=("conversion-report.json",)))
                else:
                    targets.append(path)
        store = os.path.join(self.work, REUSE_DIR)
        if reuse.is_link_or_junction(store):
            self.say(f"the reuse store {store} is a junction or link: not entered or emptied")
        elif os.path.isdir(store):
            used = {e["key"] for r in self.reports.values() for e in r["recipes"] if e.get("reused") or e.get("stored")}
            reuse_on = self.reuse_state == store
            targets.extend(
                path for name, path in children(store)
                if name.startswith(".tmp-") or (reuse_on and name not in used)
            )
        removed = failed = 0
        for path in targets:
            try:
                reuse.remove_path(path)
                removed += 1
            except OSError as exc:
                failed += 1
                self.say(f"warning: {path} could not be removed ({exc})")
        self.swept = {"removed": removed, "failed": failed}

    def code_of(self, exc):
        if _disk_full(exc):
            return NO_SPACE
        names = (getattr(exc, "filename", None), getattr(exc, "filename2", None))
        return NO_WRITE if any(_inside(n, self.N) for n in names if isinstance(n, str)) else OTHER

    def cache_bytes(self):
        total = 0
        for folder, _, files in os.walk(self.cache):
            for name in files:
                try:
                    total += os.path.getsize(os.path.join(folder, name))
                except OSError:
                    pass
        return total

    def reused_count(self):
        return sum(1 for r in self.reports.values() for e in r["recipes"] if e.get("reused"))

    def common(self):
        return {
            "user_data": self.ud,
            "engine": self.engine,
            "game": self.game,
            "doa3": self.doa3,
            "xbe": self.xbe,
            "cache": self.cache,
            "expected": self.expected,
            "actions": self.actions,
            "rename_check_left": self.rename_check_left,
            "no_eyes": self.no_eyes,
            "no_neck": self.no_neck,
            "editor_sources_missing": self.sources_missing,
            "conversions": {
                route: {
                    "report": os.path.join(self.cache, route, "conversion-report.json"),
                    "totals": self.reports[route]["totals"],
                }
                for route in sorted(self.reports)
            },
            "failed": self.failed,
            "skipped": self.skipped,
            "plan_failures": self.plan_failures,
            "archived_previous": self.archived,
            "seconds": round(time.monotonic() - self.started, 1),
        }

    def write_report(self, report):
        path = free_name(self.work, "doa3-import-" + self.stamp, ".json")
        temp = path + f".tmp{os.getpid()}"
        report["report_path"] = path
        try:
            with open(temp, "w", encoding="utf-8") as fh:
                json.dump(report, fh, indent=1, sort_keys=True, default=str)
                fh.write("\n")
            os.replace(temp, path)
            return path, None
        except OSError as exc:
            report["report_path"] = None
            try:
                if os.path.lexists(temp):
                    os.remove(temp)
            except OSError:
                pass
            return None, f"{path} could not be written ({exc})"

    def fail_report(self, refusal):
        report = dict(self.common(), result="refused", refusal=str(refusal), step=self.step)
        if self.from_game:
            report.update(from_game=True, refusal_code=refusal.code)
        path, error = self.write_report(report)
        self.fail_path = path
        self.say(f"report: {path}" if path else f"warning: {error}")

    def summary(self, report):
        lib = report["library"]
        self.say(
            "outfits per character: "
            + ", ".join(f"{c}: {v['outfits']}" for c, v in sorted(lib["per_character"].items()))
        )
        self.say(f"outfits written: {lib['outfits']}, parts {lib['parts']}, files {lib['files']}")
        for o in lib["left_out"]:
            self.say(f"left out: {o['character']}/{o['label']}: {o['reason']}")
        for e in report["failed"] + report["skipped"]:
            self.say(f"not converted: {e['asset']} ({e['route']}): {e['reason']}")
        if report["archived_previous"]:
            self.say(f"previous library: {report['archived_previous']}")
        self.say(f"cache: {self.cache} ({report['cache_bytes']} bytes)")
        if self.from_game:
            self.say(f"new library: {self.N} (put in place when the game next starts)")
        else:
            self.say(f"costumes/doa3: {self.C}")
        self.say(f"report: {report['report_path']}")

    def finish(self, recipes, left_out, lib):
        report = dict(
            self.common(),
            result="done",
            recipes=len(recipes),
            left_out_recipes=list(left_out),
            plans_folder=self.plans_folder,
            plans=self.plan_reports,
            library=lib,
            folder=self.C,
            cache_bytes=self.cache_bytes(),
        )
        if self.from_game:
            report.update(
                result=READY,
                from_game=True,
                folder=self.N,
                ready_marker=self.M,
                versions=self.versions,
                plans_removed=self.plans_removed,
                reuse=self.reuse_state,
                reused=self.reused_count(),
                swept=self.swept,
            )
        report["seconds"] = round(time.monotonic() - self.started, 1)
        path, error = self.write_report(report)
        report["report_write_error"] = error
        self.summary(report)
        if error and self.from_game:
            self.say(f"warning: the new library IS ready in {self.N}; the report {error}")
        elif error:
            self.say(f"warning: the new library IS installed in {self.C}; the report {error}")
        if self.from_game:
            self.at("phase", READY)
            self.at("result", READY, path or "-")
        return report


def run_import(user_data, *, engine_dir, game_dir, doa3_dir, cache=None, expected=None, clock=None,
               game_running=None, convert_fn=None, from_game=False, progress=None, machine=None) -> dict:
    """Import every playable DOA3 costume into `<user_data>/costumes/doa3` (or `doa3.new` + `doa3.ready` with `from_game`)."""
    return _Run(
        user_data, engine_dir, game_dir, doa3_dir, cache, expected, clock, game_running, convert_fn,
        from_game=from_game, progress=progress, machine=machine,
    ).run()

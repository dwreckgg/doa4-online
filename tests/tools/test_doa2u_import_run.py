"""Tests for the DOA2U import run (DOA2U phase 2 plan, Task 13c; ledger Q13.12, Q13c.1-Q13c.9).

tools/doa2u_importer/importer.py ties the conversion driver, the plans and the library writer together for a player:
the refusals (inputs, a running DOA4, the import lock, a library folder that cannot be renamed), the leftover states of
an earlier run (N = costumes_work/doa2u.new, M = costumes_work/doa2u.ready, C = costumes/doa2u), the two convert()
calls, the plans, library.build and the swap; cli.py is its command line.

Every fixture here is synthetic (small made-up bytes, no game file is read). convert() is replaced by FakeConvert
(the run_import seam `convert_fn`) except in the end-to-end test, which runs the real driver over the suite's fake
worker. Every swap test asserts a full listing of user data (folders, and files with size + SHA-1) before and after.
Every refusal test asserts the refusal's own text.

Run: py -3 -I tests/tools/test_doa2u_import_run.py   (writes only under per-test temporary folders)
"""
import contextlib
import datetime
import functools
import hashlib
import importlib.util
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if ROOT not in sys.path:
    sys.path.insert(0, ROOT)

from tools.doa2u_importer import ImportRefused, cli, convert, importer, library, manifest2, sources, split  # noqa: E402


def _load(name):
    """A sibling test module loaded by path, no bytecode written (as test_doa2u_library.py loads its fixtures)."""
    path = os.path.join(ROOT, "tests", "tools", name + ".py")
    spec = importlib.util.spec_from_file_location(name + "_fixtures_13c", path)
    module = importlib.util.module_from_spec(spec)
    keep, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = keep
    return module


lt = _load("test_doa2u_library")   # Builder, kasumi_world, leon_world, blob, put
ti = lt.ti                         # test_doa2u_importer: recipe(), FAKE_WORKER, fake, LEON_PIVOTS
blob, put = lt.blob, lt.put

T1 = datetime.datetime(2026, 11, 27, 18, 0, 1)
T2 = datetime.datetime(2026, 11, 27, 18, 5, 2)
S1, S2 = "20261127-180001", "20261127-180502"
NO_WINDOW = 0x08000000   # CREATE_NO_WINDOW (WinBase.h); subprocess.CREATE_NO_WINDOW on Windows
REPORT = re.compile(r"costumes_work/doa2u-import-\d{8}-\d{6}(-\d+)?\.json\Z")


def sha1(data):
    return hashlib.sha1(data).hexdigest()


def read(path):
    with open(path, "rb") as f:
        return f.read()


def tree(root):
    """{relative path: "dir" | (size, sha1) | "report"} of every folder and file under root; an import report JSON
    (its text holds timings) is listed as "report"."""
    out = {}
    if not os.path.isdir(root):
        return out
    for folder, dirs, files in os.walk(root):
        dirs.sort()
        rel = os.path.relpath(folder, root).replace(os.sep, "/")
        if rel != ".":
            out[rel] = "dir"
        for name in sorted(files):
            r = name if rel == "." else rel + "/" + name
            if REPORT.match(r):
                out[r] = "report"
                continue
            if r == "costumes_work/doa2u.lock":   # a held byte lock blocks reads on Windows: listed by size only
                out[r] = (os.path.getsize(os.path.join(folder, name)), "lock")
                continue
            data = read(os.path.join(folder, name))
            out[r] = (len(data), sha1(data))
    return out


def under(prefix, entries):
    """entries (a tree() of some folder) placed at `prefix` inside user data, the folder itself included."""
    out = {prefix: "dir"}
    out.update({prefix + "/" + k: v for k, v in entries.items()})
    return out


def spec_of(data):
    return (len(data), sha1(data))


def pivot_xbe(rows):
    """A one-section synthetic xbe holding eye pivot rows for `rows` = {character: (p17, p21)}: the layout of the
    Task 12b fixture (test_doa2u_importer.py, test_eyes_file_bytes: base 0x10000, section va 0x690000 at file 0x1000,
    pointer at 0x6978e0 + character * 4, rows at dim + bone * 16). A character without a pointer reads address 0x110:
    xbe_pivots refuses it ("no section holds"). A value may carry a third row, (p17, p21, p1): row 1, the neck row
    split.xbe_neck reads (fix 4); without it row 1 is all zero."""
    raw = bytearray(0x11000)
    struct.pack_into("<I", raw, 0x104, 0x10000)
    struct.pack_into("<II", raw, 0x11C, 1, 0x10200)
    struct.pack_into("<5I", raw, 0x200, 0, 0x690000, 0x10000, 0x1000, 0x10000)
    for i, (c, value) in enumerate(sorted(rows.items())):
        p17, p21, p1 = (tuple(value) + ((0.0, 0.0, 0.0),))[:3]
        dim = 0x696800 + 0x200 * i
        struct.pack_into("<I", raw, 0x1000 + 0x78e0 + c * 4, dim)
        struct.pack_into("<3f", raw, 0x1000 + dim - 0x690000 + 1 * 16, *p1)
        struct.pack_into("<3f", raw, 0x1000 + dim - 0x690000 + 17 * 16, *p17)
        struct.pack_into("<3f", raw, 0x1000 + dim - 0x690000 + 21 * 16, *p21)
    return bytes(raw)


class Stop(Exception):
    """Raised by a FakeConvert built with stop=True: ends a run at its first conversion, so a test reads the state that
    steps 1-4 left."""


class FakeConvert:
    """Stand-in for convert.convert (run_import's `convert_fn` seam). Contract, from convert.py: keyword arguments
    engine_dir, cache_dir, game_dir, doa2u_dir, source_executable, expected, left_out, route, alternate_assets (fix 2b
    P6: recorded in `calls`; a value that is not a frozenset, as convert.load_alternate_assets returns, is a TypeError),
    solid_assets (fix 3 P4, ruling F3-R7: the same, as convert.load_solid_assets returns)
    (any other keyword is a TypeError, as the real signature without the test-only ones); route must be 'editor' or
    'pivot' (route_for
    refuses others; run_import always forces one); an asset twice in one call is refused (convert.py:446-447); each
    ok entry's `outputs` are files on disk under cache_dir (output_files: runtime/<target>.tpr, .cat, doa2u-*.bin);
    the report is written to <cache_dir>/conversion-report.json (convert.py:477-482). Bytes: `cats` / `tprs`
    {(asset, route): bytes}, else made-up bytes salted by `salt` (a second run's files differ from the first's)."""

    def __init__(self, cats=None, tprs=None, fail=(), skip=(), salt="run1", stop=False, differs=()):
        self.cats, self.tprs, self.fail, self.skip = cats or {}, tprs or {}, set(fail), set(skip)
        self.differs = set(differs)   # converted, status "ok-differs" (a known copy disagreed; still written)
        self.salt, self.stop, self.calls = salt, stop, []

    def __call__(self, recipes, *, engine_dir, cache_dir, game_dir, doa2u_dir, source_executable, expected=None,
                 left_out=None, route=None, alternate_assets=None, solid_assets=None):
        if self.stop:
            raise Stop()
        if route not in split.ROUTES:
            raise ImportRefused("route=%r" % (route,), "is not 'editor' or 'pivot'")
        if alternate_assets is not None and type(alternate_assets) is not frozenset:
            raise TypeError("alternate_assets is a %s, not a frozenset" % type(alternate_assets).__name__)
        if solid_assets is not None and type(solid_assets) is not frozenset:
            raise TypeError("solid_assets is a %s, not a frozenset" % type(solid_assets).__name__)
        assets = [s["source"]["asset"] for s in recipes]
        self.calls.append(dict(route=route, assets=assets, cache=cache_dir, expected=expected,
                               source_executable=source_executable, engine_dir=engine_dir, game_dir=game_dir,
                               doa2u_dir=doa2u_dir, left_out=left_out, alternate_assets=alternate_assets,
                               solid_assets=solid_assets))
        cache = os.path.abspath(cache_dir)
        entries, seen = [], set()
        for s in recipes:
            asset, c, target = s["source"]["asset"], s["source"]["character"], s["target"]["asset"]
            if asset in seen:
                raise ImportRefused(asset, "appears twice in the recipe list")
            seen.add(asset)
            e = dict(asset=asset, character=c, target=target, route=route, status="ok", outputs={}, reason=None)
            if asset in self.fail or asset in self.skip:
                e.update(status="failed" if asset in self.fail else "skipped", reason="fake %s" % asset)
                entries.append(e)
                continue
            run = os.path.join(cache, "%s-1-fake" % asset, "build", "runtime")
            tag = "%s %s %s" % (asset, route, self.salt)
            e["outputs"] = {
                "runtime/%s.tpr" % target: put(os.path.join(run, target + ".tpr"),
                                               self.tprs.get((asset, route)) or blob("tpr " + tag)),
                "runtime/%s.cat" % target: put(os.path.join(run, target + ".cat"),
                                               self.cats.get((asset, route)) or blob("cat " + tag, 48)),
                "runtime/doa2u-surface.bin": put(os.path.join(run, "doa2u-surface.bin"), blob("surface " + tag))}
            if asset in self.differs:
                e["status"] = "ok-differs"
            entries.append(e)
        statuses = [e["status"] for e in entries]
        report = dict(format=1, cache=cache, recipes=entries, left_out=list(left_out or []),
                      skips=[dict(asset=e["asset"], reason=e["reason"]) for e in entries if e["status"] == "skipped"],
                      failures=[dict(asset=e["asset"], reason=e["reason"]) for e in entries if e["status"] == "failed"],
                      totals=dict(attempted=len(entries), ok=statuses.count("ok"), ok_differs=statuses.count("ok-differs"),
                                  failed=statuses.count("failed"), skipped=statuses.count("skipped")))
        os.makedirs(cache, exist_ok=True)
        with open(os.path.join(cache, "conversion-report.json"), "w", encoding="utf-8") as f:
            json.dump(report, f)
        return report

    def converted(self):
        return {(a, c["route"]) for c in self.calls for a in c["assets"]}


def c_files(asset, salt):
    """The library folder FakeConvert's made-up bytes give for one plan_whole editor recipe (names: ledger Q13.5),
    manifest.txt left out (it is checked by parsing it)."""
    tag = "%s editor %s" % (asset, salt)
    return {"%s-ed.tpr" % asset: spec_of(blob("tpr " + tag)), "%s-whole.cat" % asset: spec_of(blob("cat " + tag, 48)),
            "%s-ed-surface.bin" % asset: spec_of(blob("surface " + tag))}


class RunCase(unittest.TestCase):
    """One synthetic user data folder per test; sources' two checks and build_recipes patched (s5_check S1: the real
    pin checks cannot pass a synthetic folder; `inputs_refused` keeps them real)."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="t13c_")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        t = self.tmp
        self.ud = os.path.join(t, "ud")
        os.makedirs(self.ud)
        self.engine, self.game, self.doa2u = (os.path.join(t, n) for n in ("editor", "game", "doa2u"))
        self.cache = os.path.join(t, "cache")
        self.expected = os.path.join(t, "no-expected.json")
        self.xbe = put(os.path.join(t, "xbe", "DOA2.xbe"), pivot_xbe({}))
        self.recipes = [ti.recipe("tin01", 1, "tin00")]
        self.inputs, self.patchers = [], []
        self.patch((sources, "check_doa4"), (sources, "check_doa2u"), (convert, "build_recipes"))
        self.addCleanup(self.unpatch)
        self.out = io.StringIO()

    def patch(self, *targets):
        for target, value in targets:
            p = mock.patch.object(target, value, side_effect=getattr(self, "_" + value))
            p.start()
            self.patchers.append(p)

    def unpatch(self):
        while self.patchers:
            self.patchers.pop().stop()

    def _check_doa4(self, game_dir, pins=None):
        self.inputs.append(("check_doa4", game_dir, pins))
        return dict(key="retail", label="DOA4 original")

    def _check_doa2u(self, folder, work_dir, *a, **k):
        self.inputs.append(("check_doa2u", folder, work_dir))
        return self.xbe

    def _build_recipes(self, data_dir):
        self.inputs.append(("build_recipes", data_dir))
        return [json.loads(json.dumps(r)) for r in self.recipes], []

    def run_import(self, fake=None, clock=T1, running=False, **kw):
        args = dict(engine_dir=self.engine, game_dir=self.game, doa2u_dir=self.doa2u, cache=self.cache,
                    expected=self.expected, clock=lambda: clock, game_running=lambda: running,
                    convert_fn=fake if fake is not None else FakeConvert())
        args.update(kw)
        with contextlib.redirect_stdout(self.out):
            return importer.run_import(self.ud, **args)

    def refused(self, *a, **kw):
        with self.assertRaises(ImportRefused) as cm:
            self.run_import(*a, **kw)
        return str(cm.exception)

    # paths
    def p(self, *rel):
        return os.path.join(self.ud, *rel)

    @property
    def C(self):
        return self.p("costumes", "doa2u")

    @property
    def N(self):
        return self.p("costumes_work", "doa2u.new")

    @property
    def M(self):
        return self.p("costumes_work", "doa2u.ready")

    def work(self, reports=0, lock=True):
        out = {"costumes": "dir", "costumes_old": "dir", "costumes_work": "dir"}
        if lock:
            out["costumes_work/doa2u.lock"] = (0, "lock")
        return out

    def with_reports(self, entries, stamps):
        for s in stamps:
            entries["costumes_work/doa2u-import-%s.json" % s] = "report"
        return entries

    def new_c(self, after, salt, assets=("tin01",)):
        """The listing entries of a fresh costumes/doa2u: the library files of `assets` with FakeConvert's bytes, and
        manifest.txt as found (checked here: manifest2 accepts it and it holds exactly these outfits)."""
        out = {}
        for a in assets:
            out.update(c_files(a, salt))
        r = manifest2.parse(read(os.path.join(self.C, "manifest.txt")))
        self.assertTrue(r.ok, r.error)
        self.assertEqual(sorted(o.label for o in r.outfits), sorted(assets))
        out["manifest.txt"] = after["costumes/doa2u/manifest.txt"]
        return under("costumes/doa2u", out)

    def first_run(self, salt="run1"):
        """A clean first import (T1): returns (report, the listing of user data after it)."""
        report = self.run_import(FakeConvert(salt=salt))
        after = tree(self.ud)
        want = self.with_reports(self.work(), [S1])
        want.update(self.new_c(after, salt))
        self.assertEqual(after, want)
        return report, after

    def fail_report(self, stamp):
        """The import report JSON of `stamp` (None: the only one there is)."""
        work = self.p("costumes_work")
        names = sorted(n for n in os.listdir(work) if REPORT.match("costumes_work/" + n))
        name = "doa2u-import-%s.json" % stamp if stamp else names[0]
        if not stamp:
            self.assertEqual(len(names), 1, names)
        with open(os.path.join(work, name), encoding="utf-8") as f:
            return json.load(f)

    def plant(self, rel, files):
        for name, data in files.items():
            put(self.p(*rel.split("/"), name), data)


# ------------------------------------------------------------------------------------------------- the plan's six
class SwapTests(RunCase):
    def test_rerun_moves_previous_out_of_costumes(self):
        r1, before = self.first_run("run1")
        self.assertEqual(r1["folder"], self.C)
        self.assertIsNone(r1["archived_previous"])
        old_c = tree(self.C)
        r2 = self.run_import(FakeConvert(salt="run2"), clock=T2)
        after = tree(self.ud)
        want = self.with_reports(self.work(), [S1, S2])
        want.update(self.new_c(after, "run2"))
        want.update(under("costumes_old/doa2u-" + S2, old_c))     # outside costumes/: Load never reads it (Step 0 a)
        self.assertEqual(after, want)
        self.assertEqual(r2["archived_previous"], self.p("costumes_old", "doa2u-" + S2))
        self.assertNotEqual(old_c, tree(self.C))                  # the new library is not the old one (salted bytes)

    def test_failed_build_leaves_old_output(self):
        self.first_run()
        before = tree(self.ud)

        def refuse(plans, out_dir, **kw):
            os.makedirs(out_dir)
            put(os.path.join(out_dir, "manifest.txt"), b"doa4-costumes 2\nbroken\n")
            raise ImportRefused(out_dir, "check (a) parse: line 2: broken")
        with mock.patch.object(library, "build", side_effect=refuse):
            text = self.refused(FakeConvert(salt="run2"), clock=T2)
        self.assertEqual(text, "%s: check (a) parse: line 2: broken" % self.N)
        want = dict(before)
        want.update(under("costumes_work/doa2u.new", {"manifest.txt": spec_of(b"doa4-costumes 2\nbroken\n")}))
        want["costumes_work/doa2u-import-%s.json" % S2] = "report"   # the failure report (fix round 1, m4)
        self.assertEqual(tree(self.ud), want)                    # old C byte for byte, N kept, no M
        rep = self.fail_report(S2)
        self.assertEqual((rep["result"], rep["refusal"]), ("refused", text))
        self.assertEqual(sorted(rep["conversions"]), ["editor", "pivot"])

    def test_rerun_with_files_held_open_keeps_old(self):
        if os.name != "nt":
            print("skipped rerun_with_files_held_open_keeps_old: a held file never blocks a rename on %s (Step 0 b); "
                  "round_trip_refused_any_os covers the refusal there" % os.name)
            self.skipTest("Windows only (CreateFileW handle)")
        self.first_run()
        before = tree(self.ud)
        close = hold_open(os.path.join(self.C, "tin01-ed.tpr"))   # as the game opens it (doa4_afs_overlay.cpp:44-45)
        self.addCleanup(close)
        fake = FakeConvert(salt="run2")
        text = self.refused(fake, clock=T2)
        close()
        self.assertRegex(text, r"\Aclose DOA4 first: costumes/doa2u cannot be renamed \(\[WinError 5\] .*\); DOA4 or "
                               r"another program has a file in it open\Z")
        self.assertEqual(fake.calls, [])                         # refused before converting
        before["costumes_work/doa2u-import-%s.json" % S2] = "report"
        self.assertEqual(tree(self.ud), before)                  # C unchanged, costumes_old still empty
        self.assertEqual(self.fail_report(S2)["refusal"], text)

    def test_leftover_work_folder_handled(self):
        self.plant("costumes_work/doa2u.new", {"manifest.txt": b"half", "x.bin": b"partial"})
        left = tree(self.N)
        report = self.run_import()
        after = tree(self.ud)
        want = self.with_reports(self.work(), [S1])
        want.update(self.new_c(after, "run1"))
        want.update(under("costumes_old/doa2u.new-" + S1, left))
        self.assertEqual(after, want)
        self.assertEqual(report["state_actions"], ["%s moved to %s (an unfinished import)"
                                                   % (self.N, self.p("costumes_old", "doa2u.new-" + S1))])
        self.assertIn(report["state_actions"][0], self.out.getvalue())

    def test_interrupted_swap_completed_next_run(self):
        """One case per Q13c.2 step 3 table row that has an action (s5_check S4); a Stop at the first conversion shows
        the state steps 1-4 left. The last case runs on to show the completed swap is followed by a fresh import."""
        new = {"manifest.txt": b"doa4-costumes 2\n", "a.bin": b"new library"}
        good = sha1(new["manifest.txt"]) + "\n"
        old = {"manifest.txt": b"doa4-costumes 2\n#old\n", "b.bin": b"old library"}
        ar_n = "costumes_old/doa2u.new-" + S1
        rows = [  # (name, N, M text, C, expected listing besides the work folders, actions)
            ("M only", None, good, None, {}, ["%s removed (no unfinished import beside it)" % self.M]),
            ("M only, C kept", None, good, old, {"C": old}, ["%s removed (no unfinished import beside it)" % self.M]),
            ("N only", new, None, old, {"C": old, ar_n: new},
             ["%s moved to %s (an unfinished import)" % (self.N, self.p(*ar_n.split("/")))]),
            ("M not matching", new, "0" * 40 + "\n", None, {ar_n: new},
             ["%s moved to %s (an unfinished import)" % (self.N, self.p(*ar_n.split("/"))),
              "%s removed (it does not match %s)" % (self.M, self.N)]),
            ("N + M + C", new, good, old, {"C": old, ar_n: new},
             ["%s moved to %s (the swap had not started: %s was kept)" % (self.N, self.p(*ar_n.split("/")), self.C),
              "%s removed" % self.M]),
            ("N + M, no C", new, good, None, {"C": new},
             ["%s renamed to %s (completing the swap of an interrupted import)" % (self.N, self.C),
              "%s removed" % self.M]),
        ]
        for name, n, m, c, want_rest, actions in rows:
            with self.subTest(name):
                shutil.rmtree(self.ud)
                os.makedirs(self.ud)
                self.out = io.StringIO()
                if n is not None:
                    self.plant("costumes_work/doa2u.new", n)
                if m is not None:
                    put(self.M, m.encode("ascii"))
                if c is not None:
                    self.plant("costumes/doa2u", c)
                put(self.p("costumes_work", "doa2u.ready.tmp1234"), b"x")    # our own temp files: removed
                put(self.p("costumes_work", "doa2u-import-20261127-170000.json.tmp55"), b"{")
                with self.assertRaises(Stop):
                    self.run_import(FakeConvert(stop=True))
                want = self.work()
                for where, files in want_rest.items():
                    want.update(under("costumes/doa2u" if where == "C" else where,
                                      {k: spec_of(v) for k, v in files.items()}))
                self.assertEqual(tree(self.ud), want)
                text = self.out.getvalue()
                for a in actions + ["%s removed (a temporary file of an earlier run)" % self.p("costumes_work", t)
                                    for t in ("doa2u.ready.tmp1234", "doa2u-import-20261127-170000.json.tmp55")]:
                    self.assertIn(a, text)
        # the completed swap, then the fresh import the player asked for: the completed C is archived as usual
        shutil.rmtree(self.ud)
        os.makedirs(self.ud)
        self.plant("costumes_work/doa2u.new", new)
        put(self.M, good.encode("ascii"))
        report = self.run_import()
        self.assertEqual(report["state_actions"], [
            "%s renamed to %s (completing the swap of an interrupted import)" % (self.N, self.C), "%s removed" % self.M])
        after = tree(self.ud)
        want = self.with_reports(self.work(), [S1])
        want.update(self.new_c(after, "run1"))
        want.update(under("costumes_old/doa2u-" + S1, {k: spec_of(v) for k, v in new.items()}))
        self.assertEqual(after, want)

    def test_leftover_state_refusals_move_nothing(self):
        cases = [("N a file", lambda: put(self.N, b"x"), "%s: is not a folder; move it away and run again" % self.N),
                 ("C a file", lambda: put(self.C, b"x"), "%s: is not a folder; move it away and run again" % self.C),
                 ("M a folder", lambda: os.makedirs(self.M), "%s: is a folder, not the marker file; move it away and "
                                                             "run again" % self.M)]
        for name, make, why in cases:
            with self.subTest(name):
                shutil.rmtree(self.ud)
                os.makedirs(self.ud)
                if name != "N a file":
                    self.plant("costumes_work/doa2u.new", {"manifest.txt": b"m"})
                make()
                before = tree(self.ud)
                fake = FakeConvert()
                self.assertEqual(self.refused(fake), why)
                want = dict(before)
                want["costumes_work/doa2u.lock"] = (0, "lock")   # the lock (step 2b) is taken before step 3
                want["costumes_work/doa2u-import-%s.json" % S1] = "report"   # and the failure report (m4)
                self.assertEqual(tree(self.ud), want)
                self.assertEqual(fake.calls, [])

    def test_old_name_taken_gets_suffix(self):
        self.first_run()
        self.plant("costumes_old/doa2u-" + S2, {"x": b"someone's"})
        r = self.run_import(FakeConvert(salt="run2"), clock=T2)
        self.assertEqual(r["archived_previous"], self.p("costumes_old", "doa2u-%s-1" % S2))
        self.assertEqual(tree(self.p("costumes_old", "doa2u-" + S2)), {"x": spec_of(b"someone's")})
        os.makedirs(self.p("costumes_old", "doa2u-%s-2" % S2))   # an empty folder is taken too
        old = tree(self.C)
        r = self.run_import(FakeConvert(salt="run3"), clock=T2)
        self.assertEqual(r["archived_previous"], self.p("costumes_old", "doa2u-%s-3" % S2))
        self.assertEqual(tree(self.p("costumes_old", "doa2u-%s-3" % S2)), old)
        self.assertEqual(tree(self.p("costumes_old", "doa2u-%s-2" % S2)), {})
        self.assertEqual(tree(self.p("costumes_old", "doa2u-%s-1" % S2))["tin01-ed.tpr"],
                         c_files("tin01", "run1")["tin01-ed.tpr"])
        # the report and the plans folder take the same rule (s5_check N7)
        names = sorted(n for n in os.listdir(self.p("costumes_work")) if n.startswith("doa2u-import-"))
        self.assertEqual(names, ["doa2u-import-%s.json" % S1, "doa2u-import-%s-1.json" % S2,
                                 "doa2u-import-%s.json" % S2])
        self.assertEqual(sorted(os.listdir(os.path.join(self.cache, "plans"))), [S1, S2, S2 + "-1"])


def hold_open(path):
    """A CreateFileW(GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING) handle on `path`, as FileSource::Open makes it
    (src/doa4_afs_overlay.cpp:44-45); returns a function that closes it (safe to call twice)."""
    import ctypes
    from ctypes import wintypes
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    k.CreateFileW.restype = wintypes.HANDLE
    k.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID, wintypes.DWORD,
                              wintypes.DWORD, wintypes.HANDLE]
    k.CloseHandle.argtypes = [wintypes.HANDLE]
    h = k.CreateFileW(path, 0x80000000, 0x00000001, None, 3, 0x80, None)
    if h is None or h == ctypes.c_void_p(-1).value:
        raise OSError(ctypes.get_last_error(), "CreateFileW failed on " + path)
    held = [h]

    def close():
        if held:
            k.CloseHandle(held.pop())
    return close


def hold_lock(path):
    """The import lock taken as another run would take it (msvcrt byte lock / flock): returns the fd."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd = os.open(path, os.O_RDWR | os.O_CREAT)
    if os.name == "nt":
        import msvcrt
        os.lseek(fd, 0, 0)
        msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
    else:
        import fcntl
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    return fd


# ----------------------------------------------------------------------------------------------------- refusals
class RefusalTests(RunCase):
    def test_refuses_when_doa4_running(self):
        fake = FakeConvert()
        self.assertEqual(self.refused(fake, running=True), "close DOA4 first: dead_or_alive_4.exe is running")
        self.assertEqual(tree(self.ud), {})          # refused before the lock and the state steps: nothing made
        self.assertEqual(fake.calls, [])

        def cannot():
            raise ImportRefused("cannot tell whether DOA4 is running", "exit 1")
        self.assertEqual(self.refused(fake, game_running=cannot), "cannot tell whether DOA4 is running: exit 1")
        self.assertEqual(tree(self.ud), {})
        # the default check (no seam) is the one run_import calls: a running game seen through tasklist / ps
        line = "dead_or_alive_4.exe   1234 Console   1   50,000 K\n" if os.name == "nt" else "dead_or_alive_4\n"
        with mock.patch.object(importer.subprocess, "run",
                               return_value=subprocess.CompletedProcess([], 0, stdout=line, stderr="")) as run:
            self.assertEqual(self.refused(fake, game_running=None), "close DOA4 first: dead_or_alive_4.exe is running")
        self.assertEqual(run.call_count, 1)
        self.assertEqual(tree(self.ud), {})
        self.assertEqual(fake.calls, [])

    def test_running_check_parses_real_output(self):
        """s5_check S6: the default check over the outputs tasklist / ps give, and every way it cannot run."""
        win = (["tasklist", "/FI", "IMAGENAME eq dead_or_alive_4.exe", "/NH"], "nt",
               "dead_or_alive_4.exe            1234 Console                    1     50,000 K\n",
               "INFO: No tasks are running which match the specified criteria.\n")
        posix = (["ps", "-A", "-o", "comm="], "posix", "bash\ndead_or_alive_4\nps\n", "bash\nps\nsshd\n")
        for argv, system, yes, no in (win, posix):
            cases = [(subprocess.CompletedProcess(argv, 0, stdout=yes, stderr=""), True),
                     (subprocess.CompletedProcess(argv, 0, stdout=no, stderr=""), False),
                     (subprocess.CompletedProcess(argv, 1, stdout="", stderr="ERROR"),
                      "cannot tell whether DOA4 is running: exit 1"),
                     (OSError(2, "No such file or directory"),
                      "cannot tell whether DOA4 is running: [Errno 2] No such file or directory"),
                     (subprocess.TimeoutExpired(argv, 30),
                      "cannot tell whether DOA4 is running: Command '%s' timed out after 30 seconds" % (argv,))]
            for result, want in cases:
                with self.subTest(system=system, want=want):
                    kw = dict(side_effect=result) if isinstance(result, BaseException) else dict(return_value=result)
                    with mock.patch.object(importer.subprocess, "run", **kw) as run:
                        if isinstance(want, bool):
                            self.assertIs(importer.default_game_running(system), want)
                        else:
                            with self.assertRaises(ImportRefused) as cm:
                                importer.default_game_running(system)
                            self.assertEqual(str(cm.exception), want)
                    args, kwargs = run.call_args
                    self.assertEqual(args[0], argv)
                    self.assertEqual(kwargs.get("timeout"), 30)
                    self.assertEqual(kwargs.get("creationflags", 0), NO_WINDOW if system == "nt" else 0)
                    self.assertEqual((kwargs.get("capture_output"), kwargs.get("text")), (True, True))

    def test_second_run_refused_while_locked(self):
        self.first_run()
        before = tree(self.ud)
        fd = hold_lock(self.p("costumes_work", "doa2u.lock"))
        try:
            fake = FakeConvert(salt="run2")
            self.assertEqual(self.refused(fake, clock=T2), "%s: another DOA2U import is running for this user data"
                             % self.p("costumes_work", "doa2u.lock"))
            self.assertEqual(tree(self.ud), before)
            self.assertEqual(fake.calls, [])
        finally:
            os.close(fd)
        self.run_import(FakeConvert(salt="run2"), clock=T2)   # the lock is free again: the run completes
        self.assertTrue(os.path.isdir(self.p("costumes_old", "doa2u-" + S2)))

    def test_zero_outfits_is_failure(self):
        self.first_run()
        before = tree(self.ud)
        fake = FakeConvert(salt="run2", fail={"tin01"})
        self.assertEqual(self.refused(fake, clock=T2), "%s: no outfit survived: the old costumes/doa2u is kept" % self.N)
        after = tree(self.ud)
        n = {k: v for k, v in after.items() if k.startswith("costumes_work/doa2u.new")}
        self.assertEqual(sorted(n), ["costumes_work/doa2u.new", "costumes_work/doa2u.new/manifest.txt"])
        before["costumes_work/doa2u-import-%s.json" % S2] = "report"
        self.assertEqual({k: v for k, v in after.items() if k not in n}, before)   # old C kept, no M
        rep = self.fail_report(S2)   # fix round 1 (m4): a failed run's facts are in a file too
        self.assertEqual((rep["result"], rep["refusal"], rep["stamp"]),
                         ("refused", "%s: no outfit survived: the old costumes/doa2u is kept" % self.N, S2))
        self.assertEqual(rep["failed"], [{"asset": "tin01", "route": "editor", "reason": "fake tin01"}])
        self.assertEqual(rep["conversions"]["editor"]["report"],
                         os.path.join(self.cache, "editor", "conversion-report.json"))

    def test_os_error_becomes_refusal(self):
        """Fix round 1 (m1): an OSError outside the swap is an "import refused" line and exit 1, never a traceback."""
        self.plant("costumes_work/doa2u.new", {"manifest.txt": b"half"})
        real = importer._rename

        def rename(src, dst):
            if src == self.N:
                raise PermissionError(13, "held", src)
            return real(src, dst)
        err = io.StringIO()
        with mock.patch.object(importer, "_rename", rename), mock.patch.object(importer, "default_game_running",
                                                                                return_value=False), \
                mock.patch.object(convert, "convert", FakeConvert()), \
                contextlib.redirect_stderr(err), contextlib.redirect_stdout(self.out):
            code = cli.main(["import", "--user-data", self.ud, "--engine", self.engine, "--game", self.game,
                             "--doa2u", self.doa2u, "--cache", self.cache, "--expected", self.expected])
        self.assertEqual(code, 1)
        want = "%s: the import stopped while handling the leftover states (%s)" % (
            self.ud, PermissionError(13, "held", self.N))
        self.assertEqual(err.getvalue(), "import refused: %s\n" % want)
        self.assertEqual(self.fail_report(stamp=None)["refusal"], want)
        self.assertTrue(os.path.isdir(self.N))                 # nothing moved
        # before the lock: the lock path is a folder, so its open fails; refused by step, no report (no lock held)
        shutil.rmtree(self.ud)
        os.makedirs(self.p("costumes_work", "doa2u.lock"))
        before = tree(self.ud)
        text = self.refused()
        self.assertTrue(text.startswith("%s: the import stopped while taking the import lock ([Errno 13] "
                                        % self.ud), text)
        self.assertEqual(tree(self.ud), before)

    def test_report_write_failure_after_swap_is_warning(self):
        """Fix round 1 (m1): the library is installed; a report that cannot be written is a warning, exit 0, and its
        temporary file is removed."""
        real = os.replace

        def replace(src, dst):
            if REPORT.search(dst.replace(os.sep, "/")):
                raise PermissionError(13, "denied", dst)
            return real(src, dst)
        with mock.patch.object(importer.os, "replace", replace):
            report = self.run_import()
        self.assertIsNone(report["report_path"])
        path = self.p("costumes_work", "doa2u-import-%s.json" % S1)
        self.assertEqual(report["report_write_error"], "%s could not be written (%s)" % (
            path, PermissionError(13, "denied", path)))
        self.assertIn("warning: the new library IS installed in %s; the report %s could not be written" % (self.C, path),
                      self.out.getvalue())
        after = tree(self.ud)
        want = self.work()
        want.update(self.new_c(after, "run1"))
        self.assertEqual(after, want)                          # no report, no temp file left
        self.assertEqual(cli_exit(self, lambda *a, **k: report), 0)

    def test_rename_check_folder_restored(self):
        """Fix round 1 (m2): a kill inside the round trip leaves C in costumes_old/doa2u.rename-check-*. With no C the
        newest such folder is renamed back (printed, in the report); the others, and any with C present, are left and
        named."""
        old_a = {"manifest.txt": b"doa4-costumes 2\n#a\n", "a.bin": b"older check"}
        old_b = {"manifest.txt": b"doa4-costumes 2\n#b\n", "b.bin": b"newer check"}
        older = self.p("costumes_old", "doa2u.rename-check-20261127-170000-1")
        newer = self.p("costumes_old", "doa2u.rename-check-20261127-170000-2")
        self.plant("costumes_old/doa2u.rename-check-20261127-170000-1", old_a)
        self.plant("costumes_old/doa2u.rename-check-20261127-170000-2", old_b)
        report = self.run_import()
        restored = "%s renamed back to %s (an interrupted rename check)" % (newer, self.C)
        self.assertEqual(report["state_actions"], [restored])
        self.assertEqual(report["rename_check_left"], [older])
        self.assertIn("left alone: %s (an interrupted rename check)" % older, self.out.getvalue())
        after = tree(self.ud)
        want = self.with_reports(self.work(), [S1])
        want.update(self.new_c(after, "run1"))
        want.update(under("costumes_old/doa2u-" + S1, {k: spec_of(v) for k, v in old_b.items()}))   # restored, archived
        want.update(under("costumes_old/doa2u.rename-check-20261127-170000-1", {k: spec_of(v) for k, v in old_a.items()}))
        self.assertEqual(after, want)
        # C present: every rename-check folder is left alone and named
        report = self.run_import(FakeConvert(salt="run2"), clock=T2)
        self.assertEqual(report["state_actions"], [])
        self.assertEqual(report["rename_check_left"], [older])
        self.assertTrue(os.path.isdir(older))

    def test_inputs_refused(self):
        """s5_check S1: sources' real checks on synthetic folders (no patch); nothing under user data changes."""
        self.unpatch()
        put(os.path.join(self.game, "default.xex"), b"not a pinned xex")
        put(os.path.join(self.game, "chrtwo.afs"), b"afs")
        fake = FakeConvert()
        missing = os.path.join(self.tmp, "no-such-ud")
        a_file = put(os.path.join(self.tmp, "ud-file"), b"x")
        cases = [(dict(user_data=missing), "%s: not found (choose the DOA4 user data folder)" % missing),
                 (dict(user_data=a_file), "%s: is not a folder (choose the DOA4 user data folder)" % a_file),
                 (dict(), "%s: this default.xex is not a supported DOA4 version (the original DOA4 or Rev 1); SHA-256 %s"
                  % (os.path.join(self.game, "default.xex"), hashlib.sha256(b"not a pinned xex").hexdigest())),
                 (dict(pins=True), "%s: not found here or in its DOA2 subfolder (choose the DOA2U folder that holds "
                                   "datadvd.afs)" % os.path.join(self.doa2u, "datadvd.afs"))]
        for kw, why in cases:
            with self.subTest(why=why[-40:]):
                ud = kw.get("user_data", self.ud)
                ctx = mock.patch.object(sources, "check_doa4", return_value={}) if kw.get("pins") else \
                    contextlib.nullcontext()
                with ctx, self.assertRaises(ImportRefused) as cm:
                    with contextlib.redirect_stdout(self.out):
                        importer.run_import(ud, engine_dir=self.engine, game_dir=self.game, doa2u_dir=self.doa2u,
                                            cache=self.cache, expected=self.expected, clock=lambda: T1,
                                            game_running=lambda: False, convert_fn=fake)
                self.assertEqual(str(cm.exception), why)
                self.assertEqual(tree(self.ud), {})
                self.assertFalse(os.path.exists(missing))
                self.assertEqual(fake.calls, [])


# -------------------------------------------------------------------------------------- faults inside the swap
class FaultTests(RunCase):
    def seam(self, fail):
        """Patch importer's rename / remove seams: `fail(kind, src, dst)` True raises OSError for that call."""
        real_rename, real_remove = importer._rename, importer._remove
        hits = []

        def rename(src, dst):
            if fail("rename", src, dst):
                hits.append(("rename", src, dst))
                raise OSError(13, "injected", dst)
            return real_rename(src, dst)

        def remove(path):
            if fail("remove", path, None):
                hits.append(("remove", path))
                raise OSError(13, "injected", path)
            return real_remove(path)
        return mock.patch.multiple(importer, _rename=rename, _remove=remove), hits

    def test_swap_fault_each_point(self):
        archive = self.p("costumes_old", "doa2u-" + S2)
        points = [
            ("M temp -> M", lambda k, s, d: k == "rename" and d == self.M, "N only"),
            ("C -> costumes_old", lambda k, s, d: k == "rename" and d == archive, "N + M + C"),
            ("N -> C", lambda k, s, d: k == "rename" and s == self.N and d == self.C, "N + M, old C archived"),
            ("remove M", lambda k, s, d: k == "remove" and s == self.M, "C + M"),
        ]
        for name, fail, state in points:
            with self.subTest(name):
                shutil.rmtree(self.ud)
                shutil.rmtree(self.cache, True)
                os.makedirs(self.ud)
                _, first = self.first_run("run1")
                old_c = tree(self.C)
                patch, hits = self.seam(fail)
                with patch:
                    text = self.refused(FakeConvert(salt="run2"), clock=T2)
                self.assertEqual(len(hits), 1, hits)
                # fix round 1 (m3): each point says exactly what the next run does; a rename says "close DOA4 first"
                err = str(OSError(13, "injected", hits[0][-1] if hits[0][0] == "rename" else hits[0][1]))
                self.assertEqual(text, {
                    "N only": "close DOA4 first: %s could not be written (%s); the new library was not installed and "
                              "stays in %s; the next run moves it to costumes_old and imports again"
                              % (self.M, err, self.N),
                    "N + M + C": "close DOA4 first: costumes/doa2u could not be moved to %s (%s); the old library "
                                 "stays in costumes/doa2u and the new one in %s; the next run moves the new one to "
                                 "costumes_old and imports again" % (archive, err, self.N),
                    "N + M, old C archived": "close DOA4 first: %s could not be renamed to costumes/doa2u (%s); the "
                                             "previous library is in %s; the next run renames the new one in first, "
                                             "then imports again" % (self.N, err, archive),
                    "C + M": "%s: could not be removed (%s); the new library IS installed in costumes/doa2u; the next "
                             "run removes the marker, then imports again" % (self.M, err)}[state])
                after = tree(self.ud)
                lib = tree(self.C) if state == "C + M" else tree(self.N)   # where the new library is now
                self.assertEqual({k: v for k, v in lib.items() if k != "manifest.txt"}, c_files("tin01", "run2"))
                marker = spec_of((sha1(read(os.path.join(self.C if state == "C + M" else self.N, "manifest.txt")))
                                  + "\n").encode("ascii"))
                want = self.with_reports(self.work(), [S1, S2])          # S2: the failure report (m4)
                if state == "N only":                    # M's temp file is gone too
                    want.update(under("costumes_work/doa2u.new", lib))
                    want.update(under("costumes/doa2u", old_c))
                elif state == "N + M + C":
                    want.update(under("costumes_work/doa2u.new", lib))
                    want["costumes_work/doa2u.ready"] = marker
                    want.update(under("costumes/doa2u", old_c))
                elif state == "N + M, old C archived":
                    want.update(under("costumes_work/doa2u.new", lib))
                    want["costumes_work/doa2u.ready"] = marker
                    want.update(under("costumes_old/doa2u-" + S2, old_c))
                else:                                    # C + M: the new library is in, the marker stayed
                    want.update(under("costumes/doa2u", lib))
                    want["costumes_work/doa2u.ready"] = marker
                    want.update(under("costumes_old/doa2u-" + S2, old_c))
                self.assertEqual(after, want, state)
                # the next run (fault off) completes it, then imports afresh
                t3, s3 = datetime.datetime(2026, 11, 27, 18, 9, 3), "20261127-180903"
                self.run_import(FakeConvert(salt="run3"), clock=t3)
                after3 = tree(self.ud)
                want3 = self.with_reports(self.work(), [S1, S2, s3])
                want3.update(self.new_c(after3, "run3"))
                if state in ("N only", "N + M + C"):     # the unfinished N is archived, the old C moved out as usual
                    want3.update(under("costumes_old/doa2u.new-" + s3, lib))
                    want3.update(under("costumes_old/doa2u-" + s3, old_c))
                else:                                    # the swap was completed: run2's library is the one moved out
                    want3.update(under("costumes_old/doa2u-" + S2, old_c))
                    want3.update(under("costumes_old/doa2u-" + s3, lib))
                self.assertEqual(after3, want3, state)

    def test_rename_retries_transient_denial(self):
        """_rename on Windows: a PermissionError (a scanner's brief handle) is tried again, RENAME_TRIES times in all;
        elsewhere it is raised at once. A destination that exists is never replaced."""
        src, dst = put(self.p("a", "f"), b"x") and self.p("a"), self.p("b")
        real = os.rename
        for system, failures, moved, calls, sleeps in (("nt", 2, True, 3, 2), ("nt", 99, False, 20, 19),
                                                       ("posix", 1, False, 1, 0)):
            with self.subTest(system=system, failures=failures):
                seen = []

                def rename(a, b):
                    seen.append((a, b))
                    if len(seen) <= failures:
                        raise PermissionError(13, "held", a)
                    return real(a, b)
                with mock.patch.object(importer.os, "rename", rename), \
                        mock.patch.object(importer.os, "name", system), \
                        mock.patch.object(importer.time, "sleep") as sleep:
                    if moved:
                        importer._rename(src, dst)
                    else:
                        with self.assertRaises(PermissionError):
                            importer._rename(src, dst)
                self.assertEqual((len(seen), sleep.call_count), (calls, sleeps))
                self.assertEqual(os.path.isdir(dst), moved)
                if moved:
                    real(dst, src)
        os.makedirs(dst)
        with self.assertRaises(FileExistsError):
            importer._rename(src, dst)
        self.assertEqual((os.path.isdir(src), os.listdir(dst)), (True, []))

    def test_round_trip_refused_any_os(self):
        self.first_run()
        before = tree(self.ud)
        patch, hits = self.seam(lambda k, s, d: k == "rename" and s == self.C and
                                os.path.basename(d).startswith("doa2u.rename-check-"))
        fake = FakeConvert(salt="run2")
        with patch:
            text = self.refused(fake, clock=T2)
        self.assertEqual(len(hits), 1)
        self.assertEqual(text, "close DOA4 first: costumes/doa2u cannot be renamed ([Errno 13] injected: %r); DOA4 "
                               "or another program has a file in it open" % hits[0][2])
        self.assertEqual(os.path.dirname(hits[0][2]), self.p("costumes_old"))
        before["costumes_work/doa2u-import-%s.json" % S2] = "report"
        self.assertEqual(tree(self.ud), before)
        self.assertEqual(fake.calls, [])

    def test_refusal_before_step_5_reports_no_neck(self):
        """R3: an import refused before step 5 (here the rename round trip, step 4) still writes its refusal report,
        and it carries no_neck beside no_eyes, both empty."""
        self.first_run()
        patch, hits = self.seam(lambda k, s, d: k == "rename" and s == self.C and
                                os.path.basename(d).startswith("doa2u.rename-check-"))
        with patch:
            text = self.refused(FakeConvert(salt="run2"), clock=T2)
        self.assertEqual(len(hits), 1)
        rep = self.fail_report(S2)
        self.assertEqual((rep["result"], rep["refusal"]), ("refused", text))
        self.assertEqual((rep.get("no_eyes"), rep.get("no_neck")), ({}, {}))

    def test_round_trip_way_back_fails_says_where(self):
        self.first_run()
        old_c = tree(self.C)
        before = tree(self.ud)
        probe = self.p("costumes_old", "doa2u.rename-check-" + S2)
        patch, hits = self.seam(lambda k, s, d: k == "rename" and s == probe and d == self.C)
        fake = FakeConvert(salt="run2")
        with patch:
            text = self.refused(fake, clock=T2)
        self.assertEqual(text, "%s: was moved to %s by the rename check and could not be moved back ([Errno 13] "
                               "injected: %r); the next run moves it back (or move it back by hand); nothing else was "
                               "moved" % (self.C, probe, self.C))
        want = {k: v for k, v in before.items() if not k.startswith("costumes/doa2u")}
        want.update(under("costumes_old/doa2u.rename-check-" + S2, old_c))
        want["costumes_work/doa2u-import-%s.json" % S2] = "report"
        self.assertEqual(tree(self.ud), want)
        self.assertEqual(fake.calls, [])
        # fix round 1 (m2): the next run (fault off) renames it back first, then imports and archives it as usual
        t3, s3 = datetime.datetime(2026, 11, 27, 18, 9, 3), "20261127-180903"
        report = self.run_import(FakeConvert(salt="run3"), clock=t3)
        self.assertEqual(report["state_actions"], ["%s renamed back to %s (an interrupted rename check)"
                                                   % (probe, self.C)])
        self.assertEqual(report["archived_previous"], self.p("costumes_old", "doa2u-" + s3))
        self.assertEqual(tree(report["archived_previous"]), old_c)
        self.assertFalse(os.path.exists(probe))


def cli_exit(case, fake_run):
    with mock.patch.object(importer, "run_import", side_effect=fake_run), \
            contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
        return cli.main(["import", "--user-data", case.ud, "--engine", case.engine, "--game", case.game,
                         "--doa2u", case.doa2u])


# --------------------------------------------------------------------------------------- routes, plans, cache
class RouteTests(RunCase):
    def worlds(self):
        """Characters 5 (Kasumi-like) and 8 (Leon-like) as test_doa2u_library's worlds make them (real plan_character),
        plus 1 (editor, plan_whole), 2 (pivot with eyes) and 6 (pivot whose pivots the xbe refuses: 'no eyes')."""
        kw, lw = lt.kasumi_world(os.path.join(self.tmp, "k")), lt.leon_world(os.path.join(self.tmp, "l"))
        table = {"format": 2, "recipes": dict(kw.table["recipes"], **lw.table["recipes"]),
                 "outfits": kw.table["outfits"], "hairstyles": kw.table["hairstyles"]}
        cats, tprs, specs = {}, {}, []
        for world, c, target in ((kw, 5, "kas01"), (lw, 8, "leo00")):
            for (asset, route), r in sorted(world.recipes.items()):
                cats[(asset, route)] = r["cat"]
                tprs[(asset, route)] = read(r["tpr"])
                if asset not in [s["source"]["asset"] for s in specs]:
                    specs.append(ti.recipe(asset, c, target, menu_costume=world.table["recipes"][asset]["cos"]))
        specs += [ti.recipe("tin01", 1, "tin00"), ti.recipe("jan01", 2, "jan00"), ti.recipe("gen01", 6, "gen00"),
                  ti.recipe("bas01", 9, "bas00")]
        # 9: its xbe row reads, but eyes_file refuses it (0.75 > 0.5): 'no eyes' too, by the second check of step 5
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS, 8: ti.LEON_PIVOTS, 9: ((0.75, 0.0, 0.0), (0.0, 0.0, 0.0))}))
        self.recipes = specs
        return table, FakeConvert(cats=cats, tprs=tprs)

    def test_routes_cover_every_lookup(self):
        table, fake = self.worlds()
        looked = set()
        real = split._Planner.recipe

        def spy(planner, asset, route):
            looked.add((asset, route))
            return real(planner, asset, route)
        with mock.patch.object(split, "load_table", return_value=table), \
                mock.patch.object(split, "load_marks", return_value={}), \
                mock.patch.object(split._Planner, "recipe", spy):
            report = self.run_import(fake)
        calls = {c["route"]: c["assets"] for c in fake.calls}
        kas = sorted(a for a in table["recipes"] if a.startswith("kas"))
        self.assertEqual(sorted(calls["editor"]), sorted(kas + ["leo01", "leo02", "tin01", "gen01", "bas01"]))
        self.assertEqual(sorted(calls["pivot"]), ["jan01", "leo00", "leo01", "leo02", "leo03"])
        self.assertEqual(fake.converted(), looked)                      # every lookup made, nothing converted unused
        self.assertEqual(sorted(report["no_eyes"]), [6, 9])
        self.assertIn("no section holds", report["no_eyes"][6])
        self.assertIn("outside +-0.5", report["no_eyes"][9])
        self.assertEqual(report["editor_sources_missing"], [])
        per = report["library"]["per_character"]
        self.assertEqual({c: per[c]["outfits"] for c in per}, {1: 1, 2: 1, 5: 3, 6: 1, 8: 4, 9: 1})
        for c in fake.calls:
            self.assertEqual(c["expected"], self.expected)
            self.assertEqual(c["source_executable"], self.xbe)

    def test_editor_sources_match_planner_lookups(self):
        """split.editor_sources(table) = the sources the planner cuts hair and glasses parts from (route 'editor')."""
        kw, lw = lt.kasumi_world(os.path.join(self.tmp, "k")), lt.leon_world(os.path.join(self.tmp, "l"))
        table = {"format": 2, "recipes": dict(kw.table["recipes"], **lw.table["recipes"]),
                 "outfits": kw.table["outfits"], "hairstyles": kw.table["hairstyles"]}
        seen = []
        real = split._Planner.add_part

        def spy(planner, pid, h, variant, role, source, route, objects, rows):
            if role != "original":
                seen.append((source, route))
            return real(planner, pid, h, variant, role, source, route, objects, rows)
        with mock.patch.object(split._Planner, "add_part", spy):
            split.plan_character(table, 5, kw.recipes, {}, out_dir=os.path.join(self.tmp, "p5"))
            split.plan_character(table, 8, lw.recipes, {}, pivots=ti.LEON_PIVOTS, out_dir=os.path.join(self.tmp, "p8"))
        self.assertEqual({r for _, r in seen}, {"editor"})
        self.assertEqual(split.editor_sources(table), {s for s, _ in seen})
        self.assertEqual(split.editor_sources(table), {"kas00", "kas20", "kas40", "kas60", "kas62", "leo01", "leo02"})

    def test_short_xbe_means_no_eyes(self):
        """A 16-byte xbe: xbe_pivots raises struct.error (its struct read of the pivot rows), read as 'no eyes' (s5_check S1)."""
        put(self.xbe, b"\0" * 16)
        with self.assertRaises(struct.error):
            split.xbe_pivots(read(self.xbe), 2)
        self.recipes = [ti.recipe("jan01", 2, "jan00")]
        fake = FakeConvert()
        report = self.run_import(fake)
        self.assertEqual({c["route"]: c["assets"] for c in fake.calls}, {"editor": ["jan01"], "pivot": []})
        self.assertEqual(sorted(report["no_eyes"]), [2])
        self.assertEqual(report["library"]["outfits"], 1)

    NECK2, NECK8 = (0.03125, 0.25, -0.0625), (-0.015625, 0.375, 0.046875)   # synthetic row 1s (fix 4)

    @staticmethod
    def role_names(package):
        return {role: f.name for role, f in package.roles}

    def test_import_writes_neck_files(self):
        """R8: Leon (8, plan_character) and Jann Lee (2, plan_whole), each with its own row 1: the library holds
        leo-neck.bin and jan-neck.bin, each split.neck_file of that row, named by every body package of theirs and by
        no part's; Tina (1) and Kasumi (5) have recipes and no neck role; Bass (9) has a pointer and an all-zero row 1
        (valid); Gen Fu (6) has no pointer: no_neck."""
        table, fake = self.worlds()
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS + (self.NECK2,), 8: ti.LEON_PIVOTS + (self.NECK8,),
                                 9: ((0.75, 0.0, 0.0), (0.0, 0.0, 0.0))}))
        with mock.patch.object(split, "load_table", return_value=table), \
                mock.patch.object(split, "load_marks", return_value={}):
            report = self.run_import(fake)
        r = manifest2.parse(read(os.path.join(self.C, "manifest.txt")))
        self.assertTrue(r.ok, r.error)
        for prefix, c, row in (("leo", 8, self.NECK8), ("jan", 2, self.NECK2), ("bas", 9, (0.0, 0.0, 0.0))):
            self.assertEqual(read(os.path.join(self.C, "%s-neck.bin" % prefix)), split.neck_file(c, row))
            mine = [o for o in r.outfits if o.label.startswith(prefix)]
            self.assertTrue(mine, prefix)
            for o in mine:   # Outfit.packages: each body's, then each part row's (manifest2.Outfit)
                self.assertEqual([self.role_names(p).get("neck") for p in o.packages[:len(o.bodies)]],
                                 ["%s-neck.bin" % prefix] * len(o.bodies), o.label)
        leo_parts = [p for p in r.parts if p.files.tpr.name.startswith("leo")]
        self.assertTrue(leo_parts)
        for p in leo_parts:
            self.assertNotIn("neck", self.role_names(p.package), p.id)
        others = [o for o in r.outfits if o.label[:3] in ("tin", "kas")]
        self.assertEqual(sorted({o.label[:3] for o in others}), ["kas", "tin"])
        for o in others:
            self.assertFalse([p for p in o.packages if "neck" in self.role_names(p)], o.label)
        self.assertEqual(sorted(n for n in os.listdir(self.C) if "neck" in n), ["bas-neck.bin", "jan-neck.bin",
                                                                               "leo-neck.bin"])
        self.assertEqual(report["no_neck"], {6: "ValueError: xbe: no section holds 0x10"})

    def test_neck_refused_row_reported(self):
        """R7: a refused row ((a) no pointer: the xbe read refuses; (b) row 1 x = 0.75: neck_file refuses) writes no
        neck file and no plan note; the report's no_neck and one say line name it; the outfits are as with a good row."""
        self.recipes = [ti.recipe("jan01", 2, "jan00")]
        runs = {}
        for key, rows in (("good", {2: ti.LEON_PIVOTS + (self.NECK2,)}), ("a", {}),
                          ("b", {2: ti.LEON_PIVOTS + ((0.75, 0.0, 0.0),)})):
            self.ud = os.path.join(self.tmp, "ud-" + key)
            os.makedirs(self.ud)
            self.cache = os.path.join(self.tmp, "cache-" + key)
            self.out = io.StringIO()
            put(self.xbe, pivot_xbe(rows))
            runs[key] = (self.run_import(FakeConvert()), self.out.getvalue().splitlines(), self.C)
        good, lines, c = runs["good"]
        self.assertEqual(read(os.path.join(c, "jan-neck.bin")), split.neck_file(2, self.NECK2))
        self.assertEqual(good["no_neck"], {})
        self.assertFalse([ln for ln in lines if "neck" in ln])
        for key, why in (("a", "ValueError: xbe: no section holds 0x10"),
                         ("b", "ValueError: neck: x = 0.75 is outside -0.5..0.5")):
            report, lines, c = runs[key]
            self.assertEqual(report["plan_failures"], [], key)
            self.assertEqual(report["library"]["per_character"][2]["outfits"],
                             good["library"]["per_character"][2]["outfits"], key)
            self.assertFalse([n for n in os.listdir(c) if "neck" in n], key)
            self.assertEqual(report["no_neck"], {2: why}, key)
            self.assertEqual([ln for ln in lines if "neck" in ln],
                             ["character 2: no neck file (%s): its head is drawn at DOA4's height" % why], key)
            self.assertFalse([e for e in report["plans"][2]["report"] if e["grain"] == "neck"], key)

    def test_neck_without_eyes_at_import(self):
        """The tuple patched to Tina (1, not a pivot character): step 5 reads her row 1 (the neck loop reads
        NECK_CHARACTERS, not PIVOT_CHARACTERS); her body package names tin-neck.bin and no eyes file."""
        self.assertNotIn(1, split.PIVOT_CHARACTERS)
        put(self.xbe, pivot_xbe({1: ((0.0, 0.0, 0.0), (0.0, 0.0, 0.0), self.NECK2)}))
        with mock.patch.object(split, "NECK_CHARACTERS", (1,)):
            report = self.run_import(FakeConvert())
        self.assertEqual((report["no_eyes"], report["no_neck"]), ({}, {}))
        self.assertEqual(read(os.path.join(self.C, "tin-neck.bin")), split.neck_file(1, self.NECK2))
        r = manifest2.parse(read(os.path.join(self.C, "manifest.txt")))
        self.assertTrue(r.ok, r.error)
        tin = next(o for o in r.outfits if o.label == "tin01")
        self.assertEqual([sorted(self.role_names(p)) for p in tin.packages[:len(tin.bodies)]], [["neck", "surface"]])

    def test_cache_default_and_siblings(self):
        fake = FakeConvert()
        self.recipes = [ti.recipe("tin01", 1, "tin00"), ti.recipe("jan01", 2, "jan00")]
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS}))
        report = self.run_import(fake, cache=None, expected=None)
        cache = self.p("costumes_work", "doa2u-cache")
        self.assertEqual([(c["route"], c["cache"]) for c in fake.calls],
                         [("editor", os.path.join(cache, "editor")), ("pivot", os.path.join(cache, "pivot"))])
        default = os.path.join(ROOT, "tools", "doa2u_importer", "data", "expected_outputs.json")
        self.assertEqual([c["expected"] for c in fake.calls], [default, default])
        self.assertEqual(report["conversions"]["editor"]["report"], os.path.join(cache, "editor",
                                                                                 "conversion-report.json"))
        self.assertEqual(report["conversions"]["pivot"]["report"], os.path.join(cache, "pivot",
                                                                                "conversion-report.json"))
        for route in ("editor", "pivot"):
            self.assertTrue(os.path.isfile(report["conversions"][route]["report"]))
        self.assertEqual(sorted(os.listdir(os.path.join(cache, "plans", S1))), ["1", "2"])
        self.assertTrue(os.path.isfile(os.path.join(cache, "plans", S1, "2", "plan.json")))
        size = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(cache) for f in fs)
        self.assertEqual(report["cache_bytes"], size)
        self.assertEqual(self.inputs[1], ("check_doa2u", self.doa2u, self.p("costumes_work", "doa2u-xbe")))
        self.assertEqual(self.inputs[2], ("build_recipes", os.path.join(self.engine, "_internal", "data")))
        with open(report["report_path"], encoding="utf-8") as f:
            saved = json.load(f)
        self.assertEqual(saved["library"]["outfits"], 2)
        self.assertEqual(report["report_path"], self.p("costumes_work", "doa2u-import-%s.json" % S1))
        # the real table's part sources (Kasumi, Lei Fang, Leon) have no recipe here: named, never converted
        missing = report["editor_sources_missing"]
        self.assertEqual(missing, sorted(split.editor_sources(split.load_table())))
        self.assertTrue(any(a.startswith("leo") for a in missing) and any(a.startswith("kas") for a in missing))

    def test_importer_passes_list(self):
        """Fix 2b P6: the importer loads the alternate-binding list once, with no path (the shipped file), and passes it
        to BOTH convert calls (one recipe per route here, so both calls carry a recipe)."""
        listed = frozenset({"tin01", "synthetic-only"})        # not the shipped list: the value is the loader's
        fake = FakeConvert()
        self.recipes = [ti.recipe("tin01", 1, "tin00"), ti.recipe("jan01", 2, "jan00")]
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS}))
        with mock.patch.object(convert, "load_alternate_assets", return_value=listed) as loader:
            self.run_import(fake)
        loader.assert_called_once_with()
        self.assertEqual([(c["route"], c["assets"]) for c in fake.calls], [("editor", ["tin01"]), ("pivot", ["jan01"])])
        self.assertEqual([c["alternate_assets"] for c in fake.calls], [listed, listed])
        self.assertTrue(all(c["alternate_assets"] is listed for c in fake.calls))

    def test_importer_passes_solid_list(self):
        """Fix 3 P4: the importer loads the solid-material list once, with no path (the shipped file), and passes it to
        BOTH convert calls, beside the alternate list (one recipe per route; the solid name is the editor-route one)."""
        listed = frozenset({"tin01", "synthetic-only"})         # not the shipped list: the value is the loader's
        alternates = frozenset({"synthetic-alt"})
        fake = FakeConvert()
        self.recipes = [ti.recipe("tin01", 1, "tin00"), ti.recipe("jan01", 2, "jan00")]
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS}))
        with mock.patch.object(convert, "load_solid_assets", return_value=listed) as loader, \
                mock.patch.object(convert, "load_alternate_assets", return_value=alternates):
            self.run_import(fake)
        loader.assert_called_once_with()
        self.assertEqual([(c["route"], c["assets"]) for c in fake.calls], [("editor", ["tin01"]), ("pivot", ["jan01"])])
        self.assertTrue(all(c["solid_assets"] is listed for c in fake.calls), [c["solid_assets"] for c in fake.calls])
        self.assertTrue(all(c["alternate_assets"] is alternates for c in fake.calls))

    def test_solid_pivot_refused(self):
        """Fix 3 P4: a solid-listed recipe whose character converts on the pivot route (Jann Lee 2, with eyes) stops
        the import before EITHER convert call (the editor call would otherwise run to completion first); the refusal
        names the asset. Control: the same list with Jann Lee's pivots unreadable ('no eyes', so her route is editor)
        converts, the listed recipe in the editor call."""
        fake = FakeConvert()
        self.recipes = [ti.recipe("tin01", 1, "tin00"), ti.recipe("jan01", 2, "jan00")]
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS}))
        with mock.patch.object(convert, "load_solid_assets", return_value=frozenset({"jan01"})):
            text = self.refused(fake)
        self.assertEqual(text, "jan01: is on the solid-material list, but its route is pivot (solid_worker.py "
                               "converts on the editor route only)")
        self.assertEqual(fake.calls, [])
        self.assertEqual(self.fail_report(None)["refusal"], text)
        self.assertFalse(os.path.exists(self.C))
        fake2 = FakeConvert()
        put(self.xbe, pivot_xbe({}))                             # control: no eyes for Jann Lee, so editor route
        with mock.patch.object(convert, "load_solid_assets", return_value=frozenset({"jan01"})):
            self.run_import(fake2, clock=T2)
        self.assertEqual([(c["route"], c["assets"]) for c in fake2.calls], [("editor", ["tin01", "jan01"]),
                                                                            ("pivot", [])])

    def test_importer_bad_alternate_list_stops(self):
        """Fix 2b P5: a list the loader refuses stops the import before any convert call; the refusal (the CLI's
        `import refused:` line) and the failure report name the file; costumes/doa2u is not made."""
        bad = os.path.join(ROOT, "tools", "doa2u_importer", "data", "alternate_assets.json")
        refusal = ImportRefused(bad, "the alternate-binding list is format 2, not 1")
        fake = FakeConvert()
        with mock.patch.object(convert, "load_alternate_assets", side_effect=refusal):
            text = self.refused(fake)
        self.assertEqual(text, "%s: the alternate-binding list is format 2, not 1" % bad)
        self.assertEqual(fake.calls, [])
        self.assertEqual(self.fail_report(None)["refusal"], text)
        self.assertFalse(os.path.exists(self.C))
        err, fake2 = io.StringIO(), FakeConvert()      # the command line: the same exit as any refusal
        with mock.patch.object(convert, "load_alternate_assets", side_effect=refusal), \
                mock.patch.object(importer, "default_game_running", return_value=False), \
                mock.patch.object(convert, "convert", fake2), \
                contextlib.redirect_stderr(err), contextlib.redirect_stdout(self.out):
            code = cli.main(["import", "--user-data", self.ud, "--engine", self.engine, "--game", self.game,
                             "--doa2u", self.doa2u, "--cache", self.cache, "--expected", self.expected])
        self.assertEqual(code, 1)
        self.assertEqual(err.getvalue(), "import refused: %s\n" % text)
        self.assertEqual(fake2.calls, [])

    def test_importer_bad_solid_list_stops(self):
        """Fix 3 ruling F3-R9, the sibling of test_importer_bad_alternate_list_stops: a solid-material list the loader
        refuses stops the import before any convert call; the refusal (the CLI's `import refused:` line) and the
        failure report carry the loader's own reason naming the file; costumes/doa2u is not made. The list is a real
        file with one defect (format 2) read by the real loader (convert.SOLID_ASSETS pointed at it), so the reason is
        the loader's, not a stand-in's; the alternate list stays the shipped one."""
        bad = os.path.join(self.tmp, "solid_assets.json")
        put(bad, b'{"assets": ["tin01"], "format": 2, "note": "one defect: the format"}\n')
        fake = FakeConvert()
        with mock.patch.object(convert, "SOLID_ASSETS", bad):
            text = self.refused(fake)
        self.assertEqual(text, "%s: the solid-material list is format 2, not 1" % bad)
        self.assertEqual(fake.calls, [])
        self.assertEqual(self.fail_report(None)["refusal"], text)
        self.assertFalse(os.path.exists(self.C))
        err, fake2 = io.StringIO(), FakeConvert()      # the command line: the same exit as any refusal
        with mock.patch.object(convert, "SOLID_ASSETS", bad), \
                mock.patch.object(importer, "default_game_running", return_value=False), \
                mock.patch.object(convert, "convert", fake2), \
                contextlib.redirect_stderr(err), contextlib.redirect_stdout(self.out):
            code = cli.main(["import", "--user-data", self.ud, "--engine", self.engine, "--game", self.game,
                             "--doa2u", self.doa2u, "--cache", self.cache, "--expected", self.expected])
        self.assertEqual(code, 1)
        self.assertEqual(err.getvalue(), "import refused: %s\n" % text)
        self.assertEqual(fake2.calls, [])
        fake3 = FakeConvert()                          # control: the shipped list, the same run converts
        self.run_import(fake3, clock=T2)
        self.assertNotEqual(fake3.calls, [])

    def test_failed_and_skipped_listed_by_name(self):
        self.recipes = [ti.recipe("tin01", 1, "tin00"), ti.recipe("tin02", 1, "tin00", menu_costume=2),
                        ti.recipe("tin03", 1, "tin00", menu_costume=3), ti.recipe("tin04", 1, "tin00", menu_costume=4)]
        report = self.run_import(FakeConvert(fail={"tin02"}, skip={"tin03"}, differs={"tin04"}))
        self.assertEqual(report["failed"], [{"asset": "tin02", "route": "editor", "reason": "fake tin02"}])
        self.assertEqual(report["skipped"], [{"asset": "tin03", "route": "editor", "reason": "fake tin03"}])
        self.assertEqual(report["library"]["outfits"], 2)            # tin01 ok, tin04 ok-differs (still written)
        self.assertEqual(sorted(o.label for o in manifest2.parse(read(os.path.join(self.C, "manifest.txt"))).outfits),
                         ["tin01", "tin04"])
        text = self.out.getvalue()
        self.assertIn("failed: tin02 (editor): fake tin02", text)
        self.assertIn("skipped: tin03 (editor): fake tin03", text)

    def test_plan_failure_listed_run_continues(self):
        self.recipes = [ti.recipe("tin01", 1, "tin00"), ti.recipe("hel01", 7, "hel00")]
        real = split.plan_whole

        def plan_whole(c, *a, **k):
            if c == 7:
                raise ValueError("synthetic plan refusal")
            return real(c, *a, **k)
        with mock.patch.object(split, "plan_whole", plan_whole):
            report = self.run_import()
        self.assertEqual(report["plan_failures"], [{"character": 7, "reason": "synthetic plan refusal"}])
        self.assertEqual(report["library"]["outfits"], 1)
        self.assertIn("character 7: not planned (synthetic plan refusal)", self.out.getvalue())


class LayerTableLoadTests(RunCase):
    """fix 2 Task 3 (P6): Importer.plans is the only loader of data/layer_cuts.json; it loads it once and hands it to
    both planners; a table that cannot be loaded is one say line and no cut."""
    PLANNED = {1: 1, 2: 1, 5: 3, 6: 1, 8: 4, 9: 1}   # RouteTests.worlds' outfits per character

    def spied(self, loader):
        table, fake = RouteTests.worlds(self)
        seen = []
        real_pc, real_pw = split.plan_character, split.plan_whole

        def plan_character(*a, **k):
            seen.append(("character", a[1], k.get("layer_cuts", "absent")))
            return real_pc(*a, **k)

        def plan_whole(c, *a, **k):
            seen.append(("whole", c, k.get("layer_cuts", "absent")))
            return real_pw(c, *a, **k)
        with mock.patch.object(split, "load_table", return_value=table), \
                mock.patch.object(split, "load_marks", return_value={}), \
                mock.patch.object(split, "plan_character", plan_character), \
                mock.patch.object(split, "plan_whole", plan_whole), \
                mock.patch.object(split, "load_layer_cuts", loader):
            report = self.run_import(fake)
        self.assertEqual(loader.call_count, 1)
        self.assertEqual({(kind, c) for kind, c, _ in seen},
                         {("character", 5), ("character", 8), ("whole", 1), ("whole", 2), ("whole", 6), ("whole", 9)})
        per = report["library"]["per_character"]
        self.assertEqual({c: per[c]["outfits"] for c in per}, self.PLANNED)
        return report, [t for _, _, t in seen]

    def test_plans_pass_layer_table(self):
        mine = {"format": 1, "note": "a test table", "entries": {}, "kept": []}
        report, tables = self.spied(mock.Mock(return_value=mine))
        self.assertTrue(tables)
        for t in tables:
            self.assertIs(t, mine)
        self.assertNotIn("hair layer table unusable", self.out.getvalue())

    def bad_table(self, exc, reason):
        report, tables = self.spied(mock.Mock(side_effect=exc))
        self.assertEqual(tables, [split.EMPTY_LAYER_CUTS] * len(tables))
        self.assertEqual(split.EMPTY_LAYER_CUTS, {"format": 1, "entries": {}, "kept": []})
        line = "hair layer table unusable (%s): no hair layer rows cut" % reason
        self.assertEqual(self.out.getvalue().count(line), 1, self.out.getvalue())

    def test_plans_bad_layer_table_no_cuts(self):
        self.bad_table(ValueError("synthetic bad table"), "synthetic bad table")

    def test_plans_missing_layer_table_no_cuts(self):
        self.bad_table(OSError("synthetic missing table"), "synthetic missing table")


# ------------------------------------------------------------------------------------------- end to end, cli
class EndToEndTests(RunCase):
    def test_end_to_end_with_fake_worker(self):
        """The real convert() over the suite's fake worker (both routes), the real build_recipes over a synthetic data
        folder (Archive recipes tin11 / hel09 included), real plans and library: C's manifest is accepted by manifest2
        and the report's counts equal it."""
        self.unpatch()
        self.patch((sources, "check_doa4"), (sources, "check_doa2u"))   # build_recipes stays real
        data =os.path.join(self.engine, "_internal", "data")
        specs = [ti.recipe("tin01", 1, "tin00"), ti.recipe("hel01", 7, "hel00"), ti.recipe("jan01", 2, "jan00")]
        put(os.path.join(data, "doa2u-recipes.json"), json.dumps(specs).encode())
        inventory = []
        for i, name in enumerate(("tin11.xpr", "tin11.cat", "hel09.xpr", "hel09.cat", "tin12.xpr", "tin12.cat")):
            inventory.append({"name": name, "archive": "X:/DOA2/datadvd.afs", "index": 10 + i})
        put(os.path.join(data, "source-inventory.json"), json.dumps(inventory).encode())
        for rel in ("DOA4CharacterEditor.exe", "_internal/python/python.exe", "_internal/worker.py"):
            put(os.path.join(self.engine, *rel.split("/")), b"stand-in")
        for name in ("datadvd.afs", "datahdd.afs", "datahdd2.afs"):
            put(os.path.join(self.doa2u, name), b"afs")
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS}))
        records = os.path.join(self.tmp, "records")
        os.makedirs(records)
        plan = put(os.path.join(self.tmp, "fake-plan.json"), b"{}")
        env = dict(os.environ, FAKE_D2U_RECORD=records, FAKE_D2U_PLAN=plan)

        def command(python, worker_py):
            return [sys.executable, "-B", ti.FAKE_WORKER]
        fn = functools.partial(convert.convert, worker_command=command, pivot_command=command, doa4_pins={}, env=env,
                               timeout=60)
        report = self.run_import(fn, cache=None)
        r = manifest2.parse(read(os.path.join(self.C, "manifest.txt")))
        self.assertTrue(r.ok, r.error)
        self.assertEqual(sorted(o.label for o in r.outfits), ["hel01", "hel09", "jan01", "tin01", "tin11"])
        lib = report["library"]
        self.assertEqual((lib["outfits"], lib["parts"]), (len(r.outfits), len(r.parts)))
        self.assertEqual(lib["files"], int(manifest2.render(r)[1].split("=", 1)[1]))
        self.assertEqual(lib["check"]["result"], "ok")
        jan = [o for o in r.outfits if o.label == "jan01"][0]
        self.assertIn("eyes", [role for role, _ in jan.packages[0].roles])     # pivot route, eyes file
        tin = [o for o in r.outfits if o.label == "tin01"][0]
        self.assertNotIn("eyes", [role for role, _ in tin.packages[0].roles])
        routes = {}
        for name in os.listdir(records):
            if name.endswith(".json"):
                with open(os.path.join(records, name), encoding="utf-8") as f:
                    rec = json.load(f)
                routes[rec["asset"]] = rec["output"]
        cache = self.p("costumes_work", "doa2u-cache")
        self.assertEqual({a: os.path.basename(os.path.dirname(os.path.dirname(o))) for a, o in routes.items()},
                         {"tin01": "editor", "tin11": "editor", "hel01": "editor", "hel09": "editor", "jan01": "pivot"})
        self.assertEqual(report["conversions"]["editor"]["totals"]["ok"], 4)
        self.assertEqual(report["conversions"]["pivot"]["totals"]["ok"], 1)
        self.assertEqual(report["left_out_recipes"], [
            {"asset": "tin12", "character": 1, "archive": "datadvd", "reason": "left out (not a costume, P2.4 c)"}])
        self.assertTrue(os.path.isfile(os.path.join(cache, "editor", "conversion-report.json")))
        self.assertIn("costumes/doa2u: %s" % self.C, self.out.getvalue())


class CliTests(RunCase):
    def test_cli_usage_and_exit_codes(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(cli.main([]), 2)
            self.assertEqual(cli.main(["import", "--user-data", self.ud]), 2)
            self.assertEqual(cli.main(["nonsense"]), 2)
        self.assertIn("usage:", err.getvalue())
        seen = []

        def ok(*a, **k):
            seen.append((a, k))
            return {"library": {"outfits": 1}}
        self.assertEqual(cli_exit(self, ok), 0)
        default = os.path.join(ROOT, "tools", "doa2u_importer", "data", "expected_outputs.json")
        self.assertEqual(seen, [((self.ud,), dict(engine_dir=self.engine, game_dir=self.game, doa2u_dir=self.doa2u,
                                                  cache=None, expected=default))])
        err = io.StringIO()
        with mock.patch.object(importer, "run_import", side_effect=ImportRefused("close DOA4 first", "x is running")), \
                contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(cli.main(["import", "--user-data", self.ud, "--engine", self.engine, "--game", self.game,
                                       "--doa2u", self.doa2u, "--cache", self.cache, "--expected", self.expected]), 1)
        self.assertIn("import refused: close DOA4 first: x is running", err.getvalue())
        # a real refusal through main, no stand-in: the user data folder does not exist
        missing = os.path.join(self.tmp, "none")
        with contextlib.redirect_stderr(io.StringIO()) as e2, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(cli.main(["import", "--user-data", missing, "--engine", self.engine, "--game", self.game,
                                       "--doa2u", self.doa2u]), 1)
        self.assertIn("%s: not found (choose the DOA4 user data folder)" % missing, e2.getvalue())
        # the launcher's form (s5_check B1): -E -s -B -m from tools/, never -I (it keeps the cwd off sys.path)
        p = subprocess.run([sys.executable, "-E", "-s", "-B", "-m", "doa2u_importer", "--help"],
                           cwd=os.path.join(ROOT, "tools"), capture_output=True, text=True, timeout=60,
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("usage: python -m doa2u_importer", p.stdout)
        self.assertIn("import", p.stdout)


# ------------------------------------------------------------------------------------- Q13c.7 (m4 of Task 13b)
class RolesEqualBody0Tests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="t13c_")
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def test_roles_equal_body0(self):
        """packages_not_written_roles (s5_check B2): an orphan left by fallback (iii) whose tpr and role files equal
        body 0's -> true; one whose surface file differs by one byte -> false. No path is shared between the two."""
        surf = blob("surface shared")
        flipped = bytearray(surf)
        flipped[-1] ^= 1
        d = lt.Builder(self.tmp, 5, "roles")
        b1 = d.body("kas01", tpr=blob("tpr one"), roles={"surface": surf})
        d.outfit(1, [b1, lt.Builder.default("kas02")])
        b3 = d.body("kas03", tpr=blob("tpr three"), roles={"surface": surf})
        d.outfit(3, [b3, lt.Builder.default("kas04")])
        equal = d.conversion("kas02", "editor", tpr=blob("tpr one"), roles={"surface": surf})
        differs = d.conversion("kas04", "editor", tpr=blob("tpr three"), roles={"surface": bytes(flipped)})
        report = library.build([d.save()], os.path.join(self.tmp, "lib"))
        self.assertEqual(report["packages_not_written"], [equal, differs])
        self.assertEqual(report["packages_not_written_roles"], {
            equal: {"body0_tpr": b1["tpr"], "roles_equal_body0": True},
            differs: {"body0_tpr": b3["tpr"], "roles_equal_body0": False}})
        paths = [p for pkg in d.plan["packages"] for p in [pkg["tpr"]] + list(pkg["roles"].values())]
        self.assertEqual(len(paths), len(set(paths)))

    def test_roles_equal_body0_neck(self):
        """R12: _orphan_roles is generic over role names: an orphan whose neck file (its own path) is byte-equal to
        body 0's -> true; one whose neck file differs by one byte (surface files equal) -> false."""
        surf = blob("surface shared")
        neck = split.neck_file(5, (0.0, 0.25, 0.0))
        flipped = bytearray(neck)
        flipped[-1] ^= 1
        d = lt.Builder(self.tmp, 5, "neck")
        nk = d.neck(neck)
        b1 = d.body("kas01", tpr=blob("tpr one"), roles={"surface": surf}, neck=nk)
        d.outfit(1, [b1, lt.Builder.default("kas02")])
        b3 = d.body("kas03", tpr=blob("tpr three"), roles={"surface": surf}, neck=nk)
        d.outfit(3, [b3, lt.Builder.default("kas04")])
        equal = d.conversion("kas02", "editor", tpr=blob("tpr one"), roles={"surface": surf, "neck": neck})
        differs = d.conversion("kas04", "editor", tpr=blob("tpr three"), roles={"surface": surf, "neck": bytes(flipped)})
        report = library.build([d.save()], os.path.join(self.tmp, "lib"))
        self.assertEqual(report["packages_not_written"], [equal, differs])
        self.assertEqual(report["packages_not_written_roles"], {
            equal: {"body0_tpr": b1["tpr"], "roles_equal_body0": True},
            differs: {"body0_tpr": b3["tpr"], "roles_equal_body0": False}})
        self.assertEqual(read(os.path.join(self.tmp, "lib", "kas-neck.bin")), neck)


# ------------------------------------------------------------- one-pick import Task 1: --from-game, @ lines (spec 4.3)
from tools.doa2u_importer import templates  # noqa: E402
import errno  # noqa: E402  (fix round 1)

GIB = 1024 ** 3
CODES = r"(wrong-doa2u|doa4-files-differ|no-space|no-write|read-error|locked|other)"
GRAMMAR = [re.compile(p) for p in (r"@phase (checking|templates|converting|planning|writing|ready)\Z",
                                    r"@progress (\d+) (\d+)\Z", r"@result (ready|failed) (\S.*)\Z",
                                    r"@refused " + CODES + r" (\S.*)\Z")]
VERSIONS = b'{"conversion_version": 1, "library_version": 5}\n'   # fix 4 Task 1: the neck role files


def at_lines(text):
    """The @ lines of a stdout text; every line that starts with @ must match the grammar (spec 4.3, plan-check S4)."""
    out = []
    for line in text.splitlines():
        if line.startswith("@"):
            if not any(g.match(line) for g in GRAMMAR):
                raise AssertionError("not a grammar line: %r" % line)
            out.append(line)
    return out


class FakeConvertFG(FakeConvert):
    """FakeConvert plus the keywords importer passes under --from-game / --progress: max_parallel and slot_cap
    (required: the real convert takes both, and --from-game always passes them), progress (optional, called once per
    finished job with its entry, as convert does). Records each call's (route, max_parallel, slot_cap) and, when given
    an `events` list, appends ("convert", route) to it."""

    def __init__(self, events=None, **kw):
        super().__init__(**kw)
        self.events, self.slots = events, []

    def __call__(self, recipes, *, max_parallel, slot_cap, progress=None, **kw):
        if self.events is not None:
            self.events.append(("convert", kw.get("route")))
        self.slots.append((kw.get("route"), max_parallel, slot_cap))
        report = super().__call__(recipes, **kw)
        for e in report["recipes"]:
            if progress is not None:
                progress(e)
        return report


class FromGameCase(RunCase):
    """RunCase with templates.derive_templates recorded (its real checks need a pinned DOA4) and the from-game run."""

    def setUp(self):
        super().setUp()
        self.derive_error = None
        p = mock.patch.object(templates, "derive_templates", side_effect=self._derive)
        p.start()
        self.addCleanup(p.stop)
        self.lines, self.running_calls = [], []

    def _derive(self, game_dir, data_dir, *a, **k):
        self.inputs.append(("derive_templates", game_dir, data_dir))
        if self.derive_error is not None:
            raise self.derive_error
        return []

    def running(self):
        self.running_calls.append(1)
        return True                       # the game itself is the parent of a --from-game run: always "running"

    def run_fg(self, fake=None, clock=T1, machine=(16, 32 * GIB), **kw):
        """machine: a (cores, free RAM) reading, or a callable standing in for convert.machine."""
        args = dict(from_game=True, progress=self.lines.append,
                    machine=machine if callable(machine) else (lambda: machine), game_running=self.running)
        args.update(kw)
        return self.run_import(fake if fake is not None else FakeConvertFG(events=self.inputs), clock=clock, **args)

    def refused_fg(self, *a, **kw):
        with self.assertRaises(ImportRefused) as cm:
            self.run_fg(*a, **kw)
        return cm.exception

    def lib_files(self, salt):
        out = dict(c_files("tin01", salt))
        out["doa2u-import.json"] = spec_of(VERSIONS)
        return out


class FromGameTests(FromGameCase):
    def test_from_game_skips_process_check(self):
        report = self.run_fg()
        self.assertEqual(self.running_calls, [])                  # never asked: the check would always refuse
        self.assertEqual(report["result"], importer.READY)
        self.assertTrue(os.path.isfile(self.M))
        # control: the same seam refuses a run without the flag
        self.assertEqual(self.refused(FakeConvert(), clock=T2, game_running=self.running),
                         "close DOA4 first: dead_or_alive_4.exe is running")
        self.assertEqual(len(self.running_calls), 1)

    def test_from_game_stops_at_n_and_m(self):
        self.first_run("run1")
        before = tree(self.ud)
        report = self.run_fg(FakeConvertFG(salt="run2"), clock=T2)
        after = tree(self.ud)
        manifest = read(os.path.join(self.N, "manifest.txt"))
        self.assertEqual(read(self.M), (sha1(manifest) + "\n").encode("ascii"))
        want = dict(before)                                       # C byte for byte as before, nothing archived
        want.update(under("costumes_work/doa2u.new", dict(self.lib_files("run2"), **{"manifest.txt": spec_of(manifest)})))
        want["costumes_work/doa2u.ready"] = spec_of(read(self.M))
        want["costumes_work/doa2u-import-%s.json" % S2] = "report"
        self.assertEqual(after, want)
        self.assertTrue(manifest2.parse(manifest).ok)
        path = self.p("costumes_work", "doa2u-import-%s.json" % S2)
        self.assertEqual((report["result"], report["folder"], report["report_path"]), ("ready", self.N, path))
        self.assertEqual(self.lines[-2:], ["@phase ready", "@result ready %s" % path])
        with open(path, encoding="utf-8") as f:
            self.assertEqual(json.load(f)["result"], "ready")

    def test_from_game_writes_versions(self):
        with open(os.path.join(ROOT, "tools", "doa2u_importer", "data", "version.json"), encoding="utf-8") as f:
            self.assertEqual(json.load(f), {"conversion_version": 1, "library_version": 5})
        report = self.run_fg()
        self.assertEqual(read(os.path.join(self.N, "doa2u-import.json")), VERSIONS)
        self.assertEqual(report["versions"], {"conversion_version": 1, "library_version": 5})
        # B2: the versions file is written BEFORE M: a failed versions write leaves no M (the next start installs
        # nothing), and refuses no-write
        shutil.rmtree(self.ud)
        os.makedirs(self.ud)
        self.lines.clear()
        target = os.path.join(self.N, "doa2u-import.json")
        real = importer._rename
        hits = []

        def rename(src, dst):
            if dst == target:
                hits.append(dst)
                raise PermissionError(13, "denied", dst)
            return real(src, dst)
        with mock.patch.object(importer, "_rename", rename):
            e = self.refused_fg(clock=T2)
        self.assertEqual(hits, [target])
        self.assertEqual((e.code, e.path), ("no-write", target))
        self.assertFalse(os.path.exists(self.M))
        self.assertEqual([n for n in os.listdir(self.N) if ".tmp" in n], [])
        self.assertEqual(self.lines[-2:], ["@refused no-write %s" % e,
                                           "@result failed %s" % self.p("costumes_work", "doa2u-import-%s.json" % S2)])

    def test_from_game_supersedes_ready_state(self):
        """S13: row 1 is N + M with no C (the old code renames N to C there: the predicted RED); row 2 is N + M + C.
        In both, N moves to costumes_old/doa2u.new-<stamp>, M is removed, and C is never renamed."""
        old_n = {"manifest.txt": b"doa4-costumes 2\n", "a.bin": b"an earlier ready library"}
        old_c = {"manifest.txt": b"doa4-costumes 2\n#old\n", "b.bin": b"installed library"}
        for name, with_c in (("N + M, no C", False), ("N + M + C", True)):
            with self.subTest(name):
                shutil.rmtree(self.ud)
                shutil.rmtree(self.cache, True)
                os.makedirs(self.ud)
                self.out = io.StringIO()
                self.plant("costumes_work/doa2u.new", old_n)
                put(self.M, (sha1(old_n["manifest.txt"]) + "\n").encode("ascii"))
                if with_c:
                    self.plant("costumes/doa2u", old_c)
                report = self.run_fg()
                after = tree(self.ud)
                dest = self.p("costumes_old", "doa2u.new-" + S1)
                manifest = read(os.path.join(self.N, "manifest.txt"))
                want = self.with_reports(self.work(), [S1])
                want.update(under("costumes_old/doa2u.new-" + S1, {k: spec_of(v) for k, v in old_n.items()}))
                want.update(under("costumes_work/doa2u.new", dict(self.lib_files("run1"),
                                                                  **{"manifest.txt": spec_of(manifest)})))
                want["costumes_work/doa2u.ready"] = spec_of((sha1(manifest) + "\n").encode("ascii"))
                if with_c:
                    want.update(under("costumes/doa2u", {k: spec_of(v) for k, v in old_c.items()}))
                self.assertEqual(after, want)
                self.assertEqual(os.path.isdir(self.C), with_c)
                self.assertEqual(report["state_actions"][0], "%s moved to %s (an earlier import's library that was "
                                                             "not put in place yet; this import replaces it)"
                                 % (self.N, dest))

    def test_from_game_derives_templates_first(self):
        self.run_fg()
        names = [e[0] for e in self.inputs]
        self.assertEqual(self.inputs[names.index("derive_templates")],
                         ("derive_templates", self.game, os.path.join(self.engine, "_internal", "data")))
        self.assertLess(names.index("derive_templates"), names.index("build_recipes"))
        self.assertLess(names.index("derive_templates"), names.index("convert"))
        self.assertEqual(names.count("derive_templates"), 1)
        # a refusal there: nothing converted, @refused other, then the failure report's path
        shutil.rmtree(self.ud)
        os.makedirs(self.ud)
        self.inputs.clear()
        self.lines.clear()
        self.derive_error = ImportRefused("x.xex", "boom")
        fake = FakeConvertFG()
        e = self.refused_fg(fake, clock=T2)
        self.assertEqual(fake.calls, [])
        self.assertEqual(self.lines[-2:], ["@refused other x.xex: boom",
                                           "@result failed %s" % self.p("costumes_work", "doa2u-import-%s.json" % S2)])
        self.assertEqual(e.code, "other")

    def test_from_game_slots_from_machine(self):
        cases = [((16, 32 * GIB), 8, "conversion slots: 8 (16 cores, 32768 MB free RAM)"),
                 ((4, 8 * GIB), 2, "conversion slots: 2 (4 cores, 8192 MB free RAM)"),
                 ((None, 8 * GIB), 1, "conversion slots: 1 (the core count or the free RAM could not be read: "
                                      "cores None, free RAM 8589934592)"),
                 (OSError("no reading"), 1, "conversion slots: 1 (the core count or the free RAM could not be read: "
                                            "no reading)")]
        for machine, slots, line in cases:
            with self.subTest(slots=slots, line=line[-30:]):
                shutil.rmtree(self.ud)
                shutil.rmtree(self.cache, True)
                os.makedirs(self.ud)
                self.out = io.StringIO()
                fake = FakeConvertFG()

                def reading(machine=machine):
                    if isinstance(machine, BaseException):
                        raise machine
                    return machine
                self.run_fg(fake, machine=reading)
                self.assertEqual(fake.slots, [("editor", slots, convert.MAX_SLOTS), ("pivot", slots, convert.MAX_SLOTS)])
                self.assertEqual(self.out.getvalue().count(line), 1)

    def test_without_flag_unchanged(self):
        """Spec 4.3: no --from-game, no progress: the process check and the round trip run, no @ line, no versions
        file, the plans folder stays, and convert gets exactly today's keywords (FakeConvert refuses any other)."""
        self.first_run()
        report = self.run_import(FakeConvert(salt="run2"), clock=T2)
        self.assertEqual(at_lines(self.out.getvalue()), [])
        self.assertNotIn("@", "".join(line[:1] for line in self.out.getvalue().splitlines()))
        self.assertFalse(os.path.exists(os.path.join(self.C, "doa2u-import.json")))
        self.assertTrue(os.path.isdir(os.path.join(self.cache, "plans", S2)))
        self.assertEqual(report["result"], "done")
        self.assertNotIn("derive_templates", [e[0] for e in self.inputs])

    @unittest.skipUnless(os.name == "nt", "a held file blocks a folder rename on Windows only")
    def test_from_game_with_c_held_open(self):
        """Spec 4.3: the rename round trip is skipped, so a C the running game holds open (as FileSource::Open holds
        it) does not stop the run; without the flag the same state refuses (test_rerun_with_files_held_open_keeps_old)."""
        self.first_run()
        old_c = tree(self.C)
        close = hold_open(os.path.join(self.C, "tin01-ed.tpr"))
        self.addCleanup(close)
        report = self.run_fg(FakeConvertFG(salt="run2"), clock=T2)
        close()
        self.assertEqual(report["result"], "ready")
        self.assertEqual(tree(self.C), old_c)
        self.assertEqual([n for n in os.listdir(self.p("costumes_old"))], [])

    def test_from_game_removes_plans_folder(self):
        """N8: the plans folder of a ready run is removed (library.build copied every file it names into N)."""
        report = self.run_fg()
        self.assertEqual(report["plans_folder"], os.path.join(self.cache, "plans", S1))
        self.assertFalse(os.path.exists(report["plans_folder"]))
        self.assertTrue(os.path.isdir(os.path.join(self.cache, "editor")))       # the conversions stay


class AtLineTests(FromGameCase):
    def cli(self, *extra, ud=None):
        out, err = io.StringIO(), io.StringIO()
        self.cli_fake = FakeConvertFG(events=self.inputs)
        with mock.patch.object(convert, "convert", self.cli_fake), \
                mock.patch.object(convert, "machine", return_value=(16, 32 * GIB)), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = cli.main(["import", "--user-data", ud or self.ud, "--engine", self.engine, "--game", self.game,
                             "--doa2u", self.doa2u, "--cache", self.cache, "--expected", self.expected] + list(extra))
        return code, out.getvalue(), err.getvalue()

    def test_at_lines_grammar(self):
        self.recipes = [ti.recipe("tin01", 1, "tin00"), ti.recipe("jan01", 2, "jan00"), ti.recipe("tin02", 1, "tin00",
                                                                                                    menu_costume=2)]
        put(self.xbe, pivot_xbe({2: ti.LEON_PIVOTS}))
        with mock.patch.object(importer, "default_game_running", return_value=True):
            code, out, err = self.cli("--from-game", "--progress")
        self.assertEqual((code, err), (0, ""))
        lines = at_lines(out)
        self.assertTrue(any(not line.startswith("@") for line in out.splitlines()))   # plain text is there too
        phases = [line.split(" ")[1] for line in lines if line.startswith("@phase ")]
        self.assertEqual(phases, ["checking", "templates", "converting", "planning", "writing", "ready"])
        progress = [tuple(int(x) for x in line.split(" ")[1:]) for line in lines if line.startswith("@progress ")]
        total = 3                                     # editor call: tin01, tin02; pivot call: jan01 (S5)
        self.assertEqual(sum(len(c["assets"]) for c in self.cli_fake.calls), total)
        self.assertEqual(progress, [(0, total), (1, total), (2, total), (3, total)])
        self.assertEqual(out.splitlines()[-1], "@result ready %s" % self.p("costumes_work", self.newest_report()))
        # without --progress: no @ line; a refusal ends @refused, then @result failed - (no report before the lock)
        code, out, err = self.cli("--from-game", ud=os.path.join(self.tmp, "none"))
        self.assertEqual((code, at_lines(out)), (1, []))
        missing = os.path.join(self.tmp, "none")
        code, out, err = self.cli("--from-game", "--progress", ud=missing)
        self.assertEqual(code, 1)
        self.assertEqual(out.splitlines()[-2:], ["@refused other %s: not found (choose the DOA4 user data folder)"
                                                 % missing, "@result failed -"])
        self.assertIn("import refused: %s: not found" % missing, err)

    def newest_report(self):
        work = self.p("costumes_work")
        return sorted(n for n in os.listdir(work) if REPORT.match("costumes_work/" + n))[-1]

    def test_at_line_non_ascii_path(self):
        """Review Focus 2, T2.21: a user data path with a letter in the code page (Ü) and two outside it (Жд); the
        game reads the log as UTF-8, so the bytes are decoded that way whatever the console's code page is."""
        self.ud = os.path.join(self.tmp, "ud Ü Жд")
        os.makedirs(self.ud)
        raw = io.BytesIO()
        stream = io.TextIOWrapper(raw, encoding="cp1252", errors="strict", newline="\n")
        with contextlib.redirect_stdout(stream):
            report = importer.run_import(self.ud, engine_dir=self.engine, game_dir=self.game, doa2u_dir=self.doa2u,
                                         cache=self.cache, expected=self.expected, clock=lambda: T1,
                                         game_running=self.running, convert_fn=FakeConvertFG(),
                                         from_game=True, progress=importer.emit, machine=lambda: (4, 8 * GIB))
            stream.flush()
        data = raw.getvalue()
        path = os.path.join(self.ud, "costumes_work", "doa2u-import-%s.json" % S1)
        self.assertEqual(report["report_path"], path)
        self.assertIn(("@result ready " + path + "\n").encode("utf-8"), data)
        self.assertIn("Ü".encode("utf-8"), data)
        self.assertNotIn(b"\xdc", data)                                   # never the code page's byte for Ü
        self.assertEqual(data.decode("utf-8").splitlines()[-1], "@result ready " + path)

    def test_emit_lines_whole_under_threads(self):
        """S5: 8 threads x 200 lines through emit(); the stream writes one character at a time and yields between them
        (a stream that is not atomic per call), so only emit's own lock keeps lines whole (T1.10)."""
        import threading
        import time as time_

        class SlowStream:
            def __init__(self):
                self.parts = []

            def write(self, s):
                for ch in s:
                    self.parts.append(ch)
                    time_.sleep(0)
                return len(s)

            def flush(self):
                pass
        stream = SlowStream()

        def worker(t):
            for i in range(200):
                importer.emit("@progress %d %d" % (t, i))
        threads = [threading.Thread(target=worker, args=(t,)) for t in range(8)]
        with contextlib.redirect_stdout(stream):
            for th in threads:
                th.start()
            for th in threads:
                th.join()
        lines = "".join(stream.parts).split("\n")
        self.assertEqual(lines[-1], "")
        self.assertEqual(sorted(lines[:-1]), sorted("@progress %d %d" % (t, i) for t in range(8) for i in range(200)))
        self.assertEqual(len(at_lines("\n".join(lines))), 1600)

    def test_refusal_codes(self):
        """Each refusal kind through a run (S4): its @refused code, then @result failed with the report or -."""
        def fresh():
            shutil.rmtree(self.ud, True)
            os.makedirs(self.ud)
            self.lines.clear()
        report = self.p("costumes_work", "doa2u-import-%s.json" % S1)
        # wrong DOA2U xbe: the real check over a folder whose xbe is not an XBE
        fresh()
        for name in ("datadvd.afs", "datahdd.afs", "datahdd2.afs"):
            put(os.path.join(self.doa2u, name), b"afs")
        bad = put(os.path.join(self.doa2u, "DOA2.xbe"), b"not an xbe")
        self.unpatch()
        self.patch((sources, "check_doa4"), (convert, "build_recipes"))
        e = self.refused_fg()
        self.assertEqual(self.lines[-2:], ["@refused wrong-doa2u %s: not a readable XBE (headers truncated)" % bad,
                                           "@result failed -"])
        # check_doa4's pins: the real check over a default.xex that is no pinned DOA4
        fresh()
        self.unpatch()
        self.patch((sources, "check_doa2u"), (convert, "build_recipes"))
        put(os.path.join(self.game, "default.xex"), b"not a pinned xex")
        e = self.refused_fg()
        self.assertEqual(e.code, "doa4-files-differ")
        self.assertEqual(self.lines[-2:], ["@refused doa4-files-differ %s" % e, "@result failed -"])
        self.unpatch()
        self.patch((sources, "check_doa4"), (sources, "check_doa2u"), (convert, "build_recipes"))
        # the import lock
        fresh()
        fd = hold_lock(self.p("costumes_work", "doa2u.lock"))
        try:
            e = self.refused_fg()
        finally:
            os.close(fd)
        self.assertEqual(self.lines[-2:], ["@refused locked %s: another DOA2U import is running for this user data"
                                           % self.p("costumes_work", "doa2u.lock"), "@result failed -"])
        # the N write (library.build into costumes_work/doa2u.new)
        fresh()
        target = []

        def write_copy(path, data):
            target.append(path)
            raise PermissionError(13, "denied", path)
        with mock.patch.object(library, "_write_copy", write_copy):
            e = self.refused_fg()
        self.assertTrue(target and target[0].startswith(self.N + os.sep), target)
        self.assertEqual((e.code, str(e)), ("no-write", "%s: the import stopped while writing the library (%s)"
                                            % (self.ud, PermissionError(13, "denied", target[0]))))
        self.assertEqual(self.lines[-2:], ["@refused no-write %s" % e, "@result failed %s" % report])
        # the M write
        fresh()
        real = importer._rename

        def rename(src, dst):
            if dst == self.M:
                raise PermissionError(13, "denied", dst)
            return real(src, dst)
        with mock.patch.object(importer, "_rename", rename):
            e = self.refused_fg()
        self.assertEqual((e.code, e.path), ("no-write", self.M))
        self.assertTrue(os.path.isdir(self.N) and not os.path.exists(self.M))
        self.assertEqual(self.lines[-2:], ["@refused no-write %s" % e, "@result failed %s" % report])
        # a read error of the DOA2U executable while reading the eye pivots (the xbe path is a folder here)
        fresh()
        self.recipes = [ti.recipe("jan01", 2, "jan00")]
        self.xbe = os.path.join(self.tmp, "xbe-folder")
        os.makedirs(self.xbe, exist_ok=True)
        e = self.refused_fg()
        self.assertEqual((e.code, e.path), ("read-error", self.xbe))
        self.assertTrue(e.reason.startswith("could not be read ("), e.reason)
        self.assertEqual(self.lines[-2:], ["@refused read-error %s" % e, "@result failed %s" % report])
        # anything else: other (a leftover N that is a file)
        fresh()
        put(self.N, b"x")
        e = self.refused_fg()
        self.assertEqual(self.lines[-2:], ["@refused other %s: is not a folder; move it away and run again" % self.N,
                                           "@result failed %s" % report])


class FixRound1Tests(FromGameCase):
    """Task 1 fix round 1: read-error for the three DOA2U AFS (Important 2, the controller's ruling) and no-space for
    a full disk while writing N (the R6 amendment)."""

    def afs_fault(self, name):
        """afs.open raising OSError(5) for the AFS file `name` only (the read check opens it through afs.read_table);
        every other open is the real one."""
        from tools.doa2u_importer import afs
        real = open

        def fake_open(path, *a, **k):
            if os.path.basename(str(path)) == name:
                raise OSError(5, "Input/output error", path)
            return real(path, *a, **k)
        return mock.patch.object(afs, "open", fake_open, create=True)

    def test_doa2u_afs_read_error_refused(self):
        self.unpatch()
        self.patch((sources, "check_doa4"), (convert, "build_recipes"))    # check_doa2u stays real
        for name in sources.AFS_FILES:
            put(os.path.join(self.doa2u, name), b"afs")
        # control: files that read fine pass the read and go on to today's next refusal (no xbe here)
        self.assertEqual(self.refused_fg().code, "wrong-doa2u")
        for name in sources.AFS_FILES:
            path = os.path.join(self.doa2u, name)
            for mode in ("from-game", "no flag"):
                with self.subTest(name=name, mode=mode):
                    shutil.rmtree(self.ud)
                    os.makedirs(self.ud)
                    self.lines.clear()
                    fake = FakeConvertFG() if mode == "from-game" else FakeConvert()
                    with self.afs_fault(name), self.assertRaises(ImportRefused) as cm:
                        if mode == "from-game":
                            self.run_fg(fake)
                        else:
                            self.run_import(fake)
                    e = cm.exception
                    self.assertEqual((e.code, e.path), ("read-error", path))
                    self.assertEqual(str(e), "%s: could not be read (%s)" % (path, OSError(5, "Input/output error",
                                                                                          path)))
                    self.assertEqual(fake.calls, [])                          # no conversion started
                    self.assertEqual(tree(self.ud), {})                       # refused in the check phase
                    if mode == "from-game":
                        self.assertEqual(self.lines[-2:], ["@refused read-error %s" % e, "@result failed -"])

    def test_full_disk_is_no_space(self):
        report = self.p("costumes_work", "doa2u-import-%s.json" % S1)
        cases = [("ENOSPC at the N write", lambda path: OSError(errno.ENOSPC, "No space left on device", path)),
                 ("ENOSPC with no file name", lambda path: OSError(errno.ENOSPC, "No space left on device"))]
        if os.name == "nt":
            cases.append(("winerror 112", lambda path: OSError(0, "There is not enough space on the disk", path, 112)))
        for name, make in cases:
            with self.subTest(name):
                shutil.rmtree(self.ud)
                shutil.rmtree(self.cache, True)
                os.makedirs(self.ud)
                self.lines.clear()
                if name == "winerror 112":
                    self.assertEqual(make("x").winerror, 112)

                def write_copy(path, data, make=make):
                    raise make(path)
                with mock.patch.object(library, "_write_copy", write_copy):
                    e = self.refused_fg()
                self.assertEqual(e.code, "no-space")
                self.assertTrue(str(e).startswith("%s: the import stopped while writing the library (" % self.ud))
                self.assertEqual(self.lines[-2:], ["@refused no-space %s" % e, "@result failed %s" % report])
        # the M write (temp + rename): a full disk there is no-space too
        shutil.rmtree(self.ud)
        os.makedirs(self.ud)
        real = importer._rename

        def rename(src, dst):
            if dst == self.M:
                raise OSError(errno.ENOSPC, "No space left on device", dst)
            return real(src, dst)
        with mock.patch.object(importer, "_rename", rename):
            e = self.refused_fg()
        self.assertEqual((e.code, e.path), ("no-space", self.M))
        # control: a permission error at the same N write stays no-write (test_refusal_codes)

    def test_cfg_enabled_refused_before_conversion(self):
        self.assertFalse(importer.default_cfg_enabled("posix"))
        report = self.p("costumes_work", "doa2u-import-%s.json" % S1)
        for mode in ("from-game", "no flag"):
            with self.subTest(mode=mode):
                shutil.rmtree(self.ud)
                os.makedirs(self.ud)
                self.lines.clear()
                fake = FakeConvertFG() if mode == "from-game" else FakeConvert()
                with mock.patch.object(importer, "default_cfg_enabled", return_value=True), \
                     self.assertRaises(ImportRefused) as cm:
                    if mode == "from-game":
                        self.run_fg(fake)
                    else:
                        self.run_import(fake)
                e = cm.exception
                self.assertEqual((e.code, e.path), ("other", sys.executable))
                self.assertIn("Control Flow Guard (CFG)", str(e))
                self.assertEqual(fake.calls, [])
                data = json.loads(read(report).decode("utf-8"))
                self.assertEqual(data["result"], "refused")
                self.assertEqual(data["step"], "checking Windows Control Flow Guard (CFG)")
                if mode == "from-game":
                    self.assertEqual(self.lines[-2:], ["@refused other %s" % e, "@result failed %s" % report])


if __name__ == "__main__":
    unittest.main(verbosity=2)

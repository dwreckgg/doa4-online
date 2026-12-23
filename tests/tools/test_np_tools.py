"""Tests for the netplay phase-0 tools on synthetic run folders (no game needed).

  py -3 -I tests/tools/test_np_tools.py
"""
import contextlib
import hashlib
import importlib.util
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import traceback
import types
import zipfile

sys.dont_write_bytecode = True  # load() must not leave tools/__pycache__ in the tree

if os.name == "nt":
    # Nothing these checks start may open a window on the PC they run on (the stand-in games, the batch files, PowerShell): every
    # process this one starts gets a console without a window, and what it starts in turn inherits that console. (Only the checks:
    # the bundle's own scripts are unchanged and open whatever windows they open on the friend's PC.)
    _Popen = subprocess.Popen

    class _QuietPopen(_Popen):
        def __init__(self, *args, **kwargs):
            kwargs["creationflags"] = kwargs.get("creationflags", 0) | subprocess.CREATE_NO_WINDOW
            super().__init__(*args, **kwargs)

    subprocess.Popen = _QuietPopen

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.normpath(os.path.join(HERE, "..", "..", "tools"))
FAKE_EXE = os.path.join(HERE, "fake_game.cmd")  # the stand-in game (fake_game.py behind a .cmd)
SCRIPT = os.path.join(TOOLS, "np_scripts", "single.txt")  # handed to the runs, ignored by the stand-in
checks = 0
failures = 0


def check(cond, what):
    global checks, failures
    checks += 1
    if not cond:
        failures += 1
        print("FAIL", what)


def load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(TOOLS, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


REGIONS = [("game_obj", 0x8320D110, 0x63B0), ("frame_ctr", 0x831013E4, 4)]


def write_digest(path, frames):
    with open(path, "wb") as f:
        f.write(b"D4NPDIG1" + struct.pack("<II", 1, len(REGIONS)))
        for name, addr, length in REGIONS:
            f.write(struct.pack("<II", addr, length) + name.encode().ljust(24, b"\0"))
        for i, hashes in enumerate(frames):
            f.write(struct.pack("<II", i, 0) + struct.pack(f"<{len(REGIONS)}Q", *hashes))


def write_sweep(path, frames, per=2):
    with open(path, "wb") as f:
        f.write(b"D4NPSWP1" + struct.pack("<IIIIII", 1, 0x82B70000, 0x835B0000, 0x10000, per, 0))
        for i, hashes in enumerate(frames):
            f.write(struct.pack("<II", i, (i * per) % 164) + struct.pack(f"<{per}Q", *hashes))


COUNTERS = ["fb_main_wait", "pr_cri_passes"]


def write_counters(path, frames, names=COUNTERS):
    with open(path, "wb") as f:
        f.write(b"D4NPCNT1" + struct.pack("<II", 1, len(names)))
        for n in names:
            f.write(n.encode().ljust(24, b"\0"))
        for i, values in enumerate(frames):
            f.write(struct.pack("<II", i, 0) + struct.pack(f"<{len(names)}I", *values))


def make_run(root, name, nframes=10, digest_change=None, sweep_change=None, status="ok", fallback_at=None,
             progress_change=None, counter_rows=None, counter_names=COUNTERS, sweep_rows=None, sweep_file=True,
             sweep_per=2):
    """A synthetic run folder. Counters: fb_main_wait is 0 (1 from frame `fallback_at` on),
    pr_cri_passes is 10 + frame (99 at frame `progress_change` only); counter_rows cuts the counters
    file to that many rows (0: header only). Sweep: sweep_rows cuts sweep.d4s the same way,
    sweep_file=False leaves it out, sweep_per sets its blocks per frame."""
    out = os.path.join(root, name, "out")
    os.makedirs(out)
    frames = [(1000 + i, 2000 + i) for i in range(nframes)]
    if digest_change is not None:
        frames[digest_change] = (9, 9)
    write_digest(os.path.join(out, "digest.d4d"), frames)
    sweep = [tuple(3000 + 1000 * k + i for k in range(sweep_per)) for i in range(nframes)]
    if sweep_change is not None:
        sweep[sweep_change] = (7,) * sweep_per
    if sweep_file:
        write_sweep(os.path.join(out, "sweep.d4s"), sweep[:sweep_rows], sweep_per)
    counters = [(0, 10 + i) for i in range(nframes)]
    if fallback_at is not None:
        counters = [(1 if i >= fallback_at else 0, 10 + i) for i in range(nframes)]
    if progress_change is not None:
        counters[progress_change] = (counters[progress_change][0], 99)
    write_counters(os.path.join(out, "counters.d4k"), counters[:counter_rows], counter_names)
    with open(os.path.join(out, "run_result.txt"), "w") as f:
        f.write(f"status {status}\nexit 0\ntimeout 0\nquit quit at frame {nframes - 1}: end of the recording\n")
    return os.path.join(root, name)


def compare(a, b, *extra):
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_compare.py"), a, b, *extra],
                       capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def advisory_still_fails(root, what, **bad):
    """--sweep-advisory forgives sweep differences and nothing else: a run that is bad in another way
    still fails. B carries a sweep difference too, so the advisory branch really runs (checked)."""
    tag = what.replace(" ", "_")
    a, b = make_run(root, f"adv_a_{tag}"), make_run(root, f"adv_b_{tag}", sweep_change=3, **bad)
    code, out = compare(a, b, "--sweep-advisory")
    check("sweep differences reported only" in out, f"{what} with --sweep-advisory: advisory branch not reached\n{out}")
    check(code == 1, f"{what} with --sweep-advisory must still fail: exit {code}\n{out}")


def test_equal(root):
    code, out = compare(make_run(root, "a"), make_run(root, "b"))
    check(code == 0, f"equal runs: exit {code}\n{out}")
    check("digest first difference: none" in out, "equal runs: digest line")
    check("counters: 10 common frames; no fallbacks, progress equal" in out, f"equal runs: counters line\n{out}")


def test_truncated(root):
    code, out = compare(make_run(root, "a"), make_run(root, "b", nframes=6))
    check(code == 1, f"truncated run must fail: exit {code}\n{out}")
    check("run lengths differ (A 10 frames, B 6 frames)" in out, f"truncated run: length line\n{out}")
    advisory_still_fails(root, "truncated run", nframes=6)


def test_failed_status(root):
    code, out = compare(make_run(root, "a"), make_run(root, "b", status="failed"))
    check(code == 1, f"failed run must fail: exit {code}")
    check("run B failed: status failed" in out, f"failed run: line\n{out}")
    advisory_still_fails(root, "failed run", status="failed")


def test_digest_diff(root):
    code, out = compare(make_run(root, "a"), make_run(root, "b", digest_change=5))
    check(code == 1, f"digest difference: exit {code}")
    check("digest first difference: frame 5" in out, f"digest difference: line\n{out}")
    advisory_still_fails(root, "digest difference", digest_change=5)


def test_sweep_diff(root):
    a, b = make_run(root, "a"), make_run(root, "b", sweep_change=3)
    code, out = compare(a, b)
    check(code == 1, f"sweep difference must fail: exit {code}\n{out}")
    check("2 blocks ever differ" in out, f"sweep difference: count line\n{out}")
    code, out = compare(a, b, "--sweep-advisory")
    check(code == 0, f"sweep difference with --sweep-advisory: exit {code}\n{out}")


def test_sweep_missing(root):
    # a run without sweep.d4s says nothing about the sweep: like the digest and the counters, a missing
    # file fails the pair (in either run, and in both), unless --allow-unchecked
    a = make_run(root, "a")
    for label, x, y in (("B", a, make_run(root, "b", sweep_file=False)), ("A", make_run(root, "c", sweep_file=False), a)):
        code, out = compare(x, y)
        check(code == 1, f"sweep.d4s missing in run {label} must fail: exit {code}\n{out}")
        check(f"run {label}: no sweep.d4s" in out, f"sweep.d4s missing in run {label}: line\n{out}")
        code, out = compare(x, y, "--allow-unchecked")
        check(code == 0, f"sweep.d4s missing in run {label} with --allow-unchecked: exit {code}\n{out}")
        check(f"run {label}: no sweep.d4s (allowed)" in out, f"sweep.d4s missing in run {label}, allowed: line\n{out}")
    both = make_run(root, "d", sweep_file=False), make_run(root, "e", sweep_file=False)
    code, out = compare(*both)
    check(code == 1, f"sweep.d4s missing in both runs must fail: exit {code}\n{out}")
    check("run A: no sweep.d4s" in out and "run B: no sweep.d4s" in out, f"sweep.d4s missing in both: lines\n{out}")
    code, out = compare(*both, "--allow-unchecked")
    check(code == 0, f"sweep.d4s missing in both runs with --allow-unchecked: exit {code}\n{out}")
    # --sweep-advisory forgives sweep differences only, not a sweep that was never written
    code, out = compare(a, make_run(root, "f", sweep_file=False), "--sweep-advisory")
    check(code == 1, f"sweep.d4s missing with --sweep-advisory must fail: exit {code}\n{out}")


def test_sweep_length(root):
    # the sweep is judged over every digest frame, not over the frames both sweeps happen to have: a sweep
    # cut short (here 6 rows for 10 digest frames, equal digests) fails, in either run
    a = make_run(root, "a")
    for label, x, y in (("B", a, make_run(root, "b", sweep_rows=6)), ("A", make_run(root, "c", sweep_rows=6), a)):
        code, out = compare(x, y)
        check(code == 1, f"sweep.d4s with 6 rows in run {label} must fail: exit {code}\n{out}")
        check(f"run {label}: sweep.d4s has 6 rows for 10 digest frames" in out, f"6 sweep rows in run {label}: line\n{out}")
        check("sweep: run lengths differ" in out, f"6 sweep rows in run {label}: length line\n{out}")
        code, out = compare(x, y, "--sweep-advisory")
        check(code == 1, f"sweep.d4s with 6 rows in run {label} with --sweep-advisory must fail: exit {code}\n{out}")
    # an empty sweep (header only) has no differing block: it must not read as an equal one
    code, out = compare(a, make_run(root, "d", sweep_rows=0))
    check(code == 1, f"sweep.d4s with 0 rows must fail: exit {code}\n{out}")
    check("run B: sweep.d4s has 0 rows for 10 digest frames" in out, f"0 sweep rows: line\n{out}")
    # both sweeps short by the same amount: equal to each other, still not covering the digest
    code, out = compare(make_run(root, "e", sweep_rows=6), make_run(root, "f", sweep_rows=6))
    check(code == 1, f"both sweeps cut to 6 rows must fail: exit {code}\n{out}")
    check("sweep: run lengths differ" not in out, f"both sweeps cut to 6 rows: lengths are equal\n{out}")


def test_sweep_configuration(root):
    # sweeps hashed with different settings cannot be compared: a failure, not a silent skip
    a, b = make_run(root, "a"), make_run(root, "b", sweep_per=4)
    code, out = compare(a, b)
    check(code == 1, f"different sweep configurations must fail: exit {code}\n{out}")
    check("sweep: different configurations" in out, f"different sweep configurations: line\n{out}")
    code, out = compare(a, b, "--allow-unchecked")
    check(code == 0, f"different sweep configurations with --allow-unchecked: exit {code}\n{out}")
    check("sweep: different configurations, not compared (allowed)" in out,
          f"different sweep configurations, allowed: line\n{out}")


def test_missing_result(root):
    a, b = make_run(root, "a"), make_run(root, "b")
    os.remove(os.path.join(b, "out", "run_result.txt"))
    code, out = compare(a, b)
    check(code == 1, f"missing run_result must fail: exit {code}")
    check("run B: no run_result.txt" in out, f"missing run_result: line\n{out}")
    code, out = compare(a, b, "--allow-unchecked")
    check(code == 0, f"missing run_result with --allow-unchecked: exit {code}\n{out}")


def test_counters_fallback(root):
    code, out = compare(make_run(root, "a"), make_run(root, "b", fallback_at=4))
    check(code == 1, f"a fallback must fail: exit {code}\n{out}")
    check("run B: fb_main_wait = 1 (first at frame 4)" in out, f"fallback: line\n{out}")
    check("run A:" not in out, f"fallback: the clean run A must not be blamed\n{out}")
    advisory_still_fails(root, "a fallback", fallback_at=4)
    # in run A as well (the recording): every run is judged, not only the second one
    code, out = compare(make_run(root, "c", fallback_at=2), make_run(root, "d"))
    check(code == 1, f"a fallback in run A must fail: exit {code}\n{out}")
    check("run A: fb_main_wait = 1 (first at frame 2)" in out, f"fallback in run A: line\n{out}")
    check("run B:" not in out, f"fallback in run A: the clean run B must not be blamed\n{out}")


def test_counters_fallback_total(root):
    # the count is the last row's value and "first at" the first row above zero: a counter that rises
    # twice tells them apart from "the first nonzero value" and "the frame it reached its total"
    b = make_run(root, "b")
    fb = [0, 1, 1, 1, 1, 1, 1, 3, 3, 3]
    write_counters(os.path.join(b, "out", "counters.d4k"), [(fb[i], 10 + i) for i in range(10)])
    code, out = compare(make_run(root, "a"), b)
    check(code == 1, f"a counter that rose twice must fail: exit {code}\n{out}")
    check("run B: fb_main_wait = 3 (first at frame 1)" in out, f"fallback total: line\n{out}")


def test_counters_progress(root):
    code, out = compare(make_run(root, "a"), make_run(root, "b", progress_change=6))
    check(code == 1, f"a progress difference must fail: exit {code}\n{out}")
    check("pr_cri_passes first differs at frame 6" in out, f"progress: line\n{out}")
    check("fb_main_wait" not in out, f"progress: no fallback may be reported\n{out}")
    advisory_still_fails(root, "a progress difference", progress_change=6)
    # either direction: the run that is ahead (99 against 16) may be A as well as B
    code, out = compare(make_run(root, "c", progress_change=6), make_run(root, "d"))
    check(code == 1, f"a progress difference with A ahead must fail: exit {code}\n{out}")
    check("pr_cri_passes first differs at frame 6" in out, f"progress, A ahead: line\n{out}")


def test_counters_from(root):
    # --from starts the progress comparison later; a fallback counts wherever in the run it happened
    code, out = compare(make_run(root, "a"), make_run(root, "b", progress_change=3), "--from", "5")
    check(code == 0, f"a progress difference before --from: exit {code}\n{out}")
    check("counters: 5 common frames; no fallbacks, progress equal" in out, f"--from: counters line\n{out}")
    code, out = compare(make_run(root, "c"), make_run(root, "d", fallback_at=2), "--from", "5")
    check(code == 1, f"a fallback before --from must still fail: exit {code}\n{out}")
    check("run B: fb_main_wait = 1 (first at frame 2)" in out, f"fallback before --from: line\n{out}")


def test_counters_missing(root):
    a, b = make_run(root, "a"), make_run(root, "b")
    os.remove(os.path.join(b, "out", "counters.d4k"))
    code, out = compare(a, b)
    check(code == 1, f"missing counters must fail: exit {code}\n{out}")
    check("run B: no counters.d4k" in out, f"missing counters: line\n{out}")
    advisory = compare(a, b, "--sweep-advisory")
    check(advisory[0] == 1, f"missing counters with --sweep-advisory must fail: exit {advisory[0]}\n{advisory[1]}")
    code, out = compare(a, b, "--allow-unchecked")
    check(code == 0, f"missing counters with --allow-unchecked: exit {code}\n{out}")
    check("run B: no counters.d4k (allowed)" in out, f"missing counters, allowed: line\n{out}")
    # allowed means "not compared", not "forgiven": a run that has counters is still judged on its own
    code, out = compare(make_run(root, "c", fallback_at=4), b, "--allow-unchecked")
    check(code == 1, f"a fallback beside a run without counters, allowed: exit {code}\n{out}")
    check("run A: fb_main_wait = 1 (first at frame 4)" in out, f"fallback beside missing counters: line\n{out}")


def test_counters_shape(root):
    a = make_run(root, "a")
    code, out = compare(a, make_run(root, "b", counter_names=["fb_main_wait", "pr_other"]))
    check(code == 1, f"runs that counted different things must fail: exit {code}\n{out}")
    check("the runs counted different things" in out, f"different counters: line\n{out}")
    # a counters file that does not cover the digest's frames says nothing about the frames it lacks
    # (an empty one has no fallbacks and no differences: it must not read as a clean run)
    for rows in (6, 0):
        code, out = compare(a, make_run(root, f"c{rows}", counter_rows=rows))
        check(code == 1, f"counters with {rows} rows for 10 digest frames must fail: exit {code}\n{out}")
        check(f"run B: counters.d4k has {rows} rows for 10 digest frames" in out, f"{rows} counter rows: line\n{out}")
    advisory_still_fails(root, "cut counters", counter_rows=6)


def test_counter_names_match_source(root):
    # the stand-in game writes the real counters file layout with the real names (T3.1): pin its list, the
    # C++ names table and the enum's order against each other
    net = os.path.join(HERE, "..", "..", "src", "net")
    src = open(os.path.join(net, "np_det.cpp"), encoding="utf-8").read()
    table = re.search(r"kCounterNames\[\]\s*=\s*\{(.*?)\};", src, re.S)
    names = re.findall(r'"([^"]*)"', table.group(1)) if table else []
    # 16 since Task 11c: fb_reader (the reader fix's fallback) - a fallback counter, so np_compare's "no fallbacks"
    # judges it (NOT a pr_ name, which would only be compared between runs). 19 since the lockstep port's B2: worker
    # mode 4's three fallbacks (a stall over 2 s, an end request, a stand-down of the list pass), after fb_reader
    check(len(names) == 19, f"np_det.cpp: expected 19 counter names, found {len(names)}")
    check("fb_reader" in names, f"np_det.cpp: the reader fix's fallback counter fb_reader: {names}")
    check(names[10:13] == ["fb_lane_stall", "fb_lane_end", "fb_vsm_stand_down"],
          f"np_det.cpp: mode 4's three fallback counters right after fb_reader: {names}")
    check(all(re.fullmatch(r"(fb|pr)_[a-z_]+", n) and len(n) <= 23 for n in names),
          f"np_det.cpp: every name is fb_/pr_ and fits the file's 23 characters: {names}")
    enum = re.search(r"enum Counter : int \{(.*?)kCounterCount", open(os.path.join(net, "np_det_internal.h"),
                                                                      encoding="utf-8").read(), re.S)
    idents = re.findall(r"\bk([A-Z]\w*),", enum.group(1)) if enum else []
    snake = ["_".join(re.findall(r"[A-Z][a-z]*", i)).lower() for i in idents]
    check(len(snake) == len(names) and snake == names, f"np_det_internal.h enum order vs the names table:\n{snake}\n{names}")
    spec = importlib.util.spec_from_file_location("fake_game", os.path.join(HERE, "fake_game.py"))
    fake = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fake)
    check(fake.COUNTERS == names, f"fake_game.COUNTERS vs np_det.cpp:\n{fake.COUNTERS}\n{names}")


def test_worker_order_texts_match_source(root):
    # Lockstep port B6 (review B finding 2): np_pair judges a worker-order end by texts np_live.cpp writes, and the stand-in
    # session writes copies of them. Pin all three sides against the C++ source, so a rewording there fails here and not
    # first in a real pair (Phase C row C10).
    src = open(os.path.join(HERE, "..", "..", "src", "net", "np_live.cpp"), encoding="utf-8").read()
    leave = re.findall(r'case wire::LeaveReason::kWorkerOrder: return "([^"]*)";', src)  # ReasonText of Leave reason 4
    end = re.findall(r'case End::kWorkerOrder: return "([^"]*)";', src)  # EndText, then TerminalReason
    check(len(leave) == 1 and len(end) == 2, f"np_live.cpp: one ReasonText and two End texts of the worker order, found {leave} {end}")
    if len(leave) != 1 or len(end) != 2:
        return
    end_text, terminal = end
    mod = load("np_pair")
    check(terminal == mod.WORKER_ORDER_REASON, f"np_pair.WORKER_ORDER_REASON {mod.WORKER_ORDER_REASON!r} vs TerminalReason {terminal!r}")
    check(leave[0] == mod.WORKER_ORDER_REASON, f"np_pair.WORKER_ORDER_REASON {mod.WORKER_ORDER_REASON!r} vs ReasonText {leave[0]!r}")
    fake = open(os.path.join(HERE, "fake_online.py"), encoding="utf-8").read()
    check(f'reason = "{terminal}"' in fake, f"fake_online.py: the ending copy's terminal reason {terminal!r}")
    check(f'"session end: " + "{end_text}"' in fake, f"fake_online.py: the ending copy's session end text {end_text!r}")
    check(f'"FAKE_ONLINE_PEER_REASON", "{leave[0]}"' in fake, f"fake_online.py: the other copy's default Leave reason {leave[0]!r}")


def fake_game_module():
    spec = importlib.util.spec_from_file_location("fake_game", os.path.join(HERE, "fake_game.py"))
    fake = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fake)
    return fake


def stash_memory(flink, handle, after=0x11223344, signal=0):
    """Guest memory with a KEVENT header at +8 (np_core_host_test.cpp StashMemory, the same bytes): type word,
    signal_state, wait_list_flink, wait_list_blink = handle, then a word `after`."""
    m = bytearray((0xA0 + i) & 0xFF for i in range(48))
    m[8:12] = bytes([0, 0, 4, 0])
    m[12:16] = struct.pack(">I", signal)
    m[16:20] = flink
    m[20:24] = struct.pack(">I", handle)
    m[24:28] = struct.pack(">I", after)
    return bytes(m)


def words_left(a, b, stash_words):
    """Offsets of the 4-aligned words that differ between dumps a and b and are not a stash word in both: what a dump
    check reports once the SDK handle stash is left out (np_runs/t11c/t11c_dump_check.py, t11_dump_check.py)."""
    ignored = stash_words(a) & stash_words(b)
    return {w for w in range(0, min(len(a), len(b)) - 3, 4) if a[w:w + 4] != b[w:w + 4] and w not in ignored}


def test_stash_words(root):
    # Task 11c ruling: the SDK's handle stash (sdk-np0 include/rex/system/xobject.h StashHandle: wait_list_flink =
    # "REX\0", wait_list_blink = handle) is left out of dump checks by structure, as the in-game sweep does
    # (np_core.cpp ZeroStashWords). The same fixtures as np_core_host_test.cpp TestStashMask.
    mod = load("np_dumpdiff")
    stash_words = getattr(mod, "stash_words", None)
    check(getattr(mod, "STASH_SIGNATURE", None) == b"REX\x00", "np_dumpdiff.STASH_SIGNATURE is the bytes in guest memory")
    check(stash_words is not None, "np_dumpdiff.stash_words exists")
    if stash_words is None:
        stash_words = lambda data, before=None: set()  # noqa: E731 - lets every check below report (T1.7)
    sig, other, sig1 = b"REX\x00", b"REY\x00", b"REX\x01"
    # (1) the stash word differs, the signature is in both: ignored; the signature itself is not a stash word
    a, b = stash_memory(sig, 0xF8000054), stash_memory(sig, 0xF800005C)
    check(stash_words(a) == {20}, f"stash_words: the word after the signature only: {stash_words(a)}")
    check(words_left(a, b, stash_words) == set(), f"a differing stash word with the signature in both is ignored: {words_left(a, b, stash_words)}")
    # (2) the same difference without the signature still fails
    a, b = stash_memory(other, 0xF8000054), stash_memory(other, 0xF800005C)
    check(words_left(a, b, stash_words) == {20}, f"without the signature the difference stays: {words_left(a, b, stash_words)}")
    # (3) a difference in the signature word itself still fails (also with equal, zero handles)
    a, b = stash_memory(sig, 0xF8000054), stash_memory(sig1, 0xF8000054)
    check(16 in words_left(a, b, stash_words), f"a difference in the signature word stays: {words_left(a, b, stash_words)}")
    a, b = stash_memory(sig, 0), stash_memory(sig1, 0)
    check(words_left(a, b, stash_words) == {16}, f"only the signature word differs: reported {words_left(a, b, stash_words)}")
    # (4) a non-stash word next to a stash still fails: the word after it, and signal_state before the signature
    a, b = stash_memory(sig, 0xF8000054, 0x11223344), stash_memory(sig, 0xF800005C, 0x11223345)
    check(words_left(a, b, stash_words) == {24}, f"the word after a stash stays: {words_left(a, b, stash_words)}")
    a, b = stash_memory(sig, 0xF8000054, signal=0), stash_memory(sig, 0xF800005C, signal=1)
    check(words_left(a, b, stash_words) == {12}, f"the word before the signature stays: {words_left(a, b, stash_words)}")
    # (5) alignment and byte order: unaligned signature, reversed bytes at an aligned offset
    m = bytearray(b"\x77" * 32)
    m[6:10] = sig
    check(stash_words(bytes(m)) == set(), f"an unaligned signature marks nothing: {stash_words(bytes(m))}")
    m = bytearray(b"\x77" * 32)
    m[8:12] = b"\x00XER"
    check(stash_words(bytes(m)) == set(), f"the reversed bytes mark nothing: {stash_words(bytes(m))}")
    # (6) borders: a signature in the last word marks nothing (its stash would be beyond the data); `before`
    m = bytearray(b"\x77" * 16)
    m[12:16] = sig
    check(stash_words(bytes(m)) == set(), f"a signature in the last word marks nothing: {stash_words(bytes(m))}")
    try:
        got = stash_words(b"\x77" * 16, before=sig)
    except TypeError as e:
        got = f"raised {e}"
    check(got == {0}, f"a signature just before the data marks word 0: {got}")
    # (7) decided on the data as it is: signature, signature, X -> both following words
    m = bytearray(b"\x77" * 16)
    m[0:4], m[4:8] = sig, sig
    check(stash_words(bytes(m)) == {4, 8}, f"signature, signature, X: {stash_words(bytes(m))}")


def test_keepalive_warn_text(root):
    # The WARN the keepalive fix logs (np_det.cpp KeepAliveSkip) is the line np_run.judge fails a run on: the
    # source's format string must start with judge's prefix, and the stand-in's filled-in line must be what that
    # format string produces (T4.2: the needle comes from the code's own message).
    src = open(os.path.join(HERE, "..", "..", "src", "net", "np_det.cpp"), encoding="utf-8").read()
    fmts = re.findall(r'LogLine\(fmt::format\("(WARN[^"]*)"\s*"([^"]*)"', src)
    check(len(fmts) == 1, f"np_det.cpp: one WARN format string (two literal halves), found {fmts}")
    if len(fmts) != 1:
        return
    fmt_text = fmts[0][0] + fmts[0][1]
    prefix = getattr(load("np_run"), "WARN_PREFIX", None)
    check(isinstance(prefix, str) and prefix.strip() == "WARN" and fmt_text.startswith(prefix),
          f"np_det.cpp's WARN line starts with np_run.WARN_PREFIX {prefix!r}: {fmt_text!r}")
    prefix = prefix if isinstance(prefix, str) else "WARN "
    pattern = re.escape(fmt_text).replace(r"\{:08X\}", "[0-9A-F]{8}").replace(r"\{\}", r"\S+")
    fake = fake_game_module()
    check(re.fullmatch(pattern, fake.KEEPALIVE_WARN) is not None,
          f"the stand-in's WARN line is what np_det.cpp's format produces:\n{fmt_text}\n{fake.KEEPALIVE_WARN}")
    # the session's end-of-run summary lines (np_det.cpp Stop) are no WARN: the stand-in logs them in every good run
    check(not any(l.startswith(prefix) for l in fake.SUMMARY), f"the summary lines are not WARN lines: {fake.SUMMARY}")
    for needle in ('"keep-alive ({}): {} calls skipped on the D3D kick thread', '"reader ({}): {} file threads waited for'):
        check(needle in src, f"np_det.cpp Stop still logs {needle!r} (the stand-in's SUMMARY copies it)")


def test_judge_warn(root):
    # A WARN line (np_det.cpp: an assumption of a fix did not hold; the session ran on) fails a run that otherwise
    # ended well, in either mode, wherever it is in the log; the reason names the WARN and how the run ended.
    np_run = load("np_run")
    judge, warn = np_run.judge, fake_game_module().KEEPALIVE_WARN
    end = "quit at frame 6995: end of the recording"
    for log in (GOOD_REPLAY_LOG[:2] + [warn, end], GOOD_REPLAY_LOG + [warn]):
        check(judge("replay", 0, False, log) == ("failed", f"{warn} ({end})"), f"judge: a WARN fails a replay: {judge('replay', 0, False, log)}")
    rec = [warn, "quit at frame 9: quit frame"]
    check(judge("record", 0, False, rec) == ("failed", f"{warn} (quit at frame 9: quit frame)"),
          f"judge: a WARN fails a record run: {judge('record', 0, False, rec)}")
    check(judge("replay", 0, False, [warn]) == ("failed", f"{warn} (no quit line)"), "judge: a WARN with no quit line")
    # healthy output: a good replay with the session's summary lines, and "WARN" not at a line's start, stay ok
    summary = GOOD_REPLAY_LOG + fake_game_module().SUMMARY
    check(judge("replay", 0, False, summary) == ("ok", end), f"judge: the summary lines are healthy: {judge('replay', 0, False, summary)}")
    inside = GOOD_REPLAY_LOG[:2] + ["shot 12: WARN keep-alive in the file name"] + GOOD_REPLAY_LOG[2:]
    check(judge("replay", 0, False, inside) == ("ok", end), "judge: 'WARN' inside a line is not a WARN line")
    # a refusal is still the reason when the refused session (wrongly) also logged a WARN
    check(judge("replay", 0, False, REFUSAL_LOG + [warn])[1] == REFUSED, "judge: a refusal stays the reason")


def test_judge(root):
    judge = load("np_run").judge
    end = ["frame 599: hook avg ...", "quit at frame 9: end of the recording"]
    check(judge("replay", 0, False, end) == ("ok", "quit at frame 9: end of the recording"), "judge: replay ok")
    check(judge("replay", 0, True, end)[0] == "failed", "judge: timeout fails")
    check(judge("replay", 3, False, end)[0] == "failed", "judge: non-zero exit fails")
    check(judge("replay", 0, False, [])[0] == "failed", "judge: no quit line fails")
    check(judge("record", 0, False, ["quit at frame 9: quit frame"])[0] == "ok", "judge: record ok")
    check(judge("record", 0, False, end)[0] == "failed", "judge: record must not end at 'end of the recording'")
    check(judge("replay", 0, False, ["quit at frame 9: shutdown"])[0] == "failed", "judge: shutdown fails")
    # a request-file quit now ends a record run as "quit frame" (np_session.cpp PollRequests); a log that
    # says np_ctl.on is a quit inside the frame, before its input was recorded: not a good run
    check(judge("record", 0, False, ["quit at frame 9: np_ctl.on"])[0] == "failed", "judge: record must not end at np_ctl.on")
    # a replay that a request file cut short logs the same reason a record run ends with: not a good replay
    check(judge("replay", 0, False, ["quit at frame 9: quit frame"])[0] == "failed",
          "judge: a replay cut short by a request ('quit frame') fails")


REFUSED = "refused: the recording was made with a different sweep 4 vs 8"
CANNOT = r"cannot replay C:\runs\x\rec.d4r: unsupported recording version"
REFUSAL_LOG = [r"replay C:\runs\x\rec.d4r: 6995 frames, seed 1", REFUSED]
LEAKED_LOG = REFUSAL_LOG + ["sweep masks: 5 ranges, 1068 bytes in 4 blocks hashed as zero",
                            "session on: replay, sweep 8 blocks/frame, quit frame none"]
GOOD_REPLAY_LOG = [r"replay C:\runs\x\rec.d4r: 6995 frames, seed 1", "session on: replay, sweep 4 blocks/frame, quit frame none",
                   "quit at frame 6995: end of the recording"]


def test_judge_refusal(root):
    # A session that refuses its recording (np_session.cpp Start: another build, fix set, settings, or a
    # recording it cannot read) ends the run at once, writes no hash file and logs no "session on" line.
    # The refusal is the failure reason in run_result ("quit refused: ..."); a refusal the session did not
    # honour is a different reason, because the status is "failed" either way.
    judge = load("np_run").judge
    check(judge("replay", 0, False, REFUSAL_LOG) == ("failed", REFUSED), f"judge: a clean refusal: {judge('replay', 0, False, REFUSAL_LOG)}")
    check(judge("replay", 0, False, [CANNOT]) == ("failed", CANNOT), "judge: a recording that cannot be read is the reason")
    for line, log in ((REFUSED, LEAKED_LOG), (CANNOT, [CANNOT, "session on: replay, sweep 4 blocks/frame, quit frame none"])):
        status, why = judge("replay", 0, False, log)
        check(status == "failed" and why.startswith("refusal not honoured (a session started after it): "),
              f"judge: a session on line after '{line}' is not a clean refusal: {why!r}")
        check(line in why, f"judge: the not-honoured reason still names the refusal: {why!r}")
    status, why = judge("replay", 0, True, REFUSAL_LOG)
    check(status == "failed" and why.startswith("refusal not honoured (the run had to be ended after the timeout): "),
          f"judge: a refusal that hangs to the timeout (the host never quit): {why!r}")
    status, why = judge("replay", 5, False, REFUSAL_LOG)
    check(status == "failed" and why.startswith("refusal not honoured (exit 5): "), f"judge: a refusal that exits with an error: {why!r}")
    # the reason is the refusal line itself, not the last line of the log
    check(judge("replay", 0, False, REFUSAL_LOG + ["np_pad.on ignored: not recording"]) == ("failed", REFUSED),
          "judge: a clean refusal followed by an unrelated line still names the refusal")
    # negative controls: a refusal is recognised at the start of a line only, and a good replay stays good
    # (its log has a "session on" line, which is only a flaw AFTER a refusal)
    shot = ["shot 12: refused: no guest output yet"] + GOOD_REPLAY_LOG[1:]
    check(judge("replay", 0, False, shot) == ("ok", "quit at frame 6995: end of the recording"),
          f"judge: 'refused:' inside a line is not a refusal: {judge('replay', 0, False, shot)}")
    check(judge("replay", 0, False, GOOD_REPLAY_LOG) == ("ok", "quit at frame 6995: end of the recording"), "judge: a good replay is still ok")
    check(judge("replay", 0, False, ["session on: replay, sweep 4 blocks/frame, quit frame none"] + REFUSAL_LOG)[1].startswith("refused: "),
          "judge: a session on line BEFORE a refusal is not a flaw of the refusal")


def test_judge_refusal_digest(root):
    # a refusal that kept going has written the digest file; judge looks in the run's out folder for it
    judge = load("np_run").judge
    out = os.path.join(root, "out")
    os.makedirs(out)
    check(judge("replay", 0, False, REFUSAL_LOG, out) == ("failed", REFUSED), "judge: a refusal with an empty out folder is clean")
    open(os.path.join(out, "digest.d4d"), "wb").close()
    status, why = judge("replay", 0, False, REFUSAL_LOG, out)
    check(status == "failed" and why.startswith("refusal not honoured (digest.d4d was written): ") and REFUSED in why,
          f"judge: digest.d4d beside a refusal: {why!r}")
    status, why = judge("replay", 0, False, LEAKED_LOG, out)
    check("a session started after it; digest.d4d was written" in why, f"judge: both flaws are named: {why!r}")
    check(judge("replay", 0, False, GOOD_REPLAY_LOG, out) == ("ok", "quit at frame 6995: end of the recording"),
          "judge: digest.d4d beside a good replay is what a good replay leaves")


def stand_in_env(**extra):
    return dict(os.environ, FAKE_GAME_PYTHON=sys.executable, NP_BUNDLE_NO_WINDOW="1", **extra)  # (the helper then opens no console window for a stand-in game)


def make_userdata(root):
    ud = os.path.join(root, "ud")
    os.makedirs(ud, exist_ok=True)
    with open(os.path.join(ud, "save.bin"), "w") as f:
        f.write("x")
    return ud


def gate(root, name, *args, **env):
    """np_gate.py end to end with the stand-in game; temp user data and run folders."""
    runs = os.path.join(root, "runs")
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_gate.py"), name, "--userdata", make_userdata(root),
                        "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60", *args],
                       capture_output=True, text=True, env=stand_in_env(**env), timeout=300)
    return p.returncode, p.stdout + p.stderr, runs


def result(runs, name):
    p = os.path.join(runs, name, "out", "run_result.txt")
    return open(p).read() if os.path.exists(p) else None


def digest_rows(runs, name):
    path = os.path.join(runs, name, "out", "digest.d4d")
    if not os.path.exists(path):
        return -1
    d = open(path, "rb").read()
    n = struct.unpack_from("<II", d, 8)[1]
    return (len(d) - 16 - 32 * n) // (8 + 8 * n)


REC_OK = "status ok\nexit 0\ntimeout 0\nquit quit at frame 11: quit frame\n"
REP_OK = "status ok\nexit 0\ntimeout 0\nquit quit at frame 12: end of the recording\n"
CRASHED = "status failed\nexit 3\ntimeout 0\nquit none\n"


def test_gate_good(root):
    code, out, runs = gate(root, "g", "--script", SCRIPT, "--replays", "1", "--concurrent", "1")
    check(code == 0, f"gate, all runs good: exit {code}\n{out}")
    check("gate PASSED: 3 runs (0 failed), 3 pairs, 0 differ" in out, f"gate, all runs good: summary\n{out}")
    check(result(runs, "g_rec") == REC_OK, f"gate, all runs good: record result {result(runs, 'g_rec')!r}")
    check(result(runs, "g_rep1") == REP_OK, f"gate, all runs good: replay result {result(runs, 'g_rep1')!r}")
    check(result(runs, "g_con1") == REP_OK, f"gate, all runs good: concurrent result {result(runs, 'g_con1')!r}")
    rows = [digest_rows(runs, n) for n in ("g_rec", "g_rep1", "g_con1")]
    check(rows == [12, 12, 12], f"gate, all runs good: every run played 12 frames, got {rows}")
    check(out.count("counters: 12 common frames; no fallbacks, progress equal") == 3,
          f"gate, all runs good: every pair prints its counters line\n{out}")
    check(out.count("sweep: 12 common frames, 2 blocks/frame of 164; 0 blocks ever differ (0 block-frames)") == 3,
          f"gate, all runs good: every pair prints its sweep line\n{out}")


def test_gate_needs_a_comparison(root):
    # R4-10: a gate that compares nothing (a record and no replay: 1 run, 0 pairs) proves nothing and must not pass
    code, out, runs = gate(root, "v", "--script", SCRIPT, "--replays", "0")
    check(code == 1, f"gate, 0 comparisons: exit {code}\n{out}")
    check("gate FAILED" in out and "0 pairs" in out and "at least 1 comparison" in out, f"gate, 0 comparisons: message\n{out}")
    check(result(runs, "v_rec") == REC_OK, f"gate, 0 comparisons: the record run itself was fine {result(runs, 'v_rec')!r}")
    code, out, runs = gate(root, "w", "--script", SCRIPT, "--replays", "1")
    check(code == 0 and "gate PASSED: 2 runs (0 failed), 1 pairs, 0 differ" in out, f"gate, exactly 1 comparison still passes: exit {code}\n{out}")


def test_gate_record_fails(root):
    code, out, runs = gate(root, "r", "--script", SCRIPT, "--replays", "1", FAKE_GAME_FAIL="_rec")
    check(code == 1, f"gate, record run fails: exit {code}\n{out}")
    check("gate FAILED: the record run failed" in out, f"gate, record run fails: message\n{out}")
    check(not os.path.exists(os.path.join(runs, "r_rep1")), "gate, record run fails: no replay may start")
    check(result(runs, "r_rec") == CRASHED, f"gate, record run fails: result {result(runs, 'r_rec')!r}")


def test_gate_replay_fails(root):
    code, out, runs = gate(root, "p", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", FAKE_GAME_FAIL="_rep1")
    check(code == 1, f"gate, a replay fails: exit {code}\n{out}")
    check("p_rep1: run failed" in out, f"gate, a replay fails: run named\n{out}")
    check("gate FAILED: 3 runs (1 failed), 3 pairs, 2 differ" in out, f"gate, a replay fails: summary\n{out}")
    check(result(runs, "p_rep1") == CRASHED, f"gate, a replay fails: result {result(runs, 'p_rep1')!r}")
    check(result(runs, "p_rec") == REC_OK and result(runs, "p_con1") == REP_OK, "gate, a replay fails: the others ended well")


def test_gate_short_replay(root):
    code, out, runs = gate(root, "s", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", FAKE_GAME_SHORT="_con1")
    check(code == 1, f"gate, a replay one frame short: exit {code}\n{out}")
    check("run lengths differ (A 12 frames, B 11 frames)" in out, f"gate, a replay one frame short: length line\n{out}")
    check("gate FAILED: 3 runs (0 failed), 3 pairs, 2 differ" in out, f"gate, a replay one frame short: summary\n{out}")
    check((result(runs, "s_con1") or "").startswith("status ok\nexit 0\n"),"gate, a replay one frame short: the run itself ended cleanly")


def test_gate_short_replay_advisory(root):
    # --sweep-advisory is the production gate mode (until the strict sweep arrives): it forgives the sweep
    # and nothing else, and the gate must not turn it into "every pair is equal"
    code, out, runs = gate(root, "sa", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", "--sweep-advisory",
                           FAKE_GAME_SHORT="_con1")
    check(code == 1, f"gate --sweep-advisory, a replay one frame short: exit {code}\n{out}")
    check("run lengths differ (A 12 frames, B 11 frames)" in out, f"gate --sweep-advisory, short replay: length line\n{out}")
    check("gate FAILED: 3 runs (0 failed), 3 pairs, 2 differ" in out, f"gate --sweep-advisory, short replay: summary\n{out}")


def test_gate_fallback(root):
    # a fallback fails the gate in the production mode, in a run that itself ended well (the stand-in
    # reports fb_main_wait = 1 from frame 4 in the runs named by FAKE_GAME_FALLBACK)
    code, out, runs = gate(root, "fb", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", "--sweep-advisory",
                           FAKE_GAME_FALLBACK="_con1")
    check(code == 1, f"gate --sweep-advisory, a fallback in a replay: exit {code}\n{out}")
    check("run B: fb_main_wait = 1 (first at frame 4)" in out, f"gate, a fallback in a replay: line\n{out}")
    check("gate FAILED: 3 runs (0 failed), 3 pairs, 2 differ" in out, f"gate, a fallback in a replay: summary\n{out}")
    check(result(runs, "fb_con1") == REP_OK, f"gate, a fallback in a replay: the run ended well {result(runs, 'fb_con1')!r}")
    code, out, runs = gate(root, "fa", "--script", SCRIPT, "--replays", "1", "--sweep-advisory", FAKE_GAME_FALLBACK="_rec")
    check(code == 1, f"gate --sweep-advisory, a fallback in the record run: exit {code}\n{out}")
    check("run A: fb_main_wait = 1 (first at frame 4)" in out, f"gate, a fallback in the record run: line\n{out}")


def test_gate_warn(root):
    # a WARN line fails the gate in the production mode (strict), in a replay whose hashes, counters and quit line
    # are all good: the run itself is failed (np_run judge), so the gate counts it and every pair with it differs
    code, out, runs = gate(root, "kw", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", FAKE_GAME_WARN="_con1")
    check(code == 1, f"gate, a WARN in a replay: exit {code}\n{out}")
    check("kw_con1: run failed (see its out/run_result.txt)" in out, f"gate, a WARN in a replay: the run is failed\n{out}")
    check("gate FAILED: 3 runs (1 failed), 3 pairs, 2 differ" in out, f"gate, a WARN in a replay: summary\n{out}")
    warn = fake_game_module().KEEPALIVE_WARN
    check(result(runs, "kw_con1") == f"status failed\nexit 0\ntimeout 0\nquit {warn} (quit at frame 12: end of the recording)\n",
          f"gate, a WARN in a replay: run_result {result(runs, 'kw_con1')!r}")
    check(result(runs, "kw_rep1") == REP_OK, f"gate, a WARN in another replay: rep1 untouched {result(runs, 'kw_rep1')!r}")
    # and in the record run
    code, out, runs = gate(root, "kr", "--script", SCRIPT, "--replays", "1", FAKE_GAME_WARN="_rec")
    check(code == 1 and "gate FAILED: the record run failed" in out, f"gate, a WARN in the record run: exit {code}\n{out}")


def test_gate_progress(root):
    code, out, runs = gate(root, "pg", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", "--sweep-advisory",
                           FAKE_GAME_PROGRESS="_rep1")
    check(code == 1, f"gate --sweep-advisory, a progress difference: exit {code}\n{out}")
    check("pr_cri_passes first differs at frame 6" in out, f"gate, a progress difference: line\n{out}")
    check("gate FAILED: 3 runs (0 failed), 3 pairs, 2 differ" in out, f"gate, a progress difference: summary\n{out}")


def test_gate_sweep_strict(root):
    # from Task 7 on the production gate runs WITHOUT --sweep-advisory: a sweep difference in a run that
    # otherwise ended well fails it, through the gate's own compare calls; with the flag it is forgiven
    code, out, runs = gate(root, "sw", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", FAKE_GAME_SWEEP="_con1")
    check(code == 1, f"strict gate, a sweep difference in a replay: exit {code}\n{out}")
    check(out.count("sweep: 12 common frames, 2 blocks/frame of 164; 1 blocks ever differ (1 block-frames)") == 2,
          f"strict gate, a sweep difference: each differing pair's sweep line\n{out}")
    check("gate FAILED: 3 runs (0 failed), 3 pairs, 2 differ" in out, f"strict gate, a sweep difference: summary\n{out}")
    check(result(runs, "sw_con1") == REP_OK, f"strict gate, a sweep difference: the run ended well {result(runs, 'sw_con1')!r}")
    code, out, runs = gate(root, "sv", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", "--sweep-advisory",
                           FAKE_GAME_SWEEP="_con1")
    check(code == 0, f"gate --sweep-advisory, a sweep difference only: exit {code}\n{out}")
    check("gate PASSED: 3 runs (0 failed), 3 pairs, 0 differ" in out, f"gate --sweep-advisory, sweep only: summary\n{out}")


def test_gate_single_replay_fails(root):
    # a replay-only gate with one replay has no pair to compare: the failed run alone must fail it
    rec = os.path.join(root, "rec.txt")
    with open(rec, "w") as f:
        f.write("12\n")
    code, out, runs = gate(root, "o", "--rec", rec, "--replays", "1", FAKE_GAME_FAIL="_rep1")
    check(code == 1, f"gate, one replay, fails: exit {code}\n{out}")
    check("gate FAILED: 1 runs (1 failed), 0 pairs, 0 differ" in out, f"gate, one replay, fails: summary\n{out}")


def test_np_run_sdl_pads(root):
    # Task 11c (coordinator): the runtime opens the host's real game controllers through SDL even in a headless
    # session (game.log "SDL OnControllerDeviceAdded: Added at index 0"), so rumble could reach the user's pad.
    # np_run.py gives the game SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000 (an allow-list that matches no
    # device) unless the caller already set the variable, by --env or in its own environment.
    ud, runs = make_userdata(root), os.path.join(root, "runs")
    var = "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT"

    def seen(name, *extra, **env):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60", *extra],
                           capture_output=True, text=True, env=stand_in_env(**env), timeout=120)
        path = os.path.join(runs, name, "out", "np_log.txt")
        m = re.search(rf"^stand-in game: {var}=(.*)$", open(path).read(), re.M) if os.path.exists(path) else None
        return (m.group(1) if m else None), p.returncode

    # precondition: the default case is only a default case if the suite's own environment lacks the variable
    check(var not in os.environ, f"the suite runs without {var} in its environment (else the default is untested)")
    got, code = seen("pads_default")
    check(got == "0x0000/0x0000" and code == 0, f"np_run: the game gets {var}=0x0000/0x0000 by default: {got!r} (exit {code})")
    got, code = seen("pads_flag", "--env", f"{var}=0x045E/0x02EA")
    check(got == "0x045E/0x02EA", f"np_run: --env {var}=... is kept: {got!r}")
    got, code = seen("pads_inherited", **{var: "0x1234/0x5678"})
    check(got == "0x1234/0x5678", f"np_run: {var} in np_run's own environment is kept: {got!r}")


def test_np_offline_check_sdl_pads(root):
    # Task 11b (11c review minor 1): np_offline_check.py starts the game like np_run.py does, with
    # SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000 (SDL opens no real controller) unless the caller's own
    # environment already has the variable. Checked on the function that builds the game's environment, and through
    # main() with a stand-in game that logs the variable it was started with (the wiring).
    mod = load("np_offline_check")
    var = "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT"
    check(var not in os.environ, f"the suite runs without {var} in its environment (else the default is untested)")
    env = mod.child_env({"PATH": "p", "DOA4_NP": "record", "KEEP_ME": "1"})
    check(env.get(var) == "0x0000/0x0000", f"child_env: the default is 0x0000/0x0000: {env.get(var)!r}")
    check(env.get("KEEP_ME") == "1" and env.get("PATH") == "p", "child_env keeps the caller's other variables")
    check("DOA4_NP" not in env and env.get("DOA4_PHOTO_TEST") == "hotkey", "child_env: DOA4_ variables out, photo test on")
    env = mod.child_env({var: "0x1234/0x5678"})
    check(env.get(var) == "0x1234/0x5678", f"child_env: the caller's {var} is kept: {env.get(var)!r}")
    check(mod.child_env({}).get(var) == "0x0000/0x0000", "child_env: an empty environment gets the default")

    ud = make_userdata(root)
    runs = os.path.join(root, "runs")
    os.makedirs(runs)
    fake_exe = os.path.join(HERE, "fake_offline_game.cmd")

    def started_with(name, **environ):
        """The variable's value in the log of the stand-in game that main() started, plus the other two lines."""
        saved = {k: os.environ.get(k) for k in ("FAKE_GAME_PYTHON", var, "DOA4_NP")}
        old = (mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.RUN_SECONDS)
        try:
            os.environ["FAKE_GAME_PYTHON"] = sys.executable
            for k in (var, "DOA4_NP"):
                os.environ.pop(k, None)
            os.environ.update(environ)
            mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.RUN_SECONDS = runs, ud, os.path.join(root, "cache"), root, 1
            with contextlib.redirect_stdout(io.StringIO()):
                mod.main(["np_offline_check.py", fake_exe, name])
        finally:
            (mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.RUN_SECONDS) = old
            for k, v in saved.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v
        path = os.path.join(runs, name, "game.log")
        text = open(path).read() if os.path.exists(path) else ""
        got = {m.group(1): m.group(2) for m in re.finditer(r"^stand-in offline game: (\w+)=(.*)$", text, re.M)}
        return got

    got = started_with("offline_default")
    check(got.get(var) == "0x0000/0x0000", f"np_offline_check: the game gets {var}=0x0000/0x0000 by default: {got!r}")
    check(got.get("DOA4_PHOTO_TEST") == "hotkey", f"np_offline_check: the photo test is on: {got!r}")
    got = started_with("offline_caller", **{var: "0x1234/0x5678", "DOA4_NP": "record"})
    check(got.get(var) == "0x1234/0x5678", f"np_offline_check: the caller's {var} is kept: {got!r}")
    check(got.get("DOA4_NP") == "(unset)", f"np_offline_check: no DOA4_NP reaches the offline game: {got!r}")


def test_np_offline_check_library_options(root):
    # Costume library Task 10 (ruling C74): --userdata DIR (the folder copied into the run's ud; default the pristine
    # save), --seconds N (default 95, refused above 140 and below 1), DOA4_LIBRARY_TEST_FORCE, DOA4_SUITS_PHOTOS and
    # DOA4_SUITS_SCENE (DOA2U Task 6b: the attract scene force) reach the game (other DOA4_ variables still do not), and the
    # game always starts muted (--audio_mute=true).
    mod = load("np_offline_check")
    env = mod.child_env({"DOA4_LIBRARY_TEST_FORCE": "1", "DOA4_SUITS_PHOTOS": "200:40:30", "DOA4_NP": "record",
                         "DOA4_PROBE_FULL": "first", "DOA4_SUITS_SCENE": "0=5:#1", "DOA4_SUITS_COUNT_TRACE": "1"})
    check(env.get("DOA4_LIBRARY_TEST_FORCE") == "1", f"child_env passes DOA4_LIBRARY_TEST_FORCE: {env!r}")
    check(env.get("DOA4_SUITS_PHOTOS") == "200:40:30", f"child_env passes DOA4_SUITS_PHOTOS: {env!r}")
    check(env.get("DOA4_SUITS_SCENE") == "0=5:#1", f"child_env passes DOA4_SUITS_SCENE: {env!r}")
    check("DOA4_NP" not in env and "DOA4_PROBE_FULL" not in env, f"child_env: other DOA4_ variables stay out: {env!r}")
    # By name, not by prefix: a DOA4_SUITS_ switch other than DOA4_SUITS_PHOTOS and DOA4_SUITS_SCENE stays out too.
    check("DOA4_SUITS_COUNT_TRACE" not in env, f"child_env: DOA4_SUITS_COUNT_TRACE stays out: {env!r}")

    def parsed(*args):
        try:
            return mod.parse_args(["np_offline_check.py", *args])
        except SystemExit as e:
            return ("refused", str(e))

    got = parsed("game.exe", "run1")
    check(got == ("game.exe", "run1", mod.PRISTINE, 95), f"np_offline_check: defaults (pristine save, 95 s): {got!r}")
    got = parsed("--userdata", "D:/ud_lib", "--seconds", "140", "game.exe", "run2")
    check(got == ("game.exe", "run2", "D:/ud_lib", 140), f"np_offline_check: --userdata and --seconds 140: {got!r}")
    got = parsed("--seconds", "1", "game.exe", "run4")
    check(got == ("game.exe", "run4", mod.PRISTINE, 1), f"np_offline_check: --seconds 1 (the lower edge) is taken: {got!r}")
    for bad in ("141", "0", "-5", "ten"):
        got = parsed("--seconds", bad, "game.exe", "run3")
        check(got[0] == "refused", f"np_offline_check: --seconds {bad} is refused: {got!r}")
    check(parsed("game.exe")[0] == "refused", "np_offline_check: a missing NAME is refused")

    ud = make_userdata(root)
    lib = os.path.join(root, "ud_lib")
    shutil.copytree(ud, lib)
    os.makedirs(os.path.join(lib, "doax2_suits"))
    with open(os.path.join(lib, "doax2_suits", "marker.txt"), "w") as f:
        f.write("library copy\n")
    runs = os.path.join(root, "runs")
    os.makedirs(runs)
    fake_exe = os.path.join(HERE, "fake_offline_game.cmd")
    slept = []
    keys = ("FAKE_GAME_PYTHON", "DOA4_LIBRARY_TEST_FORCE", "DOA4_SUITS_PHOTOS", "DOA4_NP")
    saved = {k: os.environ.get(k) for k in keys}
    old = (mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.time)
    try:
        os.environ["FAKE_GAME_PYTHON"] = sys.executable
        os.environ["DOA4_LIBRARY_TEST_FORCE"] = "1"
        os.environ["DOA4_SUITS_PHOTOS"] = "200:40:30"
        os.environ["DOA4_NP"] = "record"
        mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME = runs, ud, os.path.join(root, "cache"), root
        # The asked time is recorded; the wait itself is 2 s, long enough for the stand-in to write its log (as the
        # other offline tests' RUN_SECONDS of 1-2).
        mod.time = types.SimpleNamespace(sleep=lambda s: (slept.append(s), time.sleep(2)))
        with contextlib.redirect_stdout(io.StringIO()):
            mod.main(["np_offline_check.py", "--userdata", lib, "--seconds", "140", fake_exe, "lib_run"])
            mod.main(["np_offline_check.py", fake_exe, "plain_run"])
    finally:
        (mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.time) = old
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
    check(slept == [140, 95], f"np_offline_check: the game runs --seconds, else 95: {slept!r}")

    def started(name):
        path = os.path.join(runs, name, "game.log")
        text = open(path).read() if os.path.exists(path) else ""
        return {m.group(1): m.group(2) for m in re.finditer(r"^stand-in offline game: (\w+)=(.*)$", text, re.M)}

    got = started("lib_run")
    check(got.get("DOA4_LIBRARY_TEST_FORCE") == "1" and got.get("DOA4_SUITS_PHOTOS") == "200:40:30",
          f"np_offline_check: the two switches reach the game: {got!r}")
    check(got.get("DOA4_NP") == "(unset)", f"np_offline_check: DOA4_NP still does not reach the game: {got!r}")
    check("--audio_mute=true" in got.get("args", "").split(" "), f"np_offline_check: the game starts muted: {got!r}")
    check(os.path.isfile(os.path.join(runs, "lib_run", "ud", "doax2_suits", "marker.txt")),
          "np_offline_check: --userdata is the folder copied into the run's ud")
    check(not os.path.exists(os.path.join(runs, "plain_run", "ud", "doax2_suits")),
          "np_offline_check: without --userdata the pristine save is copied")
    check("--audio_mute=true" in started("plain_run").get("args", "").split(" "),
          "np_offline_check: a run without options starts muted too")


def test_np_run_exit_status(root):
    ud, runs = make_userdata(root), os.path.join(root, "runs")

    def np_run(name, **env):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60"],
                           capture_output=True, text=True, env=stand_in_env(**env), timeout=120)
        return p.returncode, p.stdout + p.stderr

    code, out = np_run("good")
    check(code == 0, f"np_run, good run: exit {code}\n{out}")
    check(result(runs, "good") == REC_OK, f"np_run, good run: result {result(runs, 'good')!r}")
    code, out = np_run("bad", FAKE_GAME_FAIL="bad")
    check(code == 1, f"np_run, crashed run: exit {code}\n{out}")
    check(result(runs, "bad") == CRASHED, f"np_run, crashed run: result {result(runs, 'bad')!r}")


def test_np_run_refusal(root):
    # np_run end to end with the stand-in: the refusal reaches run_result as the reason, and the out
    # folder reaches judge (the leaky stand-in's reason names digest.d4d, which only the folder shows)
    ud, runs = make_userdata(root), os.path.join(root, "runs")
    rec = os.path.join(root, "rec.txt")
    with open(rec, "w") as f:
        f.write("12\n")

    def np_run(name, **env):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "replay", name, "--rec", rec,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60"],
                           capture_output=True, text=True, env=stand_in_env(**env), timeout=120)
        return p.returncode, p.stdout + p.stderr

    code, out = np_run("ref", FAKE_GAME_REFUSE="ref")
    check(code == 1, f"np_run, a refused replay: exit {code}\n{out}")
    check(result(runs, "ref") == f"status failed\nexit 0\ntimeout 0\nquit {REFUSED}\n",
          f"np_run, a refused replay: result {result(runs, 'ref')!r}")
    check(digest_rows(runs, "ref") == -1, "np_run, a refused replay writes no digest")
    code, out = np_run("leaky", FAKE_GAME_REFUSE_LEAKY="leaky")
    check(code == 1, f"np_run, a refusal the session ignored: exit {code}\n{out}")
    check(result(runs, "leaky") == "status failed\nexit 0\ntimeout 0\nquit refusal not honoured (a session started after it; "
          f"digest.d4d was written): {REFUSED}\n", f"np_run, a refusal the session ignored: result {result(runs, 'leaky')!r}")
    code, out = np_run("cant", FAKE_GAME_CANNOT="cant")
    check(code == 1, f"np_run, an unreadable recording: exit {code}\n{out}")
    check(result(runs, "cant") == f"status failed\nexit 0\ntimeout 0\nquit cannot replay {os.path.abspath(rec)}: "
          "unsupported recording version\n", f"np_run, an unreadable recording: result {result(runs, 'cant')!r}")


def system_affinity():
    """The CPU mask of the whole system (what the stand-in widens its own mask to, like the real runtime)."""
    import ctypes
    mine, system = ctypes.c_size_t(), ctypes.c_size_t()
    ctypes.windll.kernel32.GetProcessAffinityMask(ctypes.c_void_p(-1), ctypes.byref(mine), ctypes.byref(system))
    return system.value


def logged_affinity(runs, name):
    """The CPU mask the stand-in game logged for a run (None: the run has no such line)."""
    path = os.path.join(runs, name, "out", "np_log.txt")
    found = re.search(r"^stand-in game: affinity (0x[0-9a-f]+)$", open(path).read(), re.M) if os.path.exists(path) else None
    return int(found.group(1), 16) if found else None


def command_tail(runs, name):
    """The last line of the run's command.txt (None: the run has none)."""
    path = os.path.join(runs, name, "command.txt")
    return open(path).read().splitlines()[-1] if os.path.exists(path) else None


def suspended_leftovers(run_dir):
    """How many cmd.exe processes (the stand-in game's launcher) have the run folder on their command line:
    -1 if the listing failed. A refused --affinity run must leave none; the same count is 1 while one runs."""
    script = ("(Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'cmd.exe' -and $_.CommandLine -like '*"
              + run_dir.replace("'", "''") + "*' } | Measure-Object).Count")
    p = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script],
                       capture_output=True, text=True, timeout=120)
    return int(p.stdout.strip()) if p.stdout.strip().isdigit() else -1


def test_np_run_affinity(root):
    # --affinity limits the game process to the given CPUs before any of its threads runs, and the limit holds
    # when the game tries to widen it at startup (the stand-in does what the real runtime does and logs the mask it
    # ends up with). The control is a run without the option: the widened mask is the system's.
    ud, runs = make_userdata(root), os.path.join(root, "runs")
    system = system_affinity()
    one = system & -system  # the lowest CPU of the system
    check(system != one, f"np_run --affinity: the test needs at least two CPUs to tell a limit from none (system {system:#x})")

    def np_run(name, *extra):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60", *extra],
                           capture_output=True, text=True, env=stand_in_env(), timeout=120)
        return p.returncode, p.stdout + p.stderr

    code, out = np_run("free")
    check(code == 0 and result(runs, "free") == REC_OK, f"np_run, no --affinity: exit {code}\n{out}")
    check(logged_affinity(runs, "free") == system, f"np_run, no --affinity: the game ends on the system's CPUs {system:#x}, got {logged_affinity(runs, 'free')}")
    check(not (command_tail(runs, "free") or "").startswith("affinity"), "np_run, no --affinity: command.txt has no affinity line")
    code, out = np_run("cut", "--affinity", hex(one))
    check(code == 0 and result(runs, "cut") == REC_OK, f"np_run --affinity: the limited run was resumed and ended well: exit {code}\n{out}")
    check(logged_affinity(runs, "cut") == one, f"np_run --affinity {one:#x}: the game ran on {logged_affinity(runs, 'cut')}")
    check(command_tail(runs, "cut") == f"affinity {hex(one)}", f"np_run --affinity: command.txt ends with {command_tail(runs, 'cut')!r}")
    # a mask of no CPU is refused by Windows: the run stops there, before the game runs at all
    code, out = np_run("none", "--affinity", "0x0")
    check(code != 0 and "affinity 0x0 refused, the game was not run" in out, f"np_run --affinity 0x0: exit {code}\n{out}")
    check(logged_affinity(runs, "none") is None and result(runs, "none") is None, "np_run --affinity 0x0: the game must not run")
    # ... and the process np_run created suspended is ended, not left behind (a suspended game would hold its memory)
    left = suspended_leftovers(os.path.join(runs, "none"))
    check(left == 0, f"np_run --affinity 0x0: {left} process(es) of the refused run left behind (-1: the listing failed)")
    # a mask that is not a number is refused before a run folder or a process exists
    code, out = np_run("junk", "--affinity", "abc")
    check(code != 0 and "not a number" in out and not os.path.exists(os.path.join(runs, "junk")),
          f"np_run --affinity abc: exit {code}\n{out}")


def test_gate_affinity(root):
    # the gate hands --affinity to every run it starts: the record, the sequential and the concurrent replays
    system = system_affinity()
    one = system & -system
    code, out, runs = gate(root, "af", "--script", SCRIPT, "--replays", "1", "--concurrent", "1", "--affinity", hex(one))
    check(code == 0, f"gate --affinity: exit {code}\n{out}")
    for n in ("af_rec", "af_rep1", "af_con1"):
        check(logged_affinity(runs, n) == one, f"gate --affinity {one:#x}: run {n} ran on {logged_affinity(runs, n)}")
        check(command_tail(runs, n) == f"affinity {hex(one)}", f"gate --affinity: {n} command.txt ends with {command_tail(runs, n)!r}")


def test_compare_final_progress(root):
    # each run's progress counters (pr_*) at the last counters row are printed: the compare judges that the
    # runs agree, never what the value is, so a counter that is 0 in every run passes and only the printed
    # value shows it. Fallback counters (fb_*) are not progress and are not printed here.
    def pair(root, tag, a_rows, b_rows):
        names = ["fb_main_wait", "pr_cri_passes", "pr_notify"]
        runs = []
        for label, rows in (("a", a_rows), ("b", b_rows)):
            run = make_run(root, f"{tag}{label}")
            write_counters(os.path.join(run, "out", "counters.d4k"), rows, names)
            runs.append(run)
        return runs

    rising = [(0, 10 + i, 5 + i) for i in range(10)]
    code, out = compare(*pair(root, "e", rising, rising))
    check(code == 0, f"final progress, equal runs: exit {code}\n{out}")
    check("  run A final progress: pr_cri_passes=19 pr_notify=14\n" in out, f"final progress, run A line\n{out}")
    check("  run B final progress: pr_cri_passes=19 pr_notify=14\n" in out, f"final progress, run B line\n{out}")
    # B differs from A at its last row only: each line carries its own run's LAST row
    ends_low = rising[:-1] + [(0, 19, 0)]
    code, out = compare(*pair(root, "d", rising, ends_low))
    check(code == 1 and "pr_notify first differs at frame 9" in out, f"final progress, differing runs: exit {code}\n{out}")
    check("  run A final progress: pr_cri_passes=19 pr_notify=14\n" in out, f"final progress, differing runs: run A line\n{out}")
    check("  run B final progress: pr_cri_passes=19 pr_notify=0\n" in out, f"final progress, differing runs: run B line\n{out}")
    # a counter that never moves in either run is equal, so the compare passes: the printed 0 is what shows it
    zero = [(0, 10 + i, 0) for i in range(10)]
    code, out = compare(*pair(root, "z", zero, zero))
    check(code == 0, f"final progress, zeroed counter in both runs: exit {code}\n{out}")
    check("  run A final progress: pr_cri_passes=19 pr_notify=0\n" in out, f"final progress, zeroed counter: the printed value\n{out}")
    # a run without a counters file has nothing to print (the compare fails it on its own)
    a, b = make_run(root, "ma"), make_run(root, "mb")
    os.remove(os.path.join(b, "out", "counters.d4k"))
    code, out = compare(a, b)
    check(code == 1 and "run B: no counters.d4k" in out and "final progress" in out and "run B final progress" not in out,
          f"final progress, a run without counters: exit {code}\n{out}")


def test_gate_final_progress(root):
    # the gate prints every run's final progress counters once (not once per pair), so the values a good
    # build ends with are in the gate's own output. The stand-in's counter at COUNTERS index i ends at
    # (i + 1) * 100 + 11 (12 frames); pr_cri_passes is index 13 since fb_lane_stall, fb_lane_end and
    # fb_vsm_stand_down (indexes 10 to 12) came in after fb_reader (index 9; lockstep port B2).
    final = "pr_cri_passes=1411 pr_spin_steps=1511 pr_loader_jobs=1611 pr_cri_jobs=1711 pr_reseeds=1811 pr_notify=1911"
    code, out, runs = gate(root, "fp", "--script", SCRIPT, "--replays", "1", "--concurrent", "1")
    check(code == 0, f"gate, final progress: exit {code}\n{out}")
    for n in ("fp_rec", "fp_rep1", "fp_con1"):
        check(f"{n} final progress: {final}\n" in out, f"gate, final progress: the line of {n}\n{out}")
    check(out.count("final progress: ") == 3, f"gate, final progress: one line per run, not per pair\n{out}")
    # the gate imports np_compare: that must not leave bytecode behind in the tools folder (a tracked tree)
    check(not os.path.exists(os.path.join(TOOLS, "__pycache__")), "gate: no __pycache__ in tools after a gate run")
    # a run that left no counters file is named, not skipped
    code, out, runs = gate(root, "fq", "--script", SCRIPT, "--replays", "1", FAKE_GAME_CANNOT="_rep1")
    check(code == 1, f"gate, final progress, an unreadable recording: exit {code}\n{out}")
    check("fq_rep1 final progress: none (no counters.d4k)\n" in out, f"gate, final progress: the run without counters\n{out}")
    check(f"fq_rec final progress: {final}\n" in out, f"gate, final progress: the good run still printed\n{out}")
    # each line comes from its own run: one concurrent replay ends with pr_notify 1912 (+1 at its last row only),
    # the others with 1911; the pairs that include it differ and fail the gate
    code, out, runs = gate(root, "fr", "--script", SCRIPT, "--replays", "1", "--concurrent", "2", FAKE_GAME_PROGRESS_END="_con2")
    check(code == 1 and "pr_notify first differs at frame 11" in out, f"gate, final progress, runs that end apart: exit {code}\n{out}")
    for n, notify in (("fr_rec", 1911), ("fr_rep1", 1911), ("fr_con1", 1911), ("fr_con2", 1912)):
        line = final.replace("pr_notify=1911", f"pr_notify={notify}")
        check(f"{n} final progress: {line}\n" in out, f"gate, final progress, runs that end apart: the line of {n}\n{out}")
    # the helper alone: runs of different values, a missing file, a file that is not a counters file
    gate_final_progress = load("np_gate").final_progress

    def final_progress(name):  # a raise (SystemExit included) is a failed check, not the end of the suite
        try:
            return gate_final_progress(root, name)
        except BaseException as e:
            return f"raised {type(e).__name__}: {e}"

    make_run(root, "ha"), make_run(root, "hb", progress_change=9)
    c = make_run(root, "hc")
    os.remove(os.path.join(c, "out", "counters.d4k"))
    check(final_progress("ha") == "pr_cri_passes=19", f"final_progress, run a: {final_progress('ha')!r}")
    check(final_progress("hb") == "pr_cri_passes=99", f"final_progress, run b: {final_progress('hb')!r}")
    check(final_progress("hc") == "none (no counters.d4k)", f"final_progress, no file: {final_progress('hc')!r}")
    with open(os.path.join(c, "out", "counters.d4k"), "wb") as f:
        f.write(b"not a counters file at all")
    check(final_progress("hc").startswith("none (") and "not a counters file" in final_progress("hc"),
          f"final_progress, a file that is not a counters file: {final_progress('hc')!r}")


# ======================================================================================================================
# Task 12: the cross-PC bundle (tools/np_bundle.py with its templates in tools/np_bundle/) and the cross-check of the
# friend's results (tools/np_crosscheck.py). Fixture files beside this test, each from a real source:
#   dpps_canon_sample.txt       the canonical DPPS test's output on this PC
#   dpps_friend_old_sample.txt  the OLD DPPS test's output on the friend's PC
#   rec_head_v2.bin             the first 353 bytes of np_runs/t11bsingle_rec/out/rec.d4r: header, meta, two frames
#   xxh3_vectors.txt            the output of xxh3_vectors.cpp (the xxHash library's own XXH3_64bits_withSeed answers)
# ======================================================================================================================
def fixture_text(name):
    with open(os.path.join(HERE, name), "rb") as f:
        return f.read().decode("utf-8")


def attempt(fn, *args, **kw):
    """(result, None), or (None, 'Type: message') when fn raises (SystemExit included): a raise is a failed check, not the
    end of the test (T1.7)."""
    try:
        return fn(*args, **kw), None
    except BaseException as e:  # noqa: BLE001
        return None, f"{type(e).__name__}: {e}"


DPPS_LOCAL_CANONICAL = "9358b1f6111e7b0e"  # this PC (measured 2026-10-30)
DPPS_LOCAL_COMBINED = "2d0081405299d44a"  # the raw combined hash on this PC (the old exe printed the same)
DPPS_FRIEND_OLD_COMBINED = "3b6dca40b68d00a6"  # the friend's i5-12400, old exe, 2026-10-29


def test_dpps_hash(root):
    crosscheck = load("np_crosscheck")
    sample = fixture_text("dpps_canon_sample.txt")
    friend_old = fixture_text("dpps_friend_old_sample.txt")
    # fixture precondition: the per-class lines carry other 16-digit hashes, which a parse that takes "a hash" would return
    class_hashes = set(re.findall(r"\b[0-9a-f]{16}\b", "\n".join(l for l in sample.splitlines() if " hash: " not in l)))
    check(len(class_hashes) >= 6 and DPPS_LOCAL_CANONICAL not in class_hashes and DPPS_LOCAL_COMBINED not in class_hashes,
          f"fixture precondition: the sample's per-class lines hold other hashes: {sorted(class_hashes)}")

    def h(text, *kind):
        got, err = attempt(crosscheck.dpps_hash, text, *kind)
        return err if err else got

    check(h(sample, "canonical") == DPPS_LOCAL_CANONICAL, f"dpps_hash canonical: {h(sample, 'canonical')!r}")
    check(h(sample, "combined") == DPPS_LOCAL_COMBINED, f"dpps_hash combined: {h(sample, 'combined')!r}")
    check(h(sample) == DPPS_LOCAL_CANONICAL, f"dpps_hash: the default kind is the judged one, canonical: {h(sample)!r}")
    # NOT the other kind and NOT a class hash (the likeliest wrong parses: any 16-digit hash, the first one, the combined line)
    check(h(sample, "canonical") not in class_hashes | {DPPS_LOCAL_COMBINED}, "dpps_hash canonical returns neither a class hash nor the combined one")
    check(h(sample, "combined") not in class_hashes | {DPPS_LOCAL_CANONICAL}, "dpps_hash combined returns neither a class hash nor the canonical one")
    # the friend's real output of the OLD test: no canonical line (the old exe cannot give the judged value), a combined one
    check(h(friend_old, "canonical") is None, f"dpps_hash canonical over the old exe's output: {h(friend_old, 'canonical')!r}")
    check(h(friend_old, "combined") == DPPS_FRIEND_OLD_COMBINED, f"dpps_hash combined over the old exe's output: {h(friend_old, 'combined')!r}")
    # a text with one kind of line only
    only_canonical = "\n".join(l for l in sample.splitlines() if not l.startswith("DPPS combined hash"))
    only_combined = "\n".join(l for l in sample.splitlines() if not l.startswith("DPPS canonical hash"))
    check(h(only_canonical, "combined") is None and h(only_canonical, "canonical") == DPPS_LOCAL_CANONICAL,
          f"dpps_hash: canonical line only: {h(only_canonical, 'combined')!r} / {h(only_canonical, 'canonical')!r}")
    check(h(only_combined, "canonical") is None and h(only_combined, "combined") == DPPS_LOCAL_COMBINED,
          f"dpps_hash: combined line only: {h(only_combined, 'canonical')!r} / {h(only_combined, 'combined')!r}")
    # no hash, an empty text, a hash that is not 16 lowercase hex digits
    for what, text in (("no hash", "no hash here"), ("empty", ""), ("15 digits", "DPPS canonical hash: 9358b1f6111e7b0 (x)"),
                       ("17 digits", "DPPS canonical hash: 9358b1f6111e7b0e1 (x)"), ("not hex", "DPPS canonical hash: 9358b1f6111e7b0z (x)")):
        check(h(text, "canonical") is None, f"dpps_hash canonical, {what}: {h(text, 'canonical')!r}")
    # two canonical lines that disagree are no answer; two that agree are one
    check(h(sample + "DPPS canonical hash: 0123456789abcdef (x)\n", "canonical") is None, "dpps_hash: two disagreeing canonical lines")
    check(h(sample + "DPPS canonical hash: " + DPPS_LOCAL_CANONICAL + " (x)\n", "canonical") == DPPS_LOCAL_CANONICAL, "dpps_hash: two equal canonical lines")
    got, err = attempt(crosscheck.dpps_hash, sample, "nonsense")
    check(err is not None and err.startswith("ValueError"), f"dpps_hash: an unknown kind raises ValueError: {got!r} {err!r}")


FRIEND_LOG = "\n".join([  # lines of a real np_log.txt (np_runs/t11bsingle_rep1/out), the ones the cross-check prints
    "job workers: one at a time in a fixed order, never beside the main thread",
    "frame 599: hook avg 32.8 us max 1466.2 us, hash avg 20.4 us max 1465.9 us, det wait avg 641.8 us max 15984.5 us, "
    "frame period avg 16.678 ms (59.96 fps) max 77.60 ms",
    "job workers: main thread waited for them avg 994.8 us max 1676.4 us a frame in the update half, join avg 4.7 us max 20.1 us (600 frames)",
    "quit at frame 9: end of the recording"]) + "\n"


def make_results(root, names=("ra", "rb"), dpps=None, listed=True, sysinfo="OS: Windows 11\nCPU: 12th Gen Intel(R) Core(TM) i5-12400, 6 cores, 12 logical\n",
                 friend=None):
    """A results folder as run_check.bat leaves it (out/<name>/out/*, dpps.txt, sysinfo.txt, recordings.txt) and the local
    record run folders it is compared with (root/local/<name>/out/*). friend maps a name to make_run keywords for the
    FRIEND's run of it. Returns (results, local)."""
    res, local = os.path.join(root, "res"), os.path.join(root, "local")
    os.makedirs(os.path.join(res, "out"))
    for n in names:
        make_run(local, n)
        run = make_run(os.path.join(res, "out"), n, **((friend or {}).get(n, {})))
        with open(os.path.join(run, "out", "np_log.txt"), "w") as f:
            f.write(FRIEND_LOG)
    for fname, text in (("dpps.txt", dpps), ("sysinfo.txt", sysinfo), ("recordings.txt", "\r\n".join(names) + "\r\n" if listed else None)):
        if text is not None:
            with open(os.path.join(res, fname), "w", newline="") as f:
                f.write(text)
    return res, local


def crosscheck_run(res, local, *extra):
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_crosscheck.py"), res, "--local", local, *extra],
                       capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout + p.stderr


def test_crosscheck(root):
    good = fixture_text("dpps_canon_sample.txt")
    friend_old = fixture_text("dpps_friend_old_sample.txt")
    sub = lambda n: os.path.join(root, n)  # noqa: E731
    # positive control: two recordings equal, the canonical hash equal -> exit 0; the friend's lines printed
    res, local = make_results(sub("t1"), dpps=good)
    code, out = crosscheck_run(res, local)
    check(code == 0, f"crosscheck, all equal: exit {code}\n{out}")
    check("== ra: EQUAL" in out and "== rb: EQUAL" in out, f"crosscheck, all equal: per-recording lines\n{out}")
    check("friend result: status ok; exit 0; timeout 0; quit quit at frame 9: end of the recording" in out, f"crosscheck, all equal: the friend's run_result line\n{out}")
    check("crosscheck PASSED: 2 of 2 recordings equal, DPPS canonical equal" in out, f"crosscheck, all equal: summary line\n{out}")
    check(f"DPPS canonical: friend {DPPS_LOCAL_CANONICAL}, this PC {DPPS_LOCAL_CANONICAL}: EQUAL" in out, f"crosscheck, all equal: DPPS line\n{out}")
    check(f"DPPS combined (raw, not judged): friend {DPPS_LOCAL_COMBINED}, this PC {DPPS_LOCAL_COMBINED}" in out, f"crosscheck, all equal: raw hash printed for information\n{out}")
    check("friend: job workers: one at a time" in out and "frame period avg 16.678 ms" in out,
          f"crosscheck: the friend's mode-3 and frame-period lines are printed\n{out}")
    check("friend's PC: OS: Windows 11 | CPU: 12th Gen Intel(R) Core(TM) i5-12400, 6 cores, 12 logical" in out, f"crosscheck: sysinfo line\n{out}")
    # one recording differs (its digest): that one DIFFERS, the other stays EQUAL, exit 1
    res, local = make_results(sub("t2"), dpps=good, friend={"rb": {"digest_change": 5}})
    code, out = crosscheck_run(res, local)
    check(code == 1 and "== rb: DIFFERS" in out and "== ra: EQUAL" in out, f"crosscheck, a digest differs: exit {code}\n{out}")
    # equal recordings do not excuse the hash: the friend's canonical hash differs
    res, local = make_results(sub("t3"), dpps=good.replace("DPPS canonical hash: " + DPPS_LOCAL_CANONICAL, "DPPS canonical hash: 0123456789abcdef"))
    code, out = crosscheck_run(res, local)
    check(code == 1 and "== ra: EQUAL" in out and "DPPS canonical: friend 0123456789abcdef" in out and ": DIFFERS" in out, f"crosscheck, canonical hash differs: exit {code}\n{out}")
    # the raw combined hash is information only: it differs, the canonical one is equal -> exit 0 (the wrong code judges it)
    res, local = make_results(sub("t4"), dpps=good.replace("DPPS combined hash: " + DPPS_LOCAL_COMBINED, "DPPS combined hash: 0123456789abcdef"))
    code, out = crosscheck_run(res, local)
    check(code == 0 and "DPPS combined (raw, not judged): friend 0123456789abcdef" in out, f"crosscheck, only the raw hash differs: exit {code}\n{out}")
    # the OLD test's output (the friend's real one) has no canonical line: missing, exit 1
    res, local = make_results(sub("t5"), dpps=friend_old)
    code, out = crosscheck_run(res, local)
    check(code == 1 and "DPPS canonical: friend missing" in out, f"crosscheck, the old exe's output: exit {code}\n{out}")
    res, local = make_results(sub("t6"), dpps=None)
    code, out = crosscheck_run(res, local)
    check(code == 1 and "DPPS canonical: friend missing" in out, f"crosscheck, no dpps.txt: exit {code}\n{out}")
    # a recording that never ran: recordings.txt lists it, out/ does not hold it
    res, local = make_results(sub("t7"), dpps=good)
    shutil.rmtree(os.path.join(res, "out", "rb"))
    code, out = crosscheck_run(res, local)
    check(code == 1 and "rb" in out and "did not run" in out, f"crosscheck, a recording missing from the results: exit {code}\n{out}")
    # nothing ran at all: an empty out/ is not "every recording equal"
    res, local = make_results(sub("t8"), dpps=good)
    for n in ("ra", "rb"):
        shutil.rmtree(os.path.join(res, "out", n))
    code, out = crosscheck_run(res, local)
    check(code == 1, f"crosscheck, empty out/: exit {code}\n{out}")
    res, local = make_results(sub("t9"), names=(), dpps=good, listed=True)
    code, out = crosscheck_run(res, local)
    check(code == 1, f"crosscheck, no recordings at all: exit {code}\n{out}")
    # no recordings.txt: the list of what should have run is unknown; --expect gives it
    res, local = make_results(sub("t10"), dpps=good, listed=False)
    code, out = crosscheck_run(res, local)
    check(code == 1 and "recordings.txt" in out, f"crosscheck, no recordings.txt and no --expect: exit {code}\n{out}")
    code, out = crosscheck_run(res, local, "--expect", "ra,rb")
    check(code == 0, f"crosscheck, --expect names the recordings: exit {code}\n{out}")
    code, out = crosscheck_run(res, local, "--expect", "ra,rb,rc")
    check(code == 1 and "rc" in out, f"crosscheck, --expect names one that did not run: exit {code}\n{out}")
    # the friend's run did not end well (timeout): its status fails the pair
    res, local = make_results(sub("t11"), dpps=good, friend={"ra": {"status": "timeout"}})
    code, out = crosscheck_run(res, local)
    check(code == 1 and "== ra: DIFFERS" in out and "status timeout" in out, f"crosscheck, the friend's run timed out: exit {code}\n{out}")
    # no local run folder for a recording
    res, local = make_results(sub("t12"), dpps=good)
    shutil.rmtree(os.path.join(local, "rb"))
    code, out = crosscheck_run(res, local)
    check(code == 1 and "no local run folder" in out, f"crosscheck, no local run: exit {code}\n{out}")
    # an extra run in out/ that recordings.txt does not list is reported, not judged
    res, local = make_results(sub("t13"), names=("ra", "rb", "rx"), dpps=good, friend={"rx": {"digest_change": 3}})
    with open(os.path.join(res, "recordings.txt"), "w") as f:
        f.write("ra\nrb\n")
    code, out = crosscheck_run(res, local)
    check(code == 0 and "rx" in out and "not in recordings.txt" in out, f"crosscheck, an unlisted extra run: exit {code}\n{out}")


FRIEND_LOG_LANES = "\n".join([  # lines of a real np_log.txt of the lockstep port's order (np_runs/lp/b/merge/runs/mg_r1/out, build lp-b4)
    "workers: lanes, table s6v1, cs 4, vsm sort",
    "workers placed: chain 0: 0 1 6 7 12 16 20; chain 1: 2 8 13 17 21; chain 2: 3 9 14 18 22; chain 3: 4 10 23; chain 4: 5 11 15 19 24; table: yes",
    "frame 599: hook avg 32.3 us max 696.2 us, hash avg 20.8 us max 357.5 us, det wait avg 173.5 us max 7280.0 us, "
    "frame period avg 16.766 ms (59.64 fps) max 101.53 ms"]) + "\n"


def test_crosscheck_workers_line(root):
    """A lanes log has no 'job workers: one at a time' line: the friend's decision line ('workers: ...') is printed instead
    (lockstep port task B5, ledger 1074-1080)."""
    res, local = make_results(os.path.join(root, "t1"), dpps=fixture_text("dpps_canon_sample.txt"))
    with open(os.path.join(res, "out", "ra", "out", "np_log.txt"), "w") as f:
        f.write(FRIEND_LOG_LANES)
    code, out = crosscheck_run(res, local)
    check("friend: workers: lanes, table s6v1, cs 4, vsm sort" in out and "frame period avg 16.766 ms" in out,
          f"crosscheck: the friend's decision line of a lanes log is printed\n{out}")
    check("friend: workers placed:" not in out, f"crosscheck: the placement line is not one of the friend lines\n{out}")


def pattern(n, mul, add):
    """The bytes xxh3_vectors.cpp's Pattern(n, mul, add) makes."""
    return bytes((i * mul + add) & 0xFF for i in range(n))


def xxh3_reference():
    """(vectors, build) from xxh3_vectors.txt: [(length, seed, hex)] and (exe length, dll length, hex)."""
    vectors, build = [], None
    for line in fixture_text("xxh3_vectors.txt").splitlines():
        w = line.split()
        if w[:1] == ["vec"]:
            vectors.append((int(w[1]), int(w[2]), w[3]))
        elif w[:1] == ["build"]:
            build = (int(w[1]), int(w[2]), w[3])
    return vectors, build


def test_xxh3(root):
    bundle = load("np_bundle")
    vectors, build = xxh3_reference()
    lengths = sorted({n for n, _, _ in vectors})
    # fixture precondition: every code path of XXH3_64bits_withSeed (xxhash.h XXH3_64bits_internal) has a length, with both
    # sides of each of its boundaries, a seed of 0 and several other seeds (the seed changes the secret above 240 bytes),
    # and inputs of more than one 1024-byte block (the scramble step)
    needed = {"0": 0, "1-3": 3, "4-8": 5, "9-16": 9, "16/17": 17, "17-32": 32, "33-64": 33, "65-96": 65, "97-128": 97,
              "128/129": 129, "129-240": 200, "240/241": 241, "one block": 1024, "two blocks": 1025, "many blocks": 4101}
    for what, n in needed.items():
        check(n in lengths, f"xxh3 fixture precondition: a vector of {n} bytes ({what})")
    seeds = {s for _, s, _ in vectors}
    check(0 in seeds and len(seeds) >= 3 and max(seeds) > 2**63, f"xxh3 fixture precondition: seeds {sorted(seeds)}")
    check(len(vectors) == len(lengths) * len(seeds) and build is not None, f"xxh3 fixture precondition: {len(vectors)} vectors, build {build}")
    for n in lengths:
        data = pattern(n, 131, 7)
        bad = []
        for m, seed, want in vectors:
            if m == n:
                got, err = attempt(bundle.xxh3_64, data, seed)
                if err or got != int(want, 16):
                    bad.append(f"seed {seed}: got {err or format(got, '016x')}, library {want}")
        check(not bad, f"xxh3_64 over {n} bytes: {'; '.join(bad)}")


def write_bin_folder(path, exe=None, dll=None, tracy=b"tracy"):
    """A build folder as np_build.bat snapshots it (np_bin/<tag>): the 21 files, small stand-ins of the real ones."""
    bundle = load("np_bundle")
    os.makedirs(path)
    overrides = {"dead_or_alive_4.exe": exe, "rexapp.dll": dll, "TracyClient.dll": tracy}
    for idx, name in enumerate(bundle.BIN_FILES):
        data = overrides[name] if name in overrides else f"{name}-{idx}".encode("ascii")
        if data is not None:
            with open(os.path.join(path, name), "wb") as f:
                f.write(data)


def test_exe_build_id(root):
    # src/net/np_session.cpp ComputeBuildId(): exe first, then the 20 runtime DLLs sorted case-insensitively;
    # XXH3_64 of each file, then XXH3_64 of "<name>=<16 hex>\n" list (0 -> 1); 16 lowercase hex digits.
    bundle = load("np_bundle")
    exe, dll = pattern(300, 17, 1), pattern(400, 29, 5)
    b1 = os.path.join(root, "b1")
    write_bin_folder(b1, exe, dll)
    got, err = attempt(bundle.exe_build_id, b1)
    # Oracle computed independently from xxh3_64 over the sorted list
    dlls = sorted(bundle.BIN_FILES[1:], key=lambda n: (n.lower(), n))
    manifest = ""
    for name in (bundle.BIN_FILES[0], *dlls):
        with open(os.path.join(b1, name), "rb") as f:
            fh = bundle.xxh3_64(f.read(), 0)
        manifest += f"{name}={fh:016x}\n"
    h = bundle.xxh3_64(manifest.encode("utf-8"), 0)
    want = f"{(1 if h == 0 else h):016x}"
    check(err is None and got == want, f"exe_build_id of the fixture files: {err or got}, oracle {want}")
    # the id depends on the exe, on rexapp.dll, on TracyClient.dll, and on order
    flipped = lambda d: bytes([d[0] ^ 1]) + d[1:]  # noqa: E731
    cases = {"b2": (flipped(exe), dll, b"tracy"), "b3": (exe, flipped(dll), b"tracy"),
             "b4": (dll, exe, b"tracy"), "b5": (exe, dll, b"another tracy")}
    for tag, (e, d, t) in cases.items():
        write_bin_folder(os.path.join(root, tag), e, d, t)
        got, err = attempt(bundle.exe_build_id, os.path.join(root, tag))
        check(err is None and got != want, f"exe_build_id changes when the files change ({tag}): {err or got}")
    # an unrelated extra DLL (e.g. legacy rexruntime.dll) is ignored
    write_bin_folder(os.path.join(root, "b_extra"), exe, dll)
    with open(os.path.join(root, "b_extra", "rexruntime.dll"), "wb") as f:
        f.write(b"stale v0.8 dll")
    got, err = attempt(bundle.exe_build_id, os.path.join(root, "b_extra"))
    check(err is None and got == want, f"exe_build_id ignores stray DLLs: {err or got}")
    # every required file must be readable and non-empty
    for tag, (e, d) in {"b6": (exe, None), "b7": (None, dll), "b8": (b"", dll), "b9": (exe, b"")}.items():
        write_bin_folder(os.path.join(root, tag), e, d)
        got, err = attempt(bundle.exe_build_id, os.path.join(root, tag))
        check(err is not None and "BundleError" in err, f"exe_build_id refuses a missing or empty file ({tag}): {err or got}")


def rec_bytes(meta, frames=3, version=2, seed=1, flags=0):
    """A recording as src/net/np_core.cpp EncodeRecHeader/EncodeRecFrame write it (lines 300-318): "D4NPREC1", u32 version, u32 52,
    u64 seed, u32 flags, u32 meta bytes (0 in version 1), the meta text (version 2), then 52 bytes a frame."""
    meta = meta.encode() if isinstance(meta, str) else meta
    head = b"D4NPREC1" + struct.pack("<II", version, 52) + struct.pack("<Q", seed) + struct.pack("<II", flags, len(meta) if version == 2 else 0)
    return head + (meta if version == 2 else b"") + bytes(52 * frames)


def test_recording_meta(root):
    bundle = load("np_bundle")
    real = os.path.join(HERE, "rec_head_v2.bin")
    meta, err = attempt(bundle.recording_meta, real)
    check(err is None and isinstance(meta, dict), f"recording_meta of a real recording header: {err or meta}")
    meta = meta or {}
    check(meta.get("build") == "b3d118544499d1e8" and meta.get("data") == "8ce3302b3fcea98d", f"recording_meta: build and data of the real header: {meta}")
    check(meta.get("sweep") == "4" and meta.get("serial") == "default" and meta.get("fixes", "").startswith("seed,clock,sdkclock,xam,"),
          f"recording_meta: the other keys of the real header: {meta}")
    check(meta.get("tweaks") == "doa4_tag_all_stages=0,doa4_mp_hidden_characters=0", f"recording_meta: tweaks (a value with '=' signs and commas): {meta.get('tweaks')!r}")
    got, err = attempt(bundle.recording_build_id, real)
    check(err is None and got == "b3d118544499d1e8", f"recording_build_id of the real header: {err or got}")

    def write(name, data):
        p = os.path.join(root, name)
        with open(p, "wb") as f:
            f.write(data)
        return p

    # synthetic recordings built from the documented layout: the same answer for a build line anywhere in the meta
    p = write("syn.d4r", rec_bytes("fixes=seed\nbuild=0123456789abcdef\ndata=x\n"))
    got, err = attempt(bundle.recording_build_id, p)
    check(err is None and got == "0123456789abcdef", f"recording_build_id: build line not first: {err or got}")
    # refusals, each with its reason: version 1 (no meta), no build line, build=unreadable, a cut-short header, not a recording, empty
    # (each with the words of its own reason: a refusal for the wrong reason is a defect the tests must see)
    bad = {"version 1": (rec_bytes("", version=1), "has no meta"), "no build line": (rec_bytes("data=x\nfixes=seed\n"), "no build id"),
           "unreadable": (rec_bytes("build=unreadable\ndata=x\n"), "build=unreadable"), "empty build": (rec_bytes("build=\ndata=x\n"), "no build id"),
           "header cut short": (rec_bytes("build=0123456789abcdef\n")[:40], "cut short"),
           "not a recording": (b"hello world, this is no recording at all....", "not a recording"), "empty file": (b"", "not a recording"),
           "version 3": (b"D4NPREC1" + struct.pack("<II", 3, 52) + bytes(24), "unsupported recording version 3"),
           "frames of 53 bytes": (b"D4NPREC1" + struct.pack("<II", 2, 53) + bytes(24), "unsupported recording version 2 (frames of 53 bytes)")}
    for what, (data, reason) in bad.items():
        got, err = attempt(bundle.recording_build_id, write(f"bad_{what.replace(' ', '_')}.d4r", data))
        check(err is not None and "BundleError" in err and reason in err, f"recording_build_id refuses {what} with {reason!r}: {err or got}")
    got, err = attempt(bundle.recording_build_id, os.path.join(root, "missing.d4r"))
    check(err is not None and "BundleError" in err and "cannot be read" in err, f"recording_build_id refuses a missing file: {err or got}")


BUNDLE_META = "build={build}\ndata=8ce3302b3fcea98d\nfixes=seed,clock\nserial=default\nsweep=4\ntweaks=a=0,b=0\n"


def make_bundle_inputs(root, names=("ra", "rb"), builds=None, frames=12):
    """Inputs of np_bundle.py: a build folder (np_bin/<tag>: the three files), record run folders runs/<name>/out/{rec.d4r,
    run_result.txt} whose recordings (the real format) carry the build id of that folder - or builds[name] - , a user data
    folder (a nested file, an empty folder) and a stand-in for the DPPS exe."""
    _, (exe_len, dll_len, _) = xxh3_reference()
    bin_dir = os.path.join(root, "np_bin", "t12x")
    write_bin_folder(bin_dir, pattern(exe_len, 17, 1), pattern(dll_len, 29, 5))
    build = load("np_bundle").exe_build_id(bin_dir)
    runs = os.path.join(root, "runs")
    for n in names:
        out = os.path.join(runs, n, "out")
        os.makedirs(out)
        with open(os.path.join(out, "rec.d4r"), "wb") as f:
            f.write(rec_bytes(BUNDLE_META.format(build=(builds or {}).get(n, build)), frames=frames))
        with open(os.path.join(out, "run_result.txt"), "w") as f:
            f.write(REC_OK)
    ud = os.path.join(root, "ud_source")
    os.makedirs(os.path.join(ud, "sub", "deep"))
    os.makedirs(os.path.join(ud, "empty"))
    for rel, data in (("save.bin", b"save"), ("sub/deep/x.dat", b"\x00\x01\x02")):
        with open(os.path.join(ud, *rel.split("/")), "wb") as f:
            f.write(data)
    dpps = os.path.join(root, "dpps_host_test_canon.exe")
    with open(dpps, "wb") as f:
        f.write(b"MZ stand-in for the DPPS exe")
    return {"bin": bin_dir, "runs": runs, "recs": [os.path.join(runs, n) for n in names], "ud": ud, "dpps": dpps, "build": build}


def run_bundle(inp, out, recs=None, **over):
    """np_bundle.py as the user runs it. over replaces an option by its name without dashes (userdata=None drops it)."""
    args = {"bin": inp["bin"], "recs": ",".join(inp["recs"] if recs is None else recs), "userdata": inp["ud"], "dpps": inp["dpps"], "out": out}
    args.update(over)
    cmd = [sys.executable, "-I", os.path.join(TOOLS, "np_bundle.py")]
    for k, v in args.items():
        if v is not None:
            cmd += [f"--{k}", v]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    return p.returncode, p.stdout + p.stderr


def tree_files(folder):
    """{relative path with '/': absolute path} of every file under folder."""
    found = {}
    for dirpath, _, filenames in os.walk(folder):
        for f in filenames:
            p = os.path.join(dirpath, f)
            found[os.path.relpath(p, folder).replace(os.sep, "/")] = p
    return found


def file_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def test_bundle_layout(root):
    inp = make_bundle_inputs(root)
    out = os.path.join(root, "bundle_x")
    code, text = run_bundle(inp, out)
    check(code == 0, f"np_bundle, good inputs: exit {code}\n{text}")
    files = tree_files(out)
    bundle = load("np_bundle")
    expected = sorted([f"bin/{n}" for n in bundle.BIN_FILES] + ["dpps_host_test_canon.exe", "README.txt",
                       "recordings.txt", "run_check.bat", "get_game_files.bat", "run_one.ps1", "recs/ra.d4r", "recs/rb.d4r",
                       "ud_pristine/save.bin", "ud_pristine/sub/deep/x.dat"])
    check(sorted(files) == expected, f"np_bundle: the folder holds exactly the expected files:\n{sorted(files)}\n{expected}")
    # byte-for-byte copies of the sources
    copies = {f"bin/{n}": os.path.join(inp["bin"], n) for n in bundle.BIN_FILES}
    copies.update({"dpps_host_test_canon.exe": inp["dpps"], "recs/ra.d4r": os.path.join(inp["runs"], "ra", "out", "rec.d4r"),
                   "recs/rb.d4r": os.path.join(inp["runs"], "rb", "out", "rec.d4r"), "ud_pristine/save.bin": os.path.join(inp["ud"], "save.bin"),
                   "ud_pristine/sub/deep/x.dat": os.path.join(inp["ud"], "sub", "deep", "x.dat")})
    for rel, src in copies.items():
        check(rel in files and file_bytes(files[rel]) == file_bytes(src), f"np_bundle: {rel} is a byte-for-byte copy of its source")
    check(os.path.isdir(os.path.join(out, "ud_pristine", "empty")), "np_bundle: the user data's empty folder is copied too")
    # the batch file and the PowerShell helper are written for Windows: ASCII, CRLF throughout, no BOM, no placeholder left
    for rel in ("run_check.bat", "get_game_files.bat", "run_one.ps1", "README.txt", "recordings.txt"):
        data = file_bytes(files[rel]) if rel in files else b""
        cr, lf, crlf = data.count(bytes([13])), data.count(bytes([10])), data.count(bytes([13, 10]))
        check(len(data) > 0 and all(b < 128 for b in data), f"np_bundle: {rel} is non-empty ASCII")
        check(cr == lf == crlf and lf > 0 and not data.startswith(bytes([0xEF, 0xBB, 0xBF])),
              f"np_bundle: {rel} has CRLF line ends only and no BOM (CR {cr}, LF {lf}, CRLF {crlf})")
        check(not any(p in data for p in (b"@RECS@", b"@DPPS@", b"@N@", b"@MINUTES@", b"@BUILD@", b"@DATA@")),
              f"np_bundle: {rel} holds no template placeholder")
    bat = file_bytes(files["run_check.bat"]).decode("ascii") if "run_check.bat" in files else ""
    check(len(re.findall(r'^set "GAME=', bat, re.M)) == 1, "run_check.bat: exactly one GAME line, the line the friend edits")
    check("for %%R in (ra rb) do" in bat, "run_check.bat: the recordings in the for line, in order")
    check("dpps_host_test_canon.exe" in bat and "\\" in bat, "run_check.bat: runs the DPPS exe the bundle holds, with backslash paths")
    check(file_bytes(files["recordings.txt"]).decode("ascii").split() == ["ra", "rb"], "np_bundle: recordings.txt lists the names, one a line")
    readme = file_bytes(files["README.txt"]).decode("ascii") if "README.txt" in files else ""
    check(inp["build"] in readme and "8ce3302b3fcea98d" in readme, "README.txt names the build id and the game data id of the recordings")
    check("about 6 minutes" in readme, "README.txt: the time is 3 minutes a recording (default --minutes-each 3) times the 2 recordings")
    # what the friend must be told (fix round 1): step 0 gets the game files with get_game_files.bat, the network prompt, the privacy note
    for what, token in (("step 0 and its file", "get_game_files.bat"), ("the test's file", "run_check.bat"), ("the disc image", ".iso"),
                        ("the firewall prompt: Cancel is fine", "click Cancel"), ("the privacy note", "Windows user name (C:\\Users\\your name"),
                        ("the first action of step 0", "1. Double-click get_game_files.bat."), ("a pasted folder with quotes", "its own quotes")):
        check(token in readme, f"README.txt says {what} ({token!r})")
    # fix round 2 (N1, N2, N5, N7): where to extract the zip, always change the extraction folder to C:\DOA4 and why, the Windows
    # warning before step 0, the right-click Edit route for GAME, an & in a folder name, and a closed game during the extraction
    for what, token in (("replace the folder in the Extract All window", "REPLACE the folder shown"), ("the zip goes to C:\\doa4test", "C:\\doa4test"),
                        ("no accents anywhere in the path", "must not have an accent or a special letter anywhere"),
                        ("always change the extraction folder", 'ALWAYS click "Change folder..."'), ("to C:\\DOA4", 'Extract to: C:\\DOA4'),
                        ("why: no accent or special letter in the path", "must have no accent or special letter anywhere"),
                        ("the Edit route for the GAME line", "right-click run_check.bat, choose Edit"), ("what GAME means", "the folder that has the file default.xex in it"),
                        ("an & sign in the folder name", "has an & sign in it"), ("closing the game during the extraction", "removes the half copy"),
                        ("run get_game_files.bat again after that", "just double-click get_game_files.bat again")):
        check(token in readme, f"README.txt says {what} ({token!r})")
    check(0 <= readme.find("Run anyway") < readme.find("Step 0"), "README.txt: the 'Windows protected your PC' hint (Run anyway) comes before step 0")
    check("get_game_files.bat, and when the game window opens in step 0" in readme, "README.txt: the 'Windows protected your PC' hint names get_game_files.bat and the game window of step 0")
    # no CPU affinity anywhere in what runs on the friend's PC (a mask from this 16-thread PC must never reach a 12-thread CPU)
    ps1 = file_bytes(files["run_one.ps1"]).decode("ascii") if "run_one.ps1" in files else ""
    gbat = file_bytes(files["get_game_files.bat"]).decode("ascii") if "get_game_files.bat" in files else ""
    for word in ("affinity", "ProcessorAffinity", "SetProcessAffinityMask"):
        check(word.lower() not in (bat + ps1 + gbat).lower(), f"run_check.bat, get_game_files.bat and run_one.ps1 never mention {word}")
    # get_game_files.bat starts the game normally (not headless) with its save and cache folder inside the bundle (nothing in Documents)
    check('-Setup -Exe "%EXE%" -UserData "%~dp0setup_ud"' in gbat and "--headless" not in gbat.lower(),
          "get_game_files.bat: starts the exe (run_one.ps1 -Setup) with its user data folder inside the bundle, not headless")
    # the zip beside the folder: the same files at its root (no top folder), '/' separators, same bytes
    with zipfile.ZipFile(out + ".zip") as z:
        names = [n for n in z.namelist() if not n.endswith("/")]
        check(sorted(names) == expected, f"np_bundle: the zip holds the same files:\n{sorted(names)}")
        # (orig_filename: ZipFile.namelist() turns a '\' of a Windows-written name into '/', which hides the defect)
        check(all("\\" not in i.orig_filename for i in z.infolist()), "np_bundle: zip entry names use '/' as written in the file")
        check(all(z.read(n) == file_bytes(files[n]) for n in names if n in files), "np_bundle: the zip's files equal the folder's")
    check("recordings ra, rb" in text, f"np_bundle prints what it built\n{text}")


def test_bundle_refusals(root):
    # control first: inputs that are fine give a bundle (a refusal below is then about the one thing changed)
    good = make_bundle_inputs(os.path.join(root, "good"))
    code, text = run_bundle(good, os.path.join(root, "good", "out_bundle"))
    check(code == 0, f"np_bundle refusals, control: good inputs exit {code}\n{text}")
    other = "0123456789abcdef"

    def refused(case, *why, mutate=None, names=("ra", "rb"), recs=None, **over):
        sub = os.path.join(root, case)
        inp = make_bundle_inputs(sub, names=names, **({"builds": over.pop("builds")} if "builds" in over else {}))
        if mutate:
            mutate(inp)
        out = os.path.join(sub, "bundle_out")
        code, text = run_bundle(inp, out, recs=recs(inp) if recs else None, **over)
        left = [p for p in (out, out + ".zip", out + ".partial") if os.path.exists(p)]
        check(code != 0, f"np_bundle {case}: must be refused, exit {code}\n{text}")
        check("Traceback" not in text, f"np_bundle {case}: a refusal is a message, not a crash (a traceback quotes the code and satisfies any token)\n{text}")
        check(all(w in text for w in why), f"np_bundle {case}: the message names {why}\n{text}")
        check(not left, f"np_bundle {case}: nothing is left behind: {left}")

    def edit_file(inp, rel, fn):
        p = os.path.join(inp["bin"], rel) if rel.endswith((".exe", ".dll")) else rel
        data = fn(file_bytes(p))  # read and transform BEFORE the file is opened for writing (open("wb") empties it)
        with open(p, "wb") as f:
            f.write(data)

    def put_rec(name, data):
        def mutate(inp):
            with open(os.path.join(inp["runs"], name, "out", "rec.d4r"), "wb") as f:
                f.write(data)
        return mutate

    flip = lambda d: bytes([d[0] ^ 1]) + d[1:]  # noqa: E731
    # A1: every recording's build id must be the id of --bin's exe (the id the tool computes from the exe and the dll)
    refused("one_other_build", "recording rb was made by build " + other, builds={"rb": other})
    # (the next one: equal to each other, not to the exe; a check of the recordings against each other only would pass it)
    refused("all_other_build", "recording ra was made by build " + other, "recording rb was made by build " + other, builds={"ra": other, "rb": other})
    refused("two_other_builds", "recording ra was made by build " + other, "recording rb was made by build fedcba9876543210",
            builds={"ra": other, "rb": "fedcba9876543210"})
    refused("exe_changed", "made by build " + good["build"], mutate=lambda i: edit_file(i, "dead_or_alive_4.exe", flip))
    refused("dll_changed", "made by build " + good["build"], mutate=lambda i: edit_file(i, "rexapp.dll", flip))
    refused("version_1", "recording ra", "has no meta", mutate=put_rec("ra", rec_bytes("", version=1)))
    refused("no_build_line", "recording ra", "no build id", mutate=put_rec("ra", rec_bytes("data=x\nfixes=seed\n")))
    refused("unreadable_build", "recording ra", "build=unreadable", builds={"ra": "unreadable"})
    refused("cut_short", "recording ra", "cut short", mutate=put_rec("ra", rec_bytes(BUNDLE_META.format(build=other))[:40]))
    refused("not_a_recording", "recording ra", "not a recording", mutate=put_rec("ra", b"hello world, this is no recording at all...."))

    def write_text(inp, name, rel, text):
        with open(os.path.join(inp["runs"], name, "out", rel), "w") as f:
            f.write(text)

    # the record run must have ended well, and be a run folder with a recording
    refused("record_failed", "recording ra", "status failed", mutate=lambda i: write_text(i, "ra", "run_result.txt", "status failed\nexit 3\ntimeout 0\nquit none\n"))
    refused("no_run_result", "recording ra", "run_result.txt", mutate=lambda i: os.remove(os.path.join(i["runs"], "ra", "out", "run_result.txt")))
    refused("no_recording", "recording ra", "rec.d4r", mutate=lambda i: os.remove(os.path.join(i["runs"], "ra", "out", "rec.d4r")))
    refused("no_recs", "--recs", recs=lambda i: [])
    # names that cannot be put in a batch `for` list and in paths
    for tag, bad in {"space": "r a", "amp": "r&a", "percent": "r%a", "caret": "r^a", "paren": "r(a)", "semicolon": "r;a", "quote": "r'a"}.items():
        refused(f"name_{tag}", bad, "name", names=(bad,))
    refused("duplicate_names", "recording ra", "twice", recs=lambda i: [i["recs"][0], i["recs"][0]])  # (the same folder named twice)
    # the other inputs
    for rel in ("dead_or_alive_4.exe", "rexapp.dll", "TracyClient.dll"):
        refused(f"no_{rel.split('.')[0]}", rel, mutate=lambda i, rel=rel: os.remove(os.path.join(i["bin"], rel)))
    refused("empty_exe", "dead_or_alive_4.exe", mutate=lambda i: edit_file(i, "dead_or_alive_4.exe", lambda d: b""))
    # real online Task 22 (review M5): the two-PC test build starts online by default, so it is never bundled here. The
    # marker is src/retail/rpo_config.h's kTestBuildMarker (the text its exe holds); the message names the exe and the
    # marker (a build-id refusal also fires for a changed exe, so the message is what tells the guards apart)
    with open(os.path.join(os.path.dirname(TOOLS), "src", "retail", "rpo_config.h"), encoding="utf-8") as f:
        m = re.search(r'kTestBuildMarker\[\]\s*=\s*"([^"\\]*)"\s*;', f.read())
    check(m is not None, "np_bundle test-build row: rpo_config.h holds kTestBuildMarker")
    marker = m.group(1).encode("ascii") if m else b"DOA4_RPO_TEST_BUILD (rpo_config.h holds no marker)"
    refused("test_build_exe", "dead_or_alive_4.exe", "DOA4_RPO_TEST_BUILD", "test build",
            mutate=lambda i: edit_file(i, "dead_or_alive_4.exe", lambda d: d[:100] + marker + d[100:]))
    # release plan Task 2 (h): the release build (DOA4_RPO_RELEASE) starts online by default too, so it is never bundled
    # here either; its marker is rpo_config.h's kReleaseMarker, and the needles are the release message's own (the
    # test-build message and the build-id refusal hold neither)
    with open(os.path.join(os.path.dirname(TOOLS), "src", "retail", "rpo_config.h"), encoding="utf-8") as f:
        m = re.search(r'kReleaseMarker\[\]\s*=\s*"([^"\\]*)"\s*;', f.read())
    check(m is not None, "np_bundle release-build row: rpo_config.h holds kReleaseMarker")
    rel_marker = m.group(1).encode("ascii") if m else b"DOA4_RPO_RELEASE (rpo_config.h holds no marker)"
    refused("release_build_exe", "dead_or_alive_4.exe", "DOA4_RPO_RELEASE", "release build",
            mutate=lambda i: edit_file(i, "dead_or_alive_4.exe", lambda d: d[:100] + rel_marker + d[100:]))
    refused("no_userdata", "--userdata", "is not a folder", userdata=os.path.join(root, "nope"))
    refused("no_dpps", "--dpps", "is not a file", dpps=os.path.join(root, "nope.exe"))
    # an existing --out (the folder or the zip) is never overwritten or merged into
    sub = os.path.join(root, "exists")
    inp = make_bundle_inputs(sub)
    out = os.path.join(sub, "bundle_out")
    os.makedirs(out)
    with open(os.path.join(out, "keep.txt"), "w") as f:
        f.write("mine")
    code, text = run_bundle(inp, out)
    check(code != 0 and "exists" in text and os.listdir(out) == ["keep.txt"], f"np_bundle: an existing --out is refused and untouched: exit {code}\n{text}")
    shutil.rmtree(out)
    with open(out + ".zip", "w") as f:
        f.write("mine")
    code, text = run_bundle(inp, out)
    check(code != 0 and "exists" in text and not os.path.exists(out) and file_bytes(out + ".zip") == b"mine",
          f"np_bundle: an existing --out.zip is refused and untouched: exit {code}\n{text}")


def test_bundle_rollback(root):
    # a failure while the bundle is being put together leaves no folder, no .partial and no zip (an interrupted writer must not
    # leave a half bundle that looks finished: the folder is built aside and renamed when complete)
    bundle = load("np_bundle")
    inp = make_bundle_inputs(root)
    out = os.path.join(root, "bundle_rb")
    real_copy, calls = bundle.copy_file, []

    def failing(src, dst):
        calls.append(dst)
        if len(calls) == 6:
            raise OSError("disk full (injected)")
        return real_copy(src, dst)

    bundle.copy_file = failing
    try:
        _, err = attempt(bundle.build_bundle, inp["bin"], inp["recs"], inp["ud"], inp["dpps"], out)
    finally:
        bundle.copy_file = real_copy
    check(err is not None and "disk full" in err, f"bundle rollback: the injected failure comes through: {err}")
    # (shutil.copytree collects a failed copy and goes on, so the calls after the sixth still happen: at least six were made)
    check(len(calls) >= 6, f"bundle rollback fixture: the failure came after five copies, not before any: {len(calls)} calls")
    left = [p for p in (out, out + ".zip", out + ".partial") if os.path.exists(p)]
    check(not left, f"bundle rollback: nothing is left behind: {left}")
    # and the tool still builds into the same place afterwards
    got, err = attempt(bundle.build_bundle, inp["bin"], inp["recs"], inp["ud"], inp["dpps"], out)
    check(err is None and os.path.isdir(out) and os.path.exists(out + ".zip"), f"bundle rollback: a later build into the same --out works: {err}")


def test_bundle_rename_retry(root):
    # The finished bundle.partial is renamed to the bundle. On Windows another program (the search indexer, antivirus) can hold
    # a handle on the folder just written and refuse that rename for a moment: PermissionError, WinError 5 "Access is denied"
    # (suite rounds s3p and pms1 each lost a test to it). The rename is retried, a bounded number of times, on that refusal
    # only; any other error, and an injected refusal that outlasts the tries, comes through as it came and leaves nothing
    # behind (a REAL handle that outlasts them can keep .partial: the cleanup meets the same handle).
    bundle = load("np_bundle")
    inp = make_bundle_inputs(root)
    real_rename, real_sleep = getattr(bundle, "rename_dir", None), getattr(bundle, "sleep", None)
    tries, wait = getattr(bundle, "RENAME_TRIES", None), getattr(bundle, "RENAME_WAIT", None)
    check(isinstance(tries, int) and 3 <= tries <= 100 and isinstance(wait, float) and 0 < wait <= 1 and 2 <= (tries - 1) * wait <= 10,
          f"bundle rename retry: a bounded number of tries ({tries}) and a short wait ({wait} s), 2 to 10 s of waiting in all")
    check(real_rename is os.rename and real_sleep is time.sleep, f"bundle rename retry: the seams are the real os.rename and time.sleep: {real_rename} {real_sleep}")
    if not (callable(real_rename) and callable(real_sleep) and isinstance(tries, int)):
        check(False, "bundle rename retry: np_bundle has the rename_dir and sleep seams")
        return

    def refusal(src, dst, winerror=5):  # what Windows raises: errno EACCES from winerror 5 (access denied), with both paths
        return OSError(13, "Access is denied (injected)", src, winerror, dst)

    def real_rename_patiently(src, dst):
        # the stand-in's pass-through to the real rename meets the same transient refusal the fix is for; it waits that out
        # itself, so the counts below see only the injected refusals (a real refusal would otherwise add a rename and a wait)
        for n in range(200):
            try:
                return real_rename(src, dst)
            except PermissionError:
                if n == 199:
                    raise
                real_sleep(0.05)

    def run(tag, refusals, error=refusal):
        out = os.path.join(root, "bundle_" + tag)
        calls, sleeps = [], []

        def rename(src, dst):
            calls.append((src, dst))
            if len(calls) <= refusals:
                raise error(src, dst)
            return real_rename_patiently(src, dst)

        bundle.rename_dir, bundle.sleep = rename, sleeps.append
        try:
            got, err = attempt(bundle.build_bundle, inp["bin"], inp["recs"], inp["ud"], inp["dpps"], out)
        finally:
            bundle.rename_dir, bundle.sleep = real_rename, real_sleep
        left = [os.path.basename(p) for p in (out, out + ".zip", out + ".partial") if os.path.exists(p)]
        return out, got, err, calls, sleeps, left

    def left_after_wait(out, limit=5.0):
        # an absence check after the cleanup: np_bundle's rmtree(ignore_errors=True) can meet the same foreign handle
        # (antivirus, the indexer) on the just-written folder that the rename retry waits out, and the folder then goes
        # a moment later. Poll up to `limit` s; the pass case returns at the first look.
        deadline = time.monotonic() + limit
        while True:
            left = [os.path.basename(p) for p in (out, out + ".zip", out + ".partial") if os.path.exists(p)]
            if not left or time.monotonic() >= deadline:
                return left
            time.sleep(0.05)

    # fixture precondition: the injected refusal is the class Windows raises for WinError 5
    probe, probe32 = refusal("a", "b"), refusal("a", "b", 32)
    check(isinstance(probe, PermissionError) and getattr(probe, "winerror", 5) == 5, f"bundle rename retry fixture: the refusal is a PermissionError: {probe!r}")
    check(isinstance(probe32, PermissionError), f"bundle rename retry fixture: a sharing violation (winerror 32) is a PermissionError too: {probe32!r}")

    def built(tag, out, got, err, left):
        check(err is None and got == ["ra", "rb"], f"bundle rename retry ({tag}): the bundle is built: {err or got}")
        check(sorted(left) == sorted(["bundle_" + tag, "bundle_" + tag + ".zip"]), f"bundle rename retry ({tag}): the folder and the zip, no .partial: {left}")

    # control: no refusal, one rename, no wait
    out, got, err, calls, sleeps, left = run("r0", 0)
    built("r0", out, got, err, left)
    check(calls == [(out + ".partial", out)] and sleeps == [], f"bundle rename retry (no refusal): one rename, no wait: {calls} {sleeps}")
    # two refusals, then the rename goes through: three renames of the same folder, a wait before each retry
    out, got, err, calls, sleeps, left = run("r2", 2)
    built("r2", out, got, err, left)
    check(calls == [(out + ".partial", out)] * 3 and sleeps == [wait] * 2, f"bundle rename retry (2 refusals): 3 renames, 2 waits: {calls} {sleeps}")
    # a sharing violation (winerror 32, another program has the folder open) is retried as well: it is the same class
    out, got, err, calls, sleeps, left = run("r32", 1, lambda s, d: refusal(s, d, 32))
    built("r32", out, got, err, left)
    check(len(calls) == 2 and sleeps == [wait], f"bundle rename retry (winerror 32): 2 renames, 1 wait: {len(calls)} {sleeps}")
    # refused on every try but the last: the last try still happens and succeeds
    out, got, err, calls, sleeps, left = run("rl", tries - 1)
    built("rl", out, got, err, left)
    check(len(calls) == tries and sleeps == [wait] * (tries - 1), f"bundle rename retry (refused until the last try): {len(calls)} renames, {len(sleeps)} waits")
    # refused on every try: the refusal comes through after exactly `tries` renames, no wait after the last, nothing left
    out, got, err, calls, sleeps, left = run("ra", 10**6)
    left = left_after_wait(out)
    check(err is not None and err.startswith("PermissionError") and "injected" in err, f"bundle rename retry (always refused): the refusal comes through: {err or got}")
    check(len(calls) == tries and sleeps == [wait] * (tries - 1), f"bundle rename retry (always refused): {len(calls)} renames and {len(sleeps)} waits, not {tries} and {tries - 1}")
    check(left == [], f"bundle rename retry (always refused): nothing is left behind: {left}")
    # any other error is not retried: it comes through at once, and nothing is left
    for tag, error in (("rn", lambda s, d: FileNotFoundError(2, "gone (injected)", s)), ("ro", lambda s, d: OSError(28, "disk full (injected)"))):
        out, got, err, calls, sleeps, left = run(tag, 1, error)
        left = left_after_wait(out)
        check(err is not None and "injected" in err and not err.startswith("PermissionError"), f"bundle rename retry ({tag}): the error comes through: {err or got}")
        check(len(calls) == 1 and sleeps == [] and left == [], f"bundle rename retry ({tag}): not retried, nothing left: {len(calls)} renames, {sleeps}, {left}")


def snapshot(folder):
    """(relative path, size, mtime in ns) of every file and folder under `folder`: what a "was never written" check compares."""
    rows = []
    for dirpath, dirnames, filenames in os.walk(folder):
        for n in dirnames + filenames:
            p = os.path.join(dirpath, n)
            st = os.stat(p)
            rows.append((os.path.relpath(p, folder), st.st_size if os.path.isfile(p) else -1, st.st_mtime_ns))
    return sorted(rows)


def patch_bat(bundle_dir, _file="run_check.bat", **values):
    """Sets `set "KEY=value"` lines of the bundle's run_check.bat (or another batch file, _file) (the way the friend sets the
    GAME line); returns the previous values and the problems (a key that is not exactly one line)."""
    path = os.path.join(bundle_dir, _file)
    text = file_bytes(path).decode("ascii")
    old, problems = {}, []
    for key, value in values.items():
        found = re.findall(rf'^set "{key}=(.*)"\r$', text, re.M)
        if len(found) != 1:
            problems.append(f"{key}: {len(found)} lines")
            continue
        old[key] = found[0]
        # only the line that starts with the set (a plain replace would also hit a longer line that ends the same way)
        text = re.sub(rf'^set "{key}=.*"\r$', lambda mo: f'set "{key}={value}"\r', text, flags=re.M)
    with open(path, "wb") as f:
        f.write(text.encode("ascii"))
    return old, problems


def runnable_bundle(root, names, timeout=None, game_name="game dir (x86)"):
    """Record runs made by the stand-in game (np_run.py record) with real-format recordings written over theirs, a bundle
    built from them by np_bundle.py, and that bundle set up as the friend sets it up (GAME) plus the two lines only a test
    changes: EXE (the stand-in game in the bundle's bin folder, like the real exe) and TIMEOUT. The DPPS exe is a harmless
    real one (hostname.exe). Returns a dict: dir, game, local, shipped_game (the GAME line as shipped)."""
    inp = make_bundle_inputs(root, names=())
    ud, local = make_userdata(root), os.path.join(root, "local")
    for n in names:
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", n, "--script", SCRIPT, "--userdata", ud,
                            "--runs", local, "--exe", FAKE_EXE, "--timeout", "60"], capture_output=True, text=True, env=stand_in_env(), timeout=120)
        check(p.returncode == 0, f"runnable_bundle: the stand-in's record run {n}: exit {p.returncode}\n{p.stdout}{p.stderr}")
        with open(os.path.join(local, n, "out", "rec.d4r"), "wb") as f:  # the real format, 12 frames, the bundle's build id
            f.write(rec_bytes(BUNDLE_META.format(build=inp["build"]), frames=12))
    out = os.path.join(root, "bundle")
    code, text = run_bundle(inp, out, recs=[os.path.join(local, n) for n in names])
    check(code == 0, f"runnable_bundle: np_bundle exit {code}\n{text}")
    game = os.path.join(root, game_name)
    os.makedirs(os.path.join(game, "media"))
    for rel in ("default.xex", os.path.join("media", "a.dat")):
        with open(os.path.join(game, rel), "wb") as f:
            f.write(b"stand-in game data")
    for f in ("fake_game.cmd", "fake_game.py"):
        shutil.copy(os.path.join(HERE, f), os.path.join(out, "bin", f))
    shutil.copy(os.path.join(os.environ.get("SystemRoot", "C:\\Windows"), "System32", "hostname.exe"), os.path.join(out, "dpps_host_test_canon.exe"))
    values = {"GAME": game, "EXE": "%~dp0bin\\fake_game.cmd"}
    if timeout:
        values["TIMEOUT"] = str(timeout)
    old, problems = patch_bat(out, **values)
    check(not problems, f"runnable_bundle: run_check.bat lines to set: {problems}")
    return {"dir": out, "game": game, "local": local, "shipped_game": old.get("GAME"), "shipped_exe": old.get("EXE")}


def run_bat(bundle_dir, _script="run_check.bat", **env):
    """run_check.bat (or get_game_files.bat, _script) as the friend runs it, its `pause` answered; (exit code, its console output)."""
    p = subprocess.run(["cmd", "/c", os.path.join(bundle_dir, _script)], input=b"\r\n", capture_output=True,
                       env=stand_in_env(**env), timeout=600)
    return p.returncode, (p.stdout + p.stderr).decode("oem", errors="replace")


def stand_in_lines(log_text, key):
    prefix = f"stand-in game: {key} "
    return [l[len(prefix):] for l in log_text.splitlines() if l.startswith(prefix)]


def same_path(a, b):
    return os.path.normcase(os.path.normpath(a)) == os.path.normcase(os.path.normpath(b))


def test_run_check_bat(root):
    # run_check.bat end to end with the stand-in game: what it does for a replay, as np_run.py does it (the environment, the
    # command line, the working folder), what it leaves in results.zip, what it never touches, and that its result feeds np_crosscheck
    names = ("ra_ok", "rb_ok")
    b = runnable_bundle(root, names)
    bundle, game = b["dir"], b["game"]
    check(b["shipped_exe"] == "%~dp0bin\\dead_or_alive_4.exe", f"run_check.bat as shipped: the EXE line: {b['shipped_exe']!r}")
    game_before, ud_before = snapshot(game), snapshot(os.path.join(bundle, "ud_pristine"))
    # leftovers of an earlier run in the bundle folder: run_check.bat starts from nothing (a stale out/ run or results.zip would be sent back)
    os.makedirs(os.path.join(bundle, "out", "stale_run"))
    with open(os.path.join(bundle, "out", "stale_run", "x.txt"), "w") as f:
        f.write("stale")
    with open(os.path.join(bundle, "results.zip"), "w") as f:
        f.write("stale")
    # the caller's environment holds DOA4_ variables left over from other runs and a real controller allow-list
    caller = {"DOA4_NP_SEED": "999", "DOA4_NP_FIX": "none", "DOA4_NP_DUMP": "0,12", "DOA4_NP_QUIT": "5", "DOA4_PHOTO_TEST": "hotkey",
              "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT": "0x045E/0x028E"}
    code, text = run_bat(bundle, **caller)
    check(code == 0 and "DONE" in text, f"run_check.bat, good run: exit {code}\n{text}")
    check(snapshot(game) == game_before, "run_check.bat never writes the game folder (names, sizes and times equal before and after)")
    check(snapshot(os.path.join(bundle, "ud_pristine")) == ud_before, "run_check.bat never writes the bundle's pristine save (each run copies it)")
    check(os.path.isdir(os.path.join(bundle, "cache")), "run_check.bat: the shader cache folder is inside the bundle")
    zpath = os.path.join(bundle, "results.zip")
    check(os.path.exists(zpath), "run_check.bat: results.zip is made")
    unz = os.path.join(root, "unz")
    members = []
    if os.path.exists(zpath) and zipfile.is_zipfile(zpath):
        with zipfile.ZipFile(zpath) as z:
            members = z.namelist()
            raw_names = [i.orig_filename for i in z.infolist()]
            z.extractall(unz)
    else:
        raw_names = []
    check(len(members) > 0 and not any("stale" in m for m in members), f"run_check.bat: results.zip is the new one and holds nothing of the stale run: {members[:3]}")
    for n in names:
        for rel in ("out/np_log.txt", "out/run_result.txt", "out/digest.d4d", "out/sweep.d4s", "out/counters.d4k", "command.txt", "pid.txt", "stdout.txt"):
            check(f"out/{n}/{rel}" in members, f"results.zip holds out/{n}/{rel}")
        check(not any(m.startswith(f"out/{n}/ud") for m in members), f"results.zip holds no copy of the save (out/{n}/ud)")
        run = os.path.join(unz, "out", n)
        log = file_bytes(os.path.join(run, "out", "np_log.txt")).decode("utf-8", "replace") if os.path.exists(os.path.join(run, "out", "np_log.txt")) else ""
        want_args = [f"--game_data_root={game}", f"--user_data_root={os.path.join(bundle, 'out', n, 'ud')}",
                     f"--log_file={os.path.join(bundle, 'out', n, 'game.log')}", "--headless=true", f"--cache_path={os.path.join(bundle, 'cache')}"]
        got_args = (stand_in_lines(log, "args") or [""])[0].split("|")
        check(len(got_args) == 5 and all(same_path(a, w) for a, w in zip(got_args, want_args)), f"{n}: the game's command line (np_run's order, quoted paths):\n{got_args}\n{want_args}")
        cwd = (stand_in_lines(log, "cwd") or [""])[0]
        check(cwd != "" and same_path(cwd, os.path.join(bundle, "bin")), f"{n}: the game starts with the bundle's bin folder as its working folder: {cwd!r}")
        check(stand_in_lines(log, "ud") == ["yes empty,save.bin,sub"], f"{n}: the game's --user_data_root held a fresh copy of the save when it started: {stand_in_lines(log, 'ud')}")
        check(stand_in_lines(log, "console-window") in (["none"], ["hidden"]), f"{n}: the check started the whole chain without a visible window: {stand_in_lines(log, 'console-window')}")
        envs = stand_in_lines(log, "env")
        want_env = ["DOA4_NP=replay", f"DOA4_NP_DIR={os.path.join(bundle, 'out', n, 'out')}", f"DOA4_NP_REC={os.path.join(bundle, 'recs', n + '.d4r')}"]
        check(len(envs) == 3 and envs[0] == want_env[0] and all(same_path(e.split("=", 1)[1], w.split("=", 1)[1]) and e.split("=", 1)[0] == w.split("=", 1)[0]
                                                               for e, w in zip(envs[1:], want_env[1:])),
              f"{n}: exactly DOA4_NP, DOA4_NP_DIR, DOA4_NP_REC in the game's environment (the caller's DOA4_ variables are cleared):\n{envs}")
        check("stand-in game: SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000\n" in log.replace("\r\n", "\n"),
              f"{n}: SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT is 0x0000/0x0000 whatever the caller's was (0x045E/0x028E)")
        rr = file_bytes(os.path.join(run, "out", "run_result.txt")).decode("utf-8") if os.path.exists(os.path.join(run, "out", "run_result.txt")) else ""
        check(rr.replace("\r\n", "\n") == REP_OK, f"{n}: run_result.txt as np_run.py writes it:\n{rr!r}")
        cmd = file_bytes(os.path.join(run, "command.txt")).decode("utf-8").splitlines() if os.path.exists(os.path.join(run, "command.txt")) else []
        check(len(cmd) == 5 and cmd[0].startswith(os.path.join(bundle, "bin", "fake_game.cmd") + " ") and cmd[1].startswith("DOA4_NP=replay")
              and cmd[4] == "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000", f"{n}: command.txt lists the command line and the DOA4_ and SDL variables, as np_run.py's does:\n{cmd}")
    for rel in ("dpps.txt", "sysinfo.txt", "recordings.txt"):
        check(rel in members, f"results.zip holds {rel}")
    dpps_text = file_bytes(os.path.join(unz, "dpps.txt")).decode("oem", "replace").splitlines() if "dpps.txt" in members else []
    check(len(dpps_text) >= 2 and dpps_text[-1].strip() == "exit 0", f"dpps.txt: the exe's output and its exit code as the last line: {dpps_text}")
    sysinfo = file_bytes(os.path.join(unz, "sysinfo.txt")).decode("utf-8", "replace") if "sysinfo.txt" in members else ""
    check(re.search(r"^OS: .+", sysinfo, re.M) and re.search(r"^CPU: .+logical", sysinfo, re.M), f"sysinfo.txt names the OS and the CPU with its logical count:\n{sysinfo}")
    check(len(raw_names) > 0 and not any("\\" in m for m in raw_names), "results.zip: entry names use '/' as written in the file (orig_filename, not namelist())")
    # the whole chain: results -> np_crosscheck. The stand-in DPPS output has no hash: runs EQUAL, the DPPS line DIFFERS, exit 1;
    # with the real canonical output in dpps.txt (the stand-in for what the friend's exe prints) every line is EQUAL, exit 0
    if os.path.exists(unz):
        code, out = crosscheck_run(unz, b["local"])
        check(code == 1 and "== ra_ok: EQUAL" in out and "== rb_ok: EQUAL" in out and "DPPS canonical: friend missing" in out, f"chain: runs equal, no DPPS hash: exit {code}\n{out}")
        with open(os.path.join(unz, "dpps.txt"), "w", newline="") as f:
            f.write(fixture_text("dpps_canon_sample.txt"))
        code, out = crosscheck_run(unz, b["local"])
        check(code == 0 and "DPPS canonical: friend 9358b1f6111e7b0e, this PC 9358b1f6111e7b0e: EQUAL" in out, f"chain: everything equal: exit {code}\n{out}")


def test_run_check_bat_modes(root):
    # every way a replay can end, through run_check.bat: its run_result.txt is what np_run.py writes (np_run.judge is the
    # oracle for status and quit text), a hung replay is ended after TIMEOUT with "status timeout" and the NEXT recording still runs
    names = ("m_ok", "m_warn", "m_crash", "m_refuse", "m_leaky", "m_cannot", "m_badexit", "m_wrongquit", "m_hang", "m_ok2")
    b = runnable_bundle(root, names, timeout=3)
    bundle = b["dir"]
    modes = {"FAKE_GAME_WARN": "_warn", "FAKE_GAME_FAIL": "_crash", "FAKE_GAME_REFUSE": "_refuse", "FAKE_GAME_REFUSE_LEAKY": "_leaky",
             "FAKE_GAME_CANNOT": "_cannot", "FAKE_GAME_HANG": "_hang", "FAKE_GAME_BADEXIT": "_badexit", "FAKE_GAME_WRONGQUIT": "_wrongquit"}
    started = time.time()
    code, text = run_bat(bundle, **modes)
    elapsed = time.time() - started
    check(code == 0 and "DONE" in text, f"run_check.bat, every ending: exit {code}\n{text}")
    check(elapsed < 150, f"run_check.bat, every ending: finished in {elapsed:.0f} s (the hung run was ended after its 3 s timeout)")
    check("timeout after 3 s: ending pid" in text and "m_hang: status timeout" in text, f"run_check.bat: the console says the hung run was ended\n{text}")
    np_run = load("np_run")
    want = {"m_ok": ("ok", "0", "0"), "m_warn": ("failed", "0", "0"), "m_crash": ("failed", "3", "0"), "m_refuse": ("failed", "0", "0"),
            "m_leaky": ("failed", "0", "0"), "m_cannot": ("failed", "0", "0"), "m_badexit": ("failed", "5", "0"), "m_wrongquit": ("failed", "0", "0"),
            "m_hang": ("timeout", None, "1"), "m_ok2": ("ok", "0", "0")}
    fake = fake_game_module()
    for n in names:
        run_out = os.path.join(bundle, "out", n, "out")
        rr_path, log_path = os.path.join(run_out, "run_result.txt"), os.path.join(run_out, "np_log.txt")
        rr = file_bytes(rr_path).decode("utf-8") if os.path.exists(rr_path) else ""
        fields = dict(l.split(" ", 1) for l in rr.replace("\r\n", "\n").splitlines() if " " in l)
        status, exit_code, timeout = want[n]
        check(fields.get("status") == status and fields.get("timeout") == timeout and (fields.get("exit") != "0" if exit_code is None else fields.get("exit") == exit_code),
              f"{n}: run_result.txt status/exit/timeout {status}/{exit_code or 'not 0 (the process was ended)'}/{timeout}:\n{rr!r}")
        check(rr.count("\n") == 4 and rr.endswith("\n") and "\r" not in rr and not rr.startswith("\ufeff"), f"{n}: run_result.txt is four LF lines, no BOM:\n{rr!r}")
        lines = file_bytes(log_path).decode("utf-8", "replace").splitlines() if os.path.exists(log_path) else []
        oracle_status, oracle_quit = np_run.judge("replay", int(fields.get("exit", "-1")), fields.get("timeout") == "1", lines, run_out)
        check(fields.get("quit") == oracle_quit and (fields.get("status") == oracle_status or fields.get("status") == "timeout"),
              f"{n}: status and quit text equal np_run.judge's on the same log: {fields} vs {(oracle_status, oracle_quit)}")
    quit_of = lambda n: dict(l.split(" ", 1) for l in file_bytes(os.path.join(bundle, "out", n, "out", "run_result.txt")).decode().splitlines() if " " in l).get("quit", "")  # noqa: E731
    check(quit_of("m_warn").startswith(fake.KEEPALIVE_WARN) and quit_of("m_warn").endswith("(quit at frame 12: end of the recording)"), f"m_warn: {quit_of('m_warn')!r}")
    check(quit_of("m_refuse") == "refused: the recording was made with a different sweep 4 vs 8", f"m_refuse: {quit_of('m_refuse')!r}")
    check(quit_of("m_leaky").startswith("refusal not honoured (a session started after it; digest.d4d was written): refused: "), f"m_leaky: {quit_of('m_leaky')!r}")
    check(quit_of("m_cannot").startswith("cannot replay ") and "m_cannot.d4r" in quit_of("m_cannot"), f"m_cannot: {quit_of('m_cannot')!r}")
    check(quit_of("m_crash") == "none" and quit_of("m_hang") == "none", f"m_crash/m_hang: no quit line: {quit_of('m_crash')!r} {quit_of('m_hang')!r}")
    # a good quit line does not make a run good: the exit code counts, and so does the reason (only the end of the recording is good)
    check(quit_of("m_badexit") == "quit at frame 12: end of the recording", f"m_badexit: {quit_of('m_badexit')!r}")
    check(quit_of("m_wrongquit") == "quit at frame 12: quit frame", f"m_wrongquit: {quit_of('m_wrongquit')!r}")
    check(os.path.exists(os.path.join(bundle, "results.zip")), "run_check.bat: results.zip is made although runs failed")
    # the hung run's process (the stand-in's cmd.exe, started by the helper) is gone; the helper ended only that one
    check(suspended_leftovers(os.path.join(bundle, "out", "m_hang")) == 0, "run_check.bat: the hung run's process was ended")
    time.sleep(fake.HANG_SECONDS + 2)  # the stand-in's python child outlives its killed cmd.exe: let it end before the folder is removed


def test_run_check_bat_preflight(root):
    b = runnable_bundle(root, ("pa",))
    bundle, game = b["dir"], b["game"]
    # as shipped, GAME is not set: nothing is run, nothing is made, the exit code says so
    patch_bat(bundle, GAME=b["shipped_game"])
    code, text = run_bat(bundle)
    check(code == 1 and "GAME" in text, f"run_check.bat, GAME as shipped: exit {code}\n{text}")
    check(not os.path.exists(os.path.join(bundle, "out")) and not os.path.exists(os.path.join(bundle, "results.zip")), "run_check.bat, GAME as shipped: no run was made")
    # a folder without default.xex
    empty = os.path.join(root, "empty_game")
    os.makedirs(empty)
    patch_bat(bundle, GAME=empty)
    code, text = run_bat(bundle)
    check(code == 1 and "default.xex" in text and not os.path.exists(os.path.join(bundle, "out")), f"run_check.bat, GAME without default.xex: exit {code}\n{text}")
    # GAME typed with a trailing backslash (a common way to write a folder): the game gets the folder without it
    patch_bat(bundle, GAME=game + "\\")
    code, text = run_bat(bundle)
    log_path = os.path.join(bundle, "out", "pa", "out", "np_log.txt")
    log = file_bytes(log_path).decode("utf-8", "replace") if os.path.exists(log_path) else ""
    args = (stand_in_lines(log, "args") or [""])[0].split("|")
    check(code == 0 and args[0] == f"--game_data_root={game}" and "pa" in os.listdir(os.path.join(bundle, "out")),
          f"run_check.bat, GAME with a trailing backslash: exit {code}, args {args[:1]}\n{text}")
    # the helper's check, directly: a path with a letter outside plain ASCII is refused (the game decodes its command line
    # in the ANSI code page, observation #0296), and so is a bundle folder with one
    ps1 = os.path.join(bundle, "run_one.ps1")
    exe = os.path.join(bundle, "bin", "fake_game.cmd")

    def ps_check(script, game_dir, exe_path):
        p = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", script, "-Check", "-Game", game_dir,
                            "-Exe", exe_path], capture_output=True, timeout=120)
        return p.returncode, (p.stdout + p.stderr).decode("oem", errors="replace")

    code, text = ps_check(ps1, game, exe)
    check(code == 0, f"run_one.ps1 -Check, good paths: exit {code}\n{text}")
    accent = os.path.join(root, "caf\u00e9 game")
    os.makedirs(accent)
    shutil.copy(os.path.join(game, "default.xex"), os.path.join(accent, "default.xex"))
    code, text = ps_check(ps1, accent, exe)
    check(code == 1 and "plain" in text and "caf" not in text, f"run_one.ps1 -Check, a non-ASCII game folder: exit {code} (the folder is not echoed: typed into a .bat it comes out garbled)\n{text}")
    accent_bundle = os.path.join(root, "caf\u00e9 bundle")
    os.makedirs(accent_bundle)
    shutil.copy(ps1, os.path.join(accent_bundle, "run_one.ps1"))
    code, text = ps_check(os.path.join(accent_bundle, "run_one.ps1"), game, exe)
    check(code == 1 and "plain" in text, f"run_one.ps1 -Check, a non-ASCII bundle folder: exit {code}\n{text}")
    # the setup start refuses a bundle folder with such a letter too (its batch files read names in the console code page)
    p = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", os.path.join(accent_bundle, "run_one.ps1"), "-Setup",
                        "-Exe", exe, "-UserData", os.path.join(accent_bundle, "setup_ud")], capture_output=True, timeout=120)
    setup_text = (p.stdout + p.stderr).decode("oem", errors="replace")
    check(p.returncode == 1 and "plain" in setup_text and not os.path.exists(os.path.join(accent_bundle, "setup_ud")),
          f"run_one.ps1 -Setup, a non-ASCII bundle folder: exit {p.returncode}\n{setup_text}")
    code, text = ps_check(ps1, game, os.path.join(bundle, "bin", "nope.exe"))
    check(code == 1 and "nope.exe" in text, f"run_one.ps1 -Check, no exe: exit {code}\n{text}")


def write_stub_helper(bundle, **codes):
    """Replaces the bundle's run_one.ps1 by a stub that only exits: with codes['check'] for -Check, 'find' for -FindGame, 'zip' for
    -Zip, 'sysinfo' for -Sysinfo and 'name' for a replay (0 each unless given; 1 for -FindGame). -196608 is what Windows PowerShell
    exits with when it cannot run the script it was given (the file is missing, or it does not parse)."""
    body = ("param([switch]$Check, [switch]$FindGame, [string]$Sysinfo, [string]$Zip, [string]$Name, [string]$Game, [string]$Exe,\n"
            "      [string]$Run, [string]$Cache, [int]$Timeout)\n"
            f"if ($Check) {{ exit {codes.get('check', 0)} }}\n"
            f"if ($FindGame) {{ exit {codes.get('find', 1)} }}\n"
            f"if ($Zip) {{ exit {codes.get('zip', 0)} }}\n"
            f"if ($Sysinfo) {{ exit {codes.get('sysinfo', 0)} }}\n"
            f"exit {codes.get('name', 0)}\n")
    with open(os.path.join(bundle, "run_one.ps1"), "w", newline="") as f:
        f.write(body.replace("\n", "\r\n"))


def test_run_check_bat_helper_failures(root):
    # Fix round 1, I1: `if errorlevel 1` is false for a NEGATIVE exit code. A missing run_one.ps1 (the bat started from a zip viewer, or the
    # helper removed by an antivirus) made PowerShell exit -196608 and the bat print "DONE. Send the file results.zip" with no zip.
    b = runnable_bundle(root, ("hf",))
    bundle = b["dir"]
    helper = file_bytes(os.path.join(bundle, "run_one.ps1"))
    os.remove(os.path.join(bundle, "run_one.ps1"))
    for script in ("run_check.bat", "get_game_files.bat"):
        code, text = run_bat(bundle, script)
        check(code == 1 and "run_one.ps1 is missing" in text and "DONE. Send" not in text, f"{script}, no run_one.ps1: says what is wrong, no DONE: exit {code}\n{text}")
    check(not os.path.exists(os.path.join(bundle, "out")) and not os.path.exists(os.path.join(bundle, "results.zip")), "no run_one.ps1: nothing was run or made")
    # the preflight helper fails with a negative code: nothing runs
    write_stub_helper(bundle, check=-196608)
    code, text = run_bat(bundle)
    check(code == 1 and "Nothing was run" in text and "DONE. Send" not in text and not os.path.exists(os.path.join(bundle, "out")),
          f"the preflight exits -196608: nothing is run, no DONE: exit {code}\n{text}")
    # the replay helper and the zip helper fail with a negative code: every recording gets a failed result from the bat itself, and the
    # bat does not claim DONE
    write_stub_helper(bundle, name=-196608, zip=-196608)
    code, text = run_bat(bundle)
    rr_path = os.path.join(bundle, "out", "hf", "out", "run_result.txt")
    rr = file_bytes(rr_path).decode("utf-8") if os.path.exists(rr_path) else ""
    check("did not finish (exit code -196608)" in text and rr.startswith("status failed") and "quit the helper run_one.ps1 did not write a result" in rr,
          f"the replay helper exits -196608: the bat writes a failed run_result itself:\n{text}\n{rr!r}")
    check(code == 1 and "results.zip could not be made" in text and "DONE. Send" not in text, f"the zip helper exits -196608: no DONE: exit {code}\n{text}")
    # (the helper restored: the bundle works again)
    with open(os.path.join(bundle, "run_one.ps1"), "wb") as f:
        f.write(helper)
    code, text = run_bat(bundle)
    check(code == 0 and "DONE" in text, f"the real helper restored: exit {code}\n{text}")


def test_run_check_bat_quoted_game(root):
    # Fix round 1, I2: Explorer's "Copy as path" puts quotes around the folder, so the GAME line reads set "GAME="D:\x y"" and
    # the unquoted `if "%GAME:~-1%"==...` after it ended the batch with "was unexpected at this time", before any pause.
    b = runnable_bundle(root, ("qg",))
    bundle, game = b["dir"], b["game"]
    for what, value in (("quoted", f'"{game}"'), ("quoted with a trailing backslash", f'"{game}\\"'), ("with a trailing backslash", game + "\\")):
        patch_bat(bundle, GAME=value)
        code, text = run_bat(bundle)
        log_path = os.path.join(bundle, "out", "qg", "out", "np_log.txt")
        log = file_bytes(log_path).decode("utf-8", "replace") if os.path.exists(log_path) else ""
        args = (stand_in_lines(log, "args") or [""])[0].split("|")
        check(code == 0 and "DONE" in text and "unexpected" not in text and args[0] == f"--game_data_root={game}",
              f"GAME {what}: the game gets the folder without quotes or trailing backslash: exit {code}, {args[:1]}\n{text}")
        shutil.rmtree(os.path.join(bundle, "out"), ignore_errors=True)


def test_run_check_bat_start_failures(root):
    # Fix round 1, 3d: a game that cannot start gets a hint for 0xC0000135 (a missing Visual C++ runtime) and for 0xC0000139 (an old one:
    # rexruntime.dll imports msvcp140_atomic_wait.dll); another exit code gets neither
    names = ("h_135", "h_139", "h_5")
    b = runnable_bundle(root, names)
    code, text = run_bat(b["dir"], FAKE_GAME_STARTFAIL="_135=-1073741515,_139=-1073741511,_5=5")
    parts = {p.split(" ...", 1)[0]: p for p in text.replace("\r\n", "\n").split("Replaying ")[1:]}
    check(sorted(parts) == sorted(names), f"start failures: the console has a section per recording: {sorted(parts)}")
    missing, old = "a Windows component is missing", "runtime is too old"
    check(missing in parts.get("h_135", "") and old not in parts.get("h_135", ""), f"exit 0xC0000135: the hint for a missing runtime:\n{parts.get('h_135')}")
    check(old in parts.get("h_139", "") and missing not in parts.get("h_139", ""), f"exit 0xC0000139: the hint for an old runtime:\n{parts.get('h_139')}")
    check(missing not in parts.get("h_5", "") and old not in parts.get("h_5", "") and "status failed (exit 5" in parts.get("h_5", ""), f"exit 5: no hint:\n{parts.get('h_5')}")
    check("status failed (exit -1073741515" in parts.get("h_135", "") and "status failed (exit -1073741511" in parts.get("h_139", ""), "the exit codes are reported as they are")
    check(code == 0 and "DONE" in text, f"start failures: the bat goes on to collect the results: exit {code}")


def test_run_check_bat_later_steps_env(root):
    # Fix round 1, item 8: the replays' DOA4_ variables (the last one's DOA4_NP, DOA4_NP_DIR, DOA4_NP_REC) must not reach the DPPS test
    # (nor the system information and the zip step). The stand-in DPPS prints every DOA4_ variable it was started with.
    b = runnable_bundle(root, ("le",))
    bundle = b["dir"]
    shutil.copy(os.path.join(HERE, "fake_dpps.cmd"), os.path.join(bundle, "bin", "fake_dpps.cmd"))
    old, problems = patch_bat(bundle, DPPS="%~dp0bin\\fake_dpps.cmd")
    check(not problems, f"later steps: the DPPS line: {problems}")
    code, text = run_bat(bundle, DOA4_NP_SEED="9", DOA4_PHOTO_TEST="hotkey")
    zpath = os.path.join(bundle, "results.zip")
    dpps = []
    if os.path.exists(zpath) and zipfile.is_zipfile(zpath):
        with zipfile.ZipFile(zpath) as z:
            dpps = z.read("dpps.txt").decode("oem", "replace").splitlines() if "dpps.txt" in z.namelist() else []
    check(code == 0 and "fake dpps ran" in dpps and dpps[-1].strip() == "exit 0", f"later steps: the stand-in DPPS ran and exited 0: {dpps}")
    check(not any(l.startswith("DOA4_") for l in dpps), f"later steps: no DOA4_ variable reached the DPPS test: {dpps}")


def test_get_game_files_bat(root):
    # Fix round 1, the friend has a disc image and no game folder: get_game_files.bat starts the exe normally (not headless) with its
    # user data folder inside the bundle, the game's setup saves the folder it extracted to as doa4_game_files = "..." in
    # bin\dead_or_alive_4.toml (src/dead_or_alive_4_app.h SaveGameFiles/ConfigPath: the exe's own folder, NOT the user data folder), and
    # run_check.bat uses that folder while its GAME line is unset. The setup is stood in for by fake_setup.py, which writes that file.
    b = runnable_bundle(root, ("gg",))
    bundle, game = b["dir"], b["game"]
    for f in ("fake_setup.cmd", "fake_setup.py"):
        shutil.copy(os.path.join(HERE, f), os.path.join(bundle, "bin", f))
    old, problems = patch_bat(bundle, _file="get_game_files.bat", EXE="%~dp0bin\\fake_setup.cmd")
    check(not problems and old.get("EXE") == "%~dp0bin\\dead_or_alive_4.exe", f"get_game_files.bat as shipped: the EXE line {old}, {problems}")
    toml, result = os.path.join(bundle, "bin", "dead_or_alive_4.toml"), os.path.join(bundle, "game_path.txt")
    left_over = {"DOA4_NP": "replay", "DOA4_SETUP_TEST": "folder=C:/nowhere", "DOA4_NP_SEED": "7"}
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game, FAKE_SETUP_DELAY="1.5", **left_over)
    check(code == 0 and "Game files found: " in text and "run_check.bat" in text, f"get_game_files.bat, the setup saved a folder: exit {code}\n{text}")
    log_path = os.path.join(bundle, "setup_ud", "fake_setup.txt")
    log = file_bytes(log_path).decode("utf-8", "replace").splitlines() if os.path.exists(log_path) else []
    cwd = next((l[4:] for l in log if l.startswith("cwd ")), "")
    args = next((l[5:] for l in log if l.startswith("args ")), "|").split("|")
    check(cwd != "" and same_path(cwd, os.path.join(bundle, "bin")), f"get_game_files.bat: the exe starts in bin\\: {cwd!r}")
    window = next((l[len("console-window "):] for l in log if l.startswith("console-window ")), "?")
    check(window in ("none", "hidden"), f"get_game_files.bat: the stand-in setup opened no console window of its own: {window!r}")
    want =[f"--user_data_root={os.path.join(bundle, 'setup_ud')}", f"--log_file={os.path.join(bundle, 'setup_ud', 'setup.log')}"]
    check(len(args) == 2 and all(same_path(a, w) for a, w in zip(args, want)) and not any("headless" in a for a in args),
          f"get_game_files.bat: the exe's arguments (the save and cache folder inside the bundle, not headless): {args}")
    check(not any(l.startswith("env ") for l in log), f"get_game_files.bat: no DOA4_ variable reaches the game: {[l for l in log if l.startswith('env ')]}")
    check(os.path.exists(toml), "get_game_files.bat: the setup's file bin\\dead_or_alive_4.toml exists")
    found = file_bytes(result).decode("utf-8").strip() if os.path.exists(result) else ""
    check(found != "" and same_path(found, game), f"get_game_files.bat: game_path.txt holds the saved folder: {found!r}")
    # run_check.bat with the GAME line as shipped (unset): uses that folder
    patch_bat(bundle, GAME=b["shipped_game"])
    code, text = run_bat(bundle)
    log_path = os.path.join(bundle, "out", "gg", "out", "np_log.txt")
    log = file_bytes(log_path).decode("utf-8", "replace") if os.path.exists(log_path) else ""
    args = (stand_in_lines(log, "args") or [""])[0].split("|")
    check(code == 0 and "DONE" in text and "get_game_files.bat found" in text and same_path(args[0].partition("=")[2], game),
          f"run_check.bat, GAME unset: the game files get_game_files.bat found are used: exit {code}, {args[:1]}\n{text}")
    # a GAME line that is set wins over the saved folder
    other = os.path.join(root, "another game")
    os.makedirs(other)
    with open(os.path.join(other, "default.xex"), "wb") as f:
        f.write(b"x")
    patch_bat(bundle, GAME=other)
    code, text = run_bat(bundle)
    log = file_bytes(log_path).decode("utf-8", "replace") if os.path.exists(log_path) else ""
    args = (stand_in_lines(log, "args") or [""])[0].split("|")
    check(code == 0 and same_path(args[0].partition("=")[2], other), f"run_check.bat, GAME set: it wins over the saved folder: exit {code}, {args[:1]}")
    # an empty GAME is the same as unset: the value deleted (the variable is then undefined), or only its quotes left
    for what, value in (("deleted", ""), ("only quotes", '""')):
        patch_bat(bundle, GAME=value)
        code, text = run_bat(bundle)
        log = file_bytes(log_path).decode("utf-8", "replace") if os.path.exists(log_path) else ""
        args = (stand_in_lines(log, "args") or [""])[0].split("|")
        check(code == 0 and same_path(args[0].partition("=")[2], game), f"run_check.bat, GAME empty ({what}): the saved folder is used: exit {code}, {args[:1]}\n{text}")
    # the user quit the setup (nothing saved): both batch files say so and run_check.bat does not start
    os.remove(toml)
    patch_bat(bundle, GAME=b["shipped_game"])
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game, FAKE_SETUP_MODE="cancel")
    check(code == 1 and "No game files found" in text and "Now double-click" not in text and not os.path.exists(result), f"get_game_files.bat, nothing saved: exit {code}\n{text}")
    shutil.rmtree(os.path.join(bundle, "out"), ignore_errors=True)
    os.remove(os.path.join(bundle, "results.zip"))  # (the earlier good runs left one)
    code, text = run_bat(bundle)
    check(code == 1 and "get_game_files.bat" in text and "default.xex" in text and not os.path.exists(os.path.join(bundle, "out")) and not os.path.exists(os.path.join(bundle, "results.zip")),
          f"run_check.bat, GAME unset and nothing saved: says so, runs nothing: exit {code}\n{text}")
    # a saved folder that has no default.xex (moved, deleted)
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game, FAKE_SETUP_MODE="missing")
    check(code == 1 and "has no default.xex" in text, f"get_game_files.bat, the saved folder has no default.xex: exit {code}\n{text}")


def test_find_game(root):
    # run_one.ps1 -FindGame reads the folder the game's setup saved: the top-level line doa4_game_files = "..." of dead_or_alive_4.toml
    # (the line shape of src/doa4_config.cpp UpsertTomlKey/TomlString: forward slashes, \ and " escaped; the real file
    # suits_play/bin/dead_or_alive_4.toml has doa4_game_files = "C:/Users/.../DOA4" among other top-level keys)
    script = os.path.join(TOOLS, "np_bundle", "run_one.ps1")
    games = {}
    for tag, name in (("one", "g one"), ("two", "g (2)"), ("bare", "g bare")):
        games[tag] = os.path.join(root, name)
        os.makedirs(games[tag])
        if tag != "bare":
            with open(os.path.join(games[tag], "default.xex"), "wb") as f:
                f.write(b"x")
    fwd = lambda p: p.replace("\\", "/")  # noqa: E731

    def find(name, toml, stale=None, *extra):
        path, result = os.path.join(root, name + ".toml"), os.path.join(root, name + ".result.txt")
        with open(path, "wb") as f:
            f.write(toml if isinstance(toml, bytes) else toml.encode("utf-8"))
        if stale is not None:
            with open(result, "w") as f:
                f.write(stale)
        p = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", script, "-FindGame", "-Toml", path,
                            "-Result", result, *extra], capture_output=True, timeout=120)
        return p.returncode, (p.stdout + p.stderr).decode("oem", errors="replace"), (file_bytes(result).decode("utf-8") if os.path.exists(result) else None)

    want = os.path.normpath(games["one"]) + "\r\n"
    code, text, res = find("plain", f'fullscreen = true\ndoa4_game_files = "{fwd(games["one"])}"\nresolution_scale = 4\n')
    check(code == 0 and res == want, f"find_game, the saved line: exit {code}, result {res!r} (wanted {want!r})\n{text}")
    code, text, res = find("crlf_bom", "\ufeffa = 1\r\ndoa4_game_files = \"" + fwd(games["one"]) + "\" # chosen\r\nb = 2\r\n")
    check(code == 0 and res == want, f"find_game, BOM, CRLF and a comment after the value: exit {code}, result {res!r}")
    code, text, res = find("escaped", 'doa4_game_files = "' + games["one"].replace("\\", "\\\\") + '"\n')
    check(code == 0 and res == want, f"find_game, backslashes escaped as TOML writes them: exit {code}, result {res!r}")
    code, text, res = find("spaces", f'doa4_game_files   =   "{fwd(games["two"])}"   \n')
    check(code == 0 and res == os.path.normpath(games["two"]) + "\r\n", f"find_game, spaces and parentheses in the folder name: exit {code}, result {res!r}")
    code, text, res = find("decoy_first", f'[net]\ndoa4_game_files = "{fwd(games["one"])}"\n')
    check(code == 1 and res is None and "No game files found" in text, f"find_game, the key only inside a [table] is another key: exit {code}, result {res!r}\n{text}")
    code, text, res = find("decoy_after", f'x = 1\ndoa4_game_files = "{fwd(games["two"])}"\n[net]\ndoa4_game_files = "{fwd(games["one"])}"\n')
    check(code == 0 and res == os.path.normpath(games["two"]) + "\r\n", f"find_game, the top-level line wins over a table's: exit {code}, result {res!r}")
    code, text, res = find("no_key", "fullscreen = true\n")
    check(code == 1 and res is None and "No game files found" in text, f"find_game, no such line: exit {code}\n{text}")
    code, text, res = find("empty_value", 'doa4_game_files = ""\n')
    check(code == 1 and res is None, f"find_game, an empty value: exit {code}, result {res!r}")
    code, text, res = find("upper_case", f'DOA4_GAME_FILES = "{fwd(games["one"])}"\n')
    check(code == 1 and res is None, f"find_game, TOML keys are case-sensitive: exit {code}, result {res!r}")
    code, text, res = find("literal_string", f"doa4_game_files = '{fwd(games['one'])}'\n")
    check(code == 1 and res is None, f"find_game, a literal string is not what the setup writes: exit {code}, result {res!r}")
    code, text, res = find("other_escape", 'doa4_game_files = "' + fwd(games["one"]) + '\\nmore"\n')
    check(code == 1 and res is None and "escape" in text, f"find_game, an escape the setup does not write: exit {code}\n{text}")
    code, text, res = find("no_xex", f'doa4_game_files = "{fwd(games["bare"])}"\n')
    check(code == 1 and res is None and "has no default.xex" in text, f"find_game, the saved folder has no default.xex: exit {code}\n{text}")
    code, text, res = find("stale", f"x = 1\n", stale="C:\\stale\\folder\r\n")
    check(code == 1 and res is None, f"find_game, a failed search removes an older result: exit {code}, result {res!r}")
    # Fix round 2, N1: a saved folder with a letter that is not plain ASCII (the setup accepts any path; "e with
    # diaeresis" is one): exit 2, the folder named correctly in the message, and NOTHING written to the result file that
    # run_check.bat reads with `set /p` (which would read it in the wrong code page). A folder without default.xex is exit 1.
    accent = os.path.join(root, "g \u00eb folder")
    os.makedirs(accent)
    with open(os.path.join(accent, "default.xex"), "wb") as f:
        f.write(b"x")
    bare_accent = os.path.join(root, "g \u00eb bare")
    os.makedirs(bare_accent)
    code, text, res = find("accent", f'doa4_game_files = "{fwd(accent)}"\n', "C:\\stale\\folder\r\n")
    check(code == 2 and res is None and accent in text and "not plain English" in text, f"find_game, a folder with a special letter: exit {code}, result {res!r}\n{text}")
    check(not any(m in text for m in ("\u00c3\u00ab", "\u251c\u00ab", "\ufffd")), f"find_game, a folder with a special letter: the name is printed without garbling\n{text}")
    code, text, res = find("accent_bare", f'doa4_game_files = "{fwd(bare_accent)}"\n')
    check(code == 1 and res is None and "has no default.xex" in text, f"find_game, a special-letter folder without default.xex is exit 1: exit {code}\n{text}")
    # -Quiet: nothing is said when nothing is saved (the first run of get_game_files.bat); -Prefix words the first line of a success
    code, text, res = find("quiet", "x = 1\n", None, "-Quiet")
    check(code == 1 and text.strip() == "", f"find_game -Quiet, nothing saved: exit {code}, output {text!r}")
    code, text, res = find("quiet_found", f'doa4_game_files = "{fwd(games["one"])}"\n', None, "-Quiet", "-Prefix", "Game files already set up")
    check(code == 0 and text.strip() == f"Game files already set up: {os.path.normpath(games['one'])}", f"find_game -Quiet -Prefix, a saved folder: exit {code}, output {text!r}")
    code, text, res = find("quiet_accent", f'doa4_game_files = "{fwd(accent)}"\n', None, "-Quiet")
    check(code == 2 and accent in text, f"find_game -Quiet still explains a special-letter folder: exit {code}\n{text}")
    p = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", script, "-FindGame", "-Toml", os.path.join(root, "nope.toml"),
                        "-Result", os.path.join(root, "nope.result.txt")], capture_output=True, timeout=120)
    check(p.returncode == 1 and not os.path.exists(os.path.join(root, "nope.result.txt")), f"find_game, no toml file: exit {p.returncode}")


def write_saved_toml(bundle, folder):
    """bin\\dead_or_alive_4.toml as the game's setup leaves it (fake_setup.py): other keys, the folder with forward slashes in UTF-8
    (Utf8Generic), then a table with a decoy key of the same name."""
    text = folder.replace("\\", "/")
    with open(os.path.join(bundle, "bin", "dead_or_alive_4.toml"), "w", newline="", encoding="utf-8") as f:
        f.write(f'fullscreen = true\r\ndoa4_game_files = "{text}"\r\nresolution_scale = 4\r\n\r\n[net]\r\ndoa4_game_files = "decoy"\r\n')


def setup_bundle(root, names=("gg",), game_name="game dir (x86)"):
    """runnable_bundle + the setup stand-in in bin\\ and get_game_files.bat pointed at it. Returns the runnable_bundle dict."""
    b = runnable_bundle(root, names, game_name=game_name)
    for f in ("fake_setup.cmd", "fake_setup.py"):
        shutil.copy(os.path.join(HERE, f), os.path.join(b["dir"], "bin", f))
    old, problems = patch_bat(b["dir"], _file="get_game_files.bat", EXE="%~dp0bin\\fake_setup.cmd")
    check(not problems, f"setup_bundle: get_game_files.bat EXE line: {problems}")
    return b


MOJIBAKE = ("\u00c3\u00ab", "\u251c\u00ab", "\ufffd")  # an e with diaeresis read as UTF-8 in Latin-1, in the OEM code page 437, a replacement char


def test_get_game_files_second_run(root):
    # Fix round 2, N6: a second run with game files already set up says so (the folder named) and does not open the setup window again
    b = setup_bundle(root)
    bundle, game = b["dir"], b["game"]
    log_path = os.path.join(bundle, "setup_ud", "fake_setup.txt")
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game)
    check(code == 0 and "Game files found: " in text and "No game files found" not in text, f"get_game_files.bat, first run: exit {code}\n{text}")
    check("The game's setup window opens now" in text and 'ALWAYS click "Change folder..."' in text and "Extract to: C:\\DOA4" in text,
          f"get_game_files.bat, first run: the instructions (always change the folder to C:\\DOA4)\n{text}")
    check(os.path.exists(log_path), "get_game_files.bat, first run: the setup was started")
    os.remove(log_path)
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game)
    check(code == 0 and f"Game files already set up: {os.path.normpath(game)}" in text and "Now double-click run_check.bat" in text,
          f"get_game_files.bat, second run: says the files are set up, naming the folder: exit {code}\n{text}")
    check("setup window opens" not in text and not os.path.exists(log_path), f"get_game_files.bat, second run: the setup window is not opened again\n{text}")


def test_get_game_files_special_letters(root):
    # Fix round 2, N1: the setup accepts any folder ("e with diaeresis" in one), this test does not.
    # The saved folder is named correctly (no garbled letters), nothing reads it in the wrong code page (game_path.txt is never
    # written), the setup is made to appear again (the line is removed from the toml), and run_check.bat says the same.
    b = setup_bundle(root)
    bundle, game = b["dir"], b["game"]
    bad = os.path.join(root, "g\u00eb ames")
    os.makedirs(bad)
    with open(os.path.join(bad, "default.xex"), "wb") as f:
        f.write(b"x")
    toml, result = os.path.join(bundle, "bin", "dead_or_alive_4.toml"), os.path.join(bundle, "game_path.txt")
    log_path = os.path.join(bundle, "setup_ud", "fake_setup.txt")
    # (1) the setup saves a folder with the letter: get_game_files.bat explains, clears the saved folder, and ends
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=bad)
    check(code == 1 and bad in text and "special letter" in text and "Now double-click" not in text, f"get_game_files.bat, a saved folder with a special letter: exit {code}\n{text}")
    check('click "Choose extracted folder..." and pick C:\\DOA4' in text and 'pick your .iso, click "Change folder..."' in text,
          f"get_game_files.bat, a special-letter folder: the two ways out (the first-run instructions also say Change folder: the exact words of each route are checked)\n{text}")
    check(not any(m in text for m in MOJIBAKE), f"get_game_files.bat, a special-letter folder: no garbled letters in any message\n{text}")
    saved = file_bytes(toml).decode("utf-8") if os.path.exists(toml) else ""
    check('fullscreen = true\r\n' in saved and 'resolution_scale = 4\r\n' in saved and '[net]\r\ndoa4_game_files = "decoy"\r\n' in saved and 'doa4_game_files = "' + bad.replace("\\", "/") not in saved,
          f"get_game_files.bat, a special-letter folder: the saved line is gone, the rest of the file is as it was:\n{saved!r}")
    check(not os.path.exists(result), "get_game_files.bat, a special-letter folder: game_path.txt is never written")
    # (2) run_check.bat with its GAME line unset and the special-letter folder saved: says why, runs nothing
    write_saved_toml(bundle, bad)
    patch_bat(bundle, GAME=b["shipped_game"])
    code, text = run_bat(bundle)
    check(code == 1 and bad in text and "not plain English" in text and "Run get_game_files.bat" in text and "default.xex was not found" not in text and not os.path.exists(os.path.join(bundle, "out")),
          f"run_check.bat, a saved folder with a special letter: names it, runs nothing: exit {code}\n{text}")
    check(not any(m in text for m in MOJIBAKE) and not os.path.exists(result), f"run_check.bat, a saved folder with a special letter: no garbled letters, no game_path.txt\n{text}")
    # (3) get_game_files.bat again with that folder still saved: explains and clears it WITHOUT starting the setup
    os.path.exists(log_path) and os.remove(log_path)
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game)
    check(code == 1 and bad in text and not os.path.exists(log_path), f"get_game_files.bat, a special-letter folder still saved: explains, does not start the setup: exit {code}\n{text}")
    # (4) the next run opens the setup (nothing saved any more) and, with a plain folder chosen, succeeds
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game)
    check(code == 0 and "Game files found: " in text and os.path.exists(log_path), f"get_game_files.bat, after the saved folder was cleared: the setup opens again: exit {code}\n{text}")
    # (5) a special-letter extraction whose folder was deleted afterwards is "no game files", not a special-letter explanation
    shutil.rmtree(bad)
    write_saved_toml(bundle, bad)
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game, FAKE_SETUP_MODE="cancel")
    check(code == 1 and "No game files found" in text and "has no default.xex" in text, f"get_game_files.bat, a saved special-letter folder that is gone: exit {code}\n{text}")


def test_get_game_files_setup_exit(root):
    # Fix round 2, N4: the setup is where a missing Visual C++ runtime shows first; it gets the same hints as a replay, and stops.
    # Any other exit code (the game closed with Alt+F4) is not an error: the next step looks for the saved folder.
    b = setup_bundle(root)
    bundle, game = b["dir"], b["game"]
    missing, old = "a Windows component is missing", "runtime is too old"
    for what, exit_code, want, other in (("0xC0000135", "-1073741515", missing, old), ("0xC0000139", "-1073741511", old, missing)):
        code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game, FAKE_SETUP_EXIT=exit_code)
        check(code == 1 and want in text and other not in text and "The game's setup could not be started" in text and "Now double-click" not in text,
              f"get_game_files.bat, the setup exits {what}: the hint, then stops: exit {code}\n{text}")
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game, FAKE_SETUP_EXIT="3")
    check(code == 1 and missing not in text and old not in text and "could not be started" not in text and "No game files found" in text,
          f"get_game_files.bat, the setup exits 3 (closed): no hint, the next step reports the missing game files: exit {code}\n{text}")


def test_forget_game(root):
    # run_one.ps1 -ForgetGame removes the top-level doa4_game_files line and nothing else (BOM, line ends, other keys, tables, other letters)
    script = os.path.join(TOOLS, "np_bundle", "run_one.ps1")
    e = "\u00eb"

    def forget(name, data):
        path = os.path.join(root, name + ".toml")
        if data is not None:
            with open(path, "wb") as f:
                f.write(data)
        p = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", script, "-ForgetGame", "-Toml", path],
                           capture_output=True, timeout=120)
        return p.returncode, (p.stdout + p.stderr).decode("oem", errors="replace"), (file_bytes(path) if os.path.exists(path) else None)

    bom = bytes([0xEF, 0xBB, 0xBF])
    a = f"a = 1\r\n# {e} comment\r\n".encode("utf-8")
    line = b'doa4_game_files = "C:/x y/DOA4"\r\n'
    c = b'resolution_scale = 4\r\n\r\n[net]\r\ndoa4_game_files = "decoy"\r\n'
    for what, data, want in (("with a BOM, CRLF, other keys and a table", bom + a + line + c, bom + a + c),
                             ("LF line ends", b"a = 1\n" + line.replace(b"\r\n", b"\n") + b"b = 2\n", b"a = 1\nb = 2\n"),
                             ("as the last line without a line end", b"a = 1\r\n" + line.rstrip(b"\r\n"), b"a = 1\r\n"),
                             ("two top-level lines", line + a + line, a),
                             ("only a table's line", b"[net]\r\n" + line, b"[net]\r\n" + line),
                             ("no such line", a + c, a + c),
                             ("another case of the key", b'DOA4_GAME_FILES = "x"\r\n', b'DOA4_GAME_FILES = "x"\r\n')):
        code, text, got = forget("g", data)
        check(code == 0 and got == want, f"forget_game, {what}: exit {code}\n got {got!r}\nwant {want!r}")
        check(not os.path.exists(os.path.join(root, "g.toml.tmp")), f"forget_game, {what}: no temporary file is left")
        if os.path.exists(os.path.join(root, "g.toml")):
            os.remove(os.path.join(root, "g.toml"))
    code, text, got = forget("missing", None)
    check(code == 0 and got is None, f"forget_game, no toml file: nothing is created: exit {code}, {got!r}")
    code, text, got = forget("said", line + a)
    check("will ask again" in text, f"forget_game says the setup will ask again when it removed the line: {text!r}")
    code, text, got = forget("quiet_when_nothing", a)
    check("will ask again" not in text, f"forget_game says nothing when there was no line: {text!r}")


def test_run_check_bat_ampersand(root):
    # Fix round 2, N2/N3: a folder name with an & sign. Typed between the quotes of the GAME line it works. Pasted WITH its own quotes the
    # line itself breaks before the batch can do anything (cmd ends the command at the & outside the quotes): the README says so; the
    # batch then stops at its preflight with a message, never at DONE. The saved-folder route echoes the folder in quotes (N3).
    b = setup_bundle(root, ("am",), game_name="A & B (x)")
    bundle, game = b["dir"], b["game"]
    patch_bat(bundle, GAME=game)
    code, text = run_bat(bundle)
    log_path = os.path.join(bundle, "out", "am", "out", "np_log.txt")
    log = file_bytes(log_path).decode("utf-8", "replace") if os.path.exists(log_path) else ""
    args = (stand_in_lines(log, "args") or [""])[0].split("|")
    check(code == 0 and "DONE. Send" in text and args[0] == f"--game_data_root={game}", f"GAME with an & sign, typed between the quotes: exit {code}, {args[:1]}\n{text}")
    shutil.rmtree(os.path.join(bundle, "out"), ignore_errors=True)
    patch_bat(bundle, GAME=f'"{game}"')
    code, text = run_bat(bundle)
    check(code == 1 and "DONE. Send" not in text and not os.path.exists(os.path.join(bundle, "out")), f"GAME with an & sign, pasted with its own quotes: stops before running: exit {code}\n{text}")
    patch_bat(bundle, GAME=b["shipped_game"])
    code, text = run_bat(bundle, "get_game_files.bat", FAKE_SETUP_GAME=game)
    check(code == 0 and "Game files found: " in text, f"get_game_files.bat, a folder with an & sign: exit {code}\n{text}")
    code, text = run_bat(bundle)
    args = (stand_in_lines(file_bytes(log_path).decode("utf-8", "replace") if os.path.exists(log_path) else "", "args") or [""])[0].split("|")
    check(code == 0 and f'found: "{game}"' in text and "is not recognized" not in text and args[0] == f"--game_data_root={game}",
          f"run_check.bat, the saved folder has an & sign: the echo is quoted and nothing breaks: exit {code}, {args[:1]}\n{text}")


def test_crosscheck_unfinished_runs(root):
    # Fix round 1, item 5: a friend run that never got as far as a digest (a refused recording: no digest.d4d, sweep.d4s or counters.d4k)
    # is one clean line, not a FileNotFoundError traceback from np_compare; and a file np_compare cannot read is one line too
    good = fixture_text("dpps_canon_sample.txt")
    sub = lambda n: os.path.join(root, n)  # noqa: E731
    refusal = "refused: the recording was made with a different build 0123456789abcdef vs b3d118544499d1e8"
    res, local = make_results(sub("t1"), dpps=good)
    friend_out = os.path.join(res, "out", "ra", "out")
    for f in ("digest.d4d", "sweep.d4s", "counters.d4k"):
        os.remove(os.path.join(friend_out, f))
    with open(os.path.join(friend_out, "run_result.txt"), "w") as f:
        f.write(f"status failed\nexit 0\ntimeout 0\nquit {refusal}\n")
    with open(os.path.join(friend_out, "np_log.txt"), "w") as f:
        f.write(f"replay C:\\x\\recs\\ra.d4r: 12 frames, seed 1\n{refusal}\n")
    code, out = crosscheck_run(res, local)
    check(code == 1 and "== ra: DIFFERS" in out and "the friend run has no digest.d4d" in out and f"quit {refusal}" in out, f"crosscheck, a refused friend run: exit {code}\n{out}")
    check("Traceback" not in out and "FileNotFoundError" not in out, f"crosscheck, a refused friend run: no traceback\n{out}")
    check("== rb: EQUAL" in out and "crosscheck FAILED: 1 of 2 recordings equal" in out, f"crosscheck, a refused friend run: the other recording is still judged\n{out}")
    # the same for this PC's run (a record run that left no digest)
    res, local = make_results(sub("t2"), dpps=good)
    os.remove(os.path.join(local, "rb", "out", "digest.d4d"))
    code, out = crosscheck_run(res, local)
    check(code == 1 and "== rb: DIFFERS" in out and "the local run has no digest.d4d" in out and "Traceback" not in out, f"crosscheck, no local digest: exit {code}\n{out}")
    # a friend sweep file cut inside its header: np_compare raises struct.error; the cross-check says so in one line
    res, local = make_results(sub("t3"), dpps=good)
    with open(os.path.join(res, "out", "ra", "out", "sweep.d4s"), "wb") as f:
        f.write(b"D4NPSWP1xy")
    code, out = crosscheck_run(res, local)
    check(code == 1 and "== ra: DIFFERS" in out and "np_compare could not read the runs" in out and "Traceback" not in out, f"crosscheck, an unreadable sweep: exit {code}\n{out}")
    check("== rb: EQUAL" in out, f"crosscheck, an unreadable sweep: the other recording is still judged\n{out}")


def dumpdiff_labels(root, name, a, b, *extra):
    """The range lines np_dumpdiff.py prints for two dumps (the program itself, run as a user runs it)."""
    pa, pb = os.path.join(root, name + "_a.bin"), os.path.join(root, name + "_b.bin")
    for p, data in ((pa, a), (pb, b)):
        with open(p, "wb") as f:
            f.write(data)
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_dumpdiff.py"), pa, pb, *extra], capture_output=True, text=True, timeout=60)
    return p.returncode, [l for l in p.stdout.splitlines() if re.match(r"\s+[0-9A-F]{8} \+", l)]


def test_dumpdiff_label(root):
    # 11c review minor 2: the "SDK handle stash" label of np_dumpdiff.py itself (its only_stash test), through the program on
    # dumps, not a re-implementation of the filter. Same fixtures as test_stash_words.
    sig, other, sig1 = b"REX\x00", b"REY\x00", b"REX\x01"
    stash = "SDK handle stash"
    code, lines = dumpdiff_labels(root, "s1", stash_memory(sig, 0xF8000054), stash_memory(sig, 0xF800005C))
    check(code == 0 and len(lines) == 1 and stash in lines[0], f"dumpdiff: a differing stash word (signature in both) is labelled: {lines}")
    code, lines = dumpdiff_labels(root, "s2", stash_memory(other, 0xF8000054), stash_memory(other, 0xF800005C))
    check(code == 0 and len(lines) == 1 and stash not in lines[0], f"dumpdiff: the same difference without the signature is not labelled: {lines}")
    code, lines = dumpdiff_labels(root, "s3", stash_memory(sig, 0xF8000054), stash_memory(sig1, 0xF8000054))
    check(len(lines) == 1 and stash not in lines[0], f"dumpdiff: a difference in the signature word is not labelled: {lines}")
    # a stash word and the word after it differ and the two differences are one range (gap 16): not labelled, a non-stash word differs
    code, lines = dumpdiff_labels(root, "s4", stash_memory(sig, 0xF8000054, 0x11223344), stash_memory(sig, 0xF800005C, 0x11223345))
    check(len(lines) == 1 and stash not in lines[0], f"dumpdiff: a range with a non-stash word in it is not labelled: {lines}")
    # the same dumps with --gap 0: two ranges, the stash word's is labelled and the other is not
    code, lines = dumpdiff_labels(root, "s5", stash_memory(sig, 0xF8000054, 0x11223344), stash_memory(sig, 0xF800005C, 0x11223345), "--gap", "0")
    check(len(lines) == 2 and stash in lines[0] and stash not in lines[1], f"dumpdiff --gap 0: only the stash word's range is labelled: {lines}")
    # a word is a stash word for the label only if it is one in BOTH dumps: "signature, signature, handle" in one dump and
    # "signature, other signature, handle" in the other (the second signature word differs, the handle differs): the handle
    # word is a stash word in the first dump only, so the range is not labelled (a union of the two sets would label it)
    chain = lambda second, handle: b"\x77" * 12 + sig + second + struct.pack(">I", handle) + b"\x77" * 12  # noqa: E731
    code, lines = dumpdiff_labels(root, "s7", chain(sig, 0xF8000054), chain(sig1, 0xF800005C))
    check(len(lines) == 1 and stash not in lines[0], f"dumpdiff: a stash word in one dump only is not labelled: {lines}")
    # (control for that fixture: with the signature in both, the same handle difference is labelled)
    code, lines = dumpdiff_labels(root, "s7c", chain(sig, 0xF8000054), chain(sig, 0xF800005C))
    check(len(lines) == 1 and stash in lines[0], f"dumpdiff: fixture control, the signature in both dumps: {lines}")
    # equal dumps: no ranges, nothing labelled
    code, lines = dumpdiff_labels(root, "s6", stash_memory(sig, 0xF8000054), stash_memory(sig, 0xF8000054))
    check(code == 0 and lines == [], f"dumpdiff: equal dumps print no range: {lines}")


# ---------------------------------------------------------------------------------------------------------------------
# Task 10: the hidden launch, the dot-product self-test rule, and the two-copy harness np_pair.py on the online stand-in
# (fake_online.py). Every pair runs end to end: real processes, the request files, the pids.txt hand-over.
# ---------------------------------------------------------------------------------------------------------------------
def startup_note(runs, name):
    """(wShowWindow, dwFlags) the stand-in read from its own GetStartupInfoW, or None."""
    path = os.path.join(runs, name, "startup.txt")
    m = re.match(r"show_window=(\d+) flags=(0x[0-9a-f]+)", open(path).read()) if os.path.exists(path) else None
    return (int(m.group(1)), int(m.group(2), 16)) if m else None


STARTF_USESHOWWINDOW = 0x1
SW_SHOWMINNOACTIVE = 7


def test_hidden_launch(root):
    # np_run.py starts the game minimized without activation (STARTF_USESHOWWINDOW + SW_SHOWMINNOACTIVE); --show-window turns
    # that off. The stand-in reads its own GetStartupInfoW, so this is what the started process itself sees.
    ud, runs = make_userdata(root), os.path.join(root, "runs")

    def np_run(name, *extra):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60", *extra],
                           capture_output=True, text=True, env=stand_in_env(FAKE_STARTUP_NOTE="1"), timeout=120)
        return p.returncode, p.stdout + p.stderr
    code, out = np_run("hid")
    got = startup_note(runs, "hid")
    check(code == 0 and got is not None, f"np_run hidden launch: run ended well and the stand-in wrote its note: exit {code} {got}\n{out}")
    check(got is not None and got[0] == SW_SHOWMINNOACTIVE and got[1] & STARTF_USESHOWWINDOW,
          f"np_run starts the game with wShowWindow 7 and STARTF_USESHOWWINDOW: {got}")
    code, out = np_run("shown", "--show-window")
    shown = startup_note(runs, "shown")
    check(code == 0 and shown is not None and not shown[1] & STARTF_USESHOWWINDOW and shown[0] != SW_SHOWMINNOACTIVE,
          f"np_run --show-window: no show-window flag, not 7: exit {code} {shown}")
    check(shown != got, "np_run: the startup note differs between a hidden and a shown launch (it is a measurement)")


SW_SHOWNOACTIVATE = 4  # WinUser.h; the pad-box smoke's window must draw (a minimized game draws no ImGui frame), never activated


def test_show_noactivate(root):
    # Pad boxes PB20: --show-noactivate starts the game shown without activation (STARTF_USESHOWWINDOW + SW_SHOWNOACTIVATE),
    # and cannot be given with --show-window (one window state per run: argparse's usage error, exit 2, nothing started).
    mod = load("np_run")
    parser = getattr(mod, "build_parser", None)
    check(parser is not None, "np_run has build_parser() (the parser main uses)")
    base = ["record", "n", "--userdata", "u", "--runs", "r"]
    if parser is not None:
        a = parser().parse_args(base + ["--show-noactivate"])
        check(getattr(a, "show_noactivate", None) is True and a.show_window is False,
              f"np_run --show-noactivate parses to show_noactivate True, show_window False: {vars(a)}")
        a = parser().parse_args(base)
        check(getattr(a, "show_noactivate", None) is False, f"np_run: show_noactivate is False by default: {vars(a)}")
        err = io.StringIO()
        try:
            with contextlib.redirect_stderr(err):
                parser().parse_args(base + ["--show-window", "--show-noactivate"])
            code = None
        except SystemExit as e:
            code = e.code
        check(code == 2 and "not allowed with argument" in err.getvalue(),
              f"np_run --show-window with --show-noactivate is a usage error: exit {code} {err.getvalue()!r}")
    # end to end: what the started process itself reads from GetStartupInfoW
    ud, runs = make_userdata(root), os.path.join(root, "runs")

    def np_run(name, *extra):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60", *extra],
                           capture_output=True, text=True, env=stand_in_env(FAKE_STARTUP_NOTE="1"), timeout=120)
        return p.returncode, p.stdout + p.stderr
    code, out = np_run("noact", "--show-noactivate")
    got = startup_note(runs, "noact")
    check(code == 0 and got is not None and got[0] == SW_SHOWNOACTIVATE and got[1] & STARTF_USESHOWWINDOW,
          f"np_run --show-noactivate starts the game with wShowWindow 4 and STARTF_USESHOWWINDOW: exit {code} {got}\n{out}")
    code, out = np_run("both", "--show-window", "--show-noactivate")
    # "not allowed with argument" is argparse's mutually-exclusive message: an np_run without the flag also exits 2 (an
    # unrecognized argument), so the exit code alone cannot tell the group from a missing flag
    check(code == 2 and "not allowed with argument" in out and not os.path.exists(os.path.join(runs, "both")),
          f"np_run --show-window --show-noactivate: exit 2, the exclusive-group message and no run folder: exit {code}\n{out}")


def test_selftest_rule(root):
    # M2 of Task 1's review: a run whose game.log lacks the dot-product self-test line, or reports OFF, is not a good run.
    mod = load("np_run")
    on = ["x [doa4][LIFE] dot products: canonical NaN on"]
    check(mod.selftest_problem(on) is None, "selftest_problem: the on line is fine")
    check(mod.selftest_problem([]) is not None and mod.selftest_problem(["nothing here"]) is not None,
          "selftest_problem: no line is a problem")
    off = mod.selftest_problem(["a [doa4][LIFE] dot products: canonical NaN OFF (7FC00000 0 0 0)"])
    check(off is not None and "OFF" in off, f"selftest_problem: OFF is a problem: {off!r}")
    check(mod.selftest_problem(on + ["b [doa4][LIFE] dot products: canonical NaN OFF (1 2 3 4)"]) is not None,
          "selftest_problem: one OFF line among on lines is a problem")
    check(mod.selftest_problem(["[doa4][LIFE] dot products: canonical NaN once"]) is not None,
          "selftest_problem: only the word 'on' counts")
    # judge: the otherwise good run fails with the problem and keeps its quit line in the reason
    log = ["quit at frame 11: quit frame"]
    check(mod.judge("record", 0, False, log, None, on) == ("ok", "quit at frame 11: quit frame"), "judge: good run with the self-test line")
    status, why = mod.judge("record", 0, False, log, None, [])
    check(status == "failed" and "NO SELFTEST" in why and "quit at frame 11" in why, f"judge: no self-test line: {status} {why!r}")
    status, why = mod.judge("record", 0, False, log, None, ["[doa4][LIFE] dot products: canonical NaN OFF (1 2 3 4)"])
    check(status == "failed" and "OFF" in why, f"judge: OFF: {status} {why!r}")
    # through np_run and np_gate end to end, with the stand-in leaving the line out / saying OFF
    ud, runs = make_userdata(root), os.path.join(root, "runs")

    def np_run(name, **env):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60"],
                           capture_output=True, text=True, env=stand_in_env(**env), timeout=120)
        return p.returncode, p.stdout + p.stderr
    code, out = np_run("st_ok")
    check(code == 0 and result(runs, "st_ok") == REC_OK, f"np_run, self-test line present: exit {code} {result(runs, 'st_ok')!r}")
    code, out = np_run("st_none", FAKE_NO_SELFTEST="1")
    check(code == 1 and "NO SELFTEST" in (result(runs, "st_none") or ""), f"np_run, no self-test line: exit {code} {result(runs, 'st_none')!r}")
    code, out = np_run("st_off", FAKE_SELFTEST_OFF="1")
    check(code == 1 and "SELFTEST not on" in (result(runs, "st_off") or ""), f"np_run, self-test OFF: exit {code} {result(runs, 'st_off')!r}")
    code, out, runs = gate(root, "sg", "--script", SCRIPT, "--replays", "1", FAKE_NO_SELFTEST="1")
    check(code == 1 and "gate FAILED" in out, f"np_gate, no self-test line: exit {code}\n{out}")


PAIR_SAVE = os.path.join("B13EBABEBABEBABE", "544307D1")


def make_pair_userdata(root):
    ud = os.path.join(root, "pair_ud")
    os.makedirs(os.path.join(ud, PAIR_SAVE), exist_ok=True)
    for name, data in (("save0.bin", b"first save"), ("save1.bin", b"second save")):
        with open(os.path.join(ud, PAIR_SAVE, name), "wb") as f:
            f.write(data)
    return ud


def pair_script(root, quit_at=10):
    path = os.path.join(root, "pair_script.txt")
    with open(path, "w") as f:
        f.write(f"connect 0 1\n{quit_at} -\nquit\n")
    return path


def np_pair(root, name, *args, quit_at=10, tools=None, settle="1.5", **env):
    """np_pair.py end to end on the online stand-in; (exit code, output, runs folder)."""
    runs = os.path.join(root, "pruns")
    cmd = [sys.executable, "-I", os.path.join(tools or TOOLS, "np_pair.py"), name, "--script", pair_script(root, quit_at),
           "--userdata", make_pair_userdata(root), "--runs", runs, "--exe", FAKE_EXE, "--end-grace", "1",
           "--step-timeout", "30", "--timeout", "60", "--orphan-watch", "0.5", *(["--settle", settle] if settle else []), *args]
    p = subprocess.run(cmd, capture_output=True, text=True, env=stand_in_env(**env), timeout=240)
    return p.returncode, p.stdout + p.stderr, runs


def pair_pids(runs, name, side):
    path = os.path.join(runs, f"{name}_{side}", "ctl", "pids.txt")
    return [l.split() for l in open(path).read().splitlines()] if os.path.exists(path) else []


def pair_verdict(runs, name):
    path = os.path.join(runs, f"{name}_pair.txt")
    return open(path).read() if os.path.exists(path) else ""


def leftover_pids(runs, name, sides=("host", "joiner")):
    """The pids of the pair's own pids.txt files that are still alive (there must be none once np_pair has returned)."""
    mod = load("np_pair")
    return [int(row[1]) for side in sides for row in pair_pids(runs, name, side) if mod.pid_alive(int(row[1]))]


def test_pair_joiner_userdata(root):
    # Task 5: --joiner-userdata is the joiner's own copy (one side can hold an import the other lacks); the host keeps --userdata.
    other = os.path.join(root, "ud_joiner")
    shutil.copytree(make_pair_userdata(root), other)
    os.makedirs(os.path.join(other, "doax2_suits"))
    with open(os.path.join(other, "doax2_suits", "manifest.txt"), "w") as f:
        f.write("doax2-suits 1\n")
    code, out, runs = np_pair(root, "jud", "--joiner-userdata", other)
    check(code == 0 and "verdict ok" in out, f"np_pair, --joiner-userdata: exit {code}\n{out}")
    check(os.path.exists(os.path.join(runs, "jud_joiner", "ud", "doax2_suits", "manifest.txt")), "np_pair: the joiner got its own folder")
    check(not os.path.exists(os.path.join(runs, "jud_host", "ud", "doax2_suits")), "np_pair: the host did not")
    code, out, runs = np_pair(root, "jud2")
    check(code == 0 and not os.path.exists(os.path.join(runs, "jud2_joiner", "ud", "doax2_suits")), "np_pair: without the option the joiner copies --userdata")


def test_pair_ok(root):
    code, out, runs = np_pair(root, "ok")
    check(code == 0 and "verdict ok" in out, f"np_pair, an ok pair: exit {code}\n{out}")
    check("real saves unchanged" in out and "4 save files hashed" in out, f"np_pair, ok: the save check ran on 2 files x 2 copies\n{out}")
    check(pair_verdict(runs, "ok").rstrip().endswith("verdict ok"), f"np_pair, ok: verdict file\n{pair_verdict(runs, 'ok')}")
    for side in ("host", "joiner"):
        kinds = [r[2] for r in pair_pids(runs, "ok", side)]
        check(kinds == ["lobby", "session", "offline"], f"np_pair, ok: {side} pids.txt hand-over {kinds}")
        folder = os.path.join(runs, f"ok_{side}")
        check(all(os.path.exists(os.path.join(folder, n)) for n in ("ud", "ctl", "game.log", "command.txt", "run_result.txt")),
              f"np_pair, ok: {side} run folder has ud, ctl, game.log, command.txt, run_result.txt")
        text = open(os.path.join(folder, "command.txt")).read()
        for needle in ("DOA4_NP_BIND=loopback", "DOA4_NP_STUN=off", "DOA4_NP_UPNP=off", "DOA4_NP_TEST_DIR=",
                       "DOA4_NP_LOCAL_SCRIPT=", "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000", "--headless=true",
                       "--user_data_root="):
            check(needle in text, f"np_pair, ok: {side} command.txt has {needle}")
    st = {side: open(os.path.join(runs, f"ok_{side}", "ctl", "session", "digest.d4d"), "rb").read() for side in ("host", "joiner")}
    check(st["host"] == st["joiner"] and len(st["host"]) > 100, "np_pair, ok: both digests exist and are equal (non-empty)")
    check(leftover_pids(runs, "ok") == [], f"np_pair, ok: no process of the pair is left: {leftover_pids(runs, 'ok')}")


def test_pair_options(root):
    # --delay and --seed reach the host only, --sim both, --env-*/--arg-* their own copy, --cache both
    code, out, runs = np_pair(root, "opt", "--delay", "3", "--seed", "77", "--sim", "40,5,2", "--env-host", "FAKE_X=h",
                              "--env-joiner", "FAKE_X=j", "--arg-host=--netplay_match_box=true", "--cache", os.path.join(root, "cache"))
    check(code == 0, f"np_pair options: exit {code}\n{out}")
    host = open(os.path.join(runs, "opt_host", "command.txt")).read()
    joiner = open(os.path.join(runs, "opt_joiner", "command.txt")).read()
    check("DOA4_NP_DELAY=3" in host and "DOA4_NP_SEED=77" in host, f"np_pair options: the host has delay and seed\n{host}")
    check("DOA4_NP_DELAY" not in joiner and "DOA4_NP_SEED" not in joiner, f"np_pair options: the joiner has neither\n{joiner}")
    check("DOA4_NP_SIM=40,5,2" in host and "DOA4_NP_SIM=40,5,2" in joiner, "np_pair options: --sim on both sides")
    check("--netplay_match_box=true" in host and "--netplay_match_box=true" not in joiner, "np_pair options: --arg-host only on the host")
    check("--cache_path=" in host and "--cache_path=" in joiner, "np_pair options: --cache on both")


def test_pair_diverge(root):
    # digests that differ from frame 7: the verdict names the frame
    code, out, runs = np_pair(root, "dv", "--env-joiner", "FAKE_ONLINE_DIVERGE=7")
    check(code == 1 and "differ at frame 7" in out, f"np_pair, digests differ from frame 7: exit {code}\n{out}")
    check("verdict FAILED" in pair_verdict(runs, "dv"), "np_pair, differ: the verdict file says FAILED")
    check(leftover_pids(runs, "dv") == [], "np_pair, differ: no process of the pair is left")


def test_pair_desync(root):
    # --expect desync: both sides name a desync AND the digests really differ. The control: sides that name a desync while their
    # digests never differ is an expected event that did not happen (#0331).
    # Task 15 R-S7: the game's shape. Both copies name frame F (7 here); the row of frame f hashes the state entering f, so rows
    # 0..F are equal on both; the host stops at F+1 (rows 0..7), the joiner at F+3 (rows 0..9, the extra ones differ);
    # checksums crossed; post-desync dumps differ; offline relaunch 8 s after the end.
    both = ("--env-host", "FAKE_ONLINE_END=desync", "--env-joiner", "FAKE_ONLINE_END=desync",
            "--env-host", "FAKE_ONLINE_DESYNC_AT=7", "--env-host", "FAKE_ONLINE_QUIT_AT=8",
            "--env-joiner", "FAKE_ONLINE_QUIT_AT=10")
    code, out, runs = np_pair(root, "ds", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8")
    check(code == 0 and "verdict desync" in out, f"np_pair, desync expected and seen (the game's shape): exit {code}\n{out}")
    check("frames on one side only" in out and "8..9" in out, f"np_pair, desync: np_compare names the frames on one side only\n{out}")
    # Task 15 G1: the other side ended on the reported desync ("desync at frame F (reported by the other player)"): it
    # logged no checksums, so (2) checks only the values logged; (4) still needs its dump
    code, out, runs = np_pair(root, "dr", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8", "--env-joiner", "FAKE_ONLINE_DESYNC_REPORTED=1")
    check(code == 0 and "verdict desync" in out and "reported by the other player" in out,
          f"np_pair, desync with the joiner ending on the host's report: exit {code}\n{out}")
    # both sides "reported": nobody found the desync itself
    code, out, runs = np_pair(root, "drr", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8", "--env-joiner", "FAKE_ONLINE_DESYNC_REPORTED=1",
                              "--env-host", "FAKE_ONLINE_DESYNC_REPORTED=1")
    check(code == 1 and "neither copy found the desync itself" in out, f"np_pair, desync reported by both: exit {code}\n{out}")
    # (2) checksums that do not cross-match
    code, out, runs = np_pair(root, "dx", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8", "--env-joiner", "FAKE_ONLINE_DESYNC_OTHER=DEADBEEF")
    check(code == 1 and "do not cross-match" in out, f"np_pair, desync with checksums that do not cross-match: exit {code}\n{out}")
    # (3) an earlier difference on a common row: a real desync hiding behind the forced one
    code, out, runs = np_pair(root, "de", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=5")
    check(code == 1 and "common frames" in out and "frame 5" in out, f"np_pair, desync with an earlier common-row difference: exit {code}\n{out}")
    # (3) covers rows 0..F only: both copies may advance past F before they end (p1h_s7a: host to 3003, joiner to 3002),
    # and rows after F differ by design (the forced flip at F)
    code, out, runs = np_pair(root, "dp", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8", "--env-host", "FAKE_ONLINE_QUIT_AT=10")
    check(code == 0 and "verdict desync" in out, f"np_pair, desync with common rows past F that differ: exit {code}\n{out}")
    # (1) the sides name different frames
    code, out, runs = np_pair(root, "df", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=6",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8")
    check(code == 1 and "different frames" in out, f"np_pair, desync at different frames: exit {code}\n{out}")
    # (1) the forced frame: F must be the frame DOA4_NP_FORCE_DESYNC names
    code, out, runs = np_pair(root, "dfx", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8", "--env-joiner", "DOA4_NP_FORCE_DESYNC=6")
    check(code == 1 and "forced at frame 6" in out, f"np_pair, desync at another frame than the forced one: exit {code}\n{out}")
    # (4) review I1: each side needs a post-desync dump for a frame >= F; a pre-desync-only dump fails; dumps of different
    # frames are not compared ("not comparable")
    code, out, runs = np_pair(root, "dn", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8", "--env-joiner", "FAKE_ONLINE_DESYNC_DUMP_FRAME=5")
    check(code == 1 and "joiner has no post-desync dump at or after frame 7" in out, f"np_pair, desync with a pre-desync-only dump: exit {code}\n{out}")
    code, out, runs = np_pair(root, "dnc", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7",
                              "--env-joiner", "FAKE_ONLINE_DIVERGE=8")
    check(code == 0 and "not comparable (frames 8/10)" in out, f"np_pair, desync dumps of different frames: exit {code}\n{out}")
    code, out, runs = np_pair(root, "dm", "--expect", "desync", "--env-joiner", "FAKE_ONLINE_DIVERGE=7")
    check(code == 1 and "expected a desync" in out, f"np_pair, desync expected, the sides ended with a leave: exit {code}\n{out}")


def test_pair_did_not_run(root):
    code, out, runs = np_pair(root, "nr", "--env-joiner", "FAKE_ONLINE_NO_SESSION=1")
    check(code == 1 and "joiner copy did not run" in out, f"np_pair, one side without a session folder: exit {code}\n{out}")
    check("host copy did not run" not in out, "np_pair, one side without a session folder: only the joiner is named")


def test_pair_end_frames(root):
    # both sides play the same prefix but one ends earlier: equality over a common prefix is not equality (#0311)
    code, out, runs = np_pair(root, "ef", "--env-joiner", "FAKE_ONLINE_QUIT_AT=8")
    check(code == 1 and "ended at different frames: host 10, joiner 8" in out, f"np_pair, different end frames: exit {code}\n{out}")
    check("digests have different lengths: host 10 frames, joiner 8" in out, f"np_pair, different lengths: both lengths named\n{out}")
    # the digest must reach the script's quit frame (10): both sides end at 6 together
    code, out, runs = np_pair(root, "sh", "--env-host", "FAKE_ONLINE_QUIT_AT=6", "--env-joiner", "FAKE_ONLINE_QUIT_AT=6")
    check(code == 1 and "fewer than the script's quit frame 10" in out, f"np_pair, both short of the script's quit frame: exit {code}\n{out}")


def test_pair_judge_rules(root):
    code, out, runs = np_pair(root, "wn", "--env-host", "FAKE_ONLINE_WARN=1")
    check(code == 1 and "np_log holds a WARN line" in out, f"np_pair, a WARN line in one np_log: exit {code}\n{out}")
    code, out, runs = np_pair(root, "fb", "--env-joiner", "FAKE_ONLINE_FALLBACK=1")
    check(code == 1 and "verdict FAILED" in out, f"np_pair, a fallback counter above 0: exit {code}\n{out}")
    check("fb_main_wait" in out or "np_compare failed" in out, f"np_pair, fallback: the counter or np_compare is named\n{out}")
    code, out, runs = np_pair(root, "nc", "--env-host", "FAKE_ONLINE_NO_CHECKSUMS=1")
    check(code == 1 and "no 'checksums handed to GekkoNet' line" in out, f"np_pair, no checksums line: exit {code}\n{out}")
    code, out, runs = np_pair(root, "lc", "--env-joiner", "FAKE_ONLINE_CHECKSUMS=2")
    check(code == 1 and "handed 2 checksums" in out and "fewer than end frame - delay - 1 = 7" in out,
          f"np_pair, too few checksums (10 - 2 - 1 = 7): exit {code}\n{out}")
    # the boundary: end frame - delay - 1 exactly is enough
    code, out, runs = np_pair(root, "lb", "--env-joiner", "FAKE_ONLINE_CHECKSUMS=7")
    check(code == 0, f"np_pair, exactly end frame - delay - 1 checksums: exit {code}\n{out}")
    code, out, runs = np_pair(root, "lr", "--env-host", "FAKE_ONLINE_END=lost")
    check(code == 0, f"np_pair, control: a copy that watches its peer but nobody vanishes ends well: exit {code}\n{out}")
    code, out, runs = np_pair(root, "ie", "--env-host", "FAKE_ONLINE_END=internal: boom")
    check(code == 1 and "ended 'internal: boom'" in out, f"np_pair, an internal end: exit {code}\n{out}")


def test_pair_refusals(root):
    for kind, extra in (("build", ()), ("files", ("--env-joiner", "DOA4_NP_TEST_FILES_SALT=data"))):
        code, out, runs = np_pair(root, f"r_{kind}", "--expect", f"refused-{kind}", "--env-joiner", f"FAKE_ONLINE_REFUSE={kind}", *extra)
        check(code == 0 and f"verdict refused-{kind}" in out, f"np_pair, {kind} refusal expected and seen: exit {code}\n{out}")
        check(all(r[2] != "session" for s in ("host", "joiner") for r in pair_pids(runs, f"r_{kind}", s)),
              f"np_pair, {kind} refusal: no session line in either pids.txt")
    check("data" in pair_verdict(runs, "r_files"), f"np_pair, files refusal: the salted group's name is in the event\n{pair_verdict(runs, 'r_files')}")
    # a real host-side refusal: the build id salted on the joiner only, the host decides
    code, out, runs = np_pair(root, "r_hb", "--expect", "refused-build", "--env-joiner", "DOA4_NP_TEST_BUILD_SALT=1")
    check(code == 0 and "self-built exe" in out, f"np_pair, host refuses a salted build: exit {code}\n{out}")
    code, out, runs = np_pair(root, "r_hf", "--expect", "refused-files", "--env-joiner", "DOA4_NP_TEST_FILES_SALT=audio")
    check(code == 0 and "audio" in out, f"np_pair, host refuses a salted file group (named): exit {code}\n{out}")
    # busy: a third copy joins a host that has its peer
    code, out, runs = np_pair(root, "r_busy", "--expect", "refused-busy", "--third-joiner")
    check(code == 0 and "verdict refused-busy" in out and "busy" in out, f"np_pair, busy refusal of a third joiner: exit {code}\n{out}")
    check(not os.path.exists(os.path.join(runs, "r_busy_host", "ctl", "session")), "np_pair, busy: the pair never started a session")
    # the kind is judged (#0342/#0344): a files refusal where a build refusal is expected, and the reverse
    code, out, runs = np_pair(root, "r_k1", "--expect", "refused-build", "--env-joiner", "FAKE_ONLINE_REFUSE=files")
    check(code == 1 and "not a build refusal" in out, f"np_pair, expect refused-build but files refused: exit {code}\n{out}")
    code, out, runs = np_pair(root, "r_k2", "--expect", "refused-files", "--env-joiner", "FAKE_ONLINE_REFUSE=build")
    check(code == 1 and "not a files refusal" in out, f"np_pair, expect refused-files but build refused: exit {code}\n{out}")
    code, out, runs = np_pair(root, "r_k3", "--expect", "refused-busy", "--env-joiner", "FAKE_ONLINE_REFUSE=build")
    check(code == 1 and "not a busy refusal" in out, f"np_pair, expect refused-busy but build refused: exit {code}\n{out}")
    # a refusal that did not hold: the refused copy reports it and a session starts anyway
    code, out, runs = np_pair(root, "r_leak", "--expect", "refused-build", "--env-joiner", "FAKE_ONLINE_REFUSE=build",
                              "--env-joiner", "FAKE_ONLINE_LEAKY=1", "--env-joiner", "FAKE_ONLINE_FRAME_MS=3000")
    check(any(r[2] == "session" for r in pair_pids(runs, "r_leak", "joiner")), "np_pair, leaky refusal: the joiner's pids.txt has the session line (fixture precondition)")
    check("'in_session'" in out and "has a ctl/session folder" in out, f"np_pair, refused but the copy's state and folder show a session\n{out}")
    check(code == 1 and "a session started on the joiner copy" in out, f"np_pair, refused but a session line exists: exit {code}\n{out}")
    # the control: no refusal where one was expected
    code, out, runs = np_pair(root, "r_none", "--expect", "refused-build")
    check(code == 1 and "expected offline (refused)" in out, f"np_pair, a refusal expected, the pair connected: exit {code}\n{out}")
    check(all(r[2] != "session" for s in ("host", "joiner") for r in pair_pids(runs, "r_none", s)), "np_pair, no refusal: the harness did not start the session")


def test_pair_saves(root):
    code, out, runs = np_pair(root, "sv", "--env-joiner", "FAKE_ONLINE_WRITE_SAVE=1")
    check(code == 1 and "joiner copy's real save changed" in out and "save0.bin" in out, f"np_pair, a session wrote the real save: exit {code}\n{out}")
    check("real saves unchanged" not in out, "np_pair, changed save: the unchanged line must not be printed")
    check("host copy's real save changed" not in out, "np_pair, changed save: only the joiner's copy is named")
    # the pristine itself is only read
    check(open(os.path.join(root, "pair_ud", PAIR_SAVE, "save0.bin"), "rb").read() == b"first save", "np_pair: the pristine save is untouched")
    # a pristine without save files makes the check vacuous: refused
    empty = os.path.join(root, "empty_ud")
    os.makedirs(os.path.join(empty, "cache"))
    runs = os.path.join(root, "eruns")
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_pair.py"), "ev", "--script", pair_script(root), "--userdata", empty,
                        "--runs", runs, "--exe", FAKE_EXE, "--end-grace", "1", "--step-timeout", "30", "--timeout", "60"],
                       capture_output=True, text=True, env=stand_in_env(), timeout=240)
    check(p.returncode == 1 and "vacuous" in p.stdout, f"np_pair, no save files to hash: exit {p.returncode}\n{p.stdout}{p.stderr}")
    check("no save before the run" not in p.stdout, f"np_pair, no save files, without --allow-empty-save: no empty-save note\n{p.stdout}")
    # --allow-empty-save (D3): the same empty pristine passes and says so, once per copy
    runs = os.path.join(root, "earuns")
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_pair.py"), "eva", "--script", pair_script(root), "--userdata", empty,
                        "--runs", runs, "--exe", FAKE_EXE, "--end-grace", "1", "--step-timeout", "30", "--timeout", "60",
                        "--allow-empty-save"],
                       capture_output=True, text=True, env=stand_in_env(), timeout=240)
    check(p.returncode == 0 and "verdict ok" in p.stdout, f"np_pair --allow-empty-save, no save files: exit {p.returncode}\n{p.stdout}{p.stderr}")
    check("vacuous" not in p.stdout, f"np_pair --allow-empty-save: not refused as vacuous\n{p.stdout}")
    check("note: the host copy: no save before the run: none" in p.stdout and "note: the joiner copy: no save before the run: none" in p.stdout,
          f"np_pair --allow-empty-save: each empty copy is reported\n{p.stdout}")
    # a copy that had a save keeps the check with the flag: its changed save still fails the pair
    code, out, runs = np_pair(root, "sva", "--allow-empty-save", "--env-joiner", "FAKE_ONLINE_WRITE_SAVE=1")
    check(code == 1 and "joiner copy's real save changed" in out and "save0.bin" in out,
          f"np_pair --allow-empty-save, a session wrote a non-empty copy's real save: exit {code}\n{out}")
    check("no save before the run" not in out, f"np_pair --allow-empty-save, copies with saves: no empty-save note\n{out}")


def test_pair_own_processes(root):
    # the harness ends only what it started and what its pids.txt files list: another stand-in (a decoy, started here, outside
    # the harness, whose pids.txt sits in the same runs folder) is still alive afterwards.
    runs = os.path.join(root, "pruns")
    decoy_ctl = os.path.join(runs, "decoy", "ctl")
    os.makedirs(decoy_ctl)
    decoy = subprocess.Popen([FAKE_EXE], env=stand_in_env(DOA4_NP_TEST_DIR=decoy_ctl, FAKE_ONLINE_ROLE="decoy"),
                             stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    mod = load("np_pair")
    pids_file = os.path.join(decoy_ctl, "pids.txt")
    end = time.time() + 30
    while time.time() < end and not os.path.exists(pids_file):
        time.sleep(0.1)
    rows = [l.split() for l in open(pids_file).read().splitlines()] if os.path.exists(pids_file) else []
    decoy_pid = int(rows[0][1]) if rows else None
    try:
        check(decoy_pid is not None and mod.pid_alive(decoy_pid), "np_pair own processes: the decoy stand-in runs (fixture precondition)")
        code, out, runs = np_pair(root, "own")
        check(code == 0, f"np_pair own processes: the pair itself ended well: exit {code}\n{out}")
        check(decoy_pid is not None and mod.pid_alive(decoy_pid), "np_pair own processes: the decoy stand-in is still alive afterwards")
        check(leftover_pids(runs, "own") == [], "np_pair own processes: the pair's own processes are all gone")
    finally:
        if decoy_pid:
            subprocess.run(["taskkill", "/F", "/PID", str(decoy_pid)], capture_output=True)
        decoy.kill()


def test_pair_pid_reuse(root):
    # a pids.txt line whose pid belongs to another process now (reused) is not ours: its creation time does not match the line
    mod = load("np_pair")
    other = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(60)"])
    try:
        ctl = os.path.join(root, "reuse_host", "ctl")
        os.makedirs(ctl)
        with open(os.path.join(ctl, "pids.txt"), "w") as f:
            f.write(f"pid {other.pid} session {int((time.time() - 86400) * 1000)}\n")
        pair = mod.Pair(type("A", (), {"end_grace": 0.5, "orphan_watch": 0.2})())
        pair.sides.append(mod.Side("host", os.path.join(root, "reuse_host")))
        check(other.pid not in pair.owned_pids(), "np_pair: a pid whose creation time does not match its pids.txt line is not owned")
        with open(os.path.join(ctl, "pids.txt"), "w") as f:
            f.write(f"pid {other.pid} session {int(time.time() * 1000)}\n")
        check(other.pid in pair.owned_pids(), "np_pair: the same pid with a matching line is owned (control)")
        pair.end_all()
        time.sleep(0.5)
        check(other.poll() is not None, "np_pair: end_all ended the owned pid (control)")
    finally:
        other.kill()


def test_pair_close_repeated(root):
    # Task 12 fix round Q3: a relaunched game has no window for its first seconds, so one close request never reaches it
    # and end_all fell back to /F. end_all repeats the request every 2 s: the stand-in (no window for 3 s, then closes
    # on WM_CLOSE) ends by the close, not by /F, within the grace.
    mod = load("np_pair")
    result = os.path.join(root, "result.txt")
    env = dict(os.environ, FAKE_WINDOW_AFTER_S="3", FAKE_RESULT=result)
    late = subprocess.Popen([sys.executable, "-I", os.path.join(HERE, "fake_late_window.py")], env=env,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        ctl = os.path.join(root, "late_host", "ctl")
        os.makedirs(ctl)
        with open(os.path.join(ctl, "pids.txt"), "w") as f:
            f.write(f"pid {late.pid} offline {int(time.time() * 1000)}\n")
        pair = mod.Pair(type("A", (), {"end_grace": 8.0, "orphan_watch": 0.2})())
        pair.sides.append(mod.Side("host", os.path.join(root, "late_host")))
        check(late.pid in pair.owned_pids(), "np_pair close repeat: the stand-in is owned (precondition)")
        t0 = time.time()
        forced = pair.end_all()
        took = time.time() - t0
        late.wait(timeout=10)
        got = open(result).read() if os.path.exists(result) else ""
        check(forced == [], f"np_pair close repeat: no /F was needed (forced {forced}, {took:.1f} s)")
        check(got == "closed", f"np_pair close repeat: the stand-in ended by its close request (result {got!r})")
        check(3.0 <= took < 8.0, f"np_pair close repeat: it ended after its window appeared and before the grace ({took:.1f} s)")
    finally:
        if late.poll() is None:
            late.kill()


def test_pair_affinity(root):
    # the joiner's job limit is read back from its live session process (the stand-in widens its own mask the way the runtime
    # does; a job limit holds), and logged in command.txt
    system = system_affinity()
    one = system & -system
    check(system != one, f"np_pair affinity: the test needs at least two CPUs (system {system:#x})")
    slow = ("--env-joiner", "FAKE_ONLINE_FRAME_MS=50", "--env-host", "FAKE_ONLINE_FRAME_MS=50")
    code, out, runs = np_pair(root, "af", "--joiner-affinity", hex(one), *slow, quit_at=30)
    text = open(os.path.join(runs, "af_joiner", "command.txt")).read()
    check(code == 0, f"np_pair affinity: exit {code}\n{out}")
    check(f"affinity read back {one:#x}" in text, f"np_pair affinity: command.txt logs the read-back mask {one:#x}\n{text}")
    check("affinity read back" not in open(os.path.join(runs, "af_host", "command.txt")).read(), "np_pair affinity: the host has no read-back line")
    code, out, runs = np_pair(root, "af0", *slow, quit_at=30)
    check("affinity read back" not in open(os.path.join(runs, "af0_joiner", "command.txt")).read(),
          "np_pair affinity: without --joiner-affinity nothing is read back (control)")


def test_pair_hidden_launch(root):
    code, out, runs = np_pair(root, "hl", FAKE_STARTUP_NOTE="1")
    check(code == 0, f"np_pair hidden launch: exit {code}\n{out}")
    for side in ("host", "joiner"):
        got = startup_note(runs, f"hl_{side}")
        check(got is not None and got[0] == SW_SHOWMINNOACTIVE and got[1] & STARTF_USESHOWWINDOW,
              f"np_pair starts the {side} with wShowWindow 7 and STARTF_USESHOWWINDOW: {got}")
    code, out, runs = np_pair(root, "hl3", "--third-joiner", "--expect", "refused-busy", FAKE_STARTUP_NOTE="1")
    got = startup_note(runs, "hl3_third")
    check(got is not None and got[0] == SW_SHOWMINNOACTIVE and got[1] & STARTF_USESHOWWINDOW,
          f"np_pair starts the third joiner hidden too: {got}")


def test_pair_show_host(root):
    # Task 7 (R46): --show-host starts the host with the window state it asks for (a measurement of presentation); the
    # joiner stays minimized without activation. The default (test_pair_hidden_launch) hides both.
    code, out, runs = np_pair(root, "sh", "--show-host", FAKE_STARTUP_NOTE="1")
    check(code == 0, f"np_pair --show-host: exit {code}\n{out}")
    host, joiner = startup_note(runs, "sh_host"), startup_note(runs, "sh_joiner")
    check(host is not None and not host[1] & STARTF_USESHOWWINDOW and host[0] != SW_SHOWMINNOACTIVE,
          f"np_pair --show-host: the host has no show-window flag and not 7: {host}")
    check(joiner is not None and joiner[0] == SW_SHOWMINNOACTIVE and joiner[1] & STARTF_USESHOWWINDOW,
          f"np_pair --show-host: the joiner still starts with wShowWindow 7 and STARTF_USESHOWWINDOW: {joiner}")


def test_pair_joiner_game(root):
    # fix-filetimes: --joiner-game gives the joiner (and a third joiner) their own game folder, the host keeps --game (the
    # launch command is the first line of command.txt)
    def game_root(runs, folder):
        words = open(os.path.join(runs, folder, "command.txt")).read().splitlines()[0].split(" ")
        return [w for w in words if w.startswith("--game_data_root=")]
    g_host, g_join = os.path.join(root, "game_host"), os.path.join(root, "game_joiner")
    for g in (g_host, g_join):
        os.makedirs(g)
    code, out, runs = np_pair(root, "jg", "--game", g_host, "--joiner-game", g_join)
    check(code == 0, f"np_pair --joiner-game: exit {code}\n{out}")
    check(game_root(runs, "jg_host") == [f"--game_data_root={g_host}"], f"np_pair --joiner-game: the host runs on --game: {game_root(runs, 'jg_host')}")
    check(game_root(runs, "jg_joiner") == [f"--game_data_root={g_join}"],
          f"np_pair --joiner-game: the joiner runs on --joiner-game: {game_root(runs, 'jg_joiner')}")
    code, out, runs = np_pair(root, "jg3", "--game", g_host, "--joiner-game", g_join, "--third-joiner", "--expect", "refused-busy")
    check(game_root(runs, "jg3_third") == [f"--game_data_root={g_join}"],
          f"np_pair --joiner-game: a third joiner runs on --joiner-game too: {game_root(runs, 'jg3_third')}")
    # control: without --joiner-game the joiner runs on --game, like the host
    code, out, runs = np_pair(root, "jg0", "--game", g_host)
    check(code == 0 and game_root(runs, "jg0_joiner") == [f"--game_data_root={g_host}"],
          f"np_pair without --joiner-game: the joiner runs on --game: exit {code} {game_root(runs, 'jg0_joiner')}")


def test_pair_selftest(root):
    code, out, runs = np_pair(root, "stn", "--env-joiner", "FAKE_NO_SELFTEST=1")
    check(code == 1 and "joiner game.log: NO SELFTEST" in out, f"np_pair, no self-test line in the joiner's game.log: exit {code}\n{out}")
    check("host game.log" not in out, "np_pair, no self-test line: only the joiner is named")
    code, out, runs = np_pair(root, "sto", "--env-host", "FAKE_SELFTEST_OFF=1")
    check(code == 1 and "host game.log: SELFTEST not on" in out, f"np_pair, self-test OFF in the host's game.log: exit {code}\n{out}")


def test_pair_host_only(root):
    code, out, runs = np_pair(root, "ho", "--host-only", "1", "--expect", "lobby")
    check(code == 0 and "verdict lobby" in out and "state=hosting" in out, f"np_pair --host-only: exit {code}\n{out}")
    check(not os.path.exists(os.path.join(runs, "ho_joiner")), "np_pair --host-only: no joiner run folder")
    check(leftover_pids(runs, "ho", ("host",)) == [], "np_pair --host-only: the host is ended")
    # Task 15 close-out (b), the S11 rule when the host runs STUN: a join code (7 or 9 symbols of the URL-safe alphabet,
    # np_rules.h), a NAT class other than no_answer, and no mapped address anywhere in status.txt
    stun = ("--host-only", "1", "--expect", "lobby", "--env-host", "DOA4_NP_STUN=on")
    code, out, runs = np_pair(root, "hs", *stun, "--env-host", "FAKE_ONLINE_CODE=DzsFik2", "--env-host", "FAKE_ONLINE_NAT=cone")
    check(code == 0 and "verdict lobby" in out, f"np_pair --expect lobby with STUN: code and NAT class: exit {code}\n{out}")
    code, out, runs = np_pair(root, "hsn", *stun, "--env-host", "FAKE_ONLINE_CODE=DzsFik2", "--env-host", "FAKE_ONLINE_NAT=no_answer")
    check(code == 1 and "NAT class" in out, f"np_pair --expect lobby with STUN: no answer fails: exit {code}\n{out}")
    code, out, runs = np_pair(root, "hsc", *stun, "--env-host", "FAKE_ONLINE_CODE=DzsFik", "--env-host", "FAKE_ONLINE_NAT=cone")
    check(code == 1 and "join code" in out, f"np_pair --expect lobby with STUN: a 6-symbol code fails: exit {code}\n{out}")
    code, out, runs = np_pair(root, "hsa", *stun, "--env-host", "FAKE_ONLINE_CODE=DzsFik2", "--env-host", "FAKE_ONLINE_NAT=cone",
                              "--env-host", "FAKE_ONLINE_EVENT_ADDR=1")
    check(code == 1 and "mapped address" in out, f"np_pair --expect lobby with STUN: an address in status.txt fails: exit {code}\n{out}")


def test_pair_lost(root):
    # the survivor (host) sees its peer vanish: --kill-joiner-at-frame ends the joiner's own session pid once its np_log passed
    # the frame; the host holds, shows the banner 1.0 s after, ends `lost` 10.0 s after (each within 50 ms)
    slow = ("--env-host", "FAKE_ONLINE_FRAME_MS=100", "--env-joiner", "FAKE_ONLINE_FRAME_MS=100")
    code, out, runs = np_pair(root, "lo", "--expect", "lost", "--kill-joiner-at-frame", "5", "--env-host", "FAKE_ONLINE_END=lost", *slow, quit_at=200)
    check(code == 0 and "verdict lost" in out, f"np_pair, lost: exit {code}\n{out}")
    events = open(os.path.join(runs, "lo_host", "ctl", "session", "events.txt")).read()
    stamps = {m.group(2).split()[0]: int(m.group(1)) for m in re.finditer(r"^(\d+) (hold begin frame \d+|banner waiting|session ended .*)$", events, re.M)}
    check(set(stamps) == {"hold", "banner", "session"}, f"np_pair, lost: the stand-in's events.txt has the three events: {stamps}")
    check(len(stamps) == 3 and abs(stamps["banner"] - stamps["hold"] - 1000) <= 50 and abs(stamps["session"] - stamps["hold"] - 10000) <= 50,
          f"np_pair, lost: the fixture itself keeps 1.0 s / 10.0 s: {stamps}")
    joiner_frames = [l for l in open(os.path.join(runs, "lo_joiner", "ctl", "session", "np_log.txt")).read().splitlines() if l.startswith("frame ")]
    check(0 < len(joiner_frames) < 100, f"np_pair, lost: the joiner was ended mid-session, after {len(joiner_frames)} frame lines")
    check(leftover_pids(runs, "lo") == [], "np_pair, lost: no process of the pair is left")
    # the survivor that does not notice: its reason is not `lost`
    code, out, runs = np_pair(root, "ln", "--expect", "lost", "--kill-joiner-at-frame", "5", *slow, quit_at=40)
    check(code == 1 and "expected 'lost'" in out, f"np_pair, lost expected but the host ended on its own: exit {code}\n{out}")
    # the timing is judged: the stand-in can be told to show its banner late
    code, out, runs = np_pair(root, "lt", "--expect", "lost", "--kill-joiner-at-frame", "5", "--env-host", "FAKE_ONLINE_END=lost",
                              "--env-host", "FAKE_ONLINE_BANNER_S=1.5", *slow, quit_at=200)
    check(code == 1 and "the banner came" in out, f"np_pair, lost with a late banner: exit {code}\n{out}")
    code, out, runs = np_pair(root, "lw", "--expect", "lost", "--env-host", "FAKE_ONLINE_END=lost", *slow)
    check(code == 1 and "needs --kill-joiner-at-frame" in out, f"np_pair, lost without --kill-joiner-at-frame: exit {code}\n{out}")


def test_pair_quit(root):
    # Task 15 G2 (gate S6q): --expect quit with --quit-joiner-at-frame: the joiner ends `left`, the host `peer left` within
    # 1.5 s of np_pair's close request, the host relaunches offline (the joiner, ended by np_pair, is not waited for)
    slow = ("--env-host", "FAKE_ONLINE_FRAME_MS=100", "--env-joiner", "FAKE_ONLINE_FRAME_MS=100")
    q = ("--expect", "quit", "--quit-joiner-at-frame", "8", "--env-joiner", "FAKE_ONLINE_LEFT_AT=8", "--env-joiner", "FAKE_ONLINE_LEFT_DELAY_S=0.6")
    code, out, runs = np_pair(root, "pq", *q, "--env-host", "FAKE_ONLINE_PEER_LEFT_WATCH=1", *slow, quit_at=200)
    check(code == 0 and "verdict quit" in out, f"np_pair, a graceful quit ends the host at once: exit {code}\n{out}")
    check("host ended 'peer left'" in out, f"np_pair, quit: the host's end is named\n{out}")
    code, out, runs = np_pair(root, "pqn", *q, *slow, quit_at=60)
    check(code == 1 and "expected 'peer left'" in out, f"np_pair, quit: the host never learns of it: exit {code}\n{out}")
    code, out, runs = np_pair(root, "pql", *q, "--env-host", "FAKE_ONLINE_PEER_LEFT_WATCH=1", "--env-host",
                              "FAKE_ONLINE_PEER_LEFT_DELAY_S=2.5", *slow, quit_at=200)
    check(code == 1 and "after the close request, expected 0..1500" in out, f"np_pair, quit: the host ends too late: exit {code}\n{out}")
    # review M3: the joiner must end `left`; the host may not end before the close request; the joiner may not relaunch
    code, out, runs = np_pair(root, "pqx", "--expect", "quit", "--quit-joiner-at-frame", "8", "--env-host", "FAKE_ONLINE_PEER_LEFT_WATCH=1",
                              *slow, quit_at=60)
    check(code == 1 and "the joiner copy ended None, expected 'left'" in out, f"np_pair, quit: no `left` line on the joiner: exit {code}\n{out}")
    code, out, runs = np_pair(root, "pqe", *q, "--env-host", "FAKE_ONLINE_END=peer left", "--env-host", "FAKE_ONLINE_QUIT_AT=4", *slow,
                              quit_at=200)
    check(code == 1 and "after the close request, expected 0..1500" in out and "host ended -" in out,
          f"np_pair, quit: the host ended before the close request: exit {code}\n{out}")
    code, out, runs = np_pair(root, "pqr", *q, "--env-host", "FAKE_ONLINE_PEER_LEFT_WATCH=1", "--env-joiner", "FAKE_ONLINE_LEFT_RELAUNCH=1",
                              *slow, quit_at=200)
    check(code == 1 and "the joiner relaunched offline" in out, f"np_pair, quit: the joiner relaunched offline: exit {code}\n{out}")
    code, out, runs = np_pair(root, "pqk", "--expect", "quit", "--env-host", "FAKE_ONLINE_PEER_LEFT_WATCH=1", *slow)
    check(code == 1 and "needs --quit-joiner-at-frame" in out, f"np_pair, --expect quit without --quit-joiner-at-frame: exit {code}\n{out}")


def test_pair_worker_order(root):
    # Lockstep port B3 (Phase C row C10): one copy could not keep worker mode 4's order and ended `worker order`; the other ended
    # `peer left` on its Leave with reason 4 and its np_log's `session end:` line ends "(worker order))"; both name the same terminal
    # frame and both relaunch offline. Two shapes: an end after frame 0 and an end at frame 0 (nothing hashed, no frame-0 dump).
    wo = ("--expect", "worker-order")
    host_fails = ("--env-host", "FAKE_ONLINE_END=worker-order", "--env-joiner", "FAKE_ONLINE_END=peer-leave")
    joiner_fails = ("--env-joiner", "FAKE_ONLINE_END=worker-order", "--env-host", "FAKE_ONLINE_END=peer-leave")
    at0 = ("--env-host", "FAKE_ONLINE_QUIT_AT=0", "--env-joiner", "FAKE_ONLINE_QUIT_AT=0",
           "--env-host", "FAKE_ONLINE_NO_DUMP=1", "--env-joiner", "FAKE_ONLINE_NO_DUMP=1")
    code, out, runs = np_pair(root, "wo", *wo, *host_fails)
    check(code == 0 and "verdict worker-order" in out, f"np_pair, worker-order: the host could not keep the order: exit {code}\n{out}")
    check("host ended 'worker order' at frame 10, joiner ended 'peer left' at frame 10" in out, f"np_pair, worker-order: the ends are named\n{out}")
    code, out, runs = np_pair(root, "woj", *wo, *joiner_fails)
    check(code == 0 and "verdict worker-order" in out, f"np_pair, worker-order: the joiner could not keep the order: exit {code}\n{out}")
    # the end at frame 0: no frame-0 dump, so the dump check is not applied, and the verdict lines say so
    code, out, runs = np_pair(root, "wo0", *wo, *host_fails, *at0)
    check(code == 0 and "verdict worker-order" in out, f"np_pair, worker-order at frame 0: exit {code}\n{out}")
    check("frame-0 dump check not applied" in out, f"np_pair, worker-order at frame 0: the unapplied check is named\n{out}")
    # (control of that exemption: after frame 0 the dump check is a rule, so a missing frame-0 dump fails the pair)
    code, out, runs = np_pair(root, "wod", *wo, *host_fails, "--env-host", "FAKE_ONLINE_NO_DUMP=1")
    check(code == 1 and "wrote no frame-0 dump" in out, f"np_pair, worker-order after frame 0 without a frame-0 dump: exit {code}\n{out}")
    # either side's reason `left` fails it
    code, out, runs = np_pair(root, "wol", *wo, "--env-host", "FAKE_ONLINE_END=worker-order")
    check(code == 1 and "the joiner copy ended 'left', expected 'peer left'" in out, f"np_pair, worker-order, the joiner left: exit {code}\n{out}")
    code, out, runs = np_pair(root, "wolh", *wo, "--env-joiner", "FAKE_ONLINE_END=peer-leave")
    check(code == 1 and "0 copies ended 'worker order'" in out, f"np_pair, worker-order, the host left: exit {code}\n{out}")
    # the other side's `session end:` line names another reason
    code, out, runs = np_pair(root, "wor", *wo, *host_fails, "--env-joiner", "FAKE_ONLINE_PEER_REASON=timeout")
    check(code == 1 and "does not end '(worker order))'" in out, f"np_pair, worker-order, the Leave's reason is another: exit {code}\n{out}")
    # a mixed session: at frame 0 no scene generator line is written (no boundary ran), so the gate check is not applied; after
    # frame 0 an end at the frame hook comes before that frame's resync, so the resync covers the frames before the terminal frame
    mixed = ("--env-host", "FAKE_ONLINE_SUITS=mixed", "--env-joiner", "FAKE_ONLINE_SUITS=mixed") + tuple(
        x for side in ("--env-host", "--env-joiner") for x in (side, "FAKE_ONLINE_TABLES=aa", side, "FAKE_ONLINE_LABELS=bb"))
    code, out, runs = np_pair(root, "wom0", *wo, *host_fails, *at0, *mixed)
    check(code == 0 and "fight gate check not applied" in out, f"np_pair, worker-order at frame 0, mixed: exit {code}\n{out}")
    resync = lambda h, j: ("--env-host", f"FAKE_ONLINE_RESYNC_FRAMES={h}", "--env-joiner", f"FAKE_ONLINE_RESYNC_FRAMES={j}")  # noqa: E731
    # the bound is one frame lower only for the copy that ended `worker order` (the host here); the `peer left` copy ended inside
    # live->Frame, after its own resync of the terminal frame, and keeps terminal + 1
    code, out, runs = np_pair(root, "wom", *wo, *host_fails, *mixed, *resync(10, 11))
    check(code == 0 and "verdict worker-order" in out, f"np_pair, worker-order at frame 10, mixed, resync 10 / 11: exit {code}\n{out}")
    code, out, runs = np_pair(root, "wom9", *wo, *host_fails, *mixed, *resync(9, 11))
    check(code == 1 and "the host: the scene generator was made equal on 9" in out,
          f"np_pair, worker-order, mixed, the worker-order copy's resync on 9 frames: exit {code}\n{out}")
    code, out, runs = np_pair(root, "womp", *wo, *host_fails, *mixed, *resync(10, 10))
    check(code == 1 and "the joiner: the scene generator was made equal on 10" in out and "fewer than the 11 frames" in out,
          f"np_pair, worker-order, mixed, the peer-left copy's resync on the terminal frame only: exit {code}\n{out}")
    # (the rule follows the copy's own reason, not its role: with the joiner as the copy that ended `worker order`, joiner 10 / host 11 passes;
    # a rule keyed on the host would ask 11 of the joiner)
    code, out, runs = np_pair(root, "womj", *wo, *joiner_fails, *mixed, *resync(11, 10))
    check(code == 0 and "verdict worker-order" in out, f"np_pair, worker-order, mixed, the joiner failed, resync 11 / 10: exit {code}\n{out}")
    # an online end request writes no WARN line, so a WARN in either copy is another fault
    code, out, runs = np_pair(root, "wow", *wo, *host_fails, "--env-joiner", "FAKE_ONLINE_WARN=1")
    check(code == 1 and "the joiner np_log holds a WARN line" in out, f"np_pair, worker-order, a WARN line in the joiner: exit {code}\n{out}")


def test_pair_lost_s6(root):
    # Task 15 R-S6a/b (gate S6 on p1g): the real survivor's events.txt starts with the frame-0 hold (with its own banner); the
    # disconnect is judged on the LAST hold begin at or after the kill frame; a copy np_pair ended itself is not waited for
    # (a graceful quit ends `left` and never relaunches offline); --kill-joiner-at-frame ends the joiner hard, and
    # --quit-joiner-at-frame is the graceful path (a close request).
    slow = ("--env-host", "FAKE_ONLINE_FRAME_MS=100", "--env-joiner", "FAKE_ONLINE_FRAME_MS=100")
    lost = ("--expect", "lost", "--env-host", "FAKE_ONLINE_END=lost")
    code, out, runs = np_pair(root, "lb", *lost, "--kill-joiner-at-frame", "5", "--env-host", "FAKE_ONLINE_BOOT_HOLD=1",
                              "--env-joiner", "FAKE_ONLINE_BOOT_HOLD=1", *slow, quit_at=200)  # both copies hold at frame 0, as in the game
    check(code == 0 and "verdict lost" in out, f"np_pair, lost after a frame-0 hold: the later hold is judged: exit {code}\n{out}")
    events = open(os.path.join(runs, "lb_host", "ctl", "session", "events.txt")).read()
    check(events.count("hold begin frame") == 2 and "hold begin frame 0" in events, f"np_pair, lost: the fixture has the frame-0 hold and the disconnect hold:\n{events}")
    check("ended hard (taskkill /F)" in out, f"np_pair, --kill-joiner-at-frame ends the joiner hard:\n{out}")
    t0 = time.time()
    code, out, runs = np_pair(root, "lq", *lost, "--kill-joiner-at-frame", "8", "--env-joiner", "FAKE_ONLINE_LEFT_AT=8",
                              "--env-host", "FAKE_ONLINE_LOST_ANY=1", *slow, quit_at=200)
    took = time.time() - t0
    check(code == 0 and "verdict lost" in out and "offline relaunch" not in out,
          f"np_pair, the ended joiner wrote `left`: no wait for its offline relaunch: exit {code}\n{out}")
    check(took < 28, f"np_pair, the ended joiner is not waited for (step timeout 30 s): took {took:.1f} s")
    check([r[2] for r in pair_pids(runs, "lq", "joiner")] == ["lobby", "session"], f"np_pair, lq: the joiner never relaunched: {pair_pids(runs, 'lq', 'joiner')}")
    code, out, runs = np_pair(root, "lg", *lost, "--quit-joiner-at-frame", "5", *slow, quit_at=200)
    check(code == 0 and "verdict lost" in out and "close request" in out, f"np_pair, --quit-joiner-at-frame (graceful): exit {code}\n{out}")
    check(leftover_pids(runs, "lg") == [], "np_pair, --quit-joiner-at-frame: nothing left")


# ---------------------------------------------------------------------------------------------------------------------
# Task 10 fix round 1 (review I1-I4, M1-M5)
# ---------------------------------------------------------------------------------------------------------------------
def test_pair_refusal_key(root):
    # I1: the kind of a refusal is read from status.txt `refusal=`; the event text is the lobby's REAL one (np_rules.cpp), which
    # holds no keyword the earlier matcher looked for ("busy" is "already in an online session", the build text is "self-built").
    code, out, runs = np_pair(root, "k_busy", "--expect", "refused-busy", "--third-joiner")
    check(code == 0 and "verdict refused-busy" in out, f"np_pair, the real busy text carries no keyword and the key decides: exit {code}\n{out}")
    third = open(os.path.join(runs, "k_busy_third", "ctl", "status.txt")).read()
    check("refusal=busy" in third and "event=The host is already in an online session." in third, f"np_pair, busy: the third copy's status.txt\n{third}")
    code, out, runs = np_pair(root, "k_build", "--expect", "refused-build", "--env-joiner", "FAKE_ONLINE_REFUSE=build")
    check(code == 0 and "self-built exe" in out, f"np_pair, the real build text ('self-built exe'): exit {code}\n{out}")
    code, out, runs = np_pair(root, "k_files", "--expect", "refused-files", "--env-joiner", "FAKE_ONLINE_REFUSE=files",
                              "--env-joiner", "DOA4_NP_TEST_FILES_SALT=audio")
    check(code == 0 and "The game files differ (audio)" in out, f"np_pair, the real files text names the group: exit {code}\n{out}")
    # the salted group must be in the files event
    code, out, runs = np_pair(root, "k_files2", "--expect", "refused-files", "--env-joiner", "FAKE_ONLINE_REFUSE=files",
                              "--env-host", "DOA4_NP_TEST_FILES_SALT=movies")
    check(code == 1 and "does not name the salted group 'movies'" in out, f"np_pair, the files event lacks the salted group: exit {code}\n{out}")
    # a status.txt without the key cannot be judged, and the message says so
    code, out, runs = np_pair(root, "k_nokey", "--expect", "refused-build", "--env-joiner", "FAKE_ONLINE_REFUSE=build",
                              "--env-joiner", "FAKE_ONLINE_NO_REFUSAL_KEY=1")
    check(code == 1 and "has no refusal= key" in out, f"np_pair, status.txt without refusal=: exit {code}\n{out}")


def test_pair_refusal_leak(root):
    # I2: a session that starts 2 s after the refusal is seen with the default settle (8 s), and the refused copy fails on its
    # own state, session folder and hand-off too
    code, out, runs = np_pair(root, "lk", "--expect", "refused-build", "--env-joiner", "FAKE_ONLINE_REFUSE=build",
                              "--env-joiner", "FAKE_ONLINE_LEAKY=1", "--env-joiner", "FAKE_ONLINE_LEAK_S=2", "--env-joiner", "FAKE_ONLINE_FRAME_MS=3000", settle=None)
    check(any(r[2] == "session" for r in pair_pids(runs, "lk", "joiner")), "np_pair, leak after 2 s: the joiner's pids.txt has the session line (fixture precondition)")
    check(code == 1 and "a session started on the joiner copy" in out, f"np_pair, a session 2 s after the refusal: exit {code}\n{out}")
    check("'in_session'" in out and "has a ctl/session folder" in out, f"np_pair, the refused copy's own state and session folder are named\n{out}")
    check(re.search(r'"--settle", type=float, default=8,', open(os.path.join(TOOLS, "np_pair.py")).read()), "np_pair: --settle defaults to 8 s")
    # a hand-off written by the refused copy
    code, out, runs = np_pair(root, "ho2", "--expect", "refused-build", "--env-joiner", "FAKE_ONLINE_REFUSE=build",
                              "--env-joiner", "FAKE_ONLINE_HANDOFF=1")
    check(code == 1 and "wrote ud/netplay/handoff.d4h" in out, f"np_pair, a hand-off file in the refused copy: exit {code}\n{out}")
    check(not any(r[2] == "session" for r in pair_pids(runs, "ho2", "joiner")), "np_pair, hand-off: no session line (the hand-off check is the only one that sees it)")
    # the lobby's own ud/netplay/events.txt is allowed: a plain refusal (the stand-in writes it as the real lobby does) is fine
    code, out, runs = np_pair(root, "ev2", "--expect", "refused-build", "--env-joiner", "FAKE_ONLINE_REFUSE=build")
    events = os.path.join(runs, "ev2_joiner", "ud", "netplay", "events.txt")
    check(os.path.exists(events) and code == 0, f"np_pair, ud/netplay/events.txt present and allowed: exit {code}, events {os.path.exists(events)}\n{out}")


def test_pair_orphans(root):
    # I3: a game that relaunches itself after a close request (the stand-in starts another offline process 1 s after the first was
    # ended) leaves nothing behind: end_all watches pids.txt until it stops growing
    env = dict(FAKE_ONLINE_RELAUNCH="1", FAKE_ONLINE_LINGER="25")
    code, out, runs = np_pair(root, "orph", "--orphan-watch", "4", **env)
    try:
        check(code == 0, f"np_pair orphans: exit {code}\n{out}")
        rows = [r for s in ("host", "joiner") for r in pair_pids(runs, "orph", s) if r[2] == "offline"]
        check(len(rows) == 4, f"np_pair orphans: each copy has its offline process and the relaunched one (fixture precondition): {len(rows)} offline lines")
        left = leftover_pids(runs, "orph")
        check(left == [], f"np_pair orphans: nothing the stand-in started is alive afterwards: {left}")
    finally:
        for s in ("host", "joiner"):
            for r in pair_pids(runs, "orph", s):
                subprocess.run(["taskkill", "/F", "/PID", r[1]], capture_output=True)


def test_pair_delay(root):
    # M2: the checksum floor uses the HOST's delay (the session's), not the larger of both copies' or --delay
    code, out, runs = np_pair(root, "dl", "--env-joiner", "DOA4_NP_DELAY=6", "--env-joiner", "FAKE_ONLINE_CHECKSUMS=4")
    check(code == 1 and "handed 4 checksums" in out and "fewer than end frame - delay - 1 = 7" in out,
          f"np_pair, joiner status delay 6 but the host's 2 rules (10 - 2 - 1 = 7): exit {code}\n{out}")
    check(open(os.path.join(runs, "dl_joiner", "ctl", "session", "np_log.txt")).read().count("delay 2") == 1,
          "np_pair delay: the joiner's session ran the host's delay 2 (fixture precondition)")
    code, out, runs = np_pair(root, "dl2", "--delay", "3", "--env-joiner", "FAKE_ONLINE_CHECKSUMS=6")
    check(code == 0, f"np_pair, --delay 3 on the host (10 - 3 - 1 = 6 is enough): exit {code}\n{out}")


def test_pair_pid_checks(root):
    # M1: a session pid counts as alive only while its creation time matches the pids.txt line; M3: send() never replaces an
    # unread np_ctl.on
    mod = load("np_pair")
    other = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(60)"])
    try:
        side = mod.Side("joiner", os.path.join(root, "m1_joiner"))
        os.makedirs(side.ctl)
        with open(os.path.join(side.ctl, "pids.txt"), "w") as f:
            f.write(f"pid {other.pid} session {int((time.time() - 86400) * 1000)}\n")
        check(mod.pid_alive(other.pid) and not side.session_alive(), "np_pair: a live pid with a stale pids.txt time is not the session")
        with open(os.path.join(side.ctl, "pids.txt"), "w") as f:
            f.write(f"pid {other.pid} session {int(time.time() * 1000)}\n")
        check(side.session_alive(), "np_pair: the same pid with a matching time is the session (control)")
    finally:
        other.kill()
    side = mod.Side("host", os.path.join(root, "m3_host"))
    os.makedirs(side.ctl)
    path = os.path.join(side.ctl, "np_ctl.on")
    with open(path, "w") as f:
        f.write("old\n")
    try:
        side.send("new", timeout=0.3)
        raised = False
    except mod.StepError as e:
        raised = "did not take the previous np_ctl.on" in str(e)
    check(raised, "np_pair: send() raises a StepError when the previous np_ctl.on is unread")
    check(open(path).read() == "old\n" and not os.path.exists(os.path.join(side.ctl, "np_ctl.tmp")), "np_pair: the unread np_ctl.on is not replaced")


def test_helper_consoles_hidden(root):
    # M5: the helper consoles np_gate.py and np_crosscheck.py start get CREATE_NO_WINDOW; np_gate --show-window reaches np_run
    class Shim:
        def __init__(self, calls):
            self.calls = calls

        def __getattr__(self, name):
            return getattr(subprocess, name)

        def Popen(self, cmd, **kw):  # noqa: N802
            self.calls.append((cmd, kw))
            return subprocess.Popen([sys.executable, "-I", "-c", "pass"], creationflags=kw.get("creationflags", 0))

        def run(self, cmd, **kw):
            self.calls.append((cmd, kw))
            return subprocess.run(cmd, **kw)

    NO_WINDOW = 0x08000000
    mod = load("np_gate")
    calls = []
    mod.subprocess = Shim(calls)
    ns = type("A", (), dict(userdata="u", runs="r", timeout=5, exe=None, cache=None, env=[], arg=[], affinity=None, show_window=False))()
    mod.run("record", "n", ns, [])
    ns.show_window = True
    mod.run("record", "n2", ns, [])
    mod.compare("a", "b", root, False)
    popens = [c for c in calls if "np_run.py" in " ".join(c[0])]
    check(len(popens) == 2 and all(c[1].get("creationflags", 0) & NO_WINDOW for c in popens), f"np_gate: the np_run helpers get CREATE_NO_WINDOW: {[c[1].get('creationflags') for c in popens]}")
    check("--show-window" not in popens[0][0] and "--show-window" in popens[1][0], "np_gate: --show-window is passed to np_run only when asked")
    comp = [c for c in calls if "np_compare.py" in " ".join(c[0])]
    check(len(comp) == 1 and comp[0][1].get("creationflags", 0) & NO_WINDOW, "np_gate: the np_compare helper gets CREATE_NO_WINDOW")
    # end to end: the gate's runs start hidden by default and shown with --show-window
    code, out, runs = gate(root, "gh", "--script", SCRIPT, "--replays", "1", FAKE_STARTUP_NOTE="1")
    got = startup_note(runs, "gh_rec")
    check(code == 0 and got is not None and got[0] == SW_SHOWMINNOACTIVE and got[1] & STARTF_USESHOWWINDOW, f"np_gate: a gate run starts hidden: exit {code} {got}")
    code, out, runs = gate(root, "gs", "--script", SCRIPT, "--replays", "1", "--show-window", FAKE_STARTUP_NOTE="1")
    got = startup_note(runs, "gs_rec")
    check(code == 0 and got is not None and not got[1] & STARTF_USESHOWWINDOW, f"np_gate --show-window: the run is not hidden: exit {code} {got}")
    # np_crosscheck: its np_compare helper
    good = fixture_text("dpps_canon_sample.txt")
    res, local = make_results(os.path.join(root, "cc"), dpps=good)
    cc = load("np_crosscheck")
    calls = []
    cc.subprocess = Shim(calls)
    with contextlib.redirect_stdout(io.StringIO()):
        try:
            cc.main([res, "--local", local])
        except SystemExit:
            pass
    comp = [c for c in calls if "np_compare.py" in " ".join(c[0])]
    check(len(comp) >= 1 and all(c[1].get("creationflags", 0) & NO_WINDOW for c in comp), f"np_crosscheck: np_compare helpers get CREATE_NO_WINDOW ({len(comp)} calls)")


def test_np_offline_check_hidden(root):
    # I4: np_offline_check.py starts the game minimized without activation, like np_run.py
    mod = load("np_offline_check")
    ud = make_userdata(root)
    runs = os.path.join(root, "oruns")
    os.makedirs(runs)
    fake_exe = os.path.join(HERE, "fake_offline_game.cmd")
    saved = {k: os.environ.get(k) for k in ("FAKE_GAME_PYTHON", "FAKE_STARTUP_NOTE")}
    old = (mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.RUN_SECONDS)
    try:
        os.environ["FAKE_GAME_PYTHON"] = sys.executable
        os.environ["FAKE_STARTUP_NOTE"] = "1"
        mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.RUN_SECONDS = runs, ud, os.path.join(root, "cache"), root, 2
        with contextlib.redirect_stdout(io.StringIO()):
            mod.main(["np_offline_check.py", fake_exe, "oh"])
    finally:
        (mod.RUNS, mod.PRISTINE, mod.CACHE, mod.GAME, mod.RUN_SECONDS) = old
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
    got = startup_note(runs, "oh")
    check(got is not None and got[0] == SW_SHOWMINNOACTIVE and got[1] & STARTF_USESHOWWINDOW, f"np_offline_check starts the game hidden: {got}")


# ---------------------------------------------------------------------------------------------------------------------
# Task 15 carries: (a) the SDK's lazy-pool WARN tag fails a run; (b) the frame-0 .data instrument of every pair and the
# handle-shift detector; (c) no generated code imports ObOpenObjectByPointer; (f) the lobby-only peer (--expect
# refused-session).
# ---------------------------------------------------------------------------------------------------------------------
LAZY_TAG = "[netplay-lazy-pool]"


def test_lazy_pool_rule(root):
    mod = load("np_run")
    line = fake_game_module().LAZY_POOL_LINE
    # the SDK's other tagged line (sdk-np1 object_table.cpp FindFreeSlot), as game.log prints it
    other = ("[2026-10-31 10:40:50.000] [warning] [sys] [t77] [netplay-lazy-pool] ObjectTable: an ordinary object took slot "
             "9000 of the lazy pool (8192..16383); later lazy objects may move")
    # healthy game.log lines a needle must not take: other warnings, the GetNativeObject text without the tag, the tag's word
    healthy = ["[2026-10-31 10:40:48.346] [info] [core] [t1] [doa4][LIFE] dot products: canonical NaN on",
               "[2026-10-31 10:40:48.400] [warning] [sys] [t2] SDL: gamecontrollerdb.txt not found",
               "[2026-10-31 10:40:48.500] [warning] [sys] [t3] GetNativeObject: the lazy object for header 1 (type 0)",
               "[2026-10-31 10:40:48.600] [info] [core] [t4] netplay-lazy-pool mentioned without its brackets"]
    check(mod.lazy_pool_problem([]) is None and mod.lazy_pool_problem(healthy) is None,
          f"lazy_pool_problem: nothing on healthy lines: {mod.lazy_pool_problem(healthy)!r}")
    got = mod.lazy_pool_problem(healthy + [line])
    check(got is not None and LAZY_TAG in got and "GetNativeObject" in got, f"lazy_pool_problem: the GetNativeObject WARN: {got!r}")
    got = mod.lazy_pool_problem([other] + healthy)
    check(got is not None and "ObjectTable" in got, f"lazy_pool_problem: the FindFreeSlot WARN: {got!r}")
    on = ["x [doa4][LIFE] dot products: canonical NaN on"]
    log = ["quit at frame 11: quit frame"]
    status, why = mod.judge("record", 0, False, log, None, on + [line])
    check(status == "failed" and LAZY_TAG in why and "quit at frame 11" in why, f"judge: a tagged line fails a good run: {status} {why!r}")
    status, why = mod.judge("replay", 0, False, ["quit at frame 12: end of the recording"], None, on + [other])
    check(status == "failed" and LAZY_TAG in why, f"judge: a replay with the tag fails too: {status} {why!r}")
    check(mod.judge("record", 0, False, log, None, on + healthy) == ("ok", "quit at frame 11: quit frame"),
          "judge: healthy warnings leave a good run good")
    # end to end through np_run (the run's own game.log) and np_pair (each copy's own game.log)
    ud, runs = make_userdata(root), os.path.join(root, "runs")

    def np_run(name, **env):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60"],
                           capture_output=True, text=True, env=stand_in_env(**env), timeout=120)
        return p.returncode, p.stdout + p.stderr
    code, out = np_run("lz_ok")
    check(code == 0 and result(runs, "lz_ok") == REC_OK, f"np_run, control without the tag: exit {code} {result(runs, 'lz_ok')!r}")
    code, out = np_run("lz_bad", FAKE_LAZY_POOL="1")
    res = result(runs, "lz_bad") or ""
    check(code == 1 and "status failed" in res and LAZY_TAG in res, f"np_run, the tag in game.log: exit {code} {res!r}")
    code, out, pruns = np_pair(root, "lzj", "--env-joiner", "FAKE_LAZY_POOL=1")
    named = [l for l in out.splitlines() if l.startswith("problem: joiner game.log") and LAZY_TAG in l]
    check(code == 1 and len(named) == 1, f"np_pair, the tag in the joiner's game.log: exit {code}\n{out}")
    check("host game.log" not in out, f"np_pair, the tag on the joiner only: the host is not named\n{out}")
    check("verdict FAILED" in pair_verdict(pruns, "lzj"), "np_pair, the tag: the verdict file says FAILED")


def test_loader_rules(root):
    # Task 15 close-out (a): a run whose np_log holds the loader-idle line, or whose game.log holds a FIX 13 WARN line, is never
    # a good run (the record judge passed hung runs before: debug-loader-idle-report, #0396). FIX 13's info line is fine.
    mod = load("np_run")
    fake = fake_game_module()
    on = ["x [doa4][LIFE] dot products: canonical NaN on"]
    log = ["quit at frame 11: quit frame"]
    check(mod.loader_problem(log, on + [fake.LOADER_FIX_INFO]) is None, "loader_problem: healthy lines and FIX 13's info line")
    got = mod.loader_problem([fake.LOADER_IDLE_LINE] + log, on)
    check(got is not None and "not idle" in got, f"loader_problem: the idle line in np_log: {got!r}")
    got = mod.loader_problem(log, on + [fake.LOADER_FIX_WARN])
    check(got is not None and "[doa4][FIX][Loader]" in got, f"loader_problem: FIX 13's WARN in game.log: {got!r}")
    check(mod.loader_problem(["loader: 5 jobs in the last 600 frames"] + log, on) is None, "loader_problem: the loader's job line is fine")
    status, why = mod.judge("record", 0, False, [fake.LOADER_IDLE_LINE] + log, None, on)
    check(status == "failed" and "not idle" in why, f"judge: a record run with the idle line fails: {status} {why!r}")
    status, why = mod.judge("record", 0, False, log, None, on + [fake.LOADER_FIX_WARN])
    check(status == "failed" and "FIX][Loader]" in why, f"judge: a FIX 13 WARN fails: {status} {why!r}")
    ud, runs = make_userdata(root), os.path.join(root, "runs")

    def np_run(name, **env):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_run.py"), "record", name, "--script", SCRIPT,
                            "--userdata", ud, "--runs", runs, "--exe", FAKE_EXE, "--timeout", "60"],
                           capture_output=True, text=True, env=stand_in_env(**env), timeout=120)
        return p.returncode
    check(np_run("ld_info", FAKE_LOADER_INFO="1") == 0 and result(runs, "ld_info") == REC_OK, "np_run: FIX 13's info line leaves a run good")
    check(np_run("ld_idle", FAKE_LOADER_IDLE="1") == 1 and "not idle" in (result(runs, "ld_idle") or ""),
          f"np_run: the idle line fails the run: {result(runs, 'ld_idle')!r}")
    check(np_run("ld_warn", FAKE_LOADER_WARN="1") == 1 and "FIX][Loader]" in (result(runs, "ld_warn") or ""),
          f"np_run: FIX 13's WARN fails the run: {result(runs, 'ld_warn')!r}")
    code, out, pruns = np_pair(root, "ldj", "--env-joiner", "FAKE_LOADER_IDLE=1")
    check(code == 1 and "joiner" in out and "not idle" in out, f"np_pair: the idle line in the joiner's np_log: exit {code}\n{out}")
    code, out, pruns = np_pair(root, "ldh", "--env-host", "FAKE_LOADER_WARN=1")
    check(code == 1 and "host np_log/game.log: loader WARN" in out and "FIX][Loader]" in out, f"np_pair: FIX 13's WARN in the host's game.log: exit {code}\n{out}")


DUMP_LO = 0x82B70000


def dump_bytes(n=0x30000, seed=3):
    return bytearray((i * 7 + seed) & 0xFF for i in range(n))


def put_word(d, addr, value):
    struct.pack_into(">I", d, addr - DUMP_LO, value)


def test_sweep_masks_match_source(root):
    # np_dumpdiff.SWEEP_MASKS is the in-game list (np_digest.h kSweepMasks), pinned against the source. MIXED_MASKS is the frame-0 compare's
    # own: no game table to pin it to, so its rows are pinned by hand to the three size families, and to reaching none of a mixed session's list.
    mod = load("np_dumpdiff")
    src = open(os.path.join(HERE, "..", "..", "src", "net", "np_digest.h"), encoding="utf-8").read()
    for symbol, mine in (("kSweepMasks", mod.SWEEP_MASKS),):
        table = re.search(symbol + r"\[\]\s*=\s*\{(.*?)\n\};", src, re.S)
        # review M6: every row of the table (a line that opens a brace) must parse; the counts must be exact
        body = table.group(1) if table else ""
        row_lines = [l.strip() for l in body.splitlines() if l.strip().startswith("{")]
        masks, unparsed = [], []
        for l in row_lines:
            m = re.match(r"\{\s*0x([0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+|\d+),", l)
            if m:
                masks.append((int(m.group(1), 16), int(m.group(2), 0)))
            else:
                unparsed.append(l)
        check(table is not None and len(row_lines) > 0, f"np_digest.h: the {symbol} table was found and has rows")
        check(unparsed == [], f"np_digest.h {symbol} rows this test cannot parse: {unparsed}")
        check(len(masks) == len(row_lines) == len(mine), f"{symbol} rows {len(row_lines)}, parsed {len(masks)}, np_dumpdiff {len(mine)}")
        check(sorted(mine) == sorted(masks), f"np_dumpdiff vs np_digest.h {symbol}:\n{mine}\n{masks}")
    check(sorted(mod.MIXED_MASKS) == sorted([(0x82C5ED18, 4), (0x82C5ED34, 4), (0x82C5ED50, 4), (0x82C7F7F8, 4), (0x82C7F814, 4), (0x82C7F830, 4),
                                             (0x8303A10C, 132), (0x8303A350, 208), (0x8303A664, 156), (0x830B3D04, 264), (0x830B3F4C, 408), (0x830B4254, 304)]),
          f"np_dumpdiff.MIXED_MASKS is the three size families: {mod.MIXED_MASKS}")
    listed = [(0x830C1CB0, 0x38C0), (0x831011E0, 5 * 44), (0x8357C2D8, 0xD60), (0x83100F28, 24 * 28), (0x833F7600, 2504), (0x83420020, 2504),
              (0x8321B198, 2504), (0x831013E4, 4), (0x831A595C, 4), (0x83033B40, 0x78), (0x83033BDC, 0x78)]
    overlap = [(m, r) for m in mod.MIXED_MASKS for r in listed if m[0] < r[0] + r[1] and r[0] < m[0] + m[1]]
    check(overlap == [], f"MIXED_MASKS reach nothing a mixed session lists: {overlap}")


def test_pair_session_holders(root):
    # the session line's swimsuit holders (hand-off v3): read from both shapes, compared between the copies, written by np_session.cpp
    mod = load("np_pair")
    old = mod.SESSION_SUITS.match("session: host, delay 2, token 0000ABCD, peer 127.0.0.1:7201, seed 5, swimsuits mixed")
    new = mod.SESSION_SUITS.match("session: joiner, delay 2, token 0000ABCD, peer 127.0.0.1:7200, seed 5, swimsuits mixed, holders 2")
    two = lambda m: (m.groups() + (None, None))[:2] if m else None  # never raises on a pattern with fewer groups
    check(two(old) == ("mixed", None), f"np_pair: the line before holders: {two(old)}")
    check(two(new) == ("mixed", "2"), f"np_pair: the line with holders: {two(new)}")

    class Copy:
        def __init__(self, name, line):
            self.name, self.line = name, line

        def np_log(self):
            return [self.line]

        def session_dir(self):
            return os.path.join(root, "no_session_" + self.name)

    def judge(h, j):
        pair = mod.Pair.__new__(mod.Pair)
        pair.problems = []
        lines = []
        try:
            pair.suit_state(lines, Copy("host", h), Copy("joiner", j))
        except Exception as e:  # a check per call, never a raise that hides the later ones
            pair.problems.append(f"suit_state raised {e!r}")
        return lines, pair.problems

    line = "session: {}, delay 2, token 0000ABCD, peer 127.0.0.1:7200, seed 5, swimsuits mixed{}"
    lines, problems = judge(line.format("host", ", holders 2"), line.format("joiner", ", holders 2"))
    check("session swimsuit holders: host 2, joiner 2" in lines and problems == [], f"np_pair: equal holders: {lines} {problems}")
    lines, problems = judge(line.format("host", ", holders 2"), line.format("joiner", ", holders 1"))
    check(any("disagree about the swimsuit holders: host 2, joiner 1" in p for p in problems), f"np_pair: different holders: {problems}")
    lines, problems = judge(line.format("host", ""), line.format("joiner", ""))
    check(not any("holders" in l for l in lines) and problems == [], f"np_pair: lines without holders: {lines} {problems}")
    src = open(os.path.join(HERE, "..", "..", "src", "net", "np_session.cpp"), encoding="utf-8").read()
    check('", holders " + std::to_string(unsigned(s.ho.suit_holders))' in src, "np_session.cpp's session line writes the holders")


def test_digest_regions_match_source(root):
    # np_pair's region lists against np_digest.h DigestRegions, by reading its two branches in order
    mod = load("np_pair")
    src = open(os.path.join(HERE, "..", "..", "src", "net", "np_digest.h"), encoding="utf-8").read()
    body = src[src.index("inline std::vector<Region> DigestRegions"):src.index("inline std::vector<std::pair<uint32_t, uint32_t>> SweepRanges")]
    today, _, mixed = body.partition("return r;")
    names = lambda text: [m for m in re.findall(r'r\.push_back\(\{"(\w+)"|r\.push_back\((slots)\)', text)]
    flat = lambda text: ["task_slots" if b else a for a, b in names(text)]
    check(flat(today) == mod.REGIONS_TODAY, f"np_pair.REGIONS_TODAY vs np_digest.h:\n{flat(today)}\n{mod.REGIONS_TODAY}")
    check(flat(mixed) == mod.REGIONS_MIXED, f"np_pair.REGIONS_MIXED vs np_digest.h:\n{flat(mixed)}\n{mod.REGIONS_MIXED}")
    check(len(mod.REGIONS_TODAY) == 13 and len(mod.REGIONS_MIXED) == 12, f"region counts {len(mod.REGIONS_TODAY)} {len(mod.REGIONS_MIXED)}")
    # lockstep port B4 (Ruling R57): the non-mixed list is the old 10 in the old order, then the three the mixed list also carries
    check(mod.REGIONS_TODAY[:10] == ["game_obj", "netmatch", "pad_entries", "pad_mgr", "task_slots", "mt_833F7600", "mt_8357B5C0", "mt_83420020",
                                     "mt_8321B198", "frame_ctr"] and mod.REGIONS_TODAY[10:] == ["fight_state", "side0", "side1"],
          f"np_pair.REGIONS_TODAY's order: {mod.REGIONS_TODAY}")


def test_pair_regions_state(root):
    # item (c): the digest's header against the session's state, in both directions
    dig = lambda: tuple(x for side in ("--env-host", "--env-joiner") for x in (side, "FAKE_ONLINE_TABLES=aa", side, "FAKE_ONLINE_LABELS=bb"))
    both = lambda k, v: (("--env-host", f"{k}={v}", "--env-joiner", f"{k}={v}"))
    code, out, runs = np_pair(root, "rg1", *both("FAKE_ONLINE_SUITS", "mixed"), *dig())
    check(code == 0, f"np_pair, mixed, the mixed list: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rg2", *both("FAKE_ONLINE_SUITS", "same"), *dig())
    check(code == 0, f"np_pair, same, today's list: exit {code}\n{out}")
    old10 = "game_obj,netmatch,pad_entries,pad_mgr,task_slots,mt_833F7600,mt_8357B5C0,mt_83420020,mt_8321B198,frame_ctr"
    today = old10 + ",fight_state,side0,side1"  # lockstep port B4: the non-mixed list is the 10 and the fight state and the two records
    code, out, runs = np_pair(root, "rg3", *both("FAKE_ONLINE_SUITS", "mixed"), *both("FAKE_ONLINE_REGIONS", today), *dig())
    check(code == 1 and "in a session with swimsuits mixed, expected" in out, f"np_pair, mixed, today's list: exit {code}\n{out}")
    mixedlist = "netmatch,pad_entries,pad_mgr,task_slots,mt_833F7600,mt_83420020,mt_8321B198,frame_ctr,cache_flag,fight_state,side0,side1"
    code, out, runs = np_pair(root, "rg4", *both("FAKE_ONLINE_SUITS", "same"), *both("FAKE_ONLINE_REGIONS", mixedlist), *dig())
    check(code == 1 and "in a session with swimsuits same, expected" in out, f"np_pair, same, the mixed list: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rg5", *both("FAKE_ONLINE_SUITS", "none"), *both("FAKE_ONLINE_REGIONS", today + ",stage_fx,ctr_831A7AC0"))
    check(code == 0, f"np_pair, none, the hunting switch's two extra regions: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rg6", *both("FAKE_ONLINE_SUITS", "none"), *both("FAKE_ONLINE_REGIONS", today.replace(",frame_ctr", "")))
    check(code == 1 and "in a session with swimsuits none" in out, f"np_pair, none, a region missing: exit {code}\n{out}")
    for state in ("none", "same"):  # a build from before B4 hashed the 10: np_pair refuses that header now, in both non-mixed states
        code, out, runs = np_pair(root, "rg7" + state, *both("FAKE_ONLINE_SUITS", state), *both("FAKE_ONLINE_REGIONS", old10), *dig())
        check(code == 1 and f"in a session with swimsuits {state}, expected" in out, f"np_pair, {state}, the 10 regions of before B4: exit {code}\n{out}")


def test_frame0_diff(root):
    mod = load("np_dumpdiff")
    a, b = dump_bytes(), dump_bytes()
    check(mod.frame0_difference(bytes(a), bytes(b)) is None, "frame0_difference: equal dumps: none")
    # a difference inside a sweep mask (the thread-notify section's wait-list words) is not one
    b1 = bytearray(b)
    put_word(b1, 0x82B747D8, 0x52455800)
    put_word(b1, 0x82B747DC, 0xF8000054)
    check(mod.frame0_difference(bytes(a), bytes(b1)) is None, "frame0_difference: a stash inside the 82B747D8 mask is not a difference")
    # a stash word (after "REX\0" in both dumps) holding different handles is not one
    a2, b2 = bytearray(a), bytearray(b)
    a2[0x20000:0x20008] = b"REX\x00" + struct.pack(">I", 0xF8000054)
    b2[0x20000:0x20008] = b"REX\x00" + struct.pack(">I", 0xF800005C)
    check(mod.frame0_difference(bytes(a2), bytes(b2)) is None, "frame0_difference: stash words with different handles are zeroed")
    # the stash in ONE dump only (the other never stashed): the signature word itself differs -> a difference
    got = mod.frame0_difference(bytes(a2), bytes(b))
    check(got is not None and got[0] == 0x82B90000 and got[1] == 0x82B90000,
          f"frame0_difference: a stash in one dump only: first address 82B90000 in block 82B90000: {got}")
    # a byte outside every mask: its address and its 64 KB block
    b4 = bytearray(b)
    b4[0x1ABCD] ^= 1
    got = mod.frame0_difference(bytes(a), bytes(b4))
    check(got is not None and got[0] == DUMP_LO + 0x1ABCD and got[1] == 0x82B80000, f"frame0_difference: 82B8ABCD in block 82B80000: {got}")
    # the byte just past the 82B747D8+8 mask is not masked, the mask's last byte is
    b5 = bytearray(b)
    b5[0x82B747E0 - DUMP_LO] ^= 1
    check(mod.frame0_difference(bytes(a), bytes(b5)) is not None, "frame0_difference: 82B747E0 (just past the mask) differs")
    b6 = bytearray(b)
    b6[0x82B747DF - DUMP_LO] ^= 1
    check(mod.frame0_difference(bytes(a), bytes(b6)) is None, "frame0_difference: 82B747DF (the mask's last byte) is masked")
    b7 = bytearray(b)
    b7[0x82B747D7 - DUMP_LO] ^= 1
    check(mod.frame0_difference(bytes(a), bytes(b7)) is not None, "frame0_difference: 82B747D7 (just before the mask) differs")
    # different lengths are a difference (at the shorter one's end)
    got = mod.frame0_difference(bytes(a), bytes(a[:-16]))
    check(got is not None and got[0] == DUMP_LO + len(a) - 16, f"frame0_difference: different lengths: {got}")
    # every mask row applies on a full-length dump (the last one, 8357D520, lies past a short dump)
    full_a, full_b = dump_bytes(0x835B0000 - DUMP_LO), dump_bytes(0x835B0000 - DUMP_LO)
    for addr, length in mod.SWEEP_MASKS:
        full_b[addr - DUMP_LO + length - 1] ^= 0xFF
    check(mod.frame0_difference(bytes(full_a), bytes(full_b)) is None, "frame0_difference: every mask's last byte on a full dump")
    # the 2D quad batch's vertex pointer 8357C190+4 (np_digest.h; the false Tag desync of run B3_r1): its first and last bytes are
    # masked; the batch's +4 word just before it and its staging word at +12 (8357C194) just past it stay hashed
    for at, masked_byte in ((0x8357C190, True), (0x8357C193, True), (0x8357C18F, False), (0x8357C194, False)):
        fb = bytearray(full_a)
        fb[at - DUMP_LO] ^= 0xFF
        got = mod.frame0_difference(bytes(full_a), bytes(fb))
        want = None if masked_byte else (at, 0x83570000)
        check(got == want, f"frame0_difference: {at:08X} {'masked' if masked_byte else 'differs'} on a full dump: {got}")


def test_handle_shift(root):
    mod = load("np_dumpdiff")
    a, b = dump_bytes(), dump_bytes()
    for k in range(10):
        put_word(a, 0x82B80000 + 16 * k, 0xF8000100 + 4 * k)
        put_word(b, 0x82B80000 + 16 * k, 0xF8000104 + 4 * k)
    check(mod.handle_shift(bytes(a), bytes(b)) == (4, 10), f"handle_shift: +4 in 10 words: {mod.handle_shift(bytes(a), bytes(b))}")
    check(mod.handle_shift(bytes(b), bytes(a)) == (-4, 10), "handle_shift: the other order is -4")
    # the same handle words with varied deltas: no shift
    c = bytearray(b)
    for k in range(10):
        put_word(c, 0x82B80000 + 16 * k, 0xF8000100 + 4 * k + 4 * (k + 1))
    check(mod.handle_shift(bytes(a), bytes(c)) is None, f"handle_shift: varied deltas are not a shift: {mod.handle_shift(bytes(a), bytes(c))}")
    # only 3 shifted words: below the floor
    a3, d = dump_bytes(), dump_bytes()
    for k in range(3):
        put_word(a3, 0x82B80000 + 16 * k, 0xF8000100 + 4 * k)
        put_word(d, 0x82B80000 + 16 * k, 0xF8000104 + 4 * k)
    check(mod.handle_shift(bytes(a3), bytes(d)) is None, "handle_shift: 3 words are not enough")
    # words that differ by 4 but are not F80xxxxx on both sides: no shift
    e, f = dump_bytes(), dump_bytes()
    for k in range(10):
        put_word(e, 0x82B80000 + 16 * k, 0x40000100 + 4 * k)
        put_word(f, 0x82B80000 + 16 * k, 0x40000104 + 4 * k)
    check(mod.handle_shift(bytes(e), bytes(f)) is None, "handle_shift: non-handle words differing by 4 are not a shift")
    # a shift plus one other differing handle word: still named (the constant is the majority)
    g, ga = bytearray(b), bytearray(a)
    put_word(g, 0x82B88000, 0xF8001000)
    put_word(ga, 0x82B88000, 0xF8002000)
    check(mod.handle_shift(bytes(ga), bytes(g)) == (4, 10), f"handle_shift: 10 of 11 words: {mod.handle_shift(bytes(ga), bytes(g))}")
    # 4 words shifted by +4 among 8 differing handle words (the other 4 with distinct deltas): half is not a shift
    h, ha = dump_bytes(), dump_bytes()
    for k in range(4):
        put_word(ha, 0x82B80000 + 16 * k, 0xF8000100 + 4 * k)
        put_word(h, 0x82B80000 + 16 * k, 0xF8000104 + 4 * k)
        put_word(ha, 0x82B88000 + 16 * k, 0xF8002000)
        put_word(h, 0x82B88000 + 16 * k, 0xF8002000 + 8 * (k + 1))
    check(mod.handle_shift(bytes(ha), bytes(h)) is None, f"handle_shift: 4 of 8 words is below the share: {mod.handle_shift(bytes(ha), bytes(h))}")
    # through the program: the one line
    pa, pb = os.path.join(root, "hs_a.bin"), os.path.join(root, "hs_b.bin")
    open(pa, "wb").write(bytes(a))
    open(pb, "wb").write(bytes(b))
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_dumpdiff.py"), pa, pb], capture_output=True, text=True, timeout=60)
    check("handle shift +4 in 10 words" in p.stdout, f"np_dumpdiff prints the shift line:\n{p.stdout}{p.stderr}")
    open(pb, "wb").write(bytes(a))
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_dumpdiff.py"), pa, pb], capture_output=True, text=True, timeout=60)
    check(p.returncode == 0 and "handle shift" not in p.stdout and "0 differing ranges" in p.stdout,
          f"np_dumpdiff: equal dumps, no shift line:\n{p.stdout}{p.stderr}")


def test_fields_compare(root):
    # np_fields.py reads what np_core.cpp EncodeFieldsHeader + np_session.cpp WriteFieldRow write (the header bytes are pinned in
    # np_core_host_test TestFieldRanges). An empty comparison must not pass.
    table, size = 0x83033B40, 0x138

    def write(name, frames):
        d = os.path.join(root, name)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "fields.d4f"), "wb") as f:
            f.write(b"D4NPFLD1" + struct.pack("<II", 1, 1) + struct.pack("<II", table, size))
            for fr, row in frames:
                f.write(struct.pack("<II", fr, 0) + bytes(row))
        return d

    def run(a, b, *args):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_fields.py"), a, b, *args], capture_output=True, text=True)
        return p.returncode, p.stdout + p.stderr

    base = bytearray(size)
    struct.pack_into(">H", base, 0x24, 240)
    good = [(f, base) for f in range(5)]
    a = write("a", good)
    code, out = run(a, write("same", good))
    check(code == 0 and "fields: 5 common frames (0..4)" in out and out.count("equal on all 5 frames") == 6, f"np_fields, equal: {code}\n{out}")
    life = bytearray(base)
    struct.pack_into(">H", life, 156 + 0x24, 112)  # side 1's life: NOT side 0's offset
    code, out = run(a, write("life", good[:3] + [(3, life), (4, base)]))
    check(code == 1 and "side1 life 83033C00+2: first differs at frame 3 (A 0000, B 0070); 1 frames differ" in out
          and "side0 life 83033B64+2: equal" in out, f"np_fields, side 1's life differs: {code}\n{out}")
    pos = bytearray(base)
    pos[4] = 0x41
    code, out = run(a, write("pos", [(0, pos)] + good[1:]))
    check(code == 1 and "side0 position 83033B44+C: first differs at frame 0" in out, f"np_fields, side 0's position differs: {code}\n{out}")
    bone = bytearray(base)
    bone[0x7C] = 1  # past the first 0x78 bytes: the model's bones, not a fighter field
    code, out = run(a, write("bone", [(0, bone)] + good[1:]))
    check(code == 0, f"np_fields, a bone differs, the fighter fields do not: {code}\n{out}")
    code, out = run(a, write("bone2", [(0, bone)] + good[1:]), "--field", "bone:83033BBC:4")
    check(code == 1 and "bone 83033BBC+4: first differs at frame 0" in out, f"np_fields, a field named by the caller: {code}\n{out}")
    code, out = run(a, write("late", [(9, base)]))
    check(code == 2 and "0 common frames" in out, f"np_fields, no common frame: {code}\n{out}")
    code, out = run(a, os.path.join(root, "absent"))
    check(code == 2 and "no field log" in out, f"np_fields, no file: {code}\n{out}")
    code, out = run(a, a, "--field", "far:83100000:4")
    check(code == 2 and "not in the log" in out, f"np_fields, a field the log does not hold: {code}\n{out}")
    # --rounds: only frames with the fight state at 2 on both; a record difference outside a round does not count, one inside does
    code, out = run(a, a, "--rounds")
    check(code == 2 and "not in the log" in out, f"np_fields --rounds, no state in the log: {code}\n{out}")

    def write2(name, frames):
        d = os.path.join(root, name)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "fields.d4f"), "wb") as f:
            f.write(b"D4NPFLD1" + struct.pack("<II", 1, 2) + struct.pack("<II", 0x830ACF84, 4) + struct.pack("<II", table, size))
            for fr, state, row in frames:
                f.write(struct.pack("<II", fr, 0) + bytes([1, state, 0, 0]) + bytes(row))
        return d
    base2 = write2("b0", [(0, 0, base), (1, 2, base), (2, 2, base), (3, 3, base)])
    code, out = run(base2, write2("b1", [(0, 0, life), (1, 2, base), (2, 2, base), (3, 3, life)]), "--rounds")
    check(code == 0 and "rounds: 2 frames in a round" in out and "fight state: differs on 0 frames" in out, f"np_fields --rounds, a difference outside a round: {code}\n{out}")
    code, out = run(base2, write2("b2", [(0, 0, base), (1, 2, base), (2, 2, life), (3, 3, base)]), "--rounds")
    check(code == 1 and "side1 life 83033C00+2: first differs at frame 2" in out, f"np_fields --rounds, a difference in a round: {code}\n{out}")
    code, out = run(base2, write2("b3", [(0, 0, base), (1, 3, base), (2, 2, base), (3, 3, base)]), "--rounds")
    check(code == 1 and "fight state: differs on 1 frames, first 1 (A 2, B 3)" in out, f"np_fields --rounds, the peers disagree on the state: {code}\n{out}")
    # both runs agree on the state, and it is never a round: an empty comparison, not a pass (probe row f7: a first fixture that disagreed on the state let the guard go)
    none = [(0, 0, base), (1, 0, base), (2, 0, base), (3, 0, base)]
    code, out = run(write2("b4", none), write2("b5", none), "--rounds")
    check(code == 2 and "rounds: 0 frames in a round" in out, f"np_fields --rounds, no round at all: {code}\n{out}")


def test_compare_mixed_session(root):
    # --mixed-session forgives the four counters that follow file work and nothing else. The others, and the digest rows, still fail the pair.
    code, out, runs = np_pair(root, "cm0", "--env-joiner", "FAKE_ONLINE_PROGRESS=pr_loader_jobs")
    check(code == 1 and "np_compare failed" in out, f"np_pair, not mixed, a loader counter differs: exit {code}\n{out}")
    mixed = ("--env-host", "FAKE_ONLINE_SUITS=mixed", "--env-joiner", "FAKE_ONLINE_SUITS=mixed") + tuple(
        x for side in ("--env-host", "--env-joiner") for x in (side, "FAKE_ONLINE_TABLES=aa", side, "FAKE_ONLINE_LABELS=bb"))
    code, out, runs = np_pair(root, "cm1", *mixed, "--env-joiner", "FAKE_ONLINE_PROGRESS=pr_loader_jobs")
    check(code == 0, f"np_pair, mixed, a loader counter differs: exit {code}\n{out}")
    code, out, runs = np_pair(root, "cm2", *mixed, "--env-joiner", "FAKE_ONLINE_PROGRESS=pr_cri_jobs")
    check(code == 0, f"np_pair, mixed, a CRI job counter differs: exit {code}\n{out}")
    code, out, runs = np_pair(root, "cm5", *mixed, "--env-joiner", "FAKE_ONLINE_PROGRESS=pr_cri_passes")
    check(code == 0, f"np_pair, mixed, the CRI pass counter differs: exit {code}\n{out}")
    code, out, runs = np_pair(root, "cm6", *mixed, "--env-joiner", "FAKE_ONLINE_PROGRESS=pr_spin_steps")
    check(code == 0, f"np_pair, mixed, the spin counter differs: exit {code}\n{out}")
    # The CRI pass and spin counters are forgiven up to the bound, measured (f_rematch, r_rematch: a split of 2, final values not equal; the
    # others 1), and no further: the poked control fc_ko split by 11. Both sides of the line, and not by name alone.
    for name in ("pr_cri_passes", "pr_spin_steps"):
        code, out, runs = np_pair(root, f"cb2{name}", *mixed, "--env-joiner", f"FAKE_ONLINE_PROGRESS={name}", "--env-joiner", "FAKE_ONLINE_PROGRESS_BY=2")
        check(code == 0, f"np_pair, mixed, {name} splits by 2, the bound: exit {code}\n{out}")
        code, out, runs = np_pair(root, f"cb3{name}", *mixed, "--env-joiner", f"FAKE_ONLINE_PROGRESS={name}", "--env-joiner", "FAKE_ONLINE_PROGRESS_BY=3")
        check(code == 1 and "np_compare failed" in out, f"np_pair, mixed, {name} splits by 3, past the bound: exit {code}\n{out}")
        # np_pair cuts np_compare's text at 600 characters: the reason is read from np_compare itself
        session = lambda who: os.path.join(runs, f"cb3{name}_{who}", "ctl", "session")
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_compare.py"), session("host"), session("joiner"), "--allow-unchecked", "--blocks", "0", "--mixed-session"],
                           capture_output=True, text=True)
        check(p.returncode == 1 and f"{name} first differs at frame 9, splits by 3, a mixed session's bound is 2" in p.stdout,
              f"np_compare, mixed, {name} splits by 3: exit {p.returncode}\n{p.stdout}{p.stderr}")
        code, out, runs = np_pair(root, f"cb1{name}", "--env-joiner", f"FAKE_ONLINE_PROGRESS={name}")
        check(code == 1 and "np_compare failed" in out, f"np_pair, not mixed, {name} splits by 1: exit {code}\n{out}")
        # the measured split runs both ways: the host higher counts the same
        code, out, runs = np_pair(root, f"cb4{name}", *mixed, "--env-host", f"FAKE_ONLINE_PROGRESS={name}", "--env-host", "FAKE_ONLINE_PROGRESS_BY=3")
        check(code == 1 and "np_compare failed" in out, f"np_pair, mixed, {name} splits by 3 the other way: exit {code}\n{out}")
        code, out, runs = np_pair(root, f"cb5{name}", *mixed, "--env-host", f"FAKE_ONLINE_PROGRESS={name}", "--env-host", "FAKE_ONLINE_PROGRESS_BY=2")
        check(code == 0, f"np_pair, mixed, {name} splits by 2 the other way: exit {code}\n{out}")
    # The file-work counters have no bound: a PC with a suit's files really does more of it
    code, out, runs = np_pair(root, "cb9", *mixed, "--env-joiner", "FAKE_ONLINE_PROGRESS=pr_loader_jobs", "--env-joiner", "FAKE_ONLINE_PROGRESS_BY=500")
    check(code == 0, f"np_pair, mixed, a loader counter differs by 500: exit {code}\n{out}")
    code, out, runs = np_pair(root, "cm3", *mixed, "--env-joiner", "FAKE_ONLINE_PROGRESS=pr_notify")
    check(code == 1 and "np_compare failed" in out, f"np_pair, mixed, another counter differs: exit {code}\n{out}")
    code, out, runs = np_pair(root, "cm4", *mixed, "--env-joiner", "FAKE_ONLINE_DIVERGE=4")
    check(code == 1 and "differ at frame" in out, f"np_pair, mixed, a digest row differs: exit {code}\n{out}")


def test_pair_scene_resync(root):
    # A mixed session makes the scene generator equal at each frame boundary: the pair says so, and fails when it did not, or found the lock held.
    def side(*pairs):
        return tuple(x for s in ("--env-host", "--env-joiner") for k, v in pairs for x in (s, f"FAKE_ONLINE_{k}={v}"))
    tables = side(("TABLES", "aa"), ("LABELS", "bb"))
    mixed = side(("SUITS", "mixed")) + tables
    code, out, runs = np_pair(root, "rs1", *mixed)
    check(code == 0 and "host scene generator: made equal on" in out and "joiner scene generator: made equal on" in out, f"np_pair, mixed, resync on: exit {code}\n{out}")
    check("its lock held on 0" in out, f"np_pair, mixed, resync on, the count: {out}")
    code, out, runs = np_pair(root, "rs2", *mixed, *side(("NO_RESYNC_LINE", 1)))
    check(code == 1 and "wrote no scene generator line" in out, f"np_pair, mixed, no resync line: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rs3", *mixed, "--env-joiner", "FAKE_ONLINE_NO_RESYNC_LINE=1")
    check(code == 1 and "the joiner ended a mixed session and wrote no scene generator line" in out, f"np_pair, mixed, the joiner's resync line missing: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rs4", *mixed, "--env-host", "FAKE_ONLINE_RESYNC_LOCKED=2")
    check(code == 1 and "the host: the scene generator's lock was held at 2 frame boundaries" in out, f"np_pair, mixed, the lock held on the host: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rs5", *side(("SUITS", "same")), *tables)
    check(code == 0 and "scene generator" not in out, f"np_pair, same import: the line is not looked for: exit {code}\n{out}")
    # Task 7c M7: the resync must have covered every frame: frames made equal + frames found locked >= the side's terminal frame + 1. A real log
    # has `made equal on 8049 frames` and terminal frame 8048, on all 42 sides of t9's mixed pairs; the fake's default count is the same.
    m = re.search(r"^host: terminal \((\d+),", out.replace("\r", ""), re.M)
    check(m is not None, f"np_pair, resync: the host's terminal frame is in the output: {out}")
    last = int(m.group(1)) if m else 0
    code, out, runs = np_pair(root, "rs6", *mixed, "--env-host", "FAKE_ONLINE_RESYNC_FRAMES=3")
    check(code == 1 and "the host: the scene generator was made equal on 3 frames and found locked on 0" in out and "the resync did not run on every frame" in out,
          f"np_pair, mixed, the host's resync ran on 3 frames: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rs7", *mixed, "--env-joiner", f"FAKE_ONLINE_RESYNC_FRAMES={last}")
    check(code == 1 and f"the joiner: the scene generator was made equal on {last} frames" in out and "the host: the scene generator was made equal" not in out,
          f"np_pair, mixed, the joiner's resync one frame short: exit {code}\n{out}")
    code, out, runs = np_pair(root, "rs8", *mixed, *side(("RESYNC_FRAMES", last + 1)))
    check(code == 0 and "did not run on every frame" not in out, f"np_pair, mixed, the resync on exactly the real game's count: exit {code}\n{out}")
    # frames found locked count towards the total (they are skipped, not made equal): 2 held + the rest equal fails only for the lock, not for the count
    code, out, runs = np_pair(root, "rs9", *mixed, "--env-host", f"FAKE_ONLINE_RESYNC_FRAMES={last - 1}", "--env-host", "FAKE_ONLINE_RESYNC_LOCKED=2")
    check(code == 1 and "was held at 2 frame boundaries" in out and "did not run on every frame" not in out, f"np_pair, mixed, equal + locked covers the frames: exit {code}\n{out}")
    # the real game writes no line when it made no boundary equal and found none locked; the fake now does the same
    code, out, runs = np_pair(root, "rs10", *mixed, "--env-host", "FAKE_ONLINE_RESYNC_FRAMES=0")
    check(code == 1 and "the host ended a mixed session and wrote no scene generator line" in out, f"np_pair, mixed, no boundary made equal: exit {code}\n{out}")


def test_pair_gate_open(root):
    # A mixed session checks the side records only while the gate is open. A gate that never opened through a fight checked no fighter at
    # all and looks clean: that fails the pair, on every expect. "A fight was on" must not come from the gate's own comparison.
    def side(*pairs):
        return tuple(x for s in ("--env-host", "--env-joiner") for k, v in pairs for x in (s, f"FAKE_ONLINE_{k}={v}"))
    tables = side(("TABLES", "aa"), ("LABELS", "bb"))
    mixed = side(("SUITS", "mixed")) + tables
    fight = side(("FIGHT_STATES", 3))
    shut = side(("GATE_OPEN", 0))
    said = "the fight gate was open on 0 frames"

    code, out, runs = np_pair(root, "go1", *mixed, *fight)
    check(code == 0 and "host fight gate: open on" in out and "joiner fight gate: open on" in out, f"np_pair, mixed, a fight, the gate opened: exit {code}\n{out}")
    code, out, runs = np_pair(root, "go2", *mixed, *fight, *shut)
    check(code == 1 and said in out and "fight state took 3 values" in out, f"np_pair, mixed, a fight, the gate shut, expect ok: exit {code}\n{out}")
    code, out, runs = np_pair(root, "go3", *mixed, *fight, "--env-joiner", "FAKE_ONLINE_GATE_OPEN=0")
    check(code == 1 and "the joiner: " + said in out, f"np_pair, mixed, a fight, the joiner's gate alone shut: exit {code}\n{out}")
    code, out, runs = np_pair(root, "go4", *mixed, *fight, *side(("NO_GATE_LINE", 1)))
    check(code == 1 and "wrote no fight gate line" in out, f"np_pair, mixed, no gate line: exit {code}\n{out}")

    # Every expect. Each run is otherwise what its expect wants, so the gate is what fails it: the open twin shows that.
    desync = ("--expect", "desync", *side(("END", "desync"), ("DESYNC_AT", 7)), "--env-host", "FAKE_ONLINE_QUIT_AT=8",
              "--env-joiner", "FAKE_ONLINE_QUIT_AT=10", "--env-joiner", "FAKE_ONLINE_DIVERGE=8")
    code, out, runs = np_pair(root, "gd1", *mixed, *fight, *desync)
    check(code == 0 and "verdict desync" in out, f"np_pair, mixed, a fight, gate open, expect desync: exit {code}\n{out}")
    code, out, runs = np_pair(root, "gd2", *mixed, *fight, *shut, *desync)
    check(code == 1 and said in out, f"np_pair, mixed, a fight, gate shut, expect desync: exit {code}\n{out}")
    slow = side(("FRAME_MS", 100))
    lost = ("--expect", "lost", "--kill-joiner-at-frame", "5", "--env-host", "FAKE_ONLINE_END=lost", *slow)
    code, out, runs = np_pair(root, "gl1", *mixed, *fight, *lost, quit_at=200)
    check(code == 0 and "verdict lost" in out, f"np_pair, mixed, a fight, gate open, expect lost: exit {code}\n{out}")
    code, out, runs = np_pair(root, "gl2", *mixed, *fight, *shut, *lost, quit_at=200)
    check(code == 1 and "the host: " + said in out, f"np_pair, mixed, a fight, gate shut, expect lost: exit {code}\n{out}")
    quit_ = ("--expect", "quit", "--quit-joiner-at-frame", "8", "--env-joiner", "FAKE_ONLINE_LEFT_AT=8", "--env-joiner", "FAKE_ONLINE_LEFT_DELAY_S=0.6",
             "--env-host", "FAKE_ONLINE_PEER_LEFT_WATCH=1", *slow)
    code, out, runs = np_pair(root, "gq1", *mixed, *fight, *quit_, quit_at=200)
    check(code == 0 and "verdict quit" in out, f"np_pair, mixed, a fight, gate open, expect quit: exit {code}\n{out}")
    code, out, runs = np_pair(root, "gq2", *mixed, *fight, *shut, *quit_, quit_at=200)
    check(code == 1 and said in out, f"np_pair, mixed, a fight, gate shut, expect quit: exit {code}\n{out}")

    # No fight, nothing to say: menus (one state value), a session ended while the match was setting up (two)
    code, out, runs = np_pair(root, "gn1", *mixed, *shut)
    check(code == 0 and "host fight gate: open on 0 frames" in out, f"np_pair, mixed, no fight, gate shut: exit {code}\n{out}")
    code, out, runs = np_pair(root, "gn2", *mixed, *side(("FIGHT_STATES", 2)), *shut)
    check(code == 0, f"np_pair, mixed, two state values, gate shut: exit {code}\n{out}")
    # A session that is not mixed is not judged here: gate_check returns for it (since lockstep port B4 its side rows are gated too)
    code, out, runs = np_pair(root, "gn3", *side(("SUITS", "same")), *tables, *side(("GATE_OPEN", 0)))
    check(code == 0 and "fight gate" not in out, f"np_pair, same, gate count 0: exit {code}\n{out}")

    # The fact that does not read the state byte: a fighter's life falling in the fields log, the state byte standing still (a fight the
    # state handlers did not run). A reset to full, a life that never moves, and a fall on a record with +0 clear say nothing.
    table, size = 0x83033B40, 0x138

    def fields(name, lives, active=1, row_side=0):
        path = os.path.join(root, name + ".d4f")
        with open(path, "wb") as f:
            f.write(b"D4NPFLD1" + struct.pack("<II", 1, 1) + struct.pack("<II", table, size))
            for i, life in enumerate(lives):
                row = bytearray(size)
                at = 156 * row_side
                row[at] = active
                struct.pack_into(">H", row, at + 0x24, life)
                f.write(struct.pack("<II", i, 0) + bytes(row))
        return path
    falling = fields("fall", [240, 240, 200, 200])
    code, out, runs = np_pair(root, "gf1", *mixed, *shut, *side(("FIELDS_FROM", falling)))
    check(code == 1 and said in out and "side 0's life fell at frame 2" in out, f"np_pair, mixed, life falls, gate shut: exit {code}\n{out}")
    side1 = fields("fall1", [240, 200, 200], row_side=1)
    code, out, runs = np_pair(root, "gf2", *mixed, *shut, *side(("FIELDS_FROM", side1)))
    check(code == 1 and "side 1's life fell at frame 1" in out, f"np_pair, mixed, side 1's life falls, gate shut: exit {code}\n{out}")
    code, out, runs = np_pair(root, "gf3", *mixed, *side(("FIELDS_FROM", falling)))
    check(code == 0, f"np_pair, mixed, life falls, gate open: exit {code}\n{out}")
    for name, lives, active in (("flat", [240, 240, 240], 1), ("rise", [0, 0, 240], 1), ("idle", [240, 200, 200], 0)):
        code, out, runs = np_pair(root, "gf" + name, *mixed, *shut, *side(("FIELDS_FROM", fields(name, lives, active))))
        check(code == 0, f"np_pair, mixed, fields {name}, gate shut: exit {code}\n{out}")


def test_pair_sweep_state(root):
    # ruling 15: a mixed session runs no sweep, and no other session may be without one
    def pair(name, state, sweep):
        env = []
        for side in ("--env-host", "--env-joiner"):
            env += [side, f"FAKE_ONLINE_SUITS={state}", side, f"FAKE_ONLINE_SWEEP={sweep}", side, "FAKE_ONLINE_TABLES=aa", side, "FAKE_ONLINE_LABELS=bb"]
        return np_pair(root, name, *env)
    code, out, runs = pair("sw1", "mixed", 0)
    check(code == 0 and "host sweep: 0 blocks/frame" in out, f"np_pair, mixed, sweep off: exit {code}\n{out}")
    code, out, runs = pair("sw2", "mixed", 4)
    check(code == 1 and "runs 4 sweep blocks a frame in a session with swimsuits mixed" in out, f"np_pair, mixed, sweep on: exit {code}\n{out}")
    for state in ("none", "same"):
        code, out, runs = pair("sw3" + state, state, 4)
        check(code == 0 and "joiner sweep: 4 blocks/frame" in out, f"np_pair, {state}, sweep on: exit {code}\n{out}")
        code, out, runs = pair("sw4" + state, state, 0)
        check(code == 1 and f"runs 0 sweep blocks a frame in a session with swimsuits {state}" in out, f"np_pair, {state}, sweep off: exit {code}\n{out}")


def test_pair_tables_digest(root):
    # Task 6 carry b: the session's costume tables are outside .data once moved, so the two peers' digest lines are the check of
    # them. A difference fails every session expect, like a frame-0 difference.
    same = ("--env-host", "FAKE_ONLINE_TABLES=3f24002a", "--env-joiner", "FAKE_ONLINE_TABLES=3f24002a")
    code, out, runs = np_pair(root, "td1", *same)
    check(code == 0 and "costume tables digest equal: 3f24002a" in out, f"np_pair, equal table digests: exit {code}\n{out}")
    code, out, runs = np_pair(root, "td2", "--env-host", "FAKE_ONLINE_TABLES=3f24002a", "--env-joiner", "FAKE_ONLINE_TABLES=2b816649")
    check(code == 1 and "costume tables digests differ: host 3f24002a, joiner 2b816649" in out, f"np_pair, table digests differ: exit {code}\n{out}")
    code, out, runs = np_pair(root, "td3", "--env-host", "FAKE_ONLINE_TABLES=3f24002a")
    check(code == 1 and "costume tables digest on one side only: host 3f24002a, joiner none" in out, f"np_pair, one side logged a digest: exit {code}\n{out}")
    # the label table's line is read the same way, and on its own
    code, out, runs = np_pair(root, "tl1", *same, "--env-host", "FAKE_ONLINE_LABELS=aaaa", "--env-joiner", "FAKE_ONLINE_LABELS=aaaa")
    check(code == 0 and "label table digest equal: aaaa" in out, f"np_pair, equal label digests: exit {code}\n{out}")
    code, out, runs = np_pair(root, "tl2", *same, "--env-host", "FAKE_ONLINE_LABELS=aaaa", "--env-joiner", "FAKE_ONLINE_LABELS=bbbb")
    check(code == 1 and "label table digests differ: host aaaa, joiner bbbb" in out, f"np_pair, label digests differ, tables equal: exit {code}\n{out}")
    # no digest line on either side: nothing to compare with no suits, and the pair says so
    code, out, runs = np_pair(root, "td4")
    check(code == 0 and "no costume tables digest on either side" in out, f"np_pair, no digest lines: exit {code}\n{out}")
    # item (b): a session with suit tables always logs both, so no line on either side fails there
    for state in ("same", "mixed"):
        code, out, runs = np_pair(root, "tdn" + state, "--env-host", f"FAKE_ONLINE_SUITS={state}", "--env-joiner", f"FAKE_ONLINE_SUITS={state}")
        check(code == 1 and f"no costume tables digest on either side in a session with swimsuits {state}" in out
              and f"no label table digest on either side in a session with swimsuits {state}" in out, f"np_pair, {state}, no digest lines: exit {code}\n{out}")
    code, out, runs = np_pair(root, "tdo", "--env-host", "FAKE_ONLINE_SUITS=none", "--env-joiner", "FAKE_ONLINE_SUITS=none", *same)
    check(code == 0 and "costume tables digest equal" in out and "no label table digest on either side" in out, f"np_pair, none, the real shape: exit {code}\n{out}")
    # fails the desync expect too, whose verdict is otherwise fine (the desync in the game's shape, as test_pair_frame0's)
    both = ("--env-host", "FAKE_ONLINE_END=desync", "--env-joiner", "FAKE_ONLINE_END=desync", "--env-host", "FAKE_ONLINE_DESYNC_AT=7",
            "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7", "--env-host", "FAKE_ONLINE_QUIT_AT=8", "--env-joiner", "FAKE_ONLINE_QUIT_AT=10")
    code, out, runs = np_pair(root, "td5", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DIVERGE=8", *same)
    check(code == 0, f"np_pair, a desync with equal tables keeps its verdict: exit {code}\n{out}")
    code, out, runs = np_pair(root, "td6", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DIVERGE=8",
                              "--env-host", "FAKE_ONLINE_TABLES=3f24002a", "--env-joiner", "FAKE_ONLINE_TABLES=2b816649")
    check(code == 1 and "costume tables digests differ" in out, f"np_pair, a desync with different tables fails: exit {code}\n{out}")


def test_pair_frame0_mixed(root):
    # Task 6, ruling 14: in a mixed session the frame-0 check leaves out the mixed masks too; in any other session it does not
    big = ("--env-host", "FAKE_ONLINE_DUMP_BYTES=100000", "--env-joiner", "FAKE_ONLINE_DUMP_BYTES=100000")
    dig = tuple(x for side in ("--env-host", "--env-joiner") for x in (side, "FAKE_ONLINE_TABLES=aa", side, "FAKE_ONLINE_LABELS=bb"))
    big = big + dig
    mixed = ("--env-host", "FAKE_ONLINE_SUITS=mixed", "--env-joiner", "FAKE_ONLINE_SUITS=mixed")
    size = "--env-joiner", "FAKE_ONLINE_DUMP0_DIFF=82C5ED19"  # the archive's size word: masked only when mixed
    code, out, runs = np_pair(root, "fm1", *big, *mixed, *size)
    check(code == 0 and "frame-0 .data dumps equal" in out and "mixed masks applied" in out, f"np_pair, mixed, a size word differs: exit {code}\n{out}")
    for state in ("none", "same"):
        env = ("--env-host", f"FAKE_ONLINE_SUITS={state}", "--env-joiner", f"FAKE_ONLINE_SUITS={state}")
        code, out, runs = np_pair(root, "fm2" + state, *big, *env, *size)
        check(code == 1 and "frame-0 .data dumps differ at 82C5ED19" in out, f"np_pair, {state}, a size word differs: exit {code}\n{out}")
    code, out, runs = np_pair(root, "fm3", *big, *size)  # a stand-in with no state word: today's check
    check(code == 1 and "frame-0 .data dumps differ at 82C5ED19" in out, f"np_pair, no state word, a size word differs: exit {code}\n{out}")
    # NOT masked when mixed: a byte just past the word, and any byte elsewhere. A mask of everything would pass these.
    code, out, runs = np_pair(root, "fm4", *big, *mixed, "--env-joiner", "FAKE_ONLINE_DUMP0_DIFF=82C5ED1C")
    check(code == 1 and "frame-0 .data dumps differ at 82C5ED1C" in out, f"np_pair, mixed, past the size word: exit {code}\n{out}")
    code, out, runs = np_pair(root, "fm5", *big, *mixed, "--env-joiner", "FAKE_ONLINE_DUMP0_DIFF=82B8ABCD")
    check(code == 1 and "frame-0 .data dumps differ at 82B8ABCD" in out, f"np_pair, mixed, elsewhere: exit {code}\n{out}")
    # the two copies disagree about the state: never a pass, whatever the dumps say
    code, out, runs = np_pair(root, "fm6", *big, "--env-host", "FAKE_ONLINE_SUITS=mixed", "--env-joiner", "FAKE_ONLINE_SUITS=same")
    check(code == 1 and "the copies disagree about the session's swimsuits: host mixed, joiner same" in out, f"np_pair, states differ: exit {code}\n{out}")


def test_pair_frame0(root):
    # every pair passes DOA4_NP_DUMP=0 to both copies and compares the frame-0 dumps (masks + stash words applied)
    code, out, runs = np_pair(root, "f0ok")
    check(code == 0 and "frame-0 .data dumps equal" in out, f"np_pair, frame-0 dumps equal: exit {code}\n{out}")
    for side in ("host", "joiner"):
        text = open(os.path.join(runs, f"f0ok_{side}", "command.txt")).read()
        check("DOA4_NP_DUMP=0\n" in text, f"np_pair: the {side} gets DOA4_NP_DUMP=0\n{text}")
        check(os.path.exists(os.path.join(runs, f"f0ok_{side}", "ctl", "session", "dumps", "data_000000.bin")),
              f"np_pair: the {side} stand-in wrote its frame-0 dump")
    code, out, runs = np_pair(root, "f0d", "--env-joiner", "FAKE_ONLINE_DUMP0_DIFF=82B8ABCD")
    check(code == 1 and "frame-0 .data dumps differ at 82B8ABCD (block 82B80000)" in out, f"np_pair, a frame-0 difference: exit {code}\n{out}")
    code, out, runs = np_pair(root, "f0m", "--env-joiner", "FAKE_ONLINE_DUMP0_DIFF=82B747DA")
    check(code == 0, f"np_pair, a frame-0 difference inside a sweep mask is not one: exit {code}\n{out}")
    code, out, runs = np_pair(root, "f0s", "--env-joiner", "FAKE_ONLINE_STASH=F800FFF0")
    check(code == 0, f"np_pair, frame-0 stash words with different handles: exit {code}\n{out}")
    code, out, runs = np_pair(root, "f0h", "--env-host", "FAKE_ONLINE_HANDLE_SHIFT=4")
    check(code == 1 and "handle shift -4 in 12 words" in out, f"np_pair, a handle shift is named (joiner - host): exit {code}\n{out}")
    # a caller's own dump list replaces the default; without frame 0 on both sides the check is not made (said so)
    code, out, runs = np_pair(root, "f0n", "--env-host", "DOA4_NP_DUMP=", "--env-joiner", "DOA4_NP_DUMP=",
                              "--env-joiner", "FAKE_ONLINE_DUMP0_DIFF=82B8ABCD")
    check(code == 0 and "frame-0 dump check not made" in out, f"np_pair, dumps turned off by the caller: exit {code}\n{out}")
    # frame 0 asked for on the host only... no: the joiner's list lacks 0 -> the check is not made either (said so)
    # frame 0 asked for on both sides but one copy wrote no dump: a problem (the instrument did not run)
    code, out, runs = np_pair(root, "f0x", "--env-joiner", "FAKE_ONLINE_NO_DUMP=1")
    check(code == 1 and "joiner wrote no frame-0 dump" in out, f"np_pair, the joiner without a frame-0 dump: exit {code}\n{out}")
    # the frame-0 difference fails --expect ok only: a desync pair reports it and keeps its verdict
    # (the desync in the game's shape, Task 15 R-S7: same F, rows 0..F equal, the joiner's later rows differ)
    both = ("--env-host", "FAKE_ONLINE_END=desync", "--env-joiner", "FAKE_ONLINE_END=desync", "--env-host", "FAKE_ONLINE_DESYNC_AT=7",
            "--env-joiner", "FAKE_ONLINE_DESYNC_AT=7", "--env-host", "FAKE_ONLINE_QUIT_AT=8", "--env-joiner", "FAKE_ONLINE_QUIT_AT=10")
    code, out, runs = np_pair(root, "f0ds", "--expect", "desync", *both, "--env-joiner", "FAKE_ONLINE_DIVERGE=8",
                              "--env-joiner", "FAKE_ONLINE_DUMP0_DIFF=82B8ABCD")
    # review M5: a frame-0 difference fails every session expect, not only ok
    check(code == 1 and "frame-0 .data dumps differ at 82B8ABCD" in out, f"np_pair, desync expected, a frame-0 difference fails it: exit {code}\n{out}")
    # and a missing frame-0 dump fails a lost run too
    code, out, runs = np_pair(root, "f0lx", "--expect", "lost", "--kill-joiner-at-frame", "5", "--env-host", "FAKE_ONLINE_END=lost",
                              "--env-host", "FAKE_ONLINE_FRAME_MS=100", "--env-joiner", "FAKE_ONLINE_FRAME_MS=100",
                              "--env-joiner", "FAKE_ONLINE_NO_DUMP=1", quit_at=200)
    check(code == 1 and "joiner wrote no frame-0 dump" in out, f"np_pair, lost run without the joiner's frame-0 dump: exit {code}\n{out}")


def generated_sources(gen):
    """The files generated/default/sources.cmake lists (GENERATED_SOURCES: what the build compiles)."""
    text = open(os.path.join(gen, "sources.cmake"), encoding="utf-8").read()
    return [os.path.join(gen, n) for n in re.findall(r"\$\{CMAKE_CURRENT_LIST_DIR\}/([\w.]+\.cpp)", text)]


def import_users(gen, name):
    """The generated sources the build compiles that mention `name` (an import thunk symbol)."""
    return [p for p in generated_sources(gen) if name in open(p, encoding="utf-8", errors="replace").read()]


def test_no_lazy_handle_export(root):
    # carry c (re-review I4): the "no lazily created handle reaches the guest" argument rests on the game never importing
    # ObOpenObjectByPointer (sdk xboxkrnl_ob.cpp:59-69 writes a GetNativeObject result's handle to the guest). A
    # regeneration that adds the import fails here.
    gen = os.path.join(HERE, "..", "..", "generated", "default")
    files = generated_sources(gen)
    check(len(files) >= 80 and all(os.path.exists(p) for p in files), f"generated sources: {len(files)} listed, all present")
    check(len(import_users(gen, "__imp__ObReferenceObjectByHandle")) >= 1, "generated sources: control, a known Ob import is found")
    users = import_users(gen, "__imp__ObOpenObjectByPointer")
    check(users == [], f"generated sources: no code imports ObOpenObjectByPointer: {users}")
    # the check itself on a fabricated tree: one listed file that calls it, one unlisted file that does too
    fake = os.path.join(root, "gen")
    os.makedirs(fake)
    with open(os.path.join(fake, "sources.cmake"), "w") as f:
        f.write("set(GENERATED_SOURCES\n    ${CMAKE_CURRENT_LIST_DIR}/x_recomp.0.cpp\n    ${CMAKE_CURRENT_LIST_DIR}/x_recomp.1.cpp\n)\n")
    open(os.path.join(fake, "x_recomp.0.cpp"), "w").write("// nothing\n")
    open(os.path.join(fake, "x_recomp.1.cpp"), "w").write("  __imp__ObOpenObjectByPointer(ctx, base);\n")
    check(import_users(fake, "__imp__ObOpenObjectByPointer") == [os.path.join(fake, "x_recomp.1.cpp")],
          "generated sources: a fabricated call is found")


def test_pair_session_refused(root):
    # carry f (S8d): the joiner says yes but stays a lobby (DOA4_NP_TEST_NO_RESTART=1): the host's session ends at frame 0
    # with the "did not start the session" reason and relaunches offline; the joiner never has a session
    code, out, runs = np_pair(root, "rs", "--expect", "refused-session", "--env-joiner", "DOA4_NP_TEST_NO_RESTART=1")
    check(code == 0 and "verdict refused-session" in out, f"np_pair, lobby-only joiner: exit {code}\n{out}")
    check([r[2] for r in pair_pids(runs, "rs", "host")] == ["lobby", "session", "offline"], f"np_pair, refused-session: host pids {pair_pids(runs, 'rs', 'host')}")
    check([r[2] for r in pair_pids(runs, "rs", "joiner")] == ["lobby"], f"np_pair, refused-session: joiner pids {pair_pids(runs, 'rs', 'joiner')}")
    check(leftover_pids(runs, "rs") == [], "np_pair, refused-session: nothing left")
    # the joiner restarts as usual: the session runs and ends with a leave, not the expected end
    code, out, runs = np_pair(root, "rsn", "--expect", "refused-session")
    check(code == 1 and "expected 'internal: the other player's game did not start the session'" in out,
          f"np_pair, refused-session expected but the joiner restarted: exit {code}\n{out}")
    # the joiner stays a lobby but the host's session never notices (it runs its frames and leaves): not the expected end
    code, out, runs = np_pair(root, "rsi", "--expect", "refused-session", "--env-joiner", "DOA4_NP_TEST_NO_RESTART=1",
                              "--env-host", "FAKE_ONLINE_SKIP_PEER_CHECK=1")
    check(code == 1 and "the host copy ended 'left'" in out, f"np_pair, refused-session, the host never saw the refusal: exit {code}\n{out}")
    # the host ends as expected but never relaunches offline
    code, out, runs = np_pair(root, "rso", "--expect", "refused-session", "--env-joiner", "DOA4_NP_TEST_NO_RESTART=1",
                              "--env-host", "FAKE_ONLINE_NO_OFFLINE=1")
    check(code == 1 and "offline relaunch" in out, f"np_pair, refused-session without the host's offline relaunch: exit {code}\n{out}")


# ---------------------------------------------------------------------------------------------------------------------
# Task 7 (DOA4 Online update): np_lag.py, the input-lag matrix's driver and analyser, on synthetic traces.
# ---------------------------------------------------------------------------------------------------------------------
LAG_COLUMNS_T7 = ("frame,t_input_us,t_frame_start_us,t_guest_swap_us,t_host_present_us,guest_swap_index,np_frame,t_np_done_us,"
                  "t_frame_fn_done_us,t_swap_call_us,t_swap_return_us,t_present_call_us,pad_calls_main,pad_calls_other,"
                  "swap_calls_main,swap_calls_other,present_flags,fight_state")
# Task 8 (R56): the GPU thread's marks of the joined present's swap packet, after fight_state
LAG_COLUMNS = LAG_COLUMNS_T7 + (",t_gpu_wait_enter_us,t_vblank_us,t_gpu_wait_wake_us,t_gpu_swap_us,gpu_wait_us,gpu_waits,"
                                "gpu_wait_poll,gpu_wait_ref,gpu_wait_info,gpu_after_wait_packets,gpu_after_wait_sig,gpu_flags")


def lag_trace(path, frames, first_np=3394, break_swap_at=None, negative_at=None, fight=lambda i: 2, gpu=True, early=False,
              present_flags=1):
    """A synthetic lagtrace CSV: `frames` 60 fps frames from np_frame first_np, each with all points (frame start, +0.1 session,
    +0.3 frame fn, +0.5 pad, +9 swap call, +9.2 VdSwap, +9.4 swap return, +9.6 GPU wait entry, +10.5 guest vblank, +10.55 GPU
    wait wake, +10.6 GPU swap packet, +11 Present call, +11.4 return; ms). break_swap_at: that row has no swap index and no
    present (a join miss); negative_at: that row's Present return is before its call; fight(i): row i's fight_state (2, a
    round, by default); gpu=False: Task 7's header, without the GPU-thread columns. early=True: every frame presented early
    (present_before_vblank_wait: gpu_flags 1, the early IssueSwap stamped 0.02 ms after the wait entry, no vblank, no
    wake, the wait's parameters known). present_flags: every presented row's present_flags (1: tearing allowed), an int or
    a function of the row index."""
    lines = [LAG_COLUMNS if gpu else LAG_COLUMNS_T7]
    for i in range(frames):
        t = 1_000_000 + i * 16_667
        swap, call, ret = i + 1, t + 11_000, t + 11_400
        if i == break_swap_at:
            swap, call, ret = 0, None, None
        if i == negative_at:
            ret = call - 50
        v = [i + 1, t + 500, t, t + 9_200, ret, swap, first_np + i, t + 100, t + 300, t + 9_000, t + 9_400, call, 4, 0, 1, 0,
             (present_flags(i) if callable(present_flags) else present_flags) if call else None, fight(i)]
        if gpu and early:
            v += ([t + 9_600, None, None, t + 9_620, 0, 1, 123, 4, 19, 0, 0, 1] if call else [None] * 12)
        elif gpu:
            v += ([t + 9_600, t + 10_500, t + 10_550, t + 10_600, 900, 1, 123, 4, 19, 2, 25728, 0] if call else [None] * 12)
        lines.append(",".join("" if x is None else str(x) for x in v))
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    return path


def test_lag_columns_match_source(root):
    # the analyser's synthetic traces use the game's own header (src/doa4_lagtrace.cpp CsvHeader), read from the source
    src = open(os.path.join(TOOLS, "..", "src", "doa4_lagtrace.cpp")).read()
    m = re.search(r'std::string CsvHeader\(\) \{\s*return ((?:"[^"]*"\s*)+);', src)
    header = "".join(re.findall(r'"([^"]*)"', m.group(1))) if m else None
    check(header == LAG_COLUMNS, f"np_lag: the CSV header in doa4_lagtrace.cpp is LAG_COLUMNS: {header}")
    lag = load("np_lag")
    # every point column is a trace column, except the ones np_lag derives on reading (DERIVED_COLUMNS: the early IssueSwap)
    check(set(lag.POINTS.values()) - set(lag.DERIVED_COLUMNS) <= set(LAG_COLUMNS.split(",")) and lag.DERIVED_COLUMNS == ("t_gpu_early_swap_us",),
          "np_lag: every point column is a trace column (or derived)")


def test_lag_percentile_and_spread(root):
    lag = load("np_lag")
    v = list(range(1, 11))  # 1..10, shuffled order must not matter
    v = v[5:] + v[:5]
    # linear interpolation between closest ranks (numpy's default): NOT nearest-rank (5, 10, 10)
    check(lag.percentile(v, 50) == 5.5, f"np_lag percentile p50 of 1..10 = 5.5: {lag.percentile(v, 50)}")
    check(abs(lag.percentile(v, 95) - 9.55) < 1e-9, f"np_lag percentile p95 of 1..10 = 9.55: {lag.percentile(v, 95)}")
    check(abs(lag.percentile(v, 99) - 9.91) < 1e-9, f"np_lag percentile p99 of 1..10 = 9.91: {lag.percentile(v, 99)}")
    check(lag.percentile([7.0], 99) == 7.0 and lag.percentile([], 50) is None, "np_lag percentile: one value, no value")
    s = lag.summary([3.0, 1.0, 2.0])
    check(s["n"] == 3 and s["median"] == 2.0 and abs(s["p95"] - 2.9) < 1e-9 and abs(s["p99"] - 2.98) < 1e-9, f"np_lag summary: {s}")
    # spread: max - min of the runs' medians, NOT the pooled range or the stdev
    check(lag.spread([10.0, 12.5, 11.0]) == 2.5 and lag.spread([4.0]) == 0 and lag.spread([]) is None and lag.spread([None, 3.0, 5.0]) == 2.0,
          "np_lag spread: max - min of the medians, None ignored")


def test_lag_check(root):
    lag = load("np_lag")
    good = lag_trace(os.path.join(root, "good.csv"), 3700, first_np=3300)
    rows = lag.window_rows(lag.read_trace(good))
    check(len(rows) == 3600 and rows[0]["np_frame"] == 3394 and rows[-1]["np_frame"] == 6993,
          f"np_lag window: np_frame 3394..6993, 3600 rows: {len(rows)} {rows[0]['np_frame'] if rows else None}")
    n, ws, joined, neg = lag.check_trace(rows)
    check((n, ws, joined, neg) == (3600, 3600, 3600, []), f"np_lag check_trace on a whole trace: {(n, ws, joined, len(neg))}")
    # the instrument's check end to end: ok on the good trace; FAILED on one with a removed swap index and a negative time
    bad = lag_trace(os.path.join(root, "bad.csv"), 3700, first_np=3300, break_swap_at=200, negative_at=300)
    runs = []
    for path in (good, bad):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_lag.py"), "check", path], capture_output=True, text=True, timeout=60)
        runs.append((p.returncode, p.stdout + p.stderr))
    check(runs[0][0] == 0 and "check ok" in runs[0][1] and "3600 joined to a host present (100.00% of the frames)" in runs[0][1],
          f"np_lag check, good trace: {runs[0]}")
    check(runs[1][0] == 1 and "check FAILED" in runs[1][1] and "3599 joined" in runs[1][1] and "negative stage times 1" in runs[1][1]
          and "host Present call -> host Present return = -0.050 ms" in runs[1][1], f"np_lag check, broken trace: {runs[1]}")
    # coverage alone fails it: 99 % is the floor, met exactly by 36 misses in 3600 (35 = 99.03 % and 36 = 99.00 % pass,
    # 37 = 98.97 % fails)
    for misses, want in ((35, 0), (36, 0), (37, 1)):
        path = os.path.join(root, f"miss{misses}.csv")
        lag_trace(path, 3700, first_np=3300)
        lines = open(path).read().splitlines()
        for k in range(misses):  # rows 101.. of the window: no swap, no present
            parts = lines[1 + 94 + 100 + k].split(",")
            parts[3:6], parts[11], parts[16] = ["", "", "0"], "", ""
            lines[1 + 94 + 100 + k] = ",".join(parts)
        open(path, "w", newline="\n").write("\n".join(lines) + "\n")
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_lag.py"), "check", path], capture_output=True, text=True, timeout=60)
        check(p.returncode == want, f"np_lag check with {misses} join misses in 3600 frames: exit {p.returncode} (want {want})\n{p.stdout}")


def test_lag_stages(root):
    lag = load("np_lag")
    rows = lag.window_rows(lag.read_trace(lag_trace(os.path.join(root, "t.csv"), 3600)))
    order, offs = lag.measured_order(rows, list(lag.POINTS))
    check(order == ["frame start", "session step done", "frame function done", "pad read", "swap call", "guest VdSwap",
                    "swap return", "GPU wait entry", "guest vblank", "GPU wait wake", "GPU swap packet", "host Present call",
                    "host Present return"], f"np_lag measured order: {order}")
    # Task 8 (R56): the GPU thread's own work on a frame = the PREVIOUS frame's host Present return -> this frame's GPU wait
    # entry (16.667 - 11.4 + 9.6 = 14.867 ms); NOT this frame's own Present return (-1.8) or the previous Present call (15.267)
    gw = lag.gpu_work(rows)
    check(len(gw) == 3599 and all(abs(x - 14.867) < 1e-9 for x in gw), f"np_lag gpu_work = 14.867 ms over 3599 pairs: {gw[:2]} {len(gw)}")
    gw_gap = lag.gpu_work(rows[:100] + rows[101:])  # a missing frame: no pair across the gap (NOT 31.534 ms)
    check(len(gw_gap) == 3597 and all(abs(x - 14.867) < 1e-9 for x in gw_gap), f"np_lag gpu_work over a gap: {len(gw_gap)} {max(gw_gap)}")
    v = lag.stage_values(rows, "GPU wait wake", "GPU swap packet")
    check(len(v) == 3600 and all(abs(x - 0.05) < 1e-9 for x in v), f"np_lag stage GPU wait wake -> GPU swap packet = 0.05 ms: {v[:2]}")
    # a Task 7 trace (no GPU-thread columns) still analyses: the GPU points are left out, and there is no GPU work
    t7 = lag.window_rows(lag.read_trace(lag_trace(os.path.join(root, "t7.csv"), 3600, gpu=False)))
    order7, _ = lag.measured_order(t7, list(lag.POINTS))
    check(order7 == ["frame start", "session step done", "frame function done", "pad read", "swap call", "guest VdSwap",
                     "swap return", "host Present call", "host Present return"] and lag.gpu_work(t7) == [],
          f"np_lag on a Task 7 trace: {order7} {lag.gpu_work(t7)[:2]}")
    # the order follows the data, not the list: a trace whose pad read comes after the swap call puts it there
    late = os.path.join(root, "late.csv")
    lines = open(lag_trace(late, 3600)).read().splitlines()
    out = [lines[0]]
    for line in lines[1:]:
        p = line.split(",")
        p[1] = str(int(p[2]) + 9_100)  # pad read 9.1 ms after the frame start: between swap call (9.0) and VdSwap (9.2)
        out.append(",".join(p))
    open(late, "w", newline="\n").write("\n".join(out) + "\n")
    order2, _ = lag.measured_order(lag.window_rows(lag.read_trace(late)), list(lag.POINTS))
    check(order2.index("pad read") == order2.index("swap call") + 1, f"np_lag measured order follows the data: {order2}")
    vals = lag.stage_values(rows, "pad read", "host Present return")
    check(len(vals) == 3600 and all(abs(x - 10.9) < 1e-9 for x in vals), f"np_lag stage pad read -> Present return = 10.9 ms: {vals[:2]}")
    tail = lag.loop_tail(rows)
    check(len(tail) == 3599 and all(abs(x - 7.267) < 1e-9 for x in tail), f"np_lag loop tail = 16.667 - 9.4 ms: {tail[:2]}")
    check(abs(lag.fps(rows) - 1e6 / 16_667) < 1e-6, f"np_lag fps: {lag.fps(rows)}")


def test_lag_presentmon(root):
    lag = load("np_lag")
    freq = 10_000_000
    pm = os.path.join(root, "pm.csv")
    # PresentMon --v1_metrics --qpc_time columns (QPCTime in ticks); two processes; one row 0.3 ms off, one 2 ms off (no join),
    # and a decoy row 0.6 ms after the first that is NOT the nearest
    rows_pm = ["Application,ProcessID,SwapChainAddress,Runtime,SyncInterval,PresentFlags,AllowsTearing,PresentMode,Dropped,QPCTime,"
               "msInPresentAPI,msBetweenPresents,msUntilRenderComplete,msUntilDisplayed,msBetweenDisplayChange"]

    def pm_row(pid, t_us, until, between, mode="Hardware: Independent Flip", tear=1, dropped=0):
        return f"dead_or_alive_4.exe,{pid},0x1,DXGI,0,576,{tear},{mode},{dropped},{int(t_us * freq // 1_000_000)},0.2,16.7,1.0,{until},{between}"
    rows_pm.append(pm_row(4242, 1_011_300, 5.0, 16.7))   # 0.3 ms after the first frame's Present call (1_011_000)
    rows_pm.append(pm_row(4242, 1_011_900, 9.0, 16.7))   # decoy, 0.9 ms after
    rows_pm.append(pm_row(4242, 1_029_667, 4.0, 16.6))   # the second frame's call exactly (1_027_667) + 2 ms: no join
    rows_pm.append(pm_row(999, 1_044_334, 3.0, 16.7, mode="Composed: Flip"))  # another process at the third call: ignored
    rows_pm.append(pm_row(4242, 1_044_334, 0, 16.7, dropped=1))  # the third frame's call, not displayed
    open(pm, "w", newline="\n").write("\n".join(rows_pm) + "\n")
    got = lag.read_presentmon(pm, 4242, freq)
    check(len(got) == 4 and all(g["mode"] == "Hardware: Independent Flip" for g in got), f"np_lag read_presentmon: pid filter: {got}")
    check(abs(got[0]["t_us"] - 1_011_300) < 1e-6, f"np_lag read_presentmon: QPC ticks to us: {got[0]['t_us']}")
    rows = lag.window_rows(lag.read_trace(lag_trace(os.path.join(root, "t.csv"), 3)))
    joined, dts = lag.join_presentmon(rows, got)
    check(joined == 2 and sorted(round(d) for d in dts) == [0, 300], f"np_lag join_presentmon: 2 joined (0.3 ms and 0): {joined} {dts}")
    check(rows[0]["displayed_us"] == 1_011_000 + 5_000, f"np_lag join: the nearest row (5.0 ms), NOT the decoy (9.0): {rows[0]['displayed_us']}")
    check(rows[1]["displayed_us"] is None, "np_lag join: a row 2 ms off is not joined")
    check(rows[2]["displayed_us"] is None, "np_lag join: a joined row that was not displayed has no display time")
    bad = os.path.join(root, "pm_bad.csv")
    open(bad, "w").write("Application,ProcessID\nx,1\n")
    try:
        lag.read_presentmon(bad, 1, freq)
        check(False, "np_lag read_presentmon: a capture without PresentMode raises")
    except ValueError:
        check(True, "np_lag read_presentmon: a capture without PresentMode raises")


def test_lag_run_rules(root):
    lag = load("np_lag")
    # the run label: a foreign dead_or_alive_4.exe or any deadlock/RocketLeague process makes the run "shared"
    samples = [(0, {"dead_or_alive_4.exe": {10, 11}, "deadlock.exe": set(), "rocketleague.exe": set()})]
    check(lag.label_run(samples, {10, 11})[0] == "clean", "np_lag label: only the run's own games: clean")
    check(lag.label_run(samples, {10})[0] == "shared", "np_lag label: a game the run did not start: shared")
    samples2 = [(0, {"dead_or_alive_4.exe": {10}, "deadlock.exe": set(), "rocketleague.exe": {77}})]
    lab, seen = lag.label_run(samples2, {10})
    check(lab == "shared" and any("rocketleague.exe pid 77" in s for s in seen), f"np_lag label: RocketLeague seen: {lab} {seen}")
    # refusals before anything starts
    snap = os.path.join(root, "snap")
    os.makedirs(snap)
    for f in lag.SNAPSHOT_FILES:
        open(os.path.join(snap, f), "w").write("x")
    for extra, needle in ((["--mode", "borderless", "--kind", "pair", "--affinity", "0x3"], "only the joiner"),
                          # Task 11: exclusive's own keys are mode keys too
                          (["--mode", "exclusive", "--kind", "offline", "--set", "fullscreen_exclusive=false"], "already set"),
                          # Task 9b --set: a mode key, a malformed item, a key twice
                          (["--mode", "borderless", "--kind", "offline", "--set", "fullscreen=false"], "already set"),
                          (["--mode", "windowed", "--kind", "offline", "--set", "present_vsync"], "not KEY=VALUE"),
                          (["--mode", "windowed", "--kind", "offline", "--set", "Present_Vsync=true"], "not KEY=VALUE"),
                          (["--mode", "windowed", "--kind", "offline", "--set", "audio_mute=false"], "already set"),
                          (["--mode", "windowed", "--kind", "offline", "--set", "present_vsync=true", "--set",
                            "present_vsync=false"], "already set"),
                          # Task 9b review M4: a value with a newline (a smuggled second toml line), a space, a wrong-case
                          # boolean
                          (["--mode", "windowed", "--kind", "offline", "--set", "present_vsync=true\nfullscreen=true"],
                           "control"),
                          (["--mode", "windowed", "--kind", "offline", "--set", "x_y=a b"], "a space"),
                          (["--mode", "windowed", "--kind", "offline", "--set", "present_vsync=True"], "lower case"),
                          (["--mode", "windowed", "--kind", "offline", "--set", "present_vsync=yes"], "lower case")):
        p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_lag.py"), "run", "c", "--bin", snap, "--out",
                            os.path.join(root, "out"), *extra], capture_output=True, text=True, timeout=60)
        check(p.returncode != 0 and needle in p.stderr and not os.path.exists(os.path.join(root, "out", "lag")),
              f"np_lag run refuses {extra}: exit {p.returncode} {p.stderr}")
    # the settings file of a run: audio muted and the mode's key
    text, sha = lag.make_bin(snap, os.path.join(root, "bin_b"), lag.MODE_KEYS["borderless"])
    on_disk = open(os.path.join(root, "bin_b", "dead_or_alive_4.toml"), "rb").read()
    check(on_disk == b"audio_mute = true\nfullscreen = true\n" and sha == hashlib.sha256(on_disk).hexdigest(),
          f"np_lag make_bin: the toml {on_disk!r}")
    check(lag.MODE_KEYS["windowed"] == {"fullscreen": "false"}, "np_lag: windowed is fullscreen = false")
    # Task 11: exclusive writes fullscreen = true AND fullscreen_exclusive = true (exclusive is a sub-mode of fullscreen,
    # sdk window.cpp: fullscreen_exclusive alone leaves the window windowed); windowed and borderless write neither
    # fullscreen_exclusive nor present_vsync (the game's defaults: off)
    text_x, sha_x = lag.make_bin(snap, os.path.join(root, "bin_x"), lag.MODE_KEYS["exclusive"] or {})
    on_disk_x = open(os.path.join(root, "bin_x", "dead_or_alive_4.toml"), "rb").read()
    check(on_disk_x == b"audio_mute = true\nfullscreen = true\nfullscreen_exclusive = true\n" and
          sha_x == hashlib.sha256(on_disk_x).hexdigest(), f"np_lag make_bin exclusive: the toml {on_disk_x!r}")
    for mode in ("windowed", "borderless"):
        _, _ = lag.make_bin(snap, os.path.join(root, f"bin_d_{mode}"), lag.MODE_KEYS[mode])
        d = open(os.path.join(root, f"bin_d_{mode}", "dead_or_alive_4.toml"), "rb").read()
        check(b"fullscreen_exclusive" not in d and b"present_vsync" not in d and d.startswith(b"audio_mute = true\nfullscreen = "),
              f"np_lag make_bin {mode}: neither fullscreen_exclusive nor present_vsync: {d!r}")
    # Task 9b --set: the measured game's toml gets the mode's key, then each --set line as written, in order
    keys = lag.run_keys(lag.MODE_KEYS["borderless"], ["present_vsync=true", "x_y=2"])
    check(list(keys.items()) == [("fullscreen", "true"), ("present_vsync", "true"), ("x_y", "2")], f"np_lag run_keys: {keys}")
    check(lag.MODE_KEYS["borderless"] == {"fullscreen": "true"}, "np_lag run_keys: the mode's keys are not changed")
    text2, sha2 = lag.make_bin(snap, os.path.join(root, "bin_v"), keys)
    on_disk2 = open(os.path.join(root, "bin_v", "dead_or_alive_4.toml"), "rb").read()
    check(on_disk2 == b"audio_mute = true\nfullscreen = true\npresent_vsync = true\nx_y = 2\n" and
          sha2 == hashlib.sha256(on_disk2).hexdigest(), f"np_lag make_bin with --set: the toml {on_disk2!r}")
    check(lag.run_keys(lag.MODE_KEYS["windowed"], []) == {"fullscreen": "false"}, "np_lag run_keys: no --set, the mode's keys")
    # a session run's environment: the trace into its folder; --fix none adds DOA4_NP_FIX=none, nothing without it
    check(lag.session_env("L") == ["DOA4_LAG_TRACE=1", "DOA4_LAG_DIR=L"], f"np_lag session_env: {lag.session_env('L')}")
    check(lag.session_env("L", "none") == ["DOA4_LAG_TRACE=1", "DOA4_LAG_DIR=L", "DOA4_NP_FIX=none"],
          f"np_lag session_env with --fix none: {lag.session_env('L', 'none')}")


def test_lag_run_bin_dir(root):
    # Task 11 (R94): --bin-dir DIR runs the measured game from one fixed exe folder (whose Windows Firewall prompt was
    # answered once) instead of a fresh bin_<run> copy per run. DIR must hold the snapshot's own files, byte for byte
    # (else refused: a different build); its toml is rewritten for each run; a pair is refused (two exe folders).
    # Excluded wrong versions: no identity check (a stale exe in DIR runs), the toml left from the previous run, a
    # bin_<run> copy made anyway.
    lag = load("np_lag")
    snap = os.path.join(root, "snap")
    os.makedirs(snap)
    for f in lag.SNAPSHOT_FILES:
        open(os.path.join(snap, f), "w").write("x" + f)
    fixed = os.path.join(root, "fixed")
    os.makedirs(fixed)
    for f in lag.SNAPSHOT_FILES:
        open(os.path.join(fixed, f), "w").write("x" + f)
    open(os.path.join(fixed, "dead_or_alive_4.toml"), "w", newline="\n").write("audio_mute = true\nfullscreen = false\n")
    launched = []

    class FakeSubprocess:
        def __getattr__(self, name):
            return getattr(subprocess, name)

        def run(self, cmd, *args, **kwargs):
            launched.append(cmd)
            return subprocess.CompletedProcess(cmd, 0)

    def code_of(argv):
        try:
            return lag.main(argv)
        except SystemExit as e:
            return f"exit {e.code}"
        except Exception as e:  # a traceback is a result here (M3), returned so the later checks still run
            return e

    real = (lag.tasklist_pids, lag.udp7200_lines, lag.subprocess)
    lag.tasklist_pids = lambda: {}
    lag.udp7200_lines = lambda: []
    lag.subprocess = FakeSubprocess()
    out = os.path.join(root, "out")
    try:
        code = code_of(["run", "vb", "--mode", "borderless", "--kind", "offline", "--repeats", "1", "--bin", snap,
                        "--out", out, "--set", "present_vsync=true", "--bin-dir", fixed])
        toml = open(os.path.join(fixed, "dead_or_alive_4.toml"), "rb").read()
        exe_args = [c for cmd in launched for c in cmd if str(c).endswith("dead_or_alive_4.exe")]
        # the identity check: a DIR whose exe differs from the snapshot's is refused before anything starts
        open(os.path.join(fixed, "dead_or_alive_4.exe"), "w").write("other build")
        n_before = len(launched)
        code_diff = code_of(["run", "vc", "--mode", "borderless", "--kind", "offline", "--repeats", "1", "--bin", snap,
                             "--out", out, "--bin-dir", fixed])
        n_after_diff = len(launched)
        code_pair = code_of(["run", "vp", "--mode", "borderless", "--kind", "pair", "--repeats", "1", "--bin", snap,
                             "--out", out, "--bin-dir", fixed])
        # Task 11 review M3: a snapshot file missing from --bin is a clean refusal (exit with a message), not a traceback.
        # DIR is put back to the snapshot's files first, so the missing file is the only difference
        for f in lag.SNAPSHOT_FILES:
            open(os.path.join(fixed, f), "w").write("x" + f)
        snap2 = os.path.join(root, "snap2")
        os.makedirs(snap2)
        for f in lag.SNAPSHOT_FILES[:-1]:
            open(os.path.join(snap2, f), "w").write("x" + f)
        code_missing = code_of(["run", "vm", "--mode", "borderless", "--kind", "offline", "--repeats", "1", "--bin", snap2,
                                "--out", out, "--bin-dir", fixed])
        # ... and DIR changed in the middle of a batch: the second run is refused before its lag folder is made
        for f in lag.SNAPSHOT_FILES:
            open(os.path.join(fixed, f), "w").write("x" + f)
        launched_before = len(launched)

        class ChangingSubprocess(FakeSubprocess):
            def run(self, cmd, *args, **kwargs):
                launched.append(cmd)
                open(os.path.join(fixed, "dead_or_alive_4.exe"), "w").write("rebuilt during the batch")
                return subprocess.CompletedProcess(cmd, 0)
        lag.subprocess = ChangingSubprocess()
        code_mid = code_of(["run", "vq", "--mode", "borderless", "--kind", "offline", "--repeats", "2", "--bin", snap,
                            "--out", out, "--bin-dir", fixed])
    finally:
        lag.tasklist_pids, lag.udp7200_lines, lag.subprocess = real
    check(code == 0 and toml == b"audio_mute = true\nfullscreen = true\npresent_vsync = true\n",
          f"np_lag --bin-dir: the run's toml rewritten in DIR: {code} {toml!r}")
    check(exe_args == [os.path.join(fixed, "dead_or_alive_4.exe")] and not os.path.exists(os.path.join(out, "bin_vb_r1")),
          f"np_lag --bin-dir: the game runs from DIR, no bin_<run> copy: {exe_args}")
    meta = open(os.path.join(out, "vb_r1_meta.txt")).read() if os.path.exists(os.path.join(out, "vb_r1_meta.txt")) else ""
    check(f"bin_dir {fixed}" in meta, f"np_lag --bin-dir: the meta names DIR: {meta}")
    check(isinstance(code_diff, str) and n_after_diff == n_before and not os.path.exists(os.path.join(out, "lag", "vc_r1")),
          f"np_lag --bin-dir: a DIR with another build's exe is refused before anything starts: {code_diff}")
    check(isinstance(code_pair, str) and "pair" in code_pair, f"np_lag --bin-dir: refused for a pair: {code_pair}")
    check(isinstance(code_missing, str) and "missing from" in code_missing and not os.path.exists(os.path.join(out, "lag", "vm_r1")),
          f"np_lag --bin-dir: a snapshot file missing from --bin is a clean refusal: {code_missing}")
    check(isinstance(code_mid, str) and len(launched) == launched_before + 1 and os.path.isdir(os.path.join(out, "lag", "vq_r1"))
          and not os.path.exists(os.path.join(out, "lag", "vq_r2")),
          f"np_lag --bin-dir: DIR changed mid-batch, the next run refused before its lag folder: {code_mid} "
          f"{os.listdir(os.path.join(out, 'lag')) if os.path.isdir(os.path.join(out, 'lag')) else []}")


def test_lag_run_set_reaches_toml(root):
    # Task 9b review I3: cmd_run itself, with the busy check, the process sampler and the launch stubbed: a --set line is
    # in the measured game's toml (offline: the game; pair: the host) and NOT in a pair joiner's. Excluded wrong
    # versions: run_keys' result discarded (the line validated, then dropped), the joiner given the --set keys.
    lag = load("np_lag")
    snap = os.path.join(root, "snap")
    os.makedirs(snap)
    for f in lag.SNAPSHOT_FILES:
        open(os.path.join(snap, f), "w").write("x")
    launched = []

    class FakeSubprocess:
        def __getattr__(self, name):
            return getattr(subprocess, name)

        def run(self, cmd, *args, **kwargs):  # the game launch (np_run / np_pair): nothing is started
            launched.append(cmd)
            return subprocess.CompletedProcess(cmd, 0)

    real = (lag.tasklist_pids, lag.udp7200_lines, lag.subprocess)
    lag.tasklist_pids = lambda: {}
    lag.udp7200_lines = lambda: []
    lag.subprocess = FakeSubprocess()
    try:
        out = os.path.join(root, "out")
        code_off = lag.main(["run", "vs", "--mode", "borderless", "--kind", "offline", "--repeats", "1", "--bin", snap,
                             "--out", out, "--set", "present_vsync=true"])
        code_pair = lag.main(["run", "pv", "--mode", "borderless", "--kind", "pair", "--repeats", "1", "--bin", snap,
                              "--out", out, "--set", "present_vsync=true"])
        # Task 11: --mode exclusive runs (no longer refused); a pair's host is exclusive, its joiner windowed. A refusal is
        # sys.exit: caught here so it fails these checks instead of ending the suite (SystemExit is not an Exception)
        def code_of(argv):
            try:
                return lag.main(argv)
            except SystemExit as e:
                return f"exit {e.code}"
        code_xo = code_of(["run", "xo", "--mode", "exclusive", "--kind", "offline", "--repeats", "1", "--bin", snap,
                           "--out", out])
        code_xp = code_of(["run", "xp", "--mode", "exclusive", "--kind", "pair", "--repeats", "1", "--bin", snap,
                           "--out", out])
    finally:
        lag.tasklist_pids, lag.udp7200_lines, lag.subprocess = real
    check(code_off == 0 and code_pair == 0 and code_xo == 0 and code_xp == 0 and len(launched) == 4,
          f"np_lag cmd_run (stubbed): {code_off} {code_pair} {code_xo} {code_xp} {launched}")
    rd = lambda p: open(p, "rb").read() if os.path.exists(p) else b""
    xo = rd(os.path.join(out, "bin_xo_r1", "dead_or_alive_4.toml"))
    xh = rd(os.path.join(out, "bin_xp_r1_host", "dead_or_alive_4.toml"))
    xj = rd(os.path.join(out, "bin_xp_r1_joiner", "dead_or_alive_4.toml"))
    check(xo == b"audio_mute = true\nfullscreen = true\nfullscreen_exclusive = true\n", f"np_lag offline exclusive: the game's toml {xo!r}")
    check(xh == b"audio_mute = true\nfullscreen = true\nfullscreen_exclusive = true\n", f"np_lag pair exclusive: the host's toml {xh!r}")
    check(xj == b"audio_mute = true\nfullscreen = false\n", f"np_lag pair exclusive: the joiner stays windowed {xj!r}")
    game = open(os.path.join(out, "bin_vs_r1", "dead_or_alive_4.toml"), "rb").read()
    host = open(os.path.join(out, "bin_pv_r1_host", "dead_or_alive_4.toml"), "rb").read()
    joiner = open(os.path.join(out, "bin_pv_r1_joiner", "dead_or_alive_4.toml"), "rb").read()
    check(game == b"audio_mute = true\nfullscreen = true\npresent_vsync = true\n", f"np_lag offline --set: the game's toml {game!r}")
    check(host == b"audio_mute = true\nfullscreen = true\npresent_vsync = true\n", f"np_lag pair --set: the host's toml {host!r}")
    check(joiner == b"audio_mute = true\nfullscreen = false\n", f"np_lag pair --set: NOT in the joiner's toml {joiner!r}")
    meta = open(os.path.join(out, "vs_r1_meta.txt")).read()
    check("present_vsync = true" in meta, f"np_lag offline --set: the meta's toml line names it: {meta}")


def test_lag_present_call_note(root):
    # Task 9b review M3: the Present stage's note says which sync interval the presents used, from present_flags bit 2
    lag = load("np_lag")
    off = lag.present_call_note([{"present_flags": 1}, {"present_flags": 1}, {"present_flags": None}])
    on = lag.present_call_note([{"present_flags": 5}, {"present_flags": 5}])
    mixed = lag.present_call_note([{"present_flags": 1}, {"present_flags": 5}, {"present_flags": 7}])
    none = lag.present_call_note([{"present_flags": None}])
    check("sync interval 0" in off and "sync interval 1" not in off, f"np_lag present note, vsync off: {off}")
    check("sync interval 1 on every present" in on, f"np_lag present note, vsync on: {on}")
    check("sync interval 1 on 2 of 3 presents" in mixed, f"np_lag present note, mixed: {mixed}")
    check("unknown" in none, f"np_lag present note, no presents: {none}")
    check(lag.PRESENT_FLAG_INTERVAL1 == 4, "np_lag: present_flags bit 2 is the interval-1 bit (sdk pace_stats.h)")


def test_lag_exclusive_frames(root):
    # Task 11 (R69, Task 9 review I1/M8): present_flags bit 1 = presented in DXGI exclusive fullscreen (sdk
    # include/rex/pace_stats.h:61-63 LagPresentMark::flags; d3d12_presenter.cpp mark.flags ... (exclusive ? 2u : 0u)).
    # Fixture flags 1, 3, 7, 2, 5, None: bit 1 is set in 3, 7 and 2 -> 3. Excluded wrong versions: flags == 2 (1), bit 2
    # (7, 5 -> 2), bit 0 (1, 3, 7, 5 -> 4), counting the None row.
    lag = load("np_lag")
    rows = [{"present_flags": f} for f in (1, 3, 7, 2, 5, None)]
    check(lag.exclusive_frames(rows) == 3, f"np_lag exclusive_frames: {lag.exclusive_frames(rows)}")
    check(lag.PRESENT_FLAG_EXCLUSIVE == 2, "np_lag: present_flags bit 1 is the exclusive bit (sdk pace_stats.h)")
    # analyse: the run line counts the exclusive frames; an exclusive-mode run with bit 1 unset on most of its frames is
    # labelled as no exclusive measurement; a borderless run with 0 is not (it never asked for exclusive)
    out = os.path.join(root, "out")
    for name, pid, mode, flags in (("xa", 101, "exclusive", 3), ("xb", 202, "exclusive", 1), ("xc", 303, "borderless", 1),
                                   ("xd", 304, "exclusive", lambda i: 3 if i < 1000 else 1)):
        os.makedirs(os.path.join(out, "runs", name))
        os.makedirs(os.path.join(out, "lag", name))
        open(os.path.join(out, "runs", name, "pid.txt"), "w").write(str(pid))
        open(os.path.join(out, "runs", name, "game.log"), "w").write("x\n")
        lag_trace(os.path.join(out, "lag", name, f"lagtrace_{pid}.csv"), 3600, present_flags=flags)
        open(os.path.join(out, f"{name}_meta.txt"), "w").write(f"config c{name}\nrun {name}\nmode {mode}\nkind offline\nlabel clean\nexit 0\n")
    with contextlib.redirect_stdout(io.StringIO()):
        lag.analyse(out, None, 3394, 3600)
    text = open(os.path.join(out, "analysis.md")).read()
    run_line = lambda name: next((l for l in text.splitlines() if l.startswith(f"- {name}:")), "")
    check("presented exclusive 3600 of 3600 frames (present_flags bit 1)" in run_line("xa") and
          "NOT an exclusive measurement" not in run_line("xa"), f"np_lag analyse exclusive run: {run_line('xa')}")
    check("presented exclusive 0 of 3600 frames (present_flags bit 1)" in run_line("xb") and
          "NOT an exclusive measurement" in run_line("xb"), f"np_lag analyse exclusive run without bit 1: {run_line('xb')}")
    check("presented exclusive 0 of 3600 frames" in run_line("xc") and "NOT an exclusive measurement" not in run_line("xc"),
          f"np_lag analyse borderless run: {run_line('xc')}")
    # Task 11 review M2: "most frames" is a majority, not "any": 1000 of 3600 exclusive is still NOT an exclusive
    # measurement (excluded wrong version: exclusive == 0)
    check("presented exclusive 1000 of 3600 frames (present_flags bit 1)" in run_line("xd") and
          "NOT an exclusive measurement" in run_line("xd"), f"np_lag analyse exclusive run with bit 1 on 1000 frames: {run_line('xd')}")
    # Task 11 review I1: such a run is left out of the pooled rows of its configuration, with a line saying so. One
    # configuration "cx" holds ya (bit 1 on every frame) and yb (on none): the pooled stages hold ya only (one per-run median,
    # NOT "a / b"), and yb is named as left out
    out2 = os.path.join(root, "out2")
    for name, pid, flags in (("ya", 401, 3), ("yb", 402, 1)):
        os.makedirs(os.path.join(out2, "runs", name))
        os.makedirs(os.path.join(out2, "lag", name))
        open(os.path.join(out2, "runs", name, "pid.txt"), "w").write(str(pid))
        open(os.path.join(out2, "runs", name, "game.log"), "w").write("x\n")
        lag_trace(os.path.join(out2, "lag", name, f"lagtrace_{pid}.csv"), 3600, present_flags=flags)
        open(os.path.join(out2, f"{name}_meta.txt"), "w").write(f"config cx\nrun {name}\nmode exclusive\nkind offline\nlabel clean\nexit 0\n")
    with contextlib.redirect_stdout(io.StringIO()):
        lag.analyse(out2, None, 3394, 3600)
    text2 = open(os.path.join(out2, "analysis.md")).read()
    total = next((l for l in text2.splitlines() if l.startswith("| TOTAL pad read -> host Present return |")), "")
    per_run = total.split("|")[5].strip() if total.count("|") > 6 else ""
    check(per_run != "" and "/" not in per_run, f"np_lag analyse: the pooled row holds the exclusive run only: {total}")
    check(any("yb" in l and "left out of the pooled rows" in l for l in text2.splitlines()),
          f"np_lag analyse: the run without bit 1 is named as left out: {[l for l in text2.splitlines() if 'yb' in l]}")


def test_lag_display_by_mode(root):
    # Task 7 fix round 1 (R53, review I2): the display stage and the total to the screen are reported per PresentMode (each run
    # by its majority mode), never pooled across modes. Run a: independent flip, 1.0 ms from the Present call to the screen;
    # run b: composed, 11.0 ms. The trace's Present return is 0.4 ms after the call, so the display stage is 0.6 / 10.6 ms.
    lag = load("np_lag")
    out = os.path.join(root, "out")
    freq = 10_000_000
    pm_lines = ["Application,ProcessID,SwapChainAddress,Runtime,SyncInterval,PresentFlags,Dropped,TimeInSeconds,msInPresentAPI,"
                "msBetweenPresents,AllowsTearing,PresentMode,msUntilRenderComplete,msUntilDisplayed,msBetweenDisplayChange,QPCTime"]
    for name, pid, mode, tear, until in (("ra", 101, "Hardware Composed: Independent Flip", 1, 1.0), ("rb", 202, "Composed: Flip", 0, 11.0)):
        os.makedirs(os.path.join(out, "runs", name))
        os.makedirs(os.path.join(out, "lag", name))
        open(os.path.join(out, "runs", name, "pid.txt"), "w").write(str(pid))
        open(os.path.join(out, "runs", name, "game.log"), "w").write(f"[doa4][LAG] lagtrace on: x (QPC frequency {freq} Hz)\n")
        lag_trace(os.path.join(out, "lag", name, f"lagtrace_{pid}.csv"), 3600)
        open(os.path.join(out, f"{name}_meta.txt"), "w").write(f"config c\nrun {name}\nmode windowed\nkind offline\nlabel clean\nexit 0\n")
        for i in range(3600):
            call_us = 1_000_000 + i * 16_667 + 11_000
            pm_lines.append(f"dead_or_alive_4.exe,{pid},0x1,DXGI,0,512,0,0,0.1,16.7,{tear},{mode},0.5,{until},16.67,{call_us * 10}")
    pm = os.path.join(root, "pm.csv")
    open(pm, "w").write("\n".join(pm_lines) + "\n")
    with contextlib.redirect_stdout(io.StringIO()):
        lag.analyse(out, pm, 3394, 3600)
    text = open(os.path.join(out, "analysis.md")).read()
    rows = {l.split("|")[1].strip(): l.split("|")[2].strip() for l in text.splitlines() if l.startswith("| ") and "->" in l}
    check(rows.get("host Present return -> displayed [Hardware Composed: Independent Flip]") == "0.60" and
          rows.get("host Present return -> displayed [Composed: Flip]") == "10.60",
          f"np_lag analyse: a display row per PresentMode (0.60 and 10.60): {rows}")
    check(rows.get("TOTAL pad read -> displayed [Hardware Composed: Independent Flip]") == "11.50" and
          rows.get("TOTAL pad read -> displayed [Composed: Flip]") == "21.50",
          f"np_lag analyse: the total to the screen per PresentMode (11.50 and 21.50): {rows}")
    check(not any(k.startswith(("host Present return -> displayed", "TOTAL pad read -> displayed")) and "[" not in k for k in rows),
          f"np_lag analyse: NO display row pooled across modes: {[k for k in rows if 'displayed' in k]}")
    check(rows.get("pad read -> swap call") == "8.50", f"np_lag analyse: the game-side stages stay pooled: {rows.get('pad read -> swap call')}")
    check(rows.get("host Present return (previous frame) -> GPU wait entry") == "14.87",
          f"np_lag analyse: the GPU thread's own work row (Task 8): {rows.get('host Present return (previous frame) -> GPU wait entry')}")


def test_lag_call_agreement(root):
    # Task 11 review I2 (R99): per joined present, the trace's record of the call (present_flags bit 2: sync interval 1;
    # bits 0-2: the tearing flag passed only when the swap chain allows tearing, not exclusive, not vsync; sdk
    # present_choice.h) against PresentMon's SyncInterval and PresentFlags & 0x200 (DXGI_PRESENT_ALLOW_TEARING).
    # Rows: (trace flags, PresentMon SyncInterval, PresentFlags) -> sync agrees?, tearing agrees?
    #   (5, 1, 4) yes, yes;  (5, 0, 4) NO, yes;  (1, 0, 516) yes, yes;  (1, 0, 4) yes, NO;  (3, 0, 4) yes, yes;
    #   (5, no PresentMon row) not counted. -> sync 4 of 5, tearing 4 of 5.
    # Excluded wrong versions: bit 1 for the interval (sync 3 of 5: rows 1, 2 and 5 flip), bit 0 alone for the tearing
    # flag (tearing 1 of 5), counting the unjoined row (n 6).
    lag = load("np_lag")
    rows = [{"present_flags": 5, "pm": {"sync": 1, "present_flags": 4}},
            {"present_flags": 5, "pm": {"sync": 0, "present_flags": 4}},
            {"present_flags": 1, "pm": {"sync": 0, "present_flags": 516}},
            {"present_flags": 1, "pm": {"sync": 0, "present_flags": 4}},
            {"present_flags": 3, "pm": {"sync": 0, "present_flags": 4}},
            {"present_flags": 5, "pm": None}]
    got = lag.call_agreement(rows)
    check(got == (4, 4, 5), f"np_lag call_agreement (sync agree, tearing agree, n): {got}")
    # analyse: run "va" (present_vsync on: trace flags 5) whose PresentMon rows say SyncInterval 1 agrees; run "vd" with
    # the same trace whose PresentMon rows say 0 (the platform's flip) is worded as the platform's, not as a defect
    out = os.path.join(root, "out")
    freq = 10_000_000
    pm_lines = ["Application,ProcessID,SwapChainAddress,Runtime,SyncInterval,PresentFlags,Dropped,TimeInSeconds,msInPresentAPI,"
                "msBetweenPresents,AllowsTearing,PresentMode,msUntilRenderComplete,msUntilDisplayed,msBetweenDisplayChange,QPCTime"]
    for name, pid, sync in (("va", 501, 1), ("vd", 502, 0)):
        os.makedirs(os.path.join(out, "runs", name))
        os.makedirs(os.path.join(out, "lag", name))
        open(os.path.join(out, "runs", name, "pid.txt"), "w").write(str(pid))
        open(os.path.join(out, "runs", name, "game.log"), "w").write(f"[doa4][LAG] lagtrace on: x (QPC frequency {freq} Hz)\n")
        lag_trace(os.path.join(out, "lag", name, f"lagtrace_{pid}.csv"), 3600, present_flags=5)
        open(os.path.join(out, f"{name}_meta.txt"), "w").write(f"config c{name}\nrun {name}\nmode borderless\nkind offline\nlabel clean\nexit 0\n")
        for i in range(3600):
            call_us = 1_000_000 + i * 16_667 + 11_000
            pm_lines.append(f"dead_or_alive_4.exe,{pid},0x1,DXGI,{sync},4,0,0,0.1,16.7,0,Hardware Composed: Independent Flip,"
                            f"0.5,1.0,16.67,{call_us * 10}")
    pm = os.path.join(root, "pm.csv")
    open(pm, "w").write("\n".join(pm_lines) + "\n")
    with contextlib.redirect_stdout(io.StringIO()):
        lag.analyse(out, pm, 3394, 3600)
    text = open(os.path.join(out, "analysis.md")).read()
    pm_line = lambda pid: next((l for l in text.splitlines() if l.startswith("  - PresentMon:") and f"pid {pid}" in l), "")
    check("SyncInterval agree 3600 of 3600" in pm_line(501) and "tearing flag agree 3600 of 3600" in pm_line(501) and
          "the platform presented differently" not in pm_line(501), f"np_lag analyse: the agreeing run: {pm_line(501)}")
    check("SyncInterval agree 0 of 3600" in pm_line(502) and "the platform presented differently (PresentMon's SyncInterval "
          "is the kernel flip interval; e.g. VRR)" in pm_line(502), f"np_lag analyse: the disagreeing run: {pm_line(502)}")


def test_lag_early_frames(root):
    # Task 8 fix round 1 (review M4): a cut build's trace (present_before_vblank_wait). For an early frame the swap record's
    # time is the early IssueSwap at the wait's entry, not the swap packet: it is read as its own point, "GPU early
    # IssueSwap", so the order is wait entry -> early IssueSwap -> Present call (NOT "GPU swap packet" before the wait).
    lag = load("np_lag")
    rows = lag.window_rows(lag.read_trace(lag_trace(os.path.join(root, "e.csv"), 3600, early=True)))
    order, _ = lag.measured_order(rows, list(lag.POINTS))
    check(order == ["frame start", "session step done", "frame function done", "pad read", "swap call", "guest VdSwap",
                    "swap return", "GPU wait entry", "GPU early IssueSwap", "host Present call", "host Present return"],
          f"np_lag measured order of an early trace: {order}")
    v = lag.stage_values(rows, "GPU wait entry", "GPU early IssueSwap")
    check(len(v) == 3600 and all(abs(x - 0.02) < 1e-9 for x in v), f"np_lag early: wait entry -> early IssueSwap 0.02 ms: {v[:2]}")
    # the GPU thread's own work is not "previous Present return -> wait entry" when the previous present was early (that
    # span holds the previous swap's vblank sleep): no value, NOT 14.867 ms
    check(lag.gpu_work(rows) == [], f"np_lag gpu_work over early frames: {lag.gpu_work(rows)[:2]}")
    n, ws, joined, neg = lag.check_trace(rows)
    check(neg == [], f"np_lag check_trace on an early trace: {neg[:2]}")
    # analyse: the run line counts the early frames; the stage notes are the cut build's
    out = os.path.join(root, "out")
    for name, pid, early in (("ea", 101, True), ("na", 202, False)):
        os.makedirs(os.path.join(out, "runs", name))
        os.makedirs(os.path.join(out, "lag", name))
        open(os.path.join(out, "runs", name, "pid.txt"), "w").write(str(pid))
        open(os.path.join(out, "runs", name, "game.log"), "w").write("x\n")
        lag_trace(os.path.join(out, "lag", name, f"lagtrace_{pid}.csv"), 3600, early=early)
        open(os.path.join(out, f"{name}_meta.txt"), "w").write(f"config c{name}\nrun {name}\nmode windowed\nkind offline\nlabel clean\nexit 0\n")
    with contextlib.redirect_stdout(io.StringIO()):
        lag.analyse(out, None, 3394, 3600)
    text = open(os.path.join(out, "analysis.md")).read()
    early_part, plain_part = text.split("## cna")[0], text.split("## cna")[1]
    check("early-presented 3600 of 3600 frames" in early_part and "early-presented 0 of 3600 frames" in plain_part,
          "np_lag analyse: the run line counts the early frames")
    note = lambda part: next((l for l in part.splitlines() if l.startswith("| guest VdSwap -> swap return |")), "")
    check("PREVIOUS swap's packet" in note(early_part) and "6 us after host Present(N-1)" not in note(early_part),
          f"np_lag analyse: the back-pressure note of a cut run: {note(early_part)}")
    check("6 us after host Present(N-1)" in note(plain_part), f"np_lag analyse: the back-pressure note of a run without the cut: {note(plain_part)}")
    # Task 9b review M3: the Present stage's note comes from the trace's present_flags (1 here: bit 2 clear), not a static text
    present_row = next((l for l in plain_part.splitlines() if l.startswith("| host Present call -> host Present return |")), "")
    check("sync interval 0 (present_flags bit 2 clear on every present)" in present_row,
          f"np_lag analyse: the Present note from present_flags: {present_row}")
    check("host Present return (previous frame) -> GPU wait entry" not in early_part and
          "host Present return (previous frame) -> GPU wait entry" in plain_part,
          "np_lag analyse: the GPU-work row only where the previous present was not early")


def test_lag_affinity_readback(root):
    # Task 8 fix round 1 (review M5, R42 / #351 #352): with --affinity, the run folder gets the LIVE process's mask read
    # back after start-up, not the mask that was asked for. The child is limited the way np_run limits the game (a job
    # object, np_run.limit_cpus), to one CPU: its mask (0x1) differs from this process's and the system's, so a reader that
    # returns the request or the system mask is told apart only by the request it is given (0x3 below, NOT 0x1).
    lag = load("np_lag")
    np_run = load("np_run")
    p = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(60)"], creationflags=0x08000000)
    try:
        job = np_run.limit_cpus(int(p._handle), 0x1)  # noqa: F841 (the job lives while this test runs)
        got = lag.process_affinity(p.pid)
        check(got == 0x1, f"np_lag process_affinity of a job-limited child: {got!r} (want 0x1)")
        run = os.path.join(root, "runs", "c_r1")
        os.makedirs(run)
        out = os.path.join(root, "c_r1_affinity.txt")
        rb = lag.AffinityReadback(run, out, requested="0x3", delay=0.5)
        rb.start()
        time.sleep(0.3)  # the game's pid appears only after the runner started it
        open(os.path.join(run, "pid.txt"), "w").write(str(p.pid))
        rb.join(15)
        text = open(out).read() if os.path.exists(out) else ""
        check(not rb.is_alive() and f"pid {p.pid}" in text and "process affinity mask 0x1 " in text and "requested 0x3" in text
              and "match no" in text, f"np_lag affinity read-back file: {text!r}")
        m = re.search(r"read ([0-9.]+) s after the pid appeared", text)
        check(m is not None and float(m.group(1)) >= 0.5, f"np_lag affinity read-back waits its delay after start-up: {text!r}")
    finally:
        p.kill()
        p.wait()
    # no pid.txt before the run ended: the file says so (an absence is written, never a guessed mask)
    out2 = os.path.join(root, "c_r2_affinity.txt")
    rb2 = lag.AffinityReadback(os.path.join(root, "runs", "none"), out2, requested="0x1", delay=0.5)
    rb2.start()
    rb2.stop.set()
    rb2.join(5)
    text2 = open(out2).read() if os.path.exists(out2) else ""
    check("no read-back" in text2 and "pid.txt" in text2 and "mask 0x" not in text2, f"np_lag affinity read-back with no pid: {text2!r}")


def test_lag_plain(root):
    # Task 7 Resume 1 (R47): a plain launch has no session (np_frame -1); its window is the frames of a round (fight_state 2)
    lag = load("np_lag")
    # 100 frames: 0-19 title (0), 20-49 a round (2), 50-59 round over (3), 60-89 a round again (2), 90-99 the result (5)
    states = [0] * 20 + [2] * 30 + [3] * 10 + [2] * 30 + [5] * 10
    rows = lag.read_trace(lag_trace(os.path.join(root, "p.csv"), 100, first_np=-1, fight=lambda i: states[i]))
    for r in rows:
        r["np_frame"] = -1
    win = lag.window_rows(rows, 0, 45, fight=True)
    check(len(win) == 45 and [r["frame"] for r in win[:2]] == [21, 22] and win[30]["frame"] == 61 and
          all(r["fight_state"] == 2 for r in win), f"np_lag fight window: the first 45 round frames: {[r['frame'] for r in win][:3]} .. {len(win)}")
    check(lag.window_rows(rows, 0, 3600, fight=True) == [r for r in rows if r["fight_state"] == 2],
          "np_lag fight window: fewer round frames than asked: all of them")
    check(lag.window_rows(rows) == [], "np_lag: the np_frame window of a plain trace is empty (NOT the fight frames)")
    # fps over a window of two rounds counts only consecutive frames: the 10-frame gap is not a long frame
    check(abs(lag.fps(win) - 1e6 / 16_667) < 1e-6, f"np_lag fps over two rounds: {lag.fps(win)}")
    check(lag.loop_tail(win) and len(lag.loop_tail(win)) == 43, f"np_lag loop tail over two rounds: {len(lag.loop_tail(win))} intervals")
    # check --fight end to end
    path = os.path.join(root, "p2.csv")
    lag_trace(path, 100, first_np=-1, fight=lambda i: states[i])
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "np_lag.py"), "check", path, "--fight", "--window-frames", "60"],
                       capture_output=True, text=True, timeout=60)
    check(p.returncode == 0 and "the first 60 frames with fight_state 2: 60 frames" in p.stdout and "check ok" in p.stdout,
          f"np_lag check --fight: {p.returncode} {p.stdout}")
    # launch_plain: no DOA4_NP (no session), the trace switch passed, no real controller, shown; the stand-in exits at once
    run = os.path.join(root, "plain_r1")
    os.environ["FAKE_GAME_PYTHON"] = sys.executable  # the stand-in's .cmd runs this interpreter (launch_plain passes os.environ on)
    try:
        code, how = lag.launch_plain(os.path.join(HERE, "fake_offline_game.cmd"), run,
                                     {"DOA4_LAG_TRACE": "1", "DOA4_LAG_DIR": root}, 30, make_userdata(root), None, show=True)
    finally:
        del os.environ["FAKE_GAME_PYTHON"]
    log = open(os.path.join(run, "game.log")).read()
    cmd = open(os.path.join(run, "command.txt")).read()
    check(code == 0 and "exited by itself" in how, f"np_lag launch_plain: the stand-in ran and exited: {code} {how}")
    check("DOA4_NP=(unset)" in log and "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000" in log,
          f"np_lag launch_plain: no session switch, no real controller: {log}")
    check("DOA4_LAG_TRACE=1" in cmd and "DOA4_NP=" not in cmd and os.path.isdir(os.path.join(run, "ud")) and
          open(os.path.join(run, "pid.txt")).read().strip().isdigit(), f"np_lag launch_plain: command.txt, ud, pid.txt: {cmd}")
    # analyse with a PresentMon capture: a plain run that never reached a round (no window frames) is reported, not a crash
    out = os.path.join(root, "out")
    os.makedirs(os.path.join(out, "runs", "pw_r1"))
    os.makedirs(os.path.join(out, "lag", "pw_r1"))
    open(os.path.join(out, "runs", "pw_r1", "pid.txt"), "w").write("4242")
    open(os.path.join(out, "runs", "pw_r1", "game.log"), "w").write("[doa4][LAG] lagtrace on: x (QPC frequency 10000000 Hz)\n")
    lag_trace(os.path.join(out, "lag", "pw_r1", "lagtrace_4242.csv"), 50, first_np=-1, fight=lambda i: 0)
    open(os.path.join(out, "pw_r1_meta.txt"), "w").write("config pw\nrun pw_r1\nmode windowed\nkind plain\nlabel clean\nexit 1\n")
    pm = os.path.join(root, "pm.csv")
    open(pm, "w").write("Application,ProcessID,AllowsTearing,PresentMode,Dropped,QPCTime,msUntilDisplayed,msBetweenDisplayChange\n"
                        "dead_or_alive_4.exe,4242,1,Hardware: Independent Flip,0,10000000,1.0,16.7\n")
    with contextlib.redirect_stdout(io.StringIO()) as buf:
        code = lag.analyse(out, pm, 0, 3600)
    check(code == 0 and "pw_r1: windowed plain" in buf.getvalue() and "0 frames" in buf.getvalue(),
          f"np_lag analyse: a plain run with no round frames and a PresentMon capture: {code}\n{buf.getvalue()[:400]}")
    try:
        lag.launch_plain(os.path.join(HERE, "fake_offline_game.cmd"), run, {}, 30, make_userdata(os.path.join(root, "u2")), None)
        check(False, "np_lag launch_plain refuses an existing run folder")
    except SystemExit as e:
        check("run folder exists" in str(e), f"np_lag launch_plain refuses an existing run folder: {e}")


# ---------------------------------------------------------------------------------------------------------------------
# rp_pair: the retail online proof's pair driver tools/rp_pair.py (Task 3), end to end on the stand-in fake_rp_game.py
# (behind fake_rp_game.cmd) and on its pure parts in this process. Every route to the driver (rp_mod, rp_run) returns a
# default instead of raising when tools/rp_pair.py is missing, so a RED run keeps every check of this section counted.
# Every run gets a DOA4_ROOT of its own under the test's temp folder: no default of the driver can reach the real root.
# ---------------------------------------------------------------------------------------------------------------------
RP_FAKE = os.path.join(HERE, "fake_rp_game.cmd")
RP_TITLE = r"\[doa4\]\[UPDATE\] title: PRESS START on screen"
RP_NO_WINDOW = 0x08000000


def rp_mod():
    """tools/rp_pair.py loaded in this process, or None when it does not exist or cannot be loaded."""
    if not os.path.exists(os.path.join(TOOLS, "rp_pair.py")):
        return None
    try:
        return load("rp_pair")
    except Exception as e:  # a load error is reported by the check that needed the module
        print("rp_pair.py did not load:", e)
        return None


def rp_setup(root):
    """(DOA4_ROOT of this test, pristine save, shader cache), all under the test's temp folder."""
    droot = os.path.join(root, "doa4root")
    os.makedirs(droot, exist_ok=True)
    ud = os.path.join(root, "pristine")
    os.makedirs(os.path.join(ud, "B13EBABEBABEBABE"), exist_ok=True)
    with open(os.path.join(ud, "B13EBABEBABEBABE", "save.bin"), "wb") as f:
        f.write(b"pristine save")
    return droot, ud, os.path.join(root, "cache")


def rp_cmd(root, name, scenario, *args, driver=None, runs=None, doa4_root=None, userdata=True, **env):
    """(command, environment, runs folder) of an rp_pair.py run on the stand-in (see rp_run). doa4_root: the DOA4_ROOT the
    driver gets instead of the test's own (a spelling of it through a junction, for example). userdata=False: no --userdata
    (the driver's default save source is used unless the arguments name one)."""
    droot, ud, cache = rp_setup(root)
    runs = runs or os.path.join(root, "rruns")
    scen = os.path.join(root, f"{name}_scenario.txt")
    with open(scen, "w", encoding="utf-8") as f:
        f.write(scenario)
    cmd = [sys.executable, "-I", driver or os.path.join(TOOLS, "rp_pair.py"), name, "--exe", RP_FAKE, "--runs", runs,
           "--scenario", scen, *(("--userdata", ud) if userdata else ()), "--cache", cache, "--take-timeout", "5",
           "--quit-grace", "10", "--timeout", "60", *args]
    return cmd, stand_in_env(DOA4_ROOT=doa4_root or droot, RP_SEAM_TOOLS=TOOLS, **env), runs


def rp_run(root, name, scenario, *args, driver=None, timeout=180, cwd=None, runs=None, doa4_root=None, userdata=True, **env):
    """rp_pair.py end to end on the stand-in; (exit code or None, output, runs folder). Later options override the defaults
    (argparse keeps the last value). cwd: the driver's working folder; runs: the --runs value (default <root>/rruns)."""
    cmd, run_env, runs = rp_cmd(root, name, scenario, *args, driver=driver, runs=runs, doa4_root=doa4_root, userdata=userdata,
                                **env)
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, env=run_env, timeout=timeout, cwd=cwd,
                           creationflags=RP_NO_WINDOW)
        return p.returncode, p.stdout + p.stderr, runs if cwd is None else os.path.join(cwd, runs)
    except subprocess.TimeoutExpired as e:
        return None, f"the driver did not return within {timeout} s: {e}", runs


def rp_ns(root, **over):
    """The options of an in-process rp_pair.Run (main's defaults, every path under the test's temp folder)."""
    import types
    ns = dict(name="u", exe=RP_FAKE, runs=os.path.join(root, "uruns"), scenario="", solo=True, rp=None, fix=None, ping=None,
              poke_copy=None, poke=None, stats_copy=None, userdata=os.path.join(root, "pristine"), userdata_1=None,
              userdata_2=None, mask_1=None, mask_2=None, index_1="1", index_2="2", name_1="PLAYER1", name_2="PLAYER2",
              cache=os.path.join(root, "cache"), timeout=30.0, take_timeout=5.0, quit_grace=10.0, stall_timeout=60.0,
              diag=False, answers=None, quiet_pc=False, xma_trace=False, server_run_dir=None, server_delay_ms=None,
              server_counts_wait=None, extras_request=False, server_build=None)
    ns.update(over)
    return types.SimpleNamespace(**ns)


def rp_users_files(root, name):
    """Every file called `name` under the test's temp folder (a planted file of the user's save must exist only where it was
    planted: nothing copied it). Links and junctions are not followed (a junction to the planted folder is not a copy)."""
    found = []
    for d, dirs, fs in os.walk(root):
        dirs[:] = [x for x in dirs if not (os.path.islink(os.path.join(d, x)) or os.path.isjunction(os.path.join(d, x)))]
        found += [os.path.normcase(os.path.join(d, f)) for f in fs if f == name]
    return sorted(found)


def rp_text(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def rp_verdict(runs, name):
    return rp_text(os.path.join(runs, f"{name}_pair.txt"))


def rp_first(text):
    return text.splitlines()[0] if text else ""


def rp_field(text, copy, key):
    """The value of the verdict file's line 'copy <copy> <key>: <value>', or None."""
    prefix = f"copy {copy} {key}: "
    return next((l[len(prefix):] for l in text.splitlines() if l.startswith(prefix)), None)


def rp_report(runs, name, copy):
    """{key: value} of the stand-in's fake_report.txt ('env' lines as 'env NAME'); {} if it wrote none."""
    out = {}
    for line in rp_text(os.path.join(runs, f"{name}_{copy}", "fake_report.txt")).splitlines():
        key, _, value = line.partition(" ")
        if key == "env":
            k, _, v = value.partition("=")
            out["env " + k] = v
        else:
            out[key] = value
    return out


def rp_pids(runs, name, copies=(1, 2)):
    """Every pid of the run's copies: the process the driver started (pid.txt) and the stand-in behind it (fake_report.txt)."""
    pids = []
    for n in copies:
        text = rp_text(os.path.join(runs, f"{name}_{n}", "pid.txt")).strip()
        if text.isdigit():
            pids.append(int(text))
        rep = rp_report(runs, name, n)
        if rep.get("pid", "").isdigit():
            pids.append(int(rep["pid"]))
    return pids


def rp_alive(pids):
    mod = load("np_pair")
    return [p for p in pids if mod.pid_alive(p)]


def rp_same(a, b):
    return bool(a) and bool(b) and os.path.normcase(os.path.abspath(a)) == os.path.normcase(os.path.abspath(b))


def rp_steps(text):
    return [l for l in text.splitlines() if l.startswith("step ")]


# The user's other programs, in this spelling and order (Task 8, ruling R123: the user's rule of 2026-11-16): they refuse a
# run, or end it, only under --quiet-pc; every verdict file names the ones the driver's listings saw.
RP_OTHER = ("deadlock.exe", "RocketLeague.exe", "chrome.exe")
RP_GAME = "dead_or_alive_4.exe"


def rp_record(text):
    """(quiet line, made beside line) when the verdict file carries the two record lines directly after its one build line,
    in that order and each once; None otherwise."""
    lines = text.splitlines()
    builds = [i for i, l in enumerate(lines) if l.startswith("build:")]
    if len(builds) != 1 or len(lines) < builds[0] + 3:
        return None
    quiet, beside = lines[builds[0] + 1], lines[builds[0] + 2]
    if quiet not in ("quiet pc: required", "quiet pc: not required") or not beside.startswith("made beside: "):
        return None
    if sum(l.startswith("quiet pc:") for l in lines) != 1 or sum(l.startswith("made beside:") for l in lines) != 1:
        return None
    return quiet, beside


def rp_beside(text):
    """The images the verdict file's made beside: line names ([] for none), or None when the record is not in place."""
    rec = rp_record(text)
    if rec is None:
        return None
    rest = rec[1][len("made beside: "):]
    return [] if rest == "none" else rest.split(", ")


def test_rp_pair_ok(root):
    # a pair that runs well: title, pad lines, a shot, frames, quit; the verdict file quotes R6's per-copy lines
    scenario = (f"both wait game.log:{RP_TITLE} 20\n"
                "1 pad 30 -; 4 A; 10 -\n"
                "2 pad 12 -\n"
                "# a comment and a blank line are skipped\n\n"
                "both shot\n"
                "both frames 30\n"
                "both quit\n")
    code, out, runs = rp_run(root, "ok", scenario, "--rp", "on", "--mask-1", "0x3")
    v = rp_verdict(runs, "ok")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair ok: exit 0 and the verdict file starts 'verdict ok': exit {code}\n{v}\n{out}")
    for n in (1, 2):
        rep = rp_report(runs, "ok", n)
        check(rp_field(v, n, "exit") == "0", f"rp_pair ok: copy {n} exit line: {rp_field(v, n, 'exit')!r}")
        check((rp_field(v, n, "judge") or "").startswith("ok "), f"rp_pair ok: copy {n} judge line: {rp_field(v, n, 'judge')!r}")
        check((rp_field(v, n, "fixes") or "").startswith("fixes=none"), f"rp_pair ok: copy {n} fixes= line: {rp_field(v, n, 'fixes')!r}")
        mask = (rp_field(v, n, "mask") or "").split(" ")[0]
        check(mask != "" and mask == rep.get("affinity"), f"rp_pair ok: copy {n}'s mask is the one the process ended with: "
              f"verdict {mask!r}, stand-in {rep.get('affinity')!r}")
        check(rp_field(v, n, "mute") == "[doa4][RP] audio_mute=true", f"rp_pair ok: copy {n} mute line: {rp_field(v, n, 'mute')!r}")
        check(rp_field(v, n, "switch") == "[doa4][RP] the DOA ONLINE block is lifted", f"rp_pair ok: copy {n} switch line: {rp_field(v, n, 'switch')!r}")
        check(rp_field(v, n, "socket") == f"[doa4][RP] socket: copy {n} guest 10.99.0.{n}:1000 host 127.0.0.1:{7300 + n}",
              f"rp_pair ok: copy {n} socket line: {rp_field(v, n, 'socket')!r}")
        folder = os.path.join(runs, f"ok_{n}")
        check(all(os.path.exists(os.path.join(folder, p)) for p in (os.path.join("ud", "B13EBABEBABEBABE", "save.bin"), "out", "game.log", "command.txt")),
              f"rp_pair ok: copy {n} run folder has ud (the save copied), out, game.log, command.txt")
        out_dir = os.path.join(folder, "out")
        left = [f for f in os.listdir(out_dir) if f.endswith((".on", ".tmp"))] if os.path.isdir(out_dir) else ["(no out folder)"]
        check(left == [], f"rp_pair ok: copy {n} has no request or temp file left in out: {left}")
        shots = os.listdir(os.path.join(out_dir, "shots")) if os.path.isdir(os.path.join(out_dir, "shots")) else []
        check(len(shots) == 1, f"rp_pair ok: copy {n} saved one shot: {shots}")
    check((rp_field(v, 1, "mask") or "").startswith("0x3 "), f"rp_pair ok: --mask-1 0x3 limits copy 1: {rp_field(v, 1, 'mask')!r}")
    check((rp_field(v, 2, "mask") or "").split(" ")[0] not in ("", "0x3"), f"rp_pair ok: copy 2 keeps the whole system: {rp_field(v, 2, 'mask')!r}")
    np1 = rp_text(os.path.join(runs, "ok_1", "out", "np_log.txt"))
    np2 = rp_text(os.path.join(runs, "ok_2", "out", "np_log.txt"))
    check("np_pad.on: 44 frames from frame" in np1 and "np_pad.on: 12 frames from frame" in np2,
          "rp_pair ok: each copy got its own pad lines (44 and 12 frames)")
    meet = os.path.join(runs, "ok_meet")
    check(os.path.isdir(meet), "rp_pair ok: the meeting folder NAME_meet was created")
    pids = rp_pids(runs, "ok")
    check(len(pids) == 4 and rp_alive(pids) == [], f"rp_pair ok: the 4 processes of the pair are gone: {pids} alive {rp_alive(pids)}")
    check("processes at the end: none" in v, f"rp_pair ok: the verdict file says nothing was left running\n{v}")
    # Task 8: an ok verdict file carries the two record lines after its build line (the made beside: line's content comes
    # from this PC's real listing, so only its place is checked here)
    check((rp_record(v) or ("",))[0] == "quiet pc: not required",
          f"rp_pair ok: 'quiet pc: not required' and a 'made beside:' line directly after the build line, once each: {rp_record(v)}\n{v}")


def test_rp_pair_env(root):
    # point 5: the caller's DOA4_ variables are removed, each copy gets exactly its own set; the controller variable is forced;
    # the copy is started directly from its exe with the game's arguments; --userdata-2 reaches copy 2 only
    other = os.path.join(root, "other_ud")
    os.makedirs(other)
    with open(os.path.join(other, "other.bin"), "wb") as f:
        f.write(b"other save")
    code, out, runs = rp_run(root, "env", "both quit\n", "--rp", "on", "--fix", "fixA", "--ping", "40", "--poke-copy", "2",
                             "--poke", "500", "--stats-copy", "1=empty", "--userdata-2", other, "--name-1", "ABCDEFGHIJKLMNO",
                             "--name-2", "ZZ9", DOA4_NP_QUIT="5", DOA4_FOO="bar", DOA4_RP_HASH_SESSION="1", DOA4_NP_FIX="all",
                             DOA4_NP_SHOTS="3", SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT="0x045e/0x028e",
                             REX_LOG_LEVEL="error", REX_PRESENT_CALL_LOG="1", SPDLOG_LEVEL="off", Rex_Mixed_Case="1")
    v = rp_verdict(runs, "env")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair env: the run is ok: exit {code}\n{v}\n{out}")
    meet = os.path.join(runs, "env_meet")
    cache = os.path.join(root, "cache")
    for n, name in ((1, "ABCDEFGHIJKLMNO"), (2, "ZZ9")):
        rep = rp_report(runs, "env", n)
        run = os.path.join(runs, f"env_{n}")
        want = {"DOA4_NP": "record", "DOA4_NP_FIX": "fixA", "DOA4_NP_SEED": "7", "DOA4_RP": "on", "DOA4_RP_INDEX": str(n),
                "DOA4_RP_NAME": name, "DOA4_RP_PING": "40"}
        want.update({"DOA4_RP_STATS": "empty"} if n == 1 else {"DOA4_RP_POKE": "500"})
        got = {k[4:]: val for k, val in rep.items() if k.startswith("env DOA4_")}
        paths = {k: got.pop(k, None) for k in ("DOA4_NP_DIR", "DOA4_NP_SCRIPT", "DOA4_RP_DIR")}
        check(got == want, f"rp_pair env: copy {n} has exactly its own DOA4_ values (caller's removed): {got}")
        # M5 (review of Task 3): the caller's REX_ and SPDLOG_ variables (the game's log level, which can hide the info
        # lines the verdict needs) are removed like DOA4_ ones; the stand-in reports every REX_ and SPDLOG_ variable it got
        logvars = sorted(k for k in rep if k.upper().startswith(("ENV REX_", "ENV SPDLOG_")))
        check(rep != {} and logvars == [], f"rp_pair env: copy {n} gets none of the caller's REX_ / SPDLOG_ variables: {logvars}")
        check(rp_same(paths["DOA4_NP_DIR"], os.path.join(run, "out")), f"rp_pair env: copy {n} DOA4_NP_DIR is its out folder: {paths['DOA4_NP_DIR']}")
        check(rp_same(paths["DOA4_RP_DIR"], meet), f"rp_pair env: copy {n} DOA4_RP_DIR is NAME_meet: {paths['DOA4_RP_DIR']}")
        script = paths["DOA4_NP_SCRIPT"] or ""
        check(rp_same(os.path.dirname(script), run) and rp_text(script) == "connect 0 1\n",
              f"rp_pair env: copy {n}'s start script sits in its run folder and holds only 'connect 0 1': {script} {rp_text(script)!r}")
        check(rep.get("env SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT") == "0x0000/0x0000",
              f"rp_pair env: copy {n} opens no real controller (the caller's value is overridden): {rep.get('env SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT')}")
        args = rep.get("args", "").split("|")
        check("--audio_mute=true" in args, f"rp_pair env: copy {n} is started muted: {args}")
        arg = {a.split("=", 1)[0]: a.split("=", 1)[1] for a in args if "=" in a}
        check(rp_same(arg.get("--cache_path"), cache), f"rp_pair env: copy {n} gets --cache_path= the --cache folder: {arg.get('--cache_path')}")
        check(rp_same(arg.get("--user_data_root"), os.path.join(run, "ud")) and rp_same(arg.get("--log_file"), os.path.join(run, "game.log"))
              and bool(arg.get("--game_data_root")), f"rp_pair env: copy {n} gets its ud, game.log and the game data: {arg}")
        check(rp_same(rep.get("cwd"), HERE), f"rp_pair env: copy {n} runs in its exe's folder: {rep.get('cwd')}")
        check(rep.get("startup", "").startswith("show_window=7 flags=") and int(rep["startup"].split("flags=")[1], 16) & 1,
              f"rp_pair env: copy {n} is started minimized without activation (np_run.hidden_startupinfo): {rep.get('startup')}")
        check(rep.get("console-window") in ("none", "hidden"), f"rp_pair env: copy {n} has no visible console: {rep.get('console-window')}")
        first = rp_text(os.path.join(run, "command.txt")).split("\n")[0].split(" ")[0]
        check(rp_same(first, RP_FAKE), f"rp_pair env: command.txt starts with the exe itself (no cmd /c start): {first!r}")
        check(rp_field(v, n, "fixes") == "fixes=fixA (out/rec.d4r)", f"rp_pair env: copy {n} quotes its own fixes= line: {rp_field(v, n, 'fixes')!r}")
    check(os.path.exists(os.path.join(runs, "env_1", "ud", "B13EBABEBABEBABE", "save.bin"))
          and not os.path.exists(os.path.join(runs, "env_1", "ud", "other.bin")), "rp_pair env: copy 1 starts from --userdata")
    check(os.path.exists(os.path.join(runs, "env_2", "ud", "other.bin"))
          and not os.path.exists(os.path.join(runs, "env_2", "ud", "B13EBABEBABEBABE")), "rp_pair env: copy 2 starts from --userdata-2")
    # relative paths are the caller's: every path a copy gets is absolute (a copy runs in its exe's folder, not the caller's)
    work = os.path.join(root, "work")
    os.makedirs(work)
    shutil.copytree(os.path.join(root, "pristine"), os.path.join(work, "ud_rel"))
    code, out, runs = rp_run(root, "rel", "both quit\n", "--userdata", "ud_rel", "--cache", "cache_rel", cwd=work, runs="runs_rel")
    v = rp_verdict(runs, "rel")
    rep = rp_report(runs, "rel", 1)
    arg = {x.split("=", 1)[0]: x.split("=", 1)[1] for x in rep.get("args", "").split("|") if "=" in x}
    check(code == 0 and rp_first(v) == "verdict ok" and os.path.exists(os.path.join(work, "runs_rel", "rel_1", "game.log")),
          f"rp_pair relative --runs: the run is ok and its files are under the caller's folder: exit {code}\n{v}\n{out}")
    check(all(os.path.isabs(x) for x in (arg.get("--log_file", ""), arg.get("--user_data_root", ""), arg.get("--cache_path", ""),
                                         rep.get("env DOA4_NP_DIR", ""), rep.get("env DOA4_NP_SCRIPT", ""))),
          f"rp_pair relative --runs: every path the copy got is absolute: {arg} {rep.get('env DOA4_NP_DIR')}")
    check(not os.path.exists(os.path.join(HERE, "runs_rel")), "rp_pair relative --runs: nothing was written beside the exe")


def rp_refused(root, name, scenario, *args, **env):
    """(exit code, output, the names in the runs folder afterwards) of a run that should be refused before anything."""
    code, out, runs = rp_run(root, name, scenario, *args, **env)
    made = sorted(os.listdir(runs)) if os.path.isdir(runs) else []
    return code, out, made


def rp_nothing_made(made, name):
    return not any(m.startswith(name + "_") for m in made)


def test_rp_pair_refusals(root):
    # point 8, R8, R9, R16 and the options: each refused before any launch, any folder and any copy of a save
    cases = [
        ("ix11", "both quit\n", ("--index-1", "1", "--index-2", "1"), ("equal indexes", "equal ports", "127.0.0.1:7301")),
        ("ix22", "both quit\n", ("--index-1", "2", "--index-2", "2"), ("equal indexes", "equal ports", "127.0.0.1:7302")),
        ("ix3", "both quit\n", ("--index-2", "3"), ("--index-2", "1 or 2")),
        ("ix0", "both quit\n", ("--index-1", "0"), ("--index-1", "1 or 2")),
        ("nmeq", "both quit\n", ("--name-1", "SAME", "--name-2", "SAME"), ("equal names", "SAME")),
        ("nmlow", "both quit\n", ("--name-1", "lower"), ("--name-1", "lower", "A-Z, 0-9")),
        ("nmlong", "both quit\n", ("--name-2", "ABCDEFGHIJKLMNOP"), ("--name-2", "ABCDEFGHIJKLMNOP")),
        ("nmdash", "both quit\n", ("--name-1", "A-B"), ("--name-1", "A-B")),
        ("nmempty", "both quit\n", ("--name-2", ""), ("--name-2",)),
        ("verb", "both shot\n1 frames 10\n2 jump\n", (), ("line 3", "jump")),
        ("solo2", "1 shot\n2 shot\n", ("--solo",), ("line 2", "--solo")),
        ("noexe", "both quit\n", ("--exe", os.path.join(root, "missing", "dead_or_alive_4.exe")), ("exe",)),
        ("ping", "both quit\n", ("--ping", "40"), ("--ping", "--rp on")),
        ("pingon", "both quit\n", ("--rp", "on", "--ping", "1000"), ("--ping", "1 to 999")),
        ("poke", "both quit\n", ("--rp", "on", "--poke", "50"), ("--poke", "--poke-copy")),
        ("stats3", "both quit\n", ("--rp", "on", "--stats-copy", "3=empty"), ("--stats-copy",)),
        ("stsolo", "both quit\n", ("--rp", "on", "--solo", "--stats-copy", "2=empty"), ("--stats-copy", "--solo")),
        ("mask0", "both quit\n", ("--mask-1", "0"), ("--mask-1",)),
        ("maskx", "both quit\n", ("--mask-2", "zz"), ("--mask-2",)),
        # R32 (fix round 2, F): --diag needs --rp (log or on), --answers needs --rp on and a file the driver can read
        ("dgnorp", "both quit\n", ("--diag",), ("--diag", "--rp")),
        ("annorp", "both quit\n", ("--answers", os.path.join(root, "rp_answers.txt")), ("--answers", "--rp on")),
        ("anlog", "both quit\n", ("--rp", "log", "--answers", os.path.join(root, "rp_answers.txt")), ("--answers", "--rp on")),
        ("anmiss", "both quit\n", ("--rp", "on", "--answers", os.path.join(root, "missing", "answers.txt")), ("--answers", "cannot be read")),
    ]
    with open(os.path.join(root, "rp_answers.txt"), "w") as f:
        f.write("result\n")
    for name, scenario, args, needles in cases:
        code, out, made = rp_refused(root, name, scenario, *args)
        check(code == 2 and "verdict refused: " in out and all(n in out for n in needles),
              f"rp_pair refusal {name}: exit 2, 'verdict refused:' naming {needles}: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair refusal {name}: nothing was created (no run folder, no verdict file): {made}")
    # an existing run folder, an existing verdict file, a non-empty meeting folder: refused, and nothing of them is changed
    runs = os.path.join(root, "rruns")
    os.makedirs(os.path.join(runs, "ex_2"))
    with open(os.path.join(runs, "ex_2", "marker.txt"), "w") as f:
        f.write("mine")
    with open(os.path.join(runs, "exv_pair.txt"), "w") as f:
        f.write("old verdict")
    os.makedirs(os.path.join(runs, "mt_meet"))
    with open(os.path.join(runs, "mt_meet", "left.txt"), "w") as f:
        f.write("left over")
    for name, needle in (("ex", "ex_2"), ("exv", "exv_pair.txt"), ("mt", "mt_meet")):
        code, out, made = rp_refused(root, name, "both quit\n")
        check(code == 2 and "verdict refused: " in out and needle in out, f"rp_pair refusal {name}: exit 2 naming {needle}: exit {code}\n{out}")
        check(not os.path.exists(os.path.join(runs, f"{name}_1")), f"rp_pair refusal {name}: copy 1's folder was not created: {made}")
    check(sorted(os.listdir(os.path.join(runs, "ex_2"))) == ["marker.txt"] and rp_text(os.path.join(runs, "exv_pair.txt")) == "old verdict"
          and sorted(os.listdir(os.path.join(runs, "mt_meet"))) == ["left.txt"], "rp_pair refusals: the existing folders and verdict are untouched")
    # the names and the index limits at their edges are accepted (R16: 1 to 15 characters, A-Z and 0-9)
    mod = rp_mod()
    vn = getattr(mod, "valid_name", None)
    check(vn is not None and vn("A") and vn("ABCDEFGHIJKLMNO") and vn("Z09") and not vn("ABCDEFGHIJKLMNOP") and not vn("")
          and not vn("a") and not vn("A B") and not vn("\u00c4"), "rp_pair valid_name: A-Z, 0-9, 1 to 15 characters")


def test_rp_pair_user_save(root):
    # R12: --userdata, --userdata-1 or --userdata-2 at or inside <DOA4_ROOT>/userdata (resolved, any case) is refused before
    # anything; the folder does not even have to exist, so the check never needs to open it
    droot, ud, cache = rp_setup(root)
    user = os.path.join(droot, "userdata")
    cases = [("us_absent", ("--userdata", user), "--userdata")]
    for name, args, needle in cases:
        code, out, made = rp_refused(root, name, "both quit\n", *args)
        check(code == 2 and "verdict refused: " in out and needle in out and "user" in out,
              f"rp_pair R12 {name}: refused naming {needle}: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair R12 {name}: nothing created: {made}")
    os.makedirs(os.path.join(user, "sub"))
    link = os.path.join(root, "link_to_user")
    try:
        import _winapi
        _winapi.CreateJunction(user, link)
    except Exception as e:
        print("rp_pair R12: no junction:", e)
    check(os.path.isdir(os.path.join(link, "sub")), "rp_pair R12: the junction to the user folder exists (fixture precondition)")
    cases = [("us_upper", ("--userdata", user.upper()), "--userdata"),
             ("us_sub1", ("--userdata-1", os.path.join(user, "sub")), "--userdata-1"),
             ("us_dots2", ("--userdata-2", os.path.join(user, "sub", "..", "..", "userdata")), "--userdata-2"),
             ("us_link", ("--userdata", link), "--userdata"),
             ("us_linksub", ("--userdata-2", os.path.join(link, "sub")), "--userdata-2")]
    for name, args, needle in cases:
        code, out, made = rp_refused(root, name, "both quit\n", *args)
        check(code == 2 and "verdict refused: " in out and needle in out, f"rp_pair R12 {name}: refused naming {needle}: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair R12 {name}: nothing created: {made}")
    # a relative spelling of the save: the driver runs in the test's folder and the path is relative to it (a path relative
    # to the checkout cannot be made when the checkout and the temp folder are on different drives, as on a GitHub runner)
    rel = os.path.relpath(os.path.join(user, "sub"), root)
    code, out, made = rp_refused(root, "us_rel", "both quit\n", "--userdata-1", rel, cwd=root)
    check(not os.path.isabs(rel) and code == 2 and "verdict refused: " in out and "--userdata-1" in out,
          f"rp_pair R12 us_rel ({rel}): refused naming --userdata-1: exit {code}\n{out}")
    check(rp_nothing_made(made, "us_rel"), f"rp_pair R12 us_rel: nothing created: {made}")
    # control: a folder beside it whose name starts the same is not the user's save
    near = os.path.join(droot, "userdata_copy")
    shutil.copytree(ud, near)
    mod = rp_mod()
    usp = getattr(mod, "user_save_problem", None)

    def usp_of(path, roots):
        try:
            return usp(path, roots) if usp else "missing"
        except Exception as e:
            return f"raised {e!r}"
    check(usp is not None and usp_of(near, [droot]) is None and usp_of(user, [droot]) not in (None, "missing")
          and usp_of(os.path.join(link, "sub"), [droot]) not in (None, "missing") and usp_of(user, [os.path.join(root, "x"), droot]) is not None,
          "rp_pair user_save_problem: userdata_copy is fine, userdata and a junction into it are not (under any of the roots)")
    if os.path.exists(link):
        os.rmdir(link)  # the junction only (rmdir never follows it)
    # I2 and M6 (review of Task 3): a UNC or device spelling of a save, run or cache folder (two slashes of either kind first)
    # is refused before anything is touched; --runs and --cache at or inside the user's folder are refused like a save; the
    # user's planted file is never copied anywhere
    planted = os.path.join(user, "B13EBABEBABEBABE", "users_own.bin")
    os.makedirs(os.path.dirname(planted))
    with open(planted, "wb") as f:
        f.write(b"the user's save")
    bs = os.sep
    drive, rest = os.path.splitdrive(user)

    def spell(path, kind):
        if kind == "long":
            return bs + bs + "?" + bs + path
        if kind == "device":
            return bs + bs + "." + bs + path
        if kind == "admin":
            d, r = os.path.splitdrive(path)
            return bs + bs + "localhost" + bs + d[0] + "$" + r
        return "//?/" + path.replace(bs, "/")  # forward slashes
    cases = [("us_long", ("--userdata", spell(user, "long")), ("--userdata", "UNC")),
             ("us_dev", ("--userdata", spell(user, "device")), ("--userdata", "UNC")),
             ("us_adm", ("--userdata", spell(user, "admin")), ("--userdata", "UNC")),
             ("us_l1", ("--userdata-1", spell(os.path.join(user, "sub"), "long")), ("--userdata-1", "UNC")),
             ("us_f2", ("--userdata-2", spell(user, "fwd")), ("--userdata-2", "UNC")),
             ("rn_ud", ("--runs", os.path.join(user, "runs")), ("--runs", "user's save")),
             ("ca_ud", ("--cache", os.path.join(user, "cache")), ("--cache", "user's save")),
             ("ca_udup", ("--cache", user.upper()), ("--cache", "user's save")),
             ("rn_unc", ("--runs", spell(os.path.join(root, "runs_unc"), "long")), ("--runs", "UNC")),
             ("ca_unc", ("--cache", spell(os.path.join(root, "cache_unc"), "admin")), ("--cache", "UNC"))]
    for name, args, needles in cases:
        code, out, made = rp_refused(root, name, "both quit\n", *args)
        check(code == 2 and "verdict refused: " in out and all(n in out for n in needles),
              f"rp_pair R12 {name}: refused naming {needles}: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair R12 {name}: nothing created: {made}")
    check(sorted(os.listdir(user)) == ["B13EBABEBABEBABE", "sub"] and not os.path.exists(os.path.join(root, "runs_unc"))
          and not os.path.exists(os.path.join(root, "cache_unc")),
          f"rp_pair R12: no run or cache folder was created in the user's folder or through a UNC spelling: {sorted(os.listdir(user))}")
    check(rp_users_files(root, "users_own.bin") == [os.path.normcase(planted)],
          f"rp_pair R12: the user's planted file was never copied: {rp_users_files(root, 'users_own.bin')}")
    # the second protected folder: userdata beside this repository's worktree, whatever DOA4_ROOT says. A copy of the driver
    # in <root>/fakedoa4/wtx/tools protects <root>/fakedoa4/userdata while DOA4_ROOT is <root>/doa4root (the real folder
    # beside the real worktree is never named, so a mutant that drops the check can only copy this planted file)
    tools_copy = os.path.join(root, "fakedoa4", "wtx", "tools")
    os.makedirs(tools_copy)
    for f in ("rp_pair.py", "np_run.py"):
        shutil.copy(os.path.join(TOOLS, f), tools_copy)
    user2 = os.path.join(root, "fakedoa4", "userdata")
    planted2 = os.path.join(user2, "B13EBABEBABEBABE", "users_own2.bin")
    os.makedirs(os.path.dirname(planted2))
    with open(planted2, "wb") as f:
        f.write(b"the user's save, beside the worktree")
    driver2 = os.path.join(tools_copy, "rp_pair.py")
    for name, args, needle in (("r2_ud", ("--userdata", user2), "--userdata"),
                               ("r2_sub", ("--userdata-2", os.path.dirname(planted2)), "--userdata-2"),
                               ("r2_rn", ("--runs", os.path.join(user2, "runs")), "--runs"),
                               ("r2_ca", ("--cache", os.path.join(user2, "cache")), "--cache")):
        code, out, made = rp_refused(root, name, "both quit\n", *args, driver=driver2)
        check(code == 2 and "verdict refused: " in out and needle in out and "user's save" in out,
              f"rp_pair R12 second root {name}: refused naming {needle}: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair R12 second root {name}: nothing created: {made}")
    check(sorted(os.listdir(user2)) == ["B13EBABEBABEBABE"] and rp_users_files(root, "users_own2.bin") == [os.path.normcase(planted2)],
          f"rp_pair R12 second root: nothing created in it, its planted file never copied: {sorted(os.listdir(user2))} "
          f"{rp_users_files(root, 'users_own2.bin')}")
    # control: the copied driver runs well from a save outside both protected folders
    code, out, runs = rp_run(root, "r2_ok", "both quit\n", "--solo", driver=driver2)
    check(code == 0 and rp_first(rp_verdict(runs, "r2_ok")) == "verdict ok", f"rp_pair R12 second root: the copied driver runs (control): exit {code}\n{out}")
    sr = getattr(mod, "save_roots", None)
    roots = [os.path.normcase(os.path.abspath(r)) for r in (sr() if sr else [])]
    droot_mod = getattr(getattr(mod, "np_run", None), "DOA4_ROOT", None)
    check(droot_mod is not None and os.path.normcase(os.path.dirname(os.path.dirname(TOOLS))) in roots
          and os.path.normcase(os.path.abspath(droot_mod)) in roots,
          f"rp_pair save_roots: DOA4_ROOT and the folder holding this worktree: {roots}")


def rp_short(path):
    """The 8.3 short spelling Windows gives `path`, or None (short names off on the volume)."""
    import ctypes
    buf = ctypes.create_unicode_buffer(1024)
    n = ctypes.windll.kernel32.GetShortPathNameW(path, buf, 1024)
    return buf.value if 0 < n < 1024 else None


def rp_save_fixture(root):
    """The test's protected save with planted files, and every spelling class of rule E: (droot, user, planted, files, jroot,
    classes). files: an exe, a scenario and an answers file planted inside the save (a guard that let one through would
    start or read it: the scenario holds a line the driver would quote). jroot: a junction to the test's DOA4_ROOT.
    classes: [(class, needle the refusal names, spell(path) -> the value, DOA4_ROOT for the driver or None)]."""
    import _winapi
    droot, ud, cache = rp_setup(root)
    user = os.path.join(droot, "userdata")
    planted = os.path.join(user, "B13EBABEBABEBABE", "users_own.bin")
    os.makedirs(os.path.dirname(planted), exist_ok=True)
    with open(planted, "wb") as f:
        f.write(b"the user's save")
    files = {"exe": os.path.join(user, "game.cmd"), "scenario": os.path.join(user, "scen.txt"), "answers": os.path.join(user, "answers.txt")}
    shutil.copy(RP_FAKE, files["exe"])
    with open(files["scenario"], "w") as f:
        f.write("bogusplanted quit\n")
    with open(files["answers"], "w") as f:
        f.write("result\n")
    jroot = os.path.join(root, "jroot")
    if not os.path.exists(jroot):
        try:
            _winapi.CreateJunction(droot, jroot)
        except Exception as e:
            print("rp_pair E: no junction:", e)
    short = rp_short(user) or ""
    bs = os.sep

    def under(base, path):  # `path` (inside the save) spelled from `base` (a spelling of the save) on
        return base + path[len(user):]
    classes = [("slashes", "two slashes", lambda p: "//?/" + p.replace(bs, "/"), None),
               ("stream", "colon", lambda p: under(user + "::$INDEX_ALLOCATION", p), None),
               ("tilde", "~", lambda p: under(short, p), None),
               ("dot", "ends in a dot or a space", lambda p: under(user + ".", p), None),
               ("space", "ends in a dot or a space", lambda p: under(user + " ", p), None),
               ("rootlink", "user's save", lambda p: p, jroot),  # the root through a junction, the value in the real spelling
               ("valuelink", "user's save", lambda p: os.path.join(jroot, p[len(droot) + 1:]), None)]  # and the reverse
    return droot, user, planted, files, jroot, short, classes


def test_rp_pair_spellings(root):
    # E (fix round 2): every path option is refused when its text is not the one spelling the guard can compare (two slashes,
    # a colon after the drive, a ~ component, a component ending in a dot or a space), and compared against both roots in
    # both forms (as spelled and resolved), so a root given through a junction protects the real spelling and the reverse;
    # nothing is created, the planted save is never copied, the planted exe never started, the planted scenario never read
    droot, user, planted, files, jroot, short, classes = rp_save_fixture(root)
    check(os.path.isdir(os.path.join(jroot, "userdata")) and "~" in short and os.path.isdir(short)
          and os.path.isdir(user + "::$INDEX_ALLOCATION") and os.path.isdir(user + ".") and os.path.isdir(user + " "),
          f"rp_pair E: every spelling reaches the test's save (fixture precondition: a guard that let one through would use it): {short!r}")
    before = sorted(os.listdir(user))
    i = 0
    for cls, needle, spell, doa4_root in classes:
        cases = [("userdata", spell(user)), ("userdata-1", spell(os.path.join(user, "B13EBABEBABEBABE"))),
                 ("exe", spell(files["exe"])), ("scenario", spell(files["scenario"])), ("answers", spell(files["answers"]))]
        if cls in ("slashes", "stream"):
            cases.append(("runs", spell(os.path.join(user, "runs"))))
        for opt, value in cases:
            i += 1
            name = f"sp{i}"
            extra = ("--rp", "on") if opt == "answers" else ()
            code, out, made = rp_refused(root, name, "both quit\n", *extra, f"--{opt}", value, doa4_root=doa4_root)
            check(code == 2 and "verdict refused: " in out and f"--{opt} " in out and needle in out and "bogusplanted" not in out
                  and "nothing was created or started" in out,
                  f"rp_pair E {cls} --{opt}: refused before anything, naming the option and {needle!r}, the planted scenario unread: "
                  f"{value!r} exit {code}\n{out}")
            check(rp_nothing_made(made, name), f"rp_pair E {cls} --{opt}: nothing created: {made}")
    # every step of the resolution passes rule 1 too: a junction whose target is the save's 8.3 spelling is refused at the link
    import _winapi
    tl_link = os.path.join(root, "link_to_short")
    try:
        _winapi.CreateJunction(short, tl_link)
    except Exception as e:
        print("rp_pair E: no junction to the short spelling:", e)
    check(os.path.isdir(os.path.join(tl_link, "B13EBABEBABEBABE")) and "~" in os.readlink(tl_link),
          f"rp_pair E: a junction whose stored target is the save's 8.3 spelling (fixture precondition): {tl_link}")
    code, out, made = rp_refused(root, "sptl", "both quit\n", "--userdata", tl_link)
    check(code == 2 and "verdict refused: " in out and "--userdata " in out and "through a link" in out and "~" in out
          and rp_nothing_made(made, "sptl"),
          f"rp_pair E: a link to the save's 8.3 spelling is refused at the link, nothing created: exit {code}\n{out}")
    if os.path.exists(tl_link):
        os.rmdir(tl_link)  # the junction only
    check(sorted(os.listdir(user)) == before and rp_users_files(root, "users_own.bin") == [os.path.normcase(planted)]
          and not os.path.exists(os.path.join(user, "runs")),
          f"rp_pair E: nothing was created in the save and its planted file was never copied: {sorted(os.listdir(user))} "
          f"{rp_users_files(root, 'users_own.bin')}")
    # controls: the same options outside the save, spelled plainly, run (the rule refuses spellings, not options)
    outside = os.path.join(root, "outside_answers.txt")
    with open(outside, "w") as f:
        f.write("result\n")
    code, out, runs = rp_run(root, "spok", "both quit\n", "--solo", "--rp", "on", "--answers", outside, "--exe", RP_FAKE,
                             FAKE_RP_NO_ANSWERS="_1")
    check(code == 1 and rp_first(rp_verdict(runs, "spok")) == "verdict not judged: answers not applied for copy 1",
          f"rp_pair E: a plain --answers and --exe outside the save pass the guard (control; the stand-in omits the line): exit {code}\n{out}")
    code, out, runs = rp_run(root, "spjr", "both quit\n", "--solo", doa4_root=jroot)
    check(code == 0 and rp_first(rp_verdict(runs, "spjr")) == "verdict ok",
          f"rp_pair E: a DOA4_ROOT given through a junction runs with a save outside it (control): exit {code}\n{out}")
    if os.path.exists(jroot):
        os.rmdir(jroot)  # the junction only (rmdir never follows it)
    mod = rp_mod()
    sp = getattr(mod, "spelling_problem", None)
    good = ["C:/x/y", "C:\\x\\..\\y", "rel\\a.b", ".", "..\\x", "x/./y", "C:", "C:x", "a b\\c"]
    bad = ["//?/C:/x", "\\\\.\\C:", "C:/x:y", "ab:c", "C::", "1:/x", "C:/x/a~1", "~", "C:/x/y.", "C:/x/y /z", "C:/x/...", "C:/x/ "]
    got_good = [g for g in good if (sp(g) if sp else "missing") is not None]
    got_bad = [b for b in bad if (sp(b) if sp else None) is None]
    check(sp is not None and got_good == [] and got_bad == [],
          f"rp_pair spelling_problem: plain spellings pass {got_good} and every refused class is refused {got_bad}")


def rp_junction(target, link):
    """Makes the junction `link` to the folder `target`; False (and a note) when Windows refuses. A test removes each one it
    made with os.rmdir on the junction itself, never with a recursive delete of a tree that holds one."""
    import _winapi
    try:
        _winapi.CreateJunction(target, link)
        return True
    except Exception as e:
        print("rp_pair: no junction:", e)
        return False


def rp_drop_junctions(links):
    for link in links:
        if os.path.isjunction(link):
            os.rmdir(link)  # the junction only (rmdir never follows it)


def rp_driver_copy(root, *tree):
    """A copy of the driver (rp_pair.py and np_run.py) in <root>/<tree...>/wtx/tools; returns the copy's rp_pair.py. Its
    second protected root (the folder that holds "its worktree") is <root>/<tree...>, so <root>/<tree...>/userdata is a save
    under the test's temp folder that the real driver's location never names."""
    tools_copy = os.path.join(root, *tree, "wtx", "tools")
    os.makedirs(tools_copy)
    for f in ("rp_pair.py", "np_run.py"):
        shutil.copy(os.path.join(TOOLS, f), tools_copy)
    return os.path.join(tools_copy, "rp_pair.py")


def rp_load_copy(driver, doa4_root):
    """The copy `driver` of rp_pair.py loaded in this process as a module of its own, with the np_run beside it (not the np_run
    this process has loaded already) and DOA4_ROOT=`doa4_root` while it loads (np_run reads the variable once); None when it
    cannot be loaded. `doa4_root` is a folder under the test's temp folder; this process's own DOA4_ROOT, its module table
    and its import path are put back before the function returns."""
    saved_np, saved_path, saved_root = sys.modules.pop("np_run", None), list(sys.path), os.environ.get("DOA4_ROOT")
    os.environ["DOA4_ROOT"] = doa4_root
    try:
        spec = importlib.util.spec_from_file_location("rp_pair_copy", driver)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    except Exception as e:
        print("the copy of rp_pair.py did not load:", e)
        return None
    finally:
        sys.modules.pop("np_run", None)
        if saved_np is not None:
            sys.modules["np_run"] = saved_np
        sys.path[:] = saved_path
        if saved_root is None:
            os.environ.pop("DOA4_ROOT", None)
        else:
            os.environ["DOA4_ROOT"] = saved_root


class RpSpy:
    """The driver's file system calls, recorded (rule E of fix round 2; Q of fix round 4). While a call of the driver runs in
    this process, its os module and its open() are recorders, Run is replaced so nothing can start, and (roots given) the
    protected roots are the test's own. Every touched path is resolved AFTER the call (os.path.realpath; for a call that
    does not follow a link - lstat, readlink, rmdir, ... - only its parent folder is resolved), so a listing through a
    junction into the save counts as a touch inside the save although its text names another folder, and the lstat of a
    junction that sits outside the save does not. saves: the test's save folders; spellings: further texts that reach one
    and that realpath may not resolve (an 8.3 name, a stream name), matched as text."""
    OS_NAMES = {"lstat", "stat", "listdir", "scandir", "readlink", "makedirs", "mkdir", "rename", "replace", "remove", "rmdir", "access"}
    PATH_NAMES = {"isfile", "isdir", "exists", "lexists", "realpath", "islink", "isjunction", "getsize", "samefile"}
    NOFOLLOW = {"lstat", "readlink", "islink", "isjunction", "lexists", "rename", "replace", "remove", "rmdir"}

    def __init__(self, mod, saves, spellings=()):
        self.mod = mod
        self.real = [os.path.normcase(os.path.realpath(s)) for s in saves]
        self.texts = [os.path.normcase(s).replace("/", os.sep) for s in list(saves) + list(spellings) if s]
        self.touched, self.opened, self.started, self.hits = [], [], [], []
        self.calls = []  # (the call's name, its path) of every recorded call, open() among them, in order (fix round 5)

    def in_save(self, path, name="stat"):
        q = os.path.normcase(str(path)).replace("/", os.sep)
        for s in self.texts:  # as text: a spelling of the save, then its end, a separator, or what an odd spelling adds (: . space)
            for mine, save in ((q, s), (q.lstrip("\\/?."), s.lstrip("\\/?."))):
                if mine.startswith(save) and mine[len(save):len(save) + 1] in ("", os.sep, ":", ".", " "):
                    return True  # (NOT a sibling whose name only starts the same: userdata2)
        p = os.path.abspath(str(path))
        try:
            real = (os.path.join(os.path.realpath(os.path.dirname(p)), os.path.basename(p)) if name in self.NOFOLLOW
                    else os.path.realpath(p))
        except (OSError, ValueError):
            return False
        real = os.path.normcase(real)
        return any(real == s or real.startswith(s + os.sep) for s in self.real)

    def _note(self, name, path, into):
        into.append(str(path))
        self.calls.append((name, str(path)))
        if self.in_save(path, name):
            self.hits.append(f"{name} {path}")

    def _recorder(self, real, names):
        spy = self

        class Recorder:
            def __getattr__(self, name):
                attr = getattr(real, name)
                if name not in names:
                    return attr

                def wrapped(*a, **k):
                    try:
                        return attr(*a, **k)
                    finally:
                        spy._note(name, a[0] if a else "", spy.touched)  # after the call: what the path resolves to now
                return wrapped
        return Recorder()

    def _open(self, path, *a, **k):
        try:
            return open(path, *a, **k)
        finally:
            self._note("open", path, self.opened)

    def call(self, fn, roots=None):
        """fn() with the recorders in place; `roots`: what the driver's save_roots() gives meanwhile (None: its own). Returns
        fn's result, or 'raised <the exception>' (argparse exits; a mutant may raise anything)."""
        mod, spy = self.mod, self
        del self.touched[:], self.opened[:], self.started[:], self.hits[:], self.calls[:]

        class NoRun:
            def __init__(self, a, steps):
                spy.started.append(a.name)

            def execute(self):
                return 0

        class NoJob:
            def __init__(self, *a, **k):
                raise RuntimeError("the checks start no job")
        rec = self._recorder(os, self.OS_NAMES)
        rec.path = self._recorder(os.path, self.PATH_NAMES)
        new = {"os": rec, "Run": NoRun, "OwnJob": NoJob}
        if roots is not None:
            new["save_roots"] = lambda: list(roots)
        saved = {k: getattr(mod, k, None) for k in new}
        for k, v in new.items():
            setattr(mod, k, v)
        mod.open = self._open
        try:
            return fn()
        except BaseException as e:
            return f"raised {e!r}"
        finally:
            for k, v in saved.items():
                setattr(mod, k, v)
            if "open" in vars(mod):
                del mod.open

    def main(self, root, scen, args, roots=None, userdata=True, default_root=None, game_dir=None, runs=None, exe=None, name="gr"):
        """(exit code or 'raised ...', output) of the driver's main() for the run `gr` (--solo; `name`: another NAME, given
        to the driver as it is) under the recorders.
        default_root / game_dir: np_run.DOA4_ROOT / np_run.GAME_DIR while main runs (the default save source is
        <DOA4_ROOT>/np_phase0/ud_pristine; GAME_DIR is every copy's --game_data_root, by default a folder that does not exist
        under the test's folder); runs: the --runs value (default
        <root>/gruns); userdata=False: no --userdata (the arguments may name one)."""
        import signal as sig
        mod = self.mod
        old_break = sig.getsignal(sig.SIGBREAK) if hasattr(sig, "SIGBREAK") else None
        old_root, old_game = mod.np_run.DOA4_ROOT, mod.np_run.GAME_DIR
        if default_root is not None:
            mod.np_run.DOA4_ROOT = default_root
        mod.np_run.GAME_DIR = game_dir or os.path.join(root, "nogame", "xex", "DOA4")  # (never the real game data folder)
        buf = io.StringIO()

        def run_main():
            with contextlib.redirect_stdout(buf):
                return mod.main([name, "--exe", exe or RP_FAKE, "--runs", runs or os.path.join(root, "gruns"), "--scenario", scen,
                                 *(("--userdata", os.path.join(root, "pristine")) if userdata else ()),
                                 "--cache", os.path.join(root, "gcache"), "--solo", *args])
        try:
            code = self.call(run_main, roots=roots)
        finally:
            mod.np_run.DOA4_ROOT, mod.np_run.GAME_DIR = old_root, old_game
            if old_break is not None:
                sig.signal(sig.SIGBREAK, old_break)
        return code, buf.getvalue()


def test_rp_pair_guard_reads(root):
    # E (fix round 2): the guard finds a value in the save without opening, listing or stat-ing anything in it, and the
    # scenario and the answers file are opened only after every path check passed. In this process: main() with the os
    # module and open() of the driver replaced by recorders (RpSpy), Run replaced so nothing can start, and the protected
    # roots set to this test's own (the real save is never named).
    mod = rp_mod()
    droot, user, planted, files, jroot, short, classes = rp_save_fixture(root)
    scen = os.path.join(root, "outside_scen.txt")
    with open(scen, "w") as f:
        f.write("1 quit\n")
    answers = os.path.join(root, "outside_answers.txt")
    with open(answers, "w") as f:
        f.write("result\n")
    if mod is None:
        check(False, "rp_pair guard reads: the driver loads")
        return
    spy = RpSpy(mod, [user], [short, os.path.join(jroot, "userdata")])
    touched, opened, started = spy.touched, spy.opened, spy.started

    def main_with(args, doa4_root=droot, userdata=True, default_root=None):
        # default_root: np_run.DOA4_ROOT while main runs (the default save source is <it>/np_phase0/ud_pristine)
        return spy.main(root, scen, args, roots=[doa4_root], userdata=userdata, default_root=default_root)
    # control: every path outside the save, spelled plainly: the scenario and the answers file are opened, the run would
    # start, and the recorder sees the driver's file system calls (a recorder that sees nothing would pass every case below)
    code, out = main_with(["--rp", "on", "--answers", answers])
    norm = [os.path.normcase(p) for p in opened]
    check(code == 0 and started == ["gr"] and os.path.normcase(scen) in norm and os.path.normcase(answers) in norm and len(touched) >= 3,
          f"rp_pair guard reads: control: the run starts, the scenario and the answers file are read, calls are recorded: "
          f"{code} {started} {opened} {len(touched)}\n{out}")
    # Q (fix round 4, M-b): the recorder sees through links. A junction whose own text names no save, into the save: a
    # listing through it is a touch inside the save (the recorder of fix round 3 matched text and missed it), while the
    # lstat of the junction itself, which sits outside the save, is not
    jq = os.path.join(root, "jq")
    rp_junction(os.path.join(user, "B13EBABEBABEBABE"), jq)

    def through():
        return sorted(mod.os.listdir(jq)), mod.os.lstat(jq) is not None
    got = spy.call(through, roots=[droot])
    check(got == (["users_own.bin"], True) and spy.hits == [f"listdir {jq}"] and len(touched) == 2,
          f"rp_pair guard reads: the recorder counts a listing through a junction into the save, NOT the lstat of the junction "
          f"itself: {got} hits {spy.hits} touched {touched}")
    rp_drop_junctions([jq])
    for cls, needle, spell, doa4_root in classes:
        for opt in ("exe", "scenario", "answers", "userdata", "runs", "cache"):
            target = files.get(opt) or os.path.join(user, "B13EBABEBABEBABE")
            code, out = main_with(["--rp", "on", "--answers", answers, f"--{opt}", spell(target)], doa4_root=doa4_root or droot)
            inside = list(spy.hits)
            read = [p for p in opened if os.path.normcase(p) in (os.path.normcase(scen), os.path.normcase(answers))]
            check(code == 2 and started == [] and inside == [] and read == [] and f"--{opt} " in out,
                  f"rp_pair guard reads {cls} --{opt}: refused, nothing started, nothing in the save opened, listed or stat-ed, and "
                  f"neither the scenario nor the answers file read before the refusal: {code} started {started} inside {inside[:4]} "
                  f"read {read}\n{out}")
    # H, I and J (fix round 3): a save source that contains the save (the root, its parent, the root through a junction, the
    # real spelling while the root is given through a junction), a source holding a link (to the save, or to a harmless
    # folder), and the default source under a DOA4_ROOT inside the save: each refused naming its rule, nothing in the save
    # opened, listed or stat-ed. (H and J are path checks: the scenario and the answers file are not read before them. I is
    # the walk of a source that passed every path check, after the files were read, so `read` is not asked of it.)
    srcs = rp_link_sources(root, user)
    inner = os.path.join(user, "inner")
    for cls, args, roots_at, needle, path_check, kw in (
            ("H root", ["--userdata", droot], droot, "contains the user's save folder", True, {}),
            ("H root -1", ["--userdata-1", droot], droot, "contains the user's save folder", True, {}),
            ("H parent", ["--userdata", root], droot, "contains the user's save folder", True, {}),
            ("H junction", ["--userdata", jroot], droot, "contains the user's save folder", True, {}),
            ("H rootlink", ["--userdata", droot], jroot, "contains the user's save folder", True, {}),
            ("I link to save", ["--userdata", srcs["save"]], droot, "reparse point", False, {}),
            ("I harmless link", ["--userdata-1", srcs["harmless"]], droot, "reparse point", False, {}),
            ("J default", [], droot, "the default save source", True, {"userdata": False, "default_root": inner})):
        code, out = main_with(["--rp", "on", "--answers", answers, *args], doa4_root=roots_at, **kw)
        inside = list(spy.hits)
        read = [p for p in opened if os.path.normcase(p) in (os.path.normcase(scen), os.path.normcase(answers))]
        check(code == 2 and started == [] and inside == [] and (read == [] or not path_check) and needle in out,
              f"rp_pair guard reads {cls}: refused naming {needle!r}, nothing started, nothing in the save opened, listed or "
              f"stat-ed: {code} started {started} inside {inside[:4]} read {read}\n{out}")
    rp_drop_links(srcs)
    if os.path.exists(jroot):
        os.rmdir(jroot)  # the junction only
    # Q and N (fix round 4, F1): one case with the driver's REAL save_roots(), two roots. A copy of the driver in
    # <root>/qdoa4/wtx/tools protects <root>/qdoa4/userdata (its second root, a save under this test's folder); its DOA4_ROOT
    # lies inside that save while --userdata and --cache are given, so every path option is harmless and only the root
    # itself can lead into the save. The driver of fix round 3 resolved that root (os.path.realpath) inside the save and
    # accepted the run.
    save2 = os.path.join(root, "qdoa4", "userdata")
    inner2 = os.path.join(save2, "inner")
    mod2 = rp_load_copy(rp_driver_copy(root, "qdoa4"), inner2)
    os.makedirs(inner2)
    if mod2 is None:
        check(False, "rp_pair guard reads: the copy of the driver loads (two roots)")
        return
    spy2 = RpSpy(mod2, [save2])
    roots2 = [os.path.normcase(os.path.abspath(r)) for r in mod2.save_roots()]
    code, out = spy2.main(root, scen, ["--rp", "on", "--answers", answers])
    read = [p for p in spy2.opened if os.path.normcase(p) in (os.path.normcase(scen), os.path.normcase(answers))]
    check(roots2 == [os.path.normcase(inner2), os.path.normcase(os.path.join(root, "qdoa4"))],
          f"rp_pair guard reads: the copy's own two roots: DOA4_ROOT inside the second root's save (fixture precondition): {roots2}")
    check(code == 2 and spy2.started == [] and spy2.hits == [] and read == [] and "DOA4_ROOT" in out and "user's save folder" in out,
          f"rp_pair guard reads, the real save_roots: a DOA4_ROOT inside the other root's save refuses the run, nothing started, "
          f"nothing in that save opened, listed, stat-ed or resolved, neither file read: {code} started {spy2.started} inside "
          f"{spy2.hits[:4]} read {read}\n{out}")


def rp_link_sources(root, user):
    """Save sources that hold a junction (fix round 3, I), each otherwise a copy of the test's pristine save: {"save": a source
    whose B13EBABEBABEBABE/jsave is a junction to the test's save `user`, "harmless": a source whose jharm is a junction to
    <root>/harmless (a folder with one file), "links": every junction made}."""
    import _winapi
    harmless = os.path.join(root, "harmless")
    os.makedirs(harmless, exist_ok=True)
    with open(os.path.join(harmless, "harmless.bin"), "wb") as f:
        f.write(b"harmless")
    out = {"links": []}
    for key, rel, target in (("save", os.path.join("B13EBABEBABEBABE", "jsave"), user), ("harmless", "jharm", harmless)):
        src = os.path.join(root, f"src_{key}")
        if not os.path.exists(src):
            shutil.copytree(os.path.join(root, "pristine"), src)
        link = os.path.join(src, rel)
        try:
            _winapi.CreateJunction(target, link)
            out["links"].append(link)
        except Exception as e:
            print("rp_pair I: no junction:", e)
        out[key] = src
    return out


def rp_drop_links(srcs):
    for link in srcs["links"]:
        if os.path.isjunction(link):
            os.rmdir(link)  # the junction only (rmdir never follows it)


def rp_entries(top):
    """The number of files and folders under `top` (links not followed), 0 if it does not exist."""
    return sum(len(d) + len(f) for _, d, f in os.walk(top)) if os.path.isdir(top) else 0


def test_rp_pair_source_guard(root):
    # H (fix round 3, C1): a save source (--userdata, --userdata-1, --userdata-2) that CONTAINS the user's save is refused
    # like one inside it, at every step of its resolution and against both forms of the root. I (C2): a source that holds a
    # link of any kind (a junction to the save, or to a harmless folder), a file with more than one name (a hard link) or
    # more than 2000 entries is refused before anything is created; a link that appears after the walk ends the run before
    # any copy of the game starts. H's DOA4_ROOT is one level down (<root>/hp/doa4root) so the run folders lie outside every
    # source tried: a guard that let one through would copy a planted file into a run folder, where the last checks find it.
    import _winapi
    rp_setup(root)
    pristine = os.path.join(root, "pristine")
    hp = os.path.join(root, "hp")
    hroot = os.path.join(hp, "doa4root")
    user = os.path.join(hroot, "userdata")
    planted = os.path.join(user, "B13EBABEBABEBABE", "users_own_h.bin")
    os.makedirs(os.path.dirname(planted))
    with open(planted, "wb") as f:
        f.write(b"the user's save")
    jh = os.path.join(root, "jh")
    try:
        _winapi.CreateJunction(hroot, jh)
    except Exception as e:
        print("rp_pair H: no junction:", e)
    check(os.path.isdir(os.path.join(jh, "userdata", "B13EBABEBABEBABE")),
          "rp_pair H: the junction to the root reaches its save (fixture precondition)")
    before = sorted(os.listdir(user))
    shown = (os.path.join(hroot, "userdata").lower(), os.path.join(jh, "userdata").lower())
    cases = []
    for opt, tag in (("userdata", "u"), ("userdata-1", "1")):
        cases += [(f"hr{tag}", opt, hroot, hroot), (f"hp{tag}", opt, hp, hroot), (f"hj{tag}", opt, jh, hroot),
                  (f"hl{tag}", opt, hroot, jh)]  # the root, its parent, the root through a junction, the roots through one
    cases.append(("hr2", "userdata-2", hroot, hroot))
    for name, opt, value, doa4_root in cases:
        code, out, made = rp_refused(root, name, "both quit\n", f"--{opt}", value, doa4_root=doa4_root)
        check(code == 2 and "verdict refused: " in out and f"--{opt} {value}: " in out and "contains the user's save folder" in out
              and any(s in out.lower() for s in shown) and "nothing was created or started" in out,
              f"rp_pair H {name}: --{opt} {value} (DOA4_ROOT {doa4_root}) is refused naming the option, the value and the save "
              f"folder it contains: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair H {name}: nothing created: {made}")
    # the drive root (text only: a real drive root is never walked or copied here), the siblings whose names start like the
    # save's or the root's (a compare without the separator would refuse them), and a non-source (the direction is H's only)
    mod = rp_mod()
    usp = getattr(mod, "user_save_problem", None)

    def usp_of(path, source):
        try:
            return usp(path, [hroot], source=source) if usp else "missing"
        except Exception as e:
            return f"raised {e!r}"
    drive = os.path.splitdrive(hroot)[0]
    for value in (drive + os.sep, drive + "/", drive.lower() + os.sep):
        got = usp_of(value, True)
        check(isinstance(got, str) and "contains the user's save folder" in got,
              f"rp_pair H: the drive root {value!r} contains the save (compared as text): {got!r}")
    for value in (os.path.join(hroot, "userdata2"), os.path.join(hroot, "userd"), os.path.join(hp, "doa4roo")):
        check(usp_of(value, True) is None, f"rp_pair H: {value} is a sibling, not a folder that holds the save: {usp_of(value, True)!r}")
    check(usp_of(hroot, False) is None, f"rp_pair H: the 'contains' direction applies to save sources only: {usp_of(hroot, False)!r}")
    for name, sib in (("hsib2", "userdata2"), ("hsibd", "userd")):  # end to end: such a sibling is copied as a save source
        shutil.copytree(pristine, os.path.join(hroot, sib))
        code, out, runs = rp_run(root, name, "both quit\n", "--solo", "--userdata", os.path.join(hroot, sib), doa4_root=hroot)
        check(code == 0 and rp_first(rp_verdict(runs, name)) == "verdict ok"
              and os.path.exists(os.path.join(runs, f"{name}_1", "ud", "B13EBABEBABEBABE", "save.bin")),
              f"rp_pair H: the sibling {sib} is not refused by H (control): exit {code}\n{out}")
    if os.path.isjunction(jh):
        os.rmdir(jh)  # the junction only
    check(sorted(os.listdir(user)) == before and rp_users_files(root, "users_own_h.bin") == [os.path.normcase(planted)],
          f"rp_pair H: nothing was created in the save and its planted file was never copied: {sorted(os.listdir(user))} "
          f"{rp_users_files(root, 'users_own_h.bin')}")
    # I: the test's own DOA4_ROOT (<root>/doa4root) protects <root>/doa4root/userdata with a planted file
    duser = os.path.join(root, "doa4root", "userdata")
    dplanted = os.path.join(duser, "B13EBABEBABEBABE", "users_own_i.bin")
    os.makedirs(os.path.dirname(dplanted))
    with open(dplanted, "wb") as f:
        f.write(b"the user's save")
    srcs = rp_link_sources(root, duser)
    check(len(srcs["links"]) == 2 and os.path.exists(os.path.join(srcs["save"], "B13EBABEBABEBABE", "jsave", "B13EBABEBABEBABE", "users_own_i.bin")),
          "rp_pair I: the junction inside the source reaches the save (fixture precondition)")
    hard = os.path.join(root, "src_hard")
    shutil.copytree(pristine, hard)
    linked = os.path.join(hard, "B13EBABEBABEBABE", "linked.bin")
    os.link(dplanted, linked)  # a second name of the save's planted file inside the source
    check(os.lstat(linked).st_nlink == 2, f"rp_pair I: os.lstat reports the hard link's count (fixture precondition): {os.lstat(linked).st_nlink}")
    big = {}
    for n in (2000, 2001):  # files and folders together: B13EBABEBABEBABE and its save.bin, then n - 2 files
        big[n] = os.path.join(root, f"src_{n}")
        shutil.copytree(pristine, big[n])
        for i in range(n - 2):
            open(os.path.join(big[n], f"f{i:04d}.bin"), "wb").close()
    check(rp_entries(big[2000]) == 2000 and rp_entries(big[2001]) == 2001, "rp_pair I: 2000 and 2001 entries (fixture precondition)")
    for name, opt, value, needles in (("ij", "userdata", srcs["save"], ("jsave", "reparse point")),
                                      ("ij1", "userdata-1", srcs["save"], ("jsave", "reparse point")),
                                      ("ih", "userdata", srcs["harmless"], ("jharm", "reparse point")),
                                      ("ih2", "userdata-2", srcs["harmless"], ("jharm", "reparse point")),
                                      ("ik", "userdata", hard, ("linked.bin", "hard link")),
                                      ("ib", "userdata", big[2001], ("more than 2000 entries",))):
        code, out, made = rp_refused(root, name, "both quit\n", f"--{opt}", value)
        check(code == 2 and "verdict refused: " in out and f"--{opt} {value}: " in out and all(n in out for n in needles)
              and "nothing was created or started" in out,
              f"rp_pair I {name}: --{opt} {value} is refused naming {needles}: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair I {name}: nothing created: {made}")
    code, out, runs = rp_run(root, "i2000", "both quit\n", "--solo", "--userdata", big[2000])
    check(code == 0 and rp_first(rp_verdict(runs, "i2000")) == "verdict ok" and rp_entries(os.path.join(runs, "i2000_1", "ud")) == 2000,
          f"rp_pair I: a source of exactly 2000 entries is accepted and copied whole: exit {code} "
          f"{rp_entries(os.path.join(runs, 'i2000_1', 'ud'))}\n{out}")
    # a junction that appears after the walk passed the source and before the copy: the copy meets it and the run ends
    # before any copy of the game is started (the route of an error in prepare: a driver error before the first launch)
    seam = os.path.join(root, "seam_driver.py")
    with open(seam, "w") as f:
        f.write(RP_SEAM)
    late = os.path.join(root, "src_late")
    shutil.copytree(pristine, late)
    link = os.path.join(late, "B13EBABEBABEBABE", "jlate")
    code, out, runs = rp_run(root, "ilate", "both quit\n", "--userdata", late, driver=seam, RP_SEAM="linkafterwalk",
                             RP_SEAM_LINK=link, DOA4_SEAM_LINK_TARGET=duser)
    v = rp_verdict(runs, "ilate")
    check(os.path.isjunction(link), f"rp_pair I: the seam made the late junction (fixture precondition): {link}")
    check(code == 1 and rp_first(v).startswith("verdict failed: before the first launch: driver error: ") and "jlate" in rp_first(v)
          and "reparse point" in rp_first(v),
          f"rp_pair I: a link met during the copy ends the run as a driver error before the first launch: exit {code}\n{v}\n{out}")
    check(rp_field(v, 1, "exit") == "not started" and rp_field(v, 2, "exit") == "not started"
          and not any(os.path.exists(os.path.join(runs, f"ilate_{n}", f)) for n in (1, 2) for f in ("pid.txt", "fake_report.txt")),
          f"rp_pair I: no copy of the game was started: {rp_field(v, 1, 'exit')!r} {rp_field(v, 2, 'exit')!r}\n{v}")
    # Task 11 fix round, B1 (R147 (2), R149 (1)): a copy that was not started still has its game-log line, and a run
    # folder with no game log gives the "0 files" form as the whole line, nothing after it
    no_logs = not any(os.path.exists(os.path.join(runs, f"ilate_{n}", f)) for n in (1, 2) for f in ("game.log", "game.1.log"))
    check(no_logs and rp_field(v, 1, "game log") == "0 files" and rp_field(v, 2, "game log") == "0 files",
          f"rp_pair I: each not-started copy's verdict has the line 'copy N game log: 0 files' (no game log in its folder: "
          f"{no_logs}): {rp_field(v, 1, 'game log')!r} {rp_field(v, 2, 'game log')!r}\n{v}")
    if os.path.isjunction(link):
        os.rmdir(link)  # the junction only
    rp_drop_links(srcs)
    check(rp_users_files(root, "users_own_i.bin") == [os.path.normcase(dplanted)]
          and rp_users_files(root, "linked.bin") == [os.path.normcase(linked)],
          f"rp_pair I: the save's planted file was never copied, nor its second name: {rp_users_files(root, 'users_own_i.bin')} "
          f"{rp_users_files(root, 'linked.bin')}")


def test_rp_pair_default_source(root):
    # J (fix round 3, C3): the default save source <DOA4_ROOT>/np_phase0/ud_pristine (no --userdata) goes through the same
    # checks as a given one. A copy of the driver in <root>/jdoa4/wtx/tools protects <root>/jdoa4/userdata (its second
    # root); --cache is given, so only the default source can carry the save's planted file.
    # (Fix round 4: a DOA4_ROOT that itself lies inside that save, this test's first fixture, is refused as a root now (N),
    # before any source is looked at: test_rp_pair_roots has that case. J's own case is a root OUTSIDE the save whose default
    # source leads into it: <root>/jd3/np_phase0 is a junction to a folder inside the save, so the roots pass and only the
    # default source, followed link by link, reaches the planted file.)
    droot, ud, cache = rp_setup(root)
    tools_copy = os.path.join(root, "jdoa4", "wtx", "tools")
    os.makedirs(tools_copy)
    for f in ("rp_pair.py", "np_run.py"):
        shutil.copy(os.path.join(TOOLS, f), tools_copy)
    driver = os.path.join(tools_copy, "rp_pair.py")
    inner = os.path.join(root, "jdoa4", "userdata", "inner")
    default = os.path.join(inner, "np_phase0", "ud_pristine")
    shutil.copytree(ud, default)
    planted = os.path.join(default, "users_own_j.bin")
    with open(planted, "wb") as f:
        f.write(b"the user's save")
    jd3 = os.path.join(root, "jd3")
    os.makedirs(jd3)
    jlink = os.path.join(jd3, "np_phase0")
    check(rp_junction(os.path.join(inner, "np_phase0"), jlink) and os.path.exists(os.path.join(jlink, "ud_pristine", "users_own_j.bin")),
          "rp_pair J: the default source of a root outside the save reaches the save's planted file (fixture precondition)")
    for name, extra in (("jd", ()), ("jds", ("--solo",))):
        code, out, made = rp_refused(root, name, "both quit\n", *extra, driver=driver, doa4_root=jd3, userdata=False)
        check(code == 2 and "verdict refused: " in out and "the default save source" in out and "user's save folder" in out
              and "nothing was created or started" in out,
              f"rp_pair J {name}: the default source inside the save is refused, naming it: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair J {name}: nothing created: {made}")
    rp_drop_junctions([jlink])
    check(rp_users_files(root, "users_own_j.bin") == [os.path.normcase(planted)],
          f"rp_pair J: the planted file was never copied: {rp_users_files(root, 'users_own_j.bin')}")
    # controls: a DOA4_ROOT outside the save runs from its default source; a junction inside that default source refuses it (I)
    okroot = os.path.join(root, "jok")
    okdefault = os.path.join(okroot, "np_phase0", "ud_pristine")
    shutil.copytree(ud, okdefault)
    with open(os.path.join(okdefault, "default_marker.bin"), "wb") as f:
        f.write(b"the default source")
    code, out, runs = rp_run(root, "jo", "both quit\n", "--solo", driver=driver, doa4_root=okroot, userdata=False)
    check(code == 0 and rp_first(rp_verdict(runs, "jo")) == "verdict ok" and os.path.exists(os.path.join(runs, "jo_1", "ud", "default_marker.bin")),
          f"rp_pair J: with no --userdata the default source is copied (control): exit {code}\n{out}")
    import _winapi
    link = os.path.join(okdefault, "jharm")
    os.makedirs(os.path.join(root, "harmless"))
    try:
        _winapi.CreateJunction(os.path.join(root, "harmless"), link)
    except Exception as e:
        print("rp_pair J: no junction:", e)
    code, out, made = rp_refused(root, "jl", "both quit\n", "--solo", driver=driver, doa4_root=okroot, userdata=False)
    check(os.path.isjunction(link) and code == 2 and "the default save source" in out and "jharm" in out and "reparse point" in out
          and rp_nothing_made(made, "jl"),
          f"rp_pair J: the default source is walked like a given one (a junction in it refuses the run): exit {code}\n{out}")
    if os.path.isjunction(link):
        os.rmdir(link)  # the junction only


def test_rp_pair_source_copy(root):
    # I (fix round 3): the driver's own copy of a save source (copy_source, entry by entry, no link followed) gives what
    # shutil.copytree gave for a plain tree: the same relative paths, bytes, modification times, attributes and modes, on a
    # tree with nested folders, an empty folder, an empty file and a read-only file whose times are set far in the past (a
    # copy that does not carry the times would differ). And the walk stops at the limit: a 2500-entry source is refused after
    # at most 2000 entries were looked at.
    import stat as stat_mod
    mod = rp_mod()
    src = os.path.join(root, "csrc")
    files = {os.path.join("a", "b", "deep.bin"): b"deep bytes", "empty.bin": b"", "ro.bin": b"read only", "top.bin": b"top"}
    for rel, data in files.items():
        os.makedirs(os.path.dirname(os.path.join(src, rel)) or src, exist_ok=True)
        with open(os.path.join(src, rel), "wb") as f:
            f.write(data)
    os.makedirs(os.path.join(src, "a", "empty_dir"))
    t = 1_000_000_000 * 1_500_000_000  # 2017, in ns
    for i, rel in enumerate(sorted(files)):
        os.utime(os.path.join(src, rel), ns=(t + i * 7_000_000_000, t + i * 3_000_000_000))
    for i, rel in enumerate((os.path.join("a", "b"), os.path.join("a", "empty_dir"), "a", "")):  # folders after their contents
        os.utime(os.path.join(src, rel) if rel else src, ns=(t - i * 5_000_000_000, t - i * 11_000_000_000))
    os.chmod(os.path.join(src, "ro.bin"), stat_mod.S_IREAD)

    def snapshot(top):  # every stat first, then the bytes (reading a file must not move what is compared)
        out = {}
        for d, dirs, fs in os.walk(top):
            for x in dirs + fs:
                p = os.path.join(d, x)
                s = os.lstat(p)
                out[os.path.relpath(p, top)] = [os.path.isdir(p), s.st_mtime_ns, s.st_file_attributes, s.st_mode]
        s = os.lstat(top)
        out["."] = [True, s.st_mtime_ns, s.st_file_attributes, s.st_mode]
        for rel, row in out.items():
            if not row[0]:
                with open(os.path.join(top, rel), "rb") as f:
                    row.append(f.read())
        return out
    ref = os.path.join(root, "cref")
    shutil.copytree(src, ref)
    mine = os.path.join(root, "cmine")
    cp = getattr(mod, "copy_source", None)
    try:
        result = cp(src, mine) if cp else "missing"
    except Exception as e:
        result = f"raised {e!r}"
    want, got = snapshot(ref), snapshot(mine) if os.path.isdir(mine) else {}
    check(result is None and len(want) == 8 and want[os.path.join("a", "b", "deep.bin")][1] == t and want["."][1] == t - 33_000_000_000
          and got == want,
          f"rp_pair copy_source: the same paths, bytes, times, attributes and modes as shutil.copytree: {result!r}\n"
          f"differ: {sorted(k for k in set(want) | set(got) if want.get(k) != got.get(k))}")
    for top in (src, ref, mine):
        if os.path.exists(os.path.join(top, "ro.bin")):
            os.chmod(os.path.join(top, "ro.bin"), stat_mod.S_IREAD | stat_mod.S_IWRITE)  # (so the test's folder can be removed)
    big = os.path.join(root, "cbig")
    os.makedirs(big)
    for i in range(2500):
        open(os.path.join(big, f"f{i:04d}.bin"), "wb").close()
    calls = []

    class CountOs:
        def __getattr__(self, name):
            attr = getattr(os, name)
            if name not in ("lstat", "stat"):
                return attr

            def counted(*a, **k):
                calls.append(name)
                return attr(*a, **k)
            return counted
    walk = getattr(mod, "source_problem", None)
    real_os = mod.os
    mod.os = CountOs()
    try:
        why = walk(big) if walk else "missing"
    except Exception as e:
        why = f"raised {e!r}"
    finally:
        mod.os = real_os
    check(isinstance(why, str) and "more than 2000 entries" in why and 0 < len(calls) <= 2000,
          f"rp_pair source_problem: a 2500-entry source is refused after at most 2000 entries were looked at: {why!r} {len(calls)} stats")


def test_rp_pair_roots(root):
    # N (fix round 4, F1): the roots are inputs too (DOA4_ROOT comes from the environment, the second root from where the
    # driver's file sits). Before anything resolves or opens a root, each root is checked like a path value against the other
    # root's userdata: by text, at every step of its own resolution. A root at or inside the other root's userdata refuses
    # the run (exit 2), nothing opened inside that save and nothing created; a root that contains the other root is normal.
    # A copy of the driver in <root>/ndoa4/wtx/tools protects <root>/ndoa4/userdata (its second root, with a planted file);
    # --userdata and --cache are given, so only the root itself can lead into that save.
    rp_setup(root)
    driver = rp_driver_copy(root, "ndoa4")
    r2 = os.path.join(root, "ndoa4")
    save2 = os.path.join(r2, "userdata")
    planted = os.path.join(save2, "B13EBABEBABEBABE", "users_own_n.bin")
    os.makedirs(os.path.dirname(planted))
    with open(planted, "wb") as f:
        f.write(b"the user's save")
    inner = os.path.join(save2, "inner")
    os.makedirs(inner)
    jn = os.path.join(root, "jn")  # a junction outside the save whose target is a folder inside it
    jr2 = os.path.join(root, "jr2")  # a junction to the second root
    links = [l for t, l in ((inner, jn), (r2, jr2)) if rp_junction(t, l)]
    rev = os.path.join(root, "nrev")  # the other direction: the driver's own "worktree" inside DOA4_ROOT's userdata
    driver_rev = rp_driver_copy(root, "nrev", "userdata")
    try:
        check(len(links) == 2 and os.path.samefile(jn, inner) and os.path.samefile(jr2, r2),
              "rp_pair N: the junctions reach the folder inside the save and the second root (fixture precondition)")
        before = sorted(os.listdir(save2))
        for name, drv, doa4_root, needles in (
                ("na", driver, inner, ("DOA4_ROOT", inner)),  # inside, as text
                ("nb", driver, save2, ("DOA4_ROOT", save2)),  # the save folder itself
                ("nc", driver, jn, ("DOA4_ROOT", jn, "through a link")),  # inside only once its junction is followed
                ("nd", driver_rev, rev, ("the folder that holds the driver's worktree",))):  # the second root in the first's
            code, out, made = rp_refused(root, name, "both quit\n", "--solo", driver=drv, doa4_root=doa4_root)
            # (the refusal must be the roots' own: with DOA4_ROOT inside the save the game data folder under it is refused
            # too, rule 5, but only after the root was resolved inside the save)
            check(code == 2 and "verdict refused: " in out and "user's save folder" in out and all(n in out for n in needles)
                  and "a protected root is never inside another root's save" in out and "nothing was created or started" in out,
                  f"rp_pair N {name}: a root at or inside the other root's userdata refuses the run, naming {needles}: exit {code}\n{out}")
            check(rp_nothing_made(made, name), f"rp_pair N {name}: nothing created: {made}")
        check(sorted(os.listdir(save2)) == before and rp_users_files(root, "users_own_n.bin") == [os.path.normcase(planted)],
              f"rp_pair N: nothing was created in the save and its planted file was never copied: {sorted(os.listdir(save2))} "
              f"{rp_users_files(root, 'users_own_n.bin')}")
        # controls: a root that CONTAINS the other root, and a root in a sibling folder whose name starts like userdata, run
        for name, doa4_root in (("ne", root), ("nf", os.path.join(r2, "userdata2", "x"))):
            code, out, runs = rp_run(root, name, "both quit\n", "--solo", driver=driver, doa4_root=doa4_root)
            check(code == 0 and rp_first(rp_verdict(runs, name)) == "verdict ok",
                  f"rp_pair N {name}: DOA4_ROOT {doa4_root} is not refused (control): exit {code}\n{out}")
        # in this process, under the recorder: what the check looks at. A root refused by its text is refused before ANY file
        # system call; one refused through a link has touched nothing inside the save (the junction itself sits outside it).
        mod = rp_mod()
        rpb = getattr(mod, "roots_problem", None)
        spy = RpSpy(mod, [save2]) if mod is not None else None

        def rp_of(roots):
            if rpb is None:
                return "missing", [], []
            got = spy.call(lambda: rpb(list(roots)))
            return got, list(spy.touched), list(spy.hits)

        def refused(got):
            return isinstance(got, str) and not got.startswith("raised") and "user's save folder" in got
        for tag, roots in (("inside", [inner, r2]), ("the save itself", [save2, r2]), ("the second root named first", [r2, inner]),
                           ("upper case", [inner.upper(), r2])):
            got, touched, hits = rp_of(roots)
            check(refused(got) and touched == [],
                  f"rp_pair roots_problem {tag}: refused by text, before any root is resolved or opened (no file system call "
                  f"at all): {got!r} touched {touched[:4]}")
        for tag, roots in (("a root through a junction", [jn, r2]), ("the other root through a junction", [inner, jr2]),
                           ("both through junctions", [jn, jr2])):
            got, touched, hits = rp_of(roots)
            check(refused(got) and touched != [] and hits == [],
                  f"rp_pair roots_problem {tag}: refused at the link step, nothing inside the save looked at: {got!r} inside {hits[:4]}")
        # a root whose own path has a folder named userdata that is NOT the other root's save: walked once the other root is
        # resolved to its end, and accepted; two such roots cannot be told from a save without opening one, and are refused
        unrelated = [os.path.join(root, "nu1", "userdata", "x"), os.path.join(root, "nu2", "userdata", "y")]
        for path in unrelated:
            os.makedirs(path)
        got, touched, hits = rp_of([unrelated[0], r2])
        check(got is None and touched != [] and hits == [],
              f"rp_pair roots_problem: a root with a userdata folder on its path that is not the other root's save passes: {got!r} {hits[:4]}")
        got, touched, hits = rp_of(unrelated)
        check(isinstance(got, str) and "named userdata" in got and touched == [],
              f"rp_pair roots_problem: two roots that each have a folder named userdata on their path are refused before either "
              f"is opened: {got!r} touched {touched[:4]}")
        wrong = []
        for tag, roots in (("contains the other root", [root, r2]), ("is contained by it", [os.path.join(r2, "wtx"), r2]),
                           ("sibling userdata2", [os.path.join(r2, "userdata2", "x"), r2]), ("sibling userd", [os.path.join(r2, "userd"), r2]),
                           ("the same root twice", [r2, r2]), ("through a harmless junction", [jr2, os.path.join(root, "doa4root")])):
            got, touched, hits = rp_of(roots)
            if got is not None or hits != []:
                wrong.append((tag, got, hits[:2]))
        check(wrong == [], f"rp_pair roots_problem: roots that are not in each other's userdata pass (a compare without the "
              f"separator would refuse the siblings): {wrong}")
        got, touched, hits = rp_of(["//?/" + r2.replace(os.sep, "/"), os.path.join(root, "doa4root")])
        check(isinstance(got, str) and "two slashes" in got and touched == [],
              f"rp_pair roots_problem: a root in a spelling the guard cannot compare as text is refused like a path value: {got!r}")
    finally:
        rp_drop_junctions(links)


def test_rp_pair_derived(root):
    # O (fix round 4): the census of inputs. Every path the driver builds itself and then opens, lists, creates or hands to
    # a copy goes through the options' check before anything is looked at: the game data folder <DOA4_ROOT>/xex/DOA4 (every
    # copy's --game_data_root), this run's NAME_1, NAME_2, NAME_meet, NAME_pair.txt and NAME_pair.txt.tmp under --runs, and
    # snapshot.txt beside --exe. Each is made a junction into the test's save here (by text none of them is inside it). And
    # the caller's variables that are handed on to the copies are refused when one names the save as text.
    mod = rp_mod()
    droot, user, planted, files, jroot, short, classes = rp_save_fixture(root)
    rp_drop_junctions([jroot])
    scen = os.path.join(root, "outside_scen.txt")
    with open(scen, "w") as f:
        f.write("1 quit\n")
    dbin = os.path.join(root, "dbin")
    os.makedirs(dbin)
    exe = os.path.join(dbin, "game.cmd")
    shutil.copy(RP_FAKE, exe)
    snap = os.path.join(dbin, "snapshot.txt")
    with open(snap, "w") as f:
        f.write("tag rpTEST\n")
    gruns = os.path.join(root, "gruns")
    os.makedirs(gruns)
    saved_folder = os.path.join(user, "B13EBABEBABEBABE")
    empty = os.path.join(user, "emptymeet")  # an empty folder inside the save: as NAME_meet it would be accepted and used
    os.makedirs(empty)
    before = sorted(os.listdir(user))
    if mod is None:
        check(False, "rp_pair derived paths: the driver loads")
        return
    spy = RpSpy(mod, [user])
    links = []

    def main_with(**kw):
        return spy.main(root, scen, [], roots=[droot], exe=exe, **kw)
    try:
        code, out = main_with()
        check(code == 0 and spy.started == ["gr"] and spy.hits == [],
              f"rp_pair derived paths: control: with every built path plain the run starts: {code} {spy.started} {spy.hits[:4]}\n{out}")
        gd = os.path.join(root, "gd")
        os.makedirs(gd)
        links += [l for t, l in ((user, os.path.join(gd, "xex")),) if rp_junction(t, l)]
        code, out = main_with(game_dir=os.path.join(gd, "xex", "DOA4"))
        check(len(links) == 1 and code == 2 and spy.started == [] and spy.hits == [] and "game data folder" in out
              and "user's save folder" in out,
              f"rp_pair derived paths: a game data folder that leads into the save through a link refuses the run, nothing in the "
              f"save looked at: {code} started {spy.started} inside {spy.hits[:4]}\n{out}")
        for suffix, target in (("_1", saved_folder), ("_2", saved_folder), ("_meet", empty), ("_pair.txt", saved_folder),
                               ("_pair.txt.tmp", saved_folder)):
            link = os.path.join(gruns, "gr" + suffix)
            made = rp_junction(target, link)
            links.append(link)
            code, out = main_with()
            check(made and code == 2 and spy.started == [] and spy.hits == [] and f"gr{suffix} under --runs" in out
                  and "user's save folder" in out,
                  f"rp_pair derived paths: this run's gr{suffix}, a link into the save, refuses the run before it is looked at "
                  f"(not opened, listed or stat-ed through the link): {code} started {spy.started} inside {spy.hits[:4]}\n{out}")
            rp_drop_junctions([link])
        os.remove(snap)
        made = rp_junction(saved_folder, snap)
        links.append(snap)
        code, out = main_with()
        check(made and code == 2 and spy.started == [] and spy.hits == [] and "snapshot.txt beside --exe" in out
              and "user's save folder" in out,
              f"rp_pair derived paths: a snapshot.txt beside the exe that is a link into the save refuses the run: {code} started "
              f"{spy.started} inside {spy.hits[:4]}\n{out}")
        rp_drop_junctions([snap])
    finally:
        rp_drop_junctions(links)
    # the caller's variables: by text only (a value is never resolved or opened)
    ep = getattr(mod, "env_problem", None)

    def ep_of(env):
        try:
            return ep(env, [droot]) if ep else "missing"
        except Exception as e:
            return f"raised {e!r}"
    bs = os.sep
    bad = [{"TOOL_DIR": os.path.join(user, "x")}, {"TOOL_DIR": user.upper()}, {"TOOL_DIR": user.replace(bs, "/")},
           {"SOME_PATH": os.pathsep.join(["C:" + bs + "Windows", user, "C:" + bs + "Windows" + bs + "System32"])},
           {"QUOTED": '"' + os.path.join(user, "y") + '"'}, {"LONG": bs + bs + "?" + bs + user}, {"lower": user}]
    wrong = [e for e in bad if not (isinstance(ep_of(e), str) and list(e)[0] in ep_of(e) and "user's save folder" in ep_of(e))]
    check(wrong == [], f"rp_pair env_problem: a variable handed on to the copies that names the save as text refuses the run, "
          f"naming the variable (one value, upper case, forward slashes, one piece of a list, quoted, the long spelling): {wrong}")
    good = [{"DOA4_ANY": user}, {"REX_USER_DATA_ROOT": user}, {"spdlog_level": user}, {"TOOL_DIR": droot},
            {"TOOL_DIR": os.path.join(droot, "userdata2")}, {"TOOL_DIR": os.path.join(droot, "userd")}, {"N": "1"},
            {"REL": "userdata"}, {"EMPTY": ""}, {}]
    wrong = [(e, ep_of(e)) for e in good if ep_of(e) is not None]
    check(wrong == [], f"rp_pair env_problem: a variable the copies never get (DOA4_, REX_, SPDLOG_, any case), the root, a sibling "
          f"of the save and a value that is no absolute path pass: {wrong}")
    code, out, made = rp_refused(root, "ev", "both quit\n", "--solo", TOOL_DIR=os.path.join(user, "x"))
    check(code == 2 and "verdict refused: " in out and "TOOL_DIR" in out and "user's save folder" in out
          and "nothing was created or started" in out and rp_nothing_made(made, "ev"),
          f"rp_pair env: a caller's variable that names the save refuses the run before anything, naming it: exit {code} {made}\n{out}")
    code, out, runs = rp_run(root, "evok", "both quit\n", "--solo", DOA4_TOOL_DIR=os.path.join(user, "x"), REX_USER_DATA_ROOT=user,
                             REX_CACHE_PATH=os.path.join(user, "cache"), TOOL_DIR=droot)
    rep = rp_report(runs, "evok", 1)
    check(code == 0 and rp_first(rp_verdict(runs, "evok")) == "verdict ok" and rep != {}
          and not any(k.upper().startswith(("ENV DOA4_TOOL", "ENV REX_")) for k in rep),
          f"rp_pair env: DOA4_ and REX_ variables that name the save are never handed on, so they refuse nothing (the SDK reads "
          f"every setting, the path ones among them, from REX_<NAME>): exit {code} {sorted(k for k in rep if k.startswith('env '))}\n{out}")
    check(sorted(os.listdir(user)) == before and rp_users_files(root, "users_own.bin") == [os.path.normcase(planted)],
          f"rp_pair derived paths: nothing was created in the save and its planted file was never copied: {sorted(os.listdir(user))} "
          f"{rp_users_files(root, 'users_own.bin')}")


def test_rp_pair_play_folders(root):
    # final review C1 (F1): the user's play folders, every folder directly under a protected root whose name starts with
    # "DOA4 " (a space after it) in any letter case, are protected like the root's userdata: a save source, --runs,
    # --cache, --exe and an environment piece that is or lies inside one refuse the run (exit 2, naming the input and the
    # folder), and so does a save source that contains one; nothing inside such a folder is looked at, nothing is created.
    # Excluded wrong versions: the userdata-only set (every refusal row runs), a name compared in one letter case (the
    # lower-case and upper-spelled rows run), a prefix without its space or anywhere in the name (the DOA4x and xDOA4 a
    # controls are refused), only the spelled form of a root (the junction root row runs), no link step (the jplay row
    # runs), a refusal that does not name the play folder (every row asserts its text).
    mod = rp_mod()
    if mod is None:
        check(False, "rp_pair play folders: the driver loads")
        return
    droot, ud, _ = rp_setup(root)
    play = os.path.join(droot, "DOA4 retail online proof")
    lower = os.path.join(droot, "doa4 lower copy")
    for folder in (play, lower):
        os.makedirs(os.path.join(folder, "ud", "x"))
        with open(os.path.join(folder, "ud", "x", "save.bin"), "wb") as f:
            f.write(b"the user's play save")
    planted = [os.path.normcase(os.path.join(f, "ud", "x", "save.bin")) for f in (play, lower)]
    controls = [os.path.join(droot, n) for n in ("DOA4x", "xDOA4 a")]
    for c in controls:
        shutil.copytree(ud, os.path.join(c, "ud"))
    exe_in = os.path.join(play, "bin", "game.cmd")
    os.makedirs(os.path.dirname(exe_in))
    shutil.copy(RP_FAKE, exe_in)
    scen = os.path.join(root, "play_scen.txt")
    with open(scen, "w") as f:
        f.write("1 quit\n")
    gruns = os.path.join(root, "gruns")
    before_files = rp_users_files(root, "save.bin")
    before_play = sorted(os.listdir(play))
    check(all(p in before_files for p in planted), f"rp_pair play folders: the planted saves exist: {before_files}")
    jplay, jroot = os.path.join(root, "jplay"), os.path.join(root, "jroot")
    links = [l for t, l in ((play, jplay), (droot, jroot)) if rp_junction(t, l)]
    spy = RpSpy(mod, [play, lower])
    shown = "DOA4 retail online proof"
    rows = [
        ("--userdata", ["--userdata", os.path.join(play, "ud")], dict(userdata=False), ("--userdata", shown)),
        ("--runs", [], dict(runs=os.path.join(play, "runs")), ("--runs", shown)),
        ("--cache", ["--cache", os.path.join(play, "cache")], {}, ("--cache", shown)),
        ("--exe", [], dict(exe=exe_in), ("--exe", shown)),
        ("lower case", ["--userdata", os.path.join(lower, "ud")], dict(userdata=False), ("--userdata", "doa4 lower copy")),
        ("upper spelling", ["--userdata", os.path.join(droot, "DOA4 RETAIL ONLINE PROOF", "ud")], dict(userdata=False),
         ("--userdata", "DOA4 RETAIL ONLINE PROOF")),
        ("a link step", ["--userdata", os.path.join(jplay, "ud")], dict(userdata=False), ("--userdata", "through a link", shown)),
        ("the root's resolved form", ["--userdata", os.path.join(play, "ud")], dict(userdata=False, roots=[jroot]),
         ("--userdata", shown)),
        ("a source that contains one", ["--userdata", droot], dict(userdata=False), ("--userdata", "play folders")),
    ]
    try:
        check(len(links) == 2, f"rp_pair play folders: the two junctions were made: {links}")
        for label, args, kw, needles in rows:
            kw.setdefault("roots", [droot])
            code, out = spy.main(root, scen, args, **kw)
            made = sorted(os.listdir(gruns)) if os.path.isdir(gruns) else []
            check(code == 2 and spy.started == [] and spy.hits == [] and "verdict refused: " in out and "play folder" in out
                  and all(n in out for n in needles) and "nothing was created or started" in out and made == []
                  and sorted(os.listdir(play)) == before_play,
                  f"rp_pair play folders, {label}: refused (exit 2) naming the input and the play folder, nothing inside it "
                  f"looked at, nothing created: {code} started {spy.started} inside {spy.hits[:4]} made {made} "
                  f"play {sorted(os.listdir(play))}\n{out}")
        # one environment piece (a variable handed on to the copies), end to end through main
        os.environ["RP_PLAY_PIECE"] = os.pathsep.join(["C:" + os.sep + "Windows", os.path.join(play, "tools")])
        try:
            code, out = spy.main(root, scen, [], roots=[droot])
        finally:
            del os.environ["RP_PLAY_PIECE"]
        check(code == 2 and spy.started == [] and spy.hits == [] and "RP_PLAY_PIECE" in out and "play folder" in out
              and shown in out and "nothing was created or started" in out,
              f"rp_pair play folders, an environment piece: refused naming the variable and the folder: {code} {spy.started}\n{out}")
        ep = getattr(mod, "env_problem", None)

        def ep_of(env):
            try:
                return ep(env, [droot]) if ep else "missing"
            except Exception as e:
                return f"raised {e!r}"
        bad = [{"P": os.path.join(lower, "x")}, {"P": play.upper()}, {"P": play.replace(os.sep, "/")}, {"P": play}]
        wrong = [(e, ep_of(e)) for e in bad if not (isinstance(ep_of(e), str) and "play folder" in ep_of(e))]
        check(wrong == [], f"rp_pair play folders: env_problem refuses a piece in a play folder (lower case, upper case, "
              f"forward slashes, the folder itself): {wrong}")
        good = [{"P": c} for c in controls] + [{"P": os.path.join(droot, "DOA4")}, {"P": os.path.join(droot, "np", "DOA4 x")}]
        wrong = [(e, ep_of(e)) for e in good if ep_of(e) is not None]
        check(wrong == [], f"rp_pair play folders: env_problem passes DOA4x, xDOA4 a, DOA4 and a DOA4 folder deeper down: {wrong}")
        # a protected root inside another root's play folder is refused like one inside its userdata (roots_problem, N)
        rp_of = getattr(mod, "roots_problem", None)
        got = [rp_of(r) if rp_of else "missing" for r in ([droot, os.path.join(play, "inner")], [droot, controls[0]])]
        check(isinstance(got[0], str) and "play folder" in got[0] and shown in got[0] and got[1] is None,
              f"rp_pair play folders: a root inside another root's play folder is refused, one inside DOA4x is not: {got}")
        # the controls: no space after DOA4, or DOA4 not at the start, or a DOA4 folder below the root's own level: they run
        deep = os.path.join(droot, "np", "DOA4 deep")
        shutil.copytree(ud, os.path.join(deep, "ud"))
        for c in controls + [deep]:
            code, out = spy.main(root, scen, ["--userdata", os.path.join(c, "ud")], roots=[droot], userdata=False)
            check(code == 0 and spy.started == ["gr"] and spy.hits == [],
                  f"rp_pair play folders, control {os.path.basename(c)}: the run starts: {code} {spy.started}\n{out}")
    finally:
        rp_drop_junctions(links)
    # end to end in a process of its own: exit 2, nothing made
    code, out, made = rp_refused(root, "plr", "both quit\n", "--solo", "--userdata", os.path.join(play, "ud"))
    check(code == 2 and "play folder" in out and shown in out and "nothing was created or started" in out
          and rp_nothing_made(made, "plr"),
          f"rp_pair play folders: the driver's own process refuses --userdata in a play folder: exit {code} {made}\n{out}")
    after_files = [f for f in rp_users_files(root, "save.bin") if "deep" not in f]
    check(after_files == before_files and sorted(os.listdir(play)) == before_play,
          f"rp_pair play folders: save.bin only where it was planted, the play folder unchanged: {after_files} {sorted(os.listdir(play))}")


def test_rp_pair_timeouts(root):
    # final review C2 (F2): --timeout, --take-timeout, --quit-grace and --stall-timeout are refused in the text stage unless
    # finite and above 0 (nan never ends a wait: now > nan is never true). Excluded wrong versions: no check (every row
    # starts the run), "v > 0" alone (inf passes it: the inf rows), a finiteness test alone (the 0 and -5 rows), one option
    # left out (each option has its rows).
    mod = rp_mod()
    if mod is None:
        check(False, "rp_pair timeouts: the driver loads")
        return
    droot, _, _ = rp_setup(root)
    scen = os.path.join(root, "to_scen.txt")
    with open(scen, "w") as f:
        f.write("1 quit\n")
    gruns = os.path.join(root, "gruns")
    spy = RpSpy(mod, [os.path.join(droot, "userdata")])
    for opt in ("--timeout", "--take-timeout", "--quit-grace", "--stall-timeout"):
        for v in ("nan", "inf", "0", "-5"):
            code, out = spy.main(root, scen, [opt, v], roots=[droot])
            made = sorted(os.listdir(gruns)) if os.path.isdir(gruns) else []
            check(code == 2 and spy.started == [] and f"{opt} {v}" in out and "verdict refused: " in out
                  and "nothing was created or started" in out and made == [],
                  f"rp_pair timeouts: {opt} {v} is refused naming the option, nothing created: {code} {spy.started} {made}\n{out}")
        code, out = spy.main(root, scen, [opt, "30"], roots=[droot])
        check(code == 0 and spy.started == ["gr"], f"rp_pair timeouts: {opt} 30 runs: {code} {spy.started}\n{out}")
    code, out, made = rp_refused(root, "tonan", "both quit\n", "--solo", "--timeout", "nan")
    check(code == 2 and "--timeout nan" in out and "nothing was created or started" in out and rp_nothing_made(made, "tonan"),
          f"rp_pair timeouts: the driver's own process refuses --timeout nan: exit {code} {made}\n{out}")


def test_rp_pair_mode_whole(root):
    # final review C3 (F3): under --rp on the copy's mode line is compared whole with the line built from what the driver set
    # for that copy (rp_log.cpp AtStart's format: ping and poke as numbers, stats empty or keep, dir and answers printable).
    # Excluded wrong version: the prefix compare (the stats-keep row reads ok under it).
    # (R174: the row gave --ping 040, a value the game's Number() refuses; the driver refuses it now, so the row gives 40)
    code, out, runs = rp_run(root, "mwok", "1 quit\n", "--solo", "--rp", "on", "--stats-copy", "1=empty", "--ping", "40")
    v = rp_verdict(runs, "mwok")
    want = (f"[doa4][RP] DOA4_RP=on: copy 1 name PLAYER1 dir {os.path.join(runs, 'mwok_meet')} ping 40 poke none stats empty "
            "answers none")
    check(code == 0 and rp_first(v) == "verdict ok" and rp_field(v, 1, "mode") == want,
          f"rp_pair mode whole: the matching line (ping 40; stats empty) is ok: exit {code} "
          f"{rp_field(v, 1, 'mode')!r}\nwanted {want!r}\n{out}")
    code, out, runs = rp_run(root, "mwkeep", "1 quit\n", "--solo", "--rp", "on", "--stats-copy", "1=empty",
                             FAKE_RP_STATS_KEEP="_1")
    v = rp_verdict(runs, "mwkeep")
    got = rp_field(v, 1, "mode") or ""
    check(code == 1 and rp_first(v) == "verdict not judged: mode not shown for copy 1" and "stats empty" in got
          and "found '[doa4][RP] DOA4_RP=on: " in got and "stats keep answers none')" in got,
          f"rp_pair mode whole: a copy whose line says stats keep where the driver set empty is not judged, naming both lines: "
          f"exit {code} {got!r}\n{v}\n{out}")


def test_rp_pair_own_runs(root):
    # P (fix round 4, M-a): a save source that is the runs folder or contains it (the copy would be made inside its own
    # source and never end), or that is at or inside one of this run's own folders NAME_1, NAME_2, NAME_meet, is refused by
    # text like H, at every step of its resolution and of --runs'. A folder elsewhere under --runs (an earlier run's ud)
    # stays a legal source. In this process (Run replaced, nothing copied): a guard that let the first kind through would
    # copy without end.
    mod = rp_mod()
    droot, ud, cache = rp_setup(root)
    scen = os.path.join(root, "outside_scen.txt")
    with open(scen, "w") as f:
        f.write("1 quit\n")
    pz = os.path.join(root, "pz")
    runs = os.path.join(pz, "gruns")
    meet = os.path.join(runs, "gr_meet")
    two = os.path.join(runs, "gr_2", "x")
    for folder in (meet, two, os.path.join(runs, "gr_10"), os.path.join(pz, "gruns2")):
        os.makedirs(folder)
    earlier = os.path.join(runs, "old_1", "ud")
    shutil.copytree(ud, earlier)
    jpz, jruns, jmeet = os.path.join(root, "jpz"), os.path.join(root, "jruns"), os.path.join(root, "jmeet")
    links = [l for t, l in ((pz, jpz), (runs, jruns), (meet, jmeet)) if rp_junction(t, l)]
    if mod is None:
        check(False, "rp_pair P: the driver loads")
        rp_drop_junctions(links)
        return
    spy = RpSpy(mod, [os.path.join(droot, "userdata")])

    def main_with(args, runs_value=runs):
        return spy.main(root, scen, args, roots=[droot], runs=runs_value, userdata=False)
    try:
        check(len(links) == 3, f"rp_pair P: the junctions exist (fixture precondition): {links}")
        for tag, args, runs_value, needles in (
                ("the runs folder itself", ["--userdata", runs], runs, ("--userdata ", "the runs folder")),
                ("a folder that holds it", ["--userdata-1", pz], runs, ("--userdata-1 ", "the runs folder")),
                ("upper case", ["--userdata", runs.upper()], runs, ("--userdata ", "the runs folder")),
                ("the holder through a junction", ["--userdata", jpz], runs, ("--userdata ", "the runs folder", "through a link")),
                ("--runs through a junction", ["--userdata", pz], jruns, ("--userdata ", "the runs folder"))):
            code, out = main_with(args, runs_value)
            check(code == 2 and spy.started == [] and all(n in out for n in needles) and "nothing was created or started" in out,
                  f"rp_pair P {tag}: a save source that is, or contains, --runs is refused: {code} started {spy.started}\n{out}")
        for tag, args, needles in (
                ("NAME_meet", ["--userdata", meet], ("--userdata ", "gr_meet", "a folder of this run")),
                ("inside NAME_2", ["--userdata-1", two], ("--userdata-1 ", "gr_2", "a folder of this run")),
                ("NAME_1", ["--userdata", os.path.join(runs, "gr_1")], ("--userdata ", "gr_1", "a folder of this run")),
                ("NAME_meet through a junction", ["--userdata", jmeet], ("--userdata ", "gr_meet", "a folder of this run", "through a link"))):
            code, out = main_with(args)
            check(code == 2 and spy.started == [] and all(n in out for n in needles),
                  f"rp_pair P {tag}: a save source at or inside one of this run's own folders is refused: {code} started {spy.started}\n{out}")
        # controls: an earlier run's ud folder under the same --runs, a sibling of the runs folder, and a folder whose name
        # only starts like this run's (gr_10 beside gr_1) are legal sources
        wrong = []
        for tag, src in (("an earlier run's ud", earlier), ("gruns2", os.path.join(pz, "gruns2")), ("gr_10", os.path.join(runs, "gr_10"))):
            code, out = main_with(["--userdata", src])
            if code != 0 or spy.started != ["gr"]:
                wrong.append((tag, code, out))
        check(wrong == [], f"rp_pair P: folders that neither hold --runs nor belong to this run are legal sources (control): {wrong}")
    finally:
        rp_drop_junctions(links)
    # end to end: the save an earlier run left under the same --runs is copied by a later run
    code, out, eruns = rp_run(root, "pe1", "both quit\n", "--solo")
    src = os.path.join(eruns, "pe1_1", "ud")
    code2, out2, eruns = rp_run(root, "pe2", "both quit\n", "--solo", "--userdata", src)
    check(code == 0 and code2 == 0 and rp_first(rp_verdict(eruns, "pe2")) == "verdict ok"
          and os.path.exists(os.path.join(eruns, "pe2_1", "ud", "B13EBABEBABEBABE", "save.bin")),
          f"rp_pair P: an earlier run's ud under the same --runs is a legal source and is copied: exit {code} then {code2}\n{out}\n{out2}")


RP_CUT_WRITER = """import importlib.util, os, sys
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("rp_pair", sys.argv[1])
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
real_open = open
class Cut:  # the file the driver writes its verdict into: half of the text reaches the disk, then the process is gone
    def __init__(self, f):
        self.f = f
    def __enter__(self):
        return self
    def __exit__(self, *a):
        self.f.close()
    def write(self, text):
        self.f.write(text[:len(text) // 2])
        self.f.flush()
        os._exit(7)  # no unwinding, no flush, no close: what Windows leaves of a driver that is ended
mod.open = lambda path, *a, **k: Cut(real_open(path, *a, **k))
mod.write_verdict(sys.argv[2], "verdict ok" + chr(10) + ("a line of the verdict file" + chr(10)) * 400)
"""


def test_rp_pair_verdict_file(root):
    # S (fix round 4): the verdict file is written through a temporary file in the same folder and a rename, so a driver
    # that is ended in the middle of the write leaves the whole file or none; it names the mode (under --rp, each copy's own
    # "[doa4][RP] DOA4_RP=<mode>: ..." line, which must be the mode the driver asked for) and the build (the first line of
    # snapshot.txt beside --exe).
    mod = rp_mod()
    wv = getattr(mod, "write_verdict", None)
    # a driver ended in the middle of the write: a child process that is gone (os._exit, nothing unwound) once half of the
    # text is on the disk. NOT a cut-short NAME_pair.txt: no NAME_pair.txt at all, and the half is in the temporary file.
    cut = os.path.join(root, "cut_writer.py")
    with open(cut, "w") as f:
        f.write(RP_CUT_WRITER)
    vdir = os.path.join(root, "vfiles")
    os.makedirs(vdir)
    path = os.path.join(vdir, "kill_pair.txt")
    p = subprocess.run([sys.executable, "-I", cut, os.path.join(TOOLS, "rp_pair.py"), path], capture_output=True, text=True,
                       timeout=60, creationflags=RP_NO_WINDOW)
    whole = len("verdict ok\n" + "a line of the verdict file\n" * 400)
    left = {n: os.path.getsize(os.path.join(vdir, n)) for n in sorted(os.listdir(vdir))}
    check(p.returncode == 7 and len(left) == 1 and 0 < sum(left.values()) < whole,
          f"rp_pair verdict file: the writer was ended with half of the text on the disk (fixture precondition): exit "
          f"{p.returncode} {left} of {whole}\n{p.stdout}{p.stderr}")
    check(p.returncode == 7 and "kill_pair.txt" not in left,
          f"rp_pair verdict file: a driver ended in the middle of the write leaves NO NAME_pair.txt, NOT one that stops short: {left}")
    # the next write over what the ended driver left: the whole text under the final name, and no temporary file
    text = "verdict ok\ncopy 1: ...\ndriver ran 1.0 s\n"
    try:
        result = wv(path, text) if wv else "missing"
    except Exception as e:
        result = f"raised {e!r}"
    check(result is None and rp_text(path) == text and sorted(os.listdir(vdir)) == ["kill_pair.txt"],
          f"rp_pair verdict file: a later write gives the whole file and leaves no temporary file: {result!r} {sorted(os.listdir(vdir))}")
    # the mode line: quoted per copy under --rp log and --rp on, absent without --rp
    log_line = "[doa4][RP] DOA4_RP=log: Live calls logged, nothing answered"
    code, out, runs = rp_run(root, "ml", "both quit\n", "--rp", "log")
    v = rp_verdict(runs, "ml")
    check(code == 0 and rp_first(v) == "verdict ok" and [rp_field(v, n, "mode") for n in (1, 2)] == [log_line, log_line],
          f"rp_pair mode: under --rp log each copy's mode line is quoted: exit {code}\n{v}\n{out}")
    check(v.splitlines().count("build: no snapshot.txt") == 1 and code == 0,
          f"rp_pair build: no snapshot.txt beside the exe is said so in one line and is not a failure: exit {code}\n{v}")
    code, out, runs = rp_run(root, "mo", "both quit\n", "--rp", "on", "--solo", "--ping", "40")
    v = rp_verdict(runs, "mo")
    want = f"[doa4][RP] DOA4_RP=on: copy 1 name PLAYER1 dir {os.path.join(runs, 'mo_meet')} ping 40 poke none stats keep answers none"
    check(code == 0 and rp_first(v) == "verdict ok" and rp_field(v, 1, "mode") == want,
          f"rp_pair mode: under --rp on the copy's own line is quoted whole: exit {code} {rp_field(v, 1, 'mode')!r}\nwanted {want!r}\n{out}")
    for name, rp, env, copy, found in (("mn", "on", {"FAKE_RP_NO_MODE": "_2"}, 2, ""),
                                       ("mx", "on", {"FAKE_RP_MODE_OTHER": "_1"}, 1, f", found '{log_line}'"),
                                       ("my", "log", {"FAKE_RP_MODE_OTHER": "_2"}, 2, ", found '[doa4][RP] DOA4_RP=on: ")):
        code, out, runs = rp_run(root, name, "both quit\n", "--rp", rp, **env)
        v = rp_verdict(runs, name)
        check(code == 1 and rp_first(v) == f"verdict not judged: mode not shown for copy {copy}",
              f"rp_pair mode {name}: a copy with no mode line, or the line of another mode than --rp {rp}, is not judged: exit {code}\n{v}\n{out}")
        got = rp_field(v, copy, "mode") or ""
        # (final review C3: under on the wanted text is the copy's whole line, built from what the driver set for it)
        wanted = (f"[doa4][RP] DOA4_RP=on: copy {copy} name PLAYER{copy} dir {os.path.join(runs, name + '_meet')} ping 10 poke none "
                  "stats keep answers none'" if rp == "on" else f"[doa4][RP] DOA4_RP={rp}: ...'")
        check(got.startswith(f"not shown (wanted '{wanted}{found}") and (rp_field(v, 3 - copy, "mode") or "").startswith(f"[doa4][RP] DOA4_RP={rp}: "),
              f"rp_pair mode {name}: copy {copy}'s line says what was wanted and what was found, the other copy's is quoted: "
              f"{got!r} / {rp_field(v, 3 - copy, 'mode')!r}")
    # the build line: the first line of snapshot.txt beside the exe (a copy of the stand-in with a snapshot.txt of its own)
    sbin = os.path.join(root, "sbin")
    os.makedirs(sbin)
    for f in ("fake_rp_game.cmd", "fake_rp_game.py", "fake_game.py"):
        shutil.copy(os.path.join(HERE, f), sbin)
    with open(os.path.join(sbin, "snapshot.txt"), "wb") as f:
        f.write(b"tag rpTEST\r\nfrom somewhere\r\nsecond.exe 1 bytes\r\n")
    code, out, runs = rp_run(root, "bl", "both quit\n", "--solo", "--exe", os.path.join(sbin, "fake_rp_game.cmd"))
    v = rp_verdict(runs, "bl")
    check(code == 0 and rp_first(v) == "verdict ok" and [l for l in v.splitlines() if l.startswith("build:")] == ["build: tag rpTEST"]
          and rp_field(v, 1, "mode") is None,
          f"rp_pair build: the verdict file has one build line, the first line of snapshot.txt (and without --rp no mode line): "
          f"exit {code}\n{v}\n{out}")
    bl = getattr(mod, "build_line", None)

    def bl_of(folder):
        try:
            return bl(os.path.join(folder, "game.exe")) if bl else "missing"
        except Exception as e:
            return f"raised {e!r}"
    odd = {}
    for tag, data in (("bom", b"\xef\xbb\xbftag rpBOM\r\nmore\r\n"), ("empty", b""), ("noend", b"tag rpNOEND"), ("blank", b"\r\ntag later\r\n"),
                      ("long", b"x" * 500 + b"\n"), ("ctl", b"tag\x07 a\x00b\n")):
        os.makedirs(os.path.join(root, "snaps", tag))
        with open(os.path.join(root, "snaps", tag, "snapshot.txt"), "wb") as f:
            f.write(data)
        odd[tag] = bl_of(os.path.join(root, "snaps", tag))
    os.makedirs(os.path.join(root, "snaps", "folder", "snapshot.txt"))
    odd["folder"] = bl_of(os.path.join(root, "snaps", "folder"))
    odd["missing"] = bl_of(os.path.join(root, "snaps", "nothing here"))
    check(odd["bom"] == "build: tag rpBOM" and odd["noend"] == "build: tag rpNOEND" and odd["missing"] == "build: no snapshot.txt"
          and odd["empty"] == odd["blank"] == "build: snapshot.txt's first line is empty" and odd["long"] == "build: " + "x" * 200
          and odd["ctl"] == "build: tag? a?b" and odd["folder"].startswith("build: snapshot.txt not read ("),
          f"rp_pair build_line: one printable line of at most 200 characters whatever the file holds, never an error: {odd}")


def rp_tree(top):
    """Every file and folder under `top` as sorted relative paths (a link is named, never entered); [] if there is none."""
    out = []
    for d, dirs, fs in os.walk(top):
        out += [os.path.relpath(os.path.join(d, x), top) for x in dirs + fs]
        dirs[:] = [x for x in dirs if not (os.path.islink(os.path.join(d, x)) or os.path.isjunction(os.path.join(d, x)))]
    return sorted(out)


def rp_named(root, name, *args, runs=None):
    """rp_pair.py end to end on the stand-in (--solo) with the run's NAME handed to the driver as it is: (exit code or None,
    output, runs folder). rp_run names its scenario file after NAME; here that file has a name of its own, so NAME may be any
    text (a path, an empty string)."""
    cmd, env, runs = rp_cmd(root, "named", "both quit\n", "--solo", *args, runs=runs)
    cmd[cmd.index("named")] = name
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=180, creationflags=RP_NO_WINDOW)
        return p.returncode, p.stdout + p.stderr, runs
    except subprocess.TimeoutExpired as e:
        return None, f"the driver did not return within 180 s: {e}", runs


def test_rp_pair_refuse_first(root):
    # T (fix round 5; C1 of the review of fix round 4): refuse first, look later. A value that fails its own text rule ends
    # the run (exit 2) before the driver makes ANY file system call: no path is built from it, and nothing is opened,
    # stat-ed or listed on the way out, whichever input it is. The driver of fix round 4 refused a NAME with a path in it and
    # then still asked the disk about <runs>/NAME_1, NAME_pair.txt and NAME_meet (an absolute NAME drops --runs from the
    # join, one with .. climbs out of it), and its refusal said whether a folder in the save was empty. Here: the NAMEs of
    # that class, in this process under the recorder (RpSpy) and end to end, on a save and a runs folder under this test's
    # folder that hold what such a look would find; then other inputs with a text rule, and the step after it: a run the
    # guard refuses ends before the checks that look at the disk (the scenario, the exe, the save source, the run's names).
    mod = rp_mod()
    droot, user, planted, files, jroot, short, classes = rp_save_fixture(root)
    rp_drop_junctions([jroot])
    scen = os.path.join(root, "outside_scen.txt")
    with open(scen, "w") as f:
        f.write("1 quit\n")
    answers = os.path.join(root, "outside_answers.txt")
    with open(answers, "w") as f:
        f.write("result\n")
    runs = os.path.join(root, "truns")
    # what a look through each refused NAME would find, and say ("... exists", "... is not empty"): in the save a_1,
    # a_pair.txt and a non-empty a_meet; under --runs a non-empty NAME_meet for each NAME that stays there
    found = [os.path.join(user, "a_meet"), os.path.join(runs, "sub", "x_meet"), os.path.join(runs, "x_meet"),
             os.path.join(runs, "_meet"), os.path.join(runs, "x _meet")]
    for folder in found + [os.path.join(user, "a_1")]:
        os.makedirs(folder)
    for path in [os.path.join(folder, "left.txt") for folder in found] + [os.path.join(user, "a_pair.txt")]:
        with open(path, "w") as f:
            f.write("left over")
    names = [("an absolute path into the save", os.path.join(user, "a")),
             ("a path that reaches the save with ..", os.path.join("..", os.path.basename(droot), "userdata", "a")),
             ("a forward slash, staying under --runs", "sub/x"),
             ("a backslash, staying under --runs", "sub" + os.sep + "x"),
             ("a drive-relative name", "C:x"),
             ("an empty name", ""),
             ("a name ending in a space", "x ")]
    check(not os.path.exists(jroot) and all(os.listdir(os.path.join(runs, bad + "_meet")) == ["left.txt"] for _, bad in names[:4])
          and os.path.samefile(os.path.join(runs, names[1][1] + "_meet"), os.path.join(user, "a_meet")) and "~" in short,
          f"rp_pair T: every refused NAME leads to a folder that is there and not empty, two of them in the save (fixture "
          f"precondition: a driver that looked would find and say it): {short!r}")
    before = (rp_tree(user), rp_tree(runs))
    if mod is None:
        check(False, "rp_pair T: the driver loads")
        return
    spy = RpSpy(mod, [user], [short])
    suffixes = ("_1", "_2", "_meet", "_pair.txt", "_pair.txt.tmp")

    def built(text):  # the recorded calls on a path built from NAME: its text in the path, or its last part before a suffix
        ends = {re.split(r"[\\/:]", text)[-1].lower() + s for s in suffixes}
        return [f"{n} {p}" for n, p in spy.calls if (text and text.lower() in p.lower()) or os.path.basename(p).lower() in ends]

    def run_main(args, name="gr"):
        return spy.main(root, scen, args, roots=[droot], runs=runs, name=name)
    # controls: a plain NAME runs, and the recorder sees the calls on the paths built from it (zero below means something);
    # a NAME ending in a dot is a plain name by the rule (every path built from it ends in a suffix, so none ends in a dot)
    code, out = run_main([])
    check(code == 0 and spy.started == ["gr"] and built("gr") != [] and spy.hits == []
          and os.path.normcase(scen) in [os.path.normcase(p) for n, p in spy.calls if n == "open"],
          f"rp_pair T: control: a plain NAME runs, and its own paths and the scenario are seen by the recorder: {code} "
          f"{spy.started} {built('gr')[:3]} {len(spy.calls)} calls\n{out}")
    code, out = run_main([], name="x.")
    check(code == 0 and spy.started == ["x."] and built("x.") != [],
          f"rp_pair T: control: a NAME ending in a dot is a plain name and runs: {code} {spy.started}\n{out}")
    for tag, bad in names:
        code, out = run_main([], name=bad)
        mine, inside, every = built(bad), list(spy.hits), list(spy.calls)
        check(code == 2 and f"NAME {bad!r} is not a plain name" in out and spy.started == [] and mine == [] and inside == [],
              f"rp_pair T NAME, {tag}: refused (exit 2) naming NAME, nothing started, NO call on a path built from that NAME and "
              f"none inside the save: {code} started {spy.started} built {mine[:4]} inside {inside[:4]}\n{out}")
        check(code == 2 and every == [] and "is not empty" not in out and " exists" not in out
              and "nothing was created or started" in out,
              f"rp_pair T NAME, {tag}: refused before the first file system call of any kind, and the refusal says nothing "
              f"of what a folder holds: {code} calls {every[:6]}\n{out}")
    for tag, bad in names:
        code, out, _ = rp_named(root, bad, runs=runs)
        now = (rp_tree(user), rp_tree(runs))
        check(code == 2 and "verdict refused: " in out and f"NAME {bad!r} is not a plain name" in out
              and "nothing was created or started" in out and "is not empty" not in out and " exists" not in out and now == before,
              f"rp_pair T NAME end to end, {tag}: exit 2 naming NAME, nothing said of what the paths hold, nothing created or "
              f"changed in the save or under --runs: exit {code}\n{out}")
    # the same shape for other inputs with a text rule: a path option in a spelling rule 1 refuses (each reaches the save's
    # planted exe, scenario or runs folder, and has checks that look at the disk later: is the exe a file, the scenario
    # read, the run's names under --runs), an option that names no path, an option that needs another, and several at once
    spell = {cls: fn for cls, _, fn, _ in classes}
    dot_exe = spell["dot"](files["exe"])
    others = [("--exe through a component ending in a dot", "gr", ["--exe", dot_exe], ("--exe ", "ends in a dot or a space"), dot_exe),
              ("--runs through the save's 8.3 name", "gr", ["--runs", spell["tilde"](os.path.join(user, "runs"))], ("--runs ", "~"),
               spell["tilde"](os.path.join(user, "runs"))),
              ("--scenario as a stream of the save", "gr", ["--scenario", spell["stream"](files["scenario"])], ("--scenario ", "colon"),
               spell["stream"](files["scenario"])),
              ("--index-1 3", "gr", ["--index-1", "3"], ("--index-1", "1 or 2"), None),
              ("--answers without --rp on", "gr", ["--answers", answers], ("--answers", "--rp on"), None),
              ("a NAME, an index and --exe at once", names[0][1], ["--index-1", "3", "--exe", dot_exe],
               ("is not a plain name", "--index-1", "--exe ", "ends in a dot or a space"), dot_exe)]
    for tag, name, args, needles, value in others:
        code, out = run_main(args, name=name)
        mine = [f"{n} {p}" for n, p in spy.calls if value and value.lower() in p.lower()]
        check(code == 2 and all(n in out for n in needles) and spy.started == [] and mine == [] and spy.hits == []
              and spy.calls == [] and "bogusplanted" not in out and "nothing was created or started" in out,
              f"rp_pair T, {tag}: refused (exit 2) naming {needles}, nothing started, no call on a path with the value's text, "
              f"none inside the save, and none of any kind before the refusal: {code} started {spy.started} own {mine[:3]} "
              f"inside {spy.hits[:3]} calls {spy.calls[:6]}\n{out}")
    # rule 1 reads a path option as given AND made absolute: a relative --scenario given from a working folder whose own
    # spelling rule 1 refuses (the folder's 8.3 name) is refused by its text too, before any call
    work = os.path.join(root, "relative_work_folder")
    os.makedirs(work)
    work_short = rp_short(work) or work
    old_cwd = os.getcwd()
    try:
        os.chdir(work_short)
        here = os.getcwd()
        code, out = run_main(["--scenario", "rel_scen.txt"])
        every = list(spy.calls)
    finally:
        os.chdir(old_cwd)
    check("~" in os.path.basename(here) and code == 2 and "--scenario rel_scen.txt: made absolute it is " in out and "~" in out
          and spy.started == [] and every == [],
          f"rp_pair T, a relative --scenario from a working folder spelled with ~: refused (exit 2) by the text of its "
          f"absolute form, before any file system call: cwd {here!r} {code} calls {every[:6]}\n{out}")
    # the next step: a run the guard refuses (a path that is in the save by text; a path of the run's own that leads into it
    # through a link) ends there. The only calls made are the guard's own, on paths it compared first (lstat, readlink,
    # realpath): the scenario is not opened, and nothing is asked of the exe, the save source or the run's names.
    guard_calls = {"lstat", "readlink", "realpath"}
    link = os.path.join(runs, "gr_1")
    try:
        # (and no path is built from an option the guard refused: a refused --exe has no "snapshot.txt beside --exe" line of
        # its own, a refused --runs no "... under --runs" line)
        for tag, linked, args, needles, absent in (
                ("--cache inside the save", False, ["--cache", os.path.join(user, "cache")], ("--cache ", "user's save"), "(none)"),
                ("--exe inside the save", False, ["--exe", files["exe"]], ("--exe ", "user's save"), "snapshot.txt beside --exe"),
                ("--runs inside the save", False, ["--runs", os.path.join(user, "runs")], ("--runs ", "user's save"), "under --runs"),
                ("this run's gr_1, a link into the save", True, [], ("gr_1 under --runs", "user's save"), "(none)")):
            made = rp_junction(os.path.join(user, "B13EBABEBABEBABE"), link) if linked else True
            code, out = run_main(args)
            kinds = sorted({n for n, _ in spy.calls})
            check(made and code == 2 and all(n in out for n in needles) and absent not in out and spy.started == [] and spy.hits == []
                  and spy.calls != [] and set(kinds) <= guard_calls and "nothing was created or started" in out,
                  f"rp_pair T, {tag}: refused by the guard (exit 2) naming {needles} (and NOT {absent!r}), and the run ends "
                  f"there: only the guard's own calls were made, NOT open, isfile, isdir, exists, listdir or scandir: {code} "
                  f"started {spy.started} kinds {kinds} inside {spy.hits[:3]}\n{out}")
    finally:
        rp_drop_junctions([link])
    # the second line: the one place a path is built from NAME (run_path) builds none from a NAME that failed its rule,
    # whoever asks, nor with a suffix that is not one of the run's own; and the check of a save source against this run's
    # folders, asked directly with such a NAME, builds none either
    rpath = getattr(mod, "run_path", None)

    def path_of(*a):
        return spy.call(lambda: rpath(*a)) if rpath else "missing"

    def is_refusal(got):
        return isinstance(got, str) and got.startswith("raised ValueError") and "NAME" in got
    more = ["..", ".", "-x", "_x", ".x", "x y", "x" + chr(10), "x" + chr(233), "a" + os.sep, None]
    wrong, looked = [], []
    for bad in [b for _, b in names] + more:
        got = path_of(runs, bad, "_1")
        looked += spy.calls
        if not is_refusal(got):
            wrong.append((bad, got))
    check(rpath is not None and wrong == [] and looked == [],
          f"rp_pair run_path: no path is built from a NAME that failed its rule (ValueError naming NAME, nothing looked at): {wrong}")
    good = [(name, suffix) for name in ("gr", "x.", "9", "A_b-c.d") for suffix in suffixes]
    wrong = [(n, s, path_of(runs, n, s)) for n, s in good if path_of(runs, n, s) != os.path.join(runs, n + s)]
    odd = [s for s in ("", "_3", "_meet" + os.sep + "x", ".txt") if not str(path_of(runs, "gr", s)).startswith("raised ValueError")]
    check(rpath is not None and wrong == [] and odd == [],
          f"rp_pair run_path: a plain NAME gives <runs>/NAME<suffix> for the run's five suffixes (control), and no other "
          f"suffix builds a path: {wrong} {odd}")
    orp = getattr(mod, "own_run_problem", None)
    got = spy.call(lambda: orp(os.path.join(root, "pristine"), runs, names[0][1]), roots=[droot]) if orp else "missing"
    check(is_refusal(got) and built(names[0][1]) == [] and spy.hits == [],
          f"rp_pair own_run_problem: asked directly with a NAME that failed its rule it builds no folder name from it "
          f"(ValueError, NOT a silent pass): {got!r} built {built(names[0][1])[:3]}")
    dp = getattr(mod, "derived_paths", None)
    got = spy.call(lambda: dp(rp_ns(root, name=names[0][1], runs=runs, scenario=scen))) if dp else "missing"
    check(is_refusal(got) and spy.calls == [],
          f"rp_pair derived_paths: asked directly with a NAME that failed its rule it builds no path from it (ValueError, NOT "
          f"a list that leaves the run's names out, which is how the driver of fix round 4 came to look at them unchecked): "
          f"{got!r} calls {spy.calls[:3]}")
    check((rp_tree(user), rp_tree(runs)) == before and rp_users_files(root, "users_own.bin") == [os.path.normcase(planted)],
          f"rp_pair T: nothing was created or changed in the save or under --runs, and the planted file was never copied: "
          f"{[x for x in rp_tree(runs) if x not in before[1]]} {rp_users_files(root, 'users_own.bin')}")
    # control, end to end: a plain NAME (one ending in a dot) runs, in folders named after it
    code, out, eruns = rp_run(root, "x.", "both quit\n", "--solo", runs=runs)
    check(code == 0 and rp_first(rp_verdict(eruns, "x.")) == "verdict ok" and os.path.isdir(os.path.join(eruns, "x._1", "ud"))
          and os.path.isdir(os.path.join(eruns, "x._meet")),
          f"rp_pair T: control: a plain NAME runs end to end (x.: the folders x._1 and x._meet): exit {code}\n{out}")


def test_rp_pair_verdict_tmp(root):
    # U (fix round 5; M3 of the review of fix round 4): the verdict is written as NAME_pair.txt.tmp and renamed, so a
    # NAME_pair.txt.tmp that is already there (a file, a folder, a read-only file, a link whose target is gone) is refused
    # before launch like an existing verdict file. The driver of fix round 4 ran the copies first and then wrote over a
    # plain file, or could not write its verdict at all (a folder, a read-only file): a run that happened with no verdict.
    import stat as stat_mod
    rp_setup(root)
    runs = os.path.join(root, "rruns")
    os.makedirs(runs)
    gone = os.path.join(root, "gone_target")
    os.makedirs(gone)
    tmps = {n: os.path.join(runs, f"{n}_pair.txt.tmp") for n in ("tf", "td", "tr", "tj")}
    with open(tmps["tf"], "w") as f:
        f.write("left by an earlier driver")
    os.makedirs(tmps["td"])
    with open(tmps["tr"], "w") as f:
        f.write("read only")
    os.chmod(tmps["tr"], stat_mod.S_IREAD)
    made = rp_junction(gone, tmps["tj"])
    os.rmdir(gone)
    try:
        check(made and os.path.lexists(tmps["tj"]) and not os.path.exists(tmps["tj"]) and not os.access(tmps["tr"], os.W_OK),
              "rp_pair U: a junction whose target is gone is there (lexists) and does not 'exist', and the read-only file "
              "cannot be written (fixture precondition)")
        before = rp_tree(runs)
        for name, what in (("tf", "a file"), ("td", "a folder"), ("tr", "a read-only file"), ("tj", "a link whose target is gone")):
            code, out, _ = rp_refused(root, name, "both quit\n", "--solo")
            check(code == 2 and "verdict refused: " in out and f"{name}_pair.txt.tmp" in out and "nothing was created or started" in out
                  and rp_tree(runs) == before and rp_text(tmps["tf"]) == "left by an earlier driver" and rp_text(tmps["tr"]) == "read only",
                  f"rp_pair U {name}: a NAME_pair.txt.tmp that is there ({what}) refuses the run before launch, naming it; no "
                  f"copy ran, nothing was created and what was there is unchanged: exit {code} "
                  f"{[x for x in rp_tree(runs) if x not in before]}\n{out}")
    finally:
        rp_drop_junctions([tmps["tj"]])
        os.chmod(tmps["tr"], stat_mod.S_IREAD | stat_mod.S_IWRITE)  # (so the test's folder can be removed)
    # control: with no NAME_pair.txt.tmp the run happens, writes its verdict and leaves no temporary file
    code, out, runs = rp_run(root, "tc", "both quit\n", "--solo")
    check(code == 0 and rp_first(rp_verdict(runs, "tc")) == "verdict ok" and not os.path.lexists(os.path.join(runs, "tc_pair.txt.tmp")),
          f"rp_pair U: control: without a temporary file in the way the run is ok and leaves none: exit {code}\n{out}")


def test_rp_pair_build_linked(root):
    # V (fix round 5): the verdict's build line is the first line of snapshot.txt beside --exe, and that file is an input.
    # build_line decides from os.lstat alone: a file with more than one name (a hard link: its bytes may be any file's, a
    # file of the user's save among them) or a reparse point of any kind gives "build: not read (linked)" and is NEVER
    # opened. The review of fix round 4 made the driver print a line of another file through a hard link.
    mod = rp_mod()
    rp_setup(root)
    save = os.path.join(root, "doa4root", "userdata")
    secret = os.path.join(save, "B13EBABEBABEBABE", "users_own_v.bin")
    os.makedirs(os.path.dirname(secret))
    with open(secret, "wb") as f:
        f.write(b"SAVEBYTES of the user\nsecond line\n")
    hard, junc, plain = (os.path.join(root, d) for d in ("hbin", "jbin", "pbin"))
    for folder in (hard, junc, plain, os.path.join(root, "harmless_v")):
        os.makedirs(folder)
    os.link(secret, os.path.join(hard, "snapshot.txt"))  # a second name of the save's file, outside the save
    made = rp_junction(os.path.join(root, "harmless_v"), os.path.join(junc, "snapshot.txt"))
    with open(os.path.join(plain, "snapshot.txt"), "wb") as f:
        f.write(b"tag rpPLAIN\nsecond line\n")
    bl = getattr(mod, "build_line", None)
    try:
        check(made and os.lstat(os.path.join(hard, "snapshot.txt")).st_nlink == 2 and os.lstat(os.path.join(plain, "snapshot.txt")).st_nlink == 1
              and os.path.isjunction(os.path.join(junc, "snapshot.txt")),
              "rp_pair V: os.lstat reports the hard link's two names and the plain file's one, and the junction is one "
              "(fixture precondition)")
        if mod is None or bl is None:
            check(False, "rp_pair V: the driver loads and has build_line")
            return
        spy = RpSpy(mod, [save])
        got = {}
        for tag, folder in (("hard", hard), ("junction", junc), ("plain", plain)):
            got[tag] = (spy.call(lambda: bl(os.path.join(folder, "game.exe"))), [n for n, _ in spy.calls], list(spy.opened))
        check(got["hard"][0] == "build: not read (linked)" and got["hard"][2] == [] and "open" not in got["hard"][1],
              f"rp_pair V: a snapshot.txt with a second name gives 'build: not read (linked)' and is NOT opened (no line of "
              f"the other file is read): {got['hard']}")
        check(got["junction"][0] == "build: not read (linked)" and got["junction"][2] == [],
              f"rp_pair V: a snapshot.txt that is a reparse point gives 'build: not read (linked)' and is not opened: {got['junction']}")
        check(got["plain"][0] == "build: tag rpPLAIN"
              and [os.path.normcase(p) for p in got["plain"][2]] == [os.path.normcase(os.path.join(plain, "snapshot.txt"))],
              f"rp_pair V: control: a plain snapshot.txt (one name, no reparse point) is opened and its first line quoted: "
              f"{got['plain']}")
        # end to end: the stand-in beside a snapshot.txt that is a second name of the save's file
        for f in ("fake_rp_game.cmd", "fake_rp_game.py", "fake_game.py"):
            shutil.copy(os.path.join(HERE, f), hard)
        code, out, runs = rp_run(root, "bh", "both quit\n", "--solo", "--exe", os.path.join(hard, "fake_rp_game.cmd"))
        v = rp_verdict(runs, "bh")
        check(code == 0 and rp_first(v) == "verdict ok" and [l for l in v.splitlines() if l.startswith("build:")] == ["build: not read (linked)"]
              and "SAVEBYTES" not in v + out,
              f"rp_pair V end to end: the run is ok, its one build line is 'build: not read (linked)' and no byte of the "
              f"other file is in the verdict: exit {code}\n{v}\n{out}")
    finally:
        rp_drop_junctions([os.path.join(junc, "snapshot.txt")])


def rp_decoy(root, image):
    """A process the driver did not start whose image name is `image`: a copy of ping.exe that waits about a minute."""
    folder = os.path.join(root, "decoy_" + image.split(".")[0])
    os.makedirs(folder, exist_ok=True)
    exe = os.path.join(folder, image)
    shutil.copy(os.path.join(os.environ.get("SystemRoot", "C:/Windows"), "System32", "PING.EXE"), exe)
    p = subprocess.Popen([exe, "-n", "60", "127.0.0.1"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, creationflags=RP_NO_WINDOW)
    return p, exe


def test_rp_pair_quiet_rules(root):
    # Task 8 (R123, the user's rule of 2026-11-16), the pure functions on rows this check writes (no process listing): which
    # processes refuse or end a run, and the text of the verdict file's two record lines. The game is foreign in every run
    # unless the driver started it; the user's other programs (deadlock.exe, RocketLeague.exe, chrome.exe, any case) only
    # under --quiet-pc; a process of another name never.
    mod = rp_mod()
    check(getattr(mod, "GAME_IMAGE", None) == RP_GAME and getattr(mod, "OTHER_IMAGES", None) == RP_OTHER,
          f"rp_pair: the game and the user's other programs are two constants, in this spelling and order: "
          f"{getattr(mod, 'GAME_IMAGE', None)!r} {getattr(mod, 'OTHER_IMAGES', None)!r}")
    fp = getattr(mod, "foreign_processes", None)

    def fpq(rows, owned, quiet):
        try:
            return fp(rows, owned, quiet) if fp else "missing"
        except Exception as e:
            return f"raised {e!r}"
    rows = [(10, 1, "dead_or_alive_4.exe"), (11, 1, "DEAD_OR_ALIVE_4.EXE"), (12, 1, "deadlock.exe"), (13, 1, "ROCKETLEAGUE.EXE"),
            (14, 1, "Chrome.exe"), (15, 1, "python.exe"), (16, 1, "chrome.exe.old"), (17, 1, "notchrome.exe")]
    others = [(12, "deadlock.exe"), (13, "ROCKETLEAGUE.EXE"), (14, "Chrome.exe")]
    for owned, quiet, want in (({10}, False, [(11, "DEAD_OR_ALIVE_4.EXE")]),
                               ({10}, True, [(11, "DEAD_OR_ALIVE_4.EXE")] + others),
                               ({10, 11}, False, []),
                               ({10, 11}, True, others),
                               (set(range(10, 18)), True, others),
                               (set(), False, [(10, "dead_or_alive_4.exe"), (11, "DEAD_OR_ALIVE_4.EXE")])):
        got = fpq(rows, owned, quiet)
        check(got == want, f"rp_pair foreign_processes(owned {sorted(owned)}, quiet {quiet}): an unowned game (any case) is "
              f"foreign in both kinds of run, an owned game never, the other programs only with quiet, python.exe and the "
              f"near names never: {got} (wanted {want})")
    for image in RP_OTHER:
        for spelled in (image, image.upper()):
            got = (fpq([(20, 1, spelled)], set(), True), fpq([(20, 1, spelled)], set(), False))
            check(got == ([(20, spelled)], []), f"rp_pair foreign_processes: {spelled} is foreign with quiet and NOT without: {got}")
    bl = getattr(mod, "beside_line", None)
    for images, want in (([], "made beside: none"),
                         (["deadlock.exe"], "made beside: deadlock.exe"),
                         (["CHROME.EXE", "rocketleague.exe", "DeadLock.exe"], "made beside: deadlock.exe, RocketLeague.exe, chrome.exe"),
                         (["chrome.exe", "Chrome.exe", "chrome.exe"], "made beside: chrome.exe"),
                         (["dead_or_alive_4.exe", "python.exe", "chrome.exe.old"], "made beside: none"),
                         (["DEAD_OR_ALIVE_4.EXE", "rocketleague.exe"], "made beside: RocketLeague.exe")):
        try:
            got = bl(images) if bl else "missing"
        except Exception as e:
            got = f"raised {e!r}"
        check(got == want, f"rp_pair beside_line({images}): each of the other programs once, in the constant's spelling and "
              f"order, never the game: {got!r} (wanted {want!r})")
    ql = getattr(mod, "quiet_line", None)
    try:
        got = (ql(True), ql(False)) if ql else "missing"
    except Exception as e:
        got = f"raised {e!r}"
    check(got == ("quiet pc: required", "quiet pc: not required"), f"rp_pair quiet_line: {got}")
    # noted(): what every listing of the driver goes through on its way to the record; it hands the rows on unchanged
    nt = getattr(mod, "noted", None)
    seen = set()
    try:
        back = nt(seen, list(rows)) if nt else "missing"
        got = (back == rows, bl(seen) if bl else "missing")
    except Exception as e:
        got = f"raised {e!r}"
    check(got == (True, "made beside: deadlock.exe, RocketLeague.exe, chrome.exe"),
          f"rp_pair noted: the rows are handed on, the other programs among them are recorded and the game is not: {got}")


def test_rp_pair_foreign(root):
    # point 1, R14 and R123: before any launch a dead_or_alive_4.exe the driver did not start refuses the run, with and without
    # --quiet-pc; RocketLeague.exe and chrome.exe refuse only a --quiet-pc run (named with image, pid and path; nothing
    # created); without --quiet-pc the run goes as it would without them and its verdict file says it was made beside them.
    # The driver ends none of them. (Checks look for their own decoy's image or pid only: this PC runs Chrome.)
    cases = [(RP_GAME, False), (RP_GAME, True), ("RocketLeague.exe", False), ("RocketLeague.exe", True), ("chrome.exe", False),
             ("chrome.exe", True)]
    for i, (image, quiet) in enumerate(cases):
        p, exe = rp_decoy(root, image)
        tag = f"{image}{' --quiet-pc' if quiet else ''}"
        try:
            time.sleep(0.5)
            listed = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {image}", "/FO", "CSV", "/NH"], capture_output=True,
                                    text=True, creationflags=RP_NO_WINDOW).stdout
            check(p.poll() is None and f'"{p.pid}"' in listed, f"rp_pair foreign {tag}: the decoy runs under that image name (fixture precondition)\n{listed}")
            name = f"fg{i}"
            if quiet or image == RP_GAME:
                code, out, made = rp_refused(root, name, "both quit\n", *(("--quiet-pc",) if quiet else ()))
                check(code == 2 and "verdict refused: " in out and image in out and str(p.pid) in out
                      and os.path.normcase(exe) in os.path.normcase(out),
                      f"rp_pair foreign {tag}: refused naming the image, pid {p.pid} and path: exit {code}\n{out}")
                check(rp_nothing_made(made, name), f"rp_pair foreign {tag}: nothing created (no verdict file): {made}")
            else:
                code, out, runs = rp_run(root, name, "both quit\n", "--solo")
                v = rp_verdict(runs, name)
                check(code == 0 and rp_first(v) == "verdict ok" and image in (rp_beside(v) or []),
                      f"rp_pair foreign {tag}: the run starts and is ok, and its 'made beside:' line names {image}: exit "
                      f"{code} {rp_record(v)}\n{v}\n{out}")
            check(p.poll() is None, f"rp_pair foreign {tag}: the decoy is still running (the driver ends only its own)")
        finally:
            p.kill()
            p.wait()
    mod = rp_mod()
    lp = getattr(mod, "list_processes", None)
    mine = [p for p in (lp() if lp else []) if p[0] == os.getpid()]
    check(len(mine) == 1 and mine[0][2].lower().endswith(".exe"), f"rp_pair list_processes: this process is listed by image name: {mine}")


def test_rp_pair_midrun_game(root):
    # M7 (review of Task 3) and R123 (Task 8): a dead_or_alive_4.exe the driver did not start that appears DURING the run ends
    # the copies at once and makes the verdict "not judged: <image> pid <n> started during the run", with and without
    # --quiet-pc; deadlock.exe does that only to a --quiet-pc run: without it the run goes on and is judged as if it were
    # absent, and its verdict file says it was made beside it. The driver ends none of the user's processes.
    # A --quiet-pc run cannot start beside this PC's real Chrome, so those two rows run the seam driver "quiet", which hides
    # the other programs from every listing unless their exe lies under this check's folder (the decoys).
    seam = os.path.join(root, "seam_driver.py")
    with open(seam, "w") as f:
        f.write(RP_SEAM)
    stop = "both wait game.log:never there 20\n"
    goes_on = "both wait game.log:audio_mute=true 10\nboth frames 1200\nboth quit\n"  # about 10 s of frames at 120 fps
    for i, (image, quiet, scenario, hold) in enumerate(((RP_GAME, False, stop, None), (RP_GAME, True, stop, None),
                                                        ("deadlock.exe", True, stop, None), ("deadlock.exe", False, goes_on, 2.5))):
        name = f"mg{i}"
        tag = f"{image}{' --quiet-pc' if quiet else ''}"
        args = ("--timeout", "40") + (("--quiet-pc",) if quiet else ())
        extra = dict(driver=seam, RP_SEAM="quiet", RP_SEAM_ROOT=root) if quiet else {}
        cmd, env, runs = rp_cmd(root, name, scenario, *args, **extra)
        drv = subprocess.Popen(cmd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, creationflags=RP_NO_WINDOW)
        decoy = None
        try:
            logs = [os.path.join(runs, f"{name}_{n}", "game.log") for n in (1, 2)]
            end = time.monotonic() + 20
            while time.monotonic() < end and not all("audio_mute=true" in rp_text(l) for l in logs) and drv.poll() is None:
                time.sleep(0.1)
            check(all("audio_mute=true" in rp_text(l) for l in logs) and drv.poll() is None,
                  f"rp_pair mid-run {tag}: both copies run before the decoy starts (fixture precondition)")
            decoy, exe = rp_decoy(root, image)
            t = time.monotonic()
            if hold is not None:  # the decoy is there for a while in the middle of the run and gone before its end
                time.sleep(hold)
                check(drv.poll() is None, f"rp_pair mid-run {tag}: the run still goes when the decoy is ended after {hold} s "
                      f"(fixture precondition: only the listings during the run can have seen it)")
                decoy.kill()
                decoy.wait()
            try:
                out, _ = drv.communicate(timeout=60)
            except subprocess.TimeoutExpired:
                out = "(the driver did not return within 60 s)"
            took = time.monotonic() - t
            v = rp_verdict(runs, name)
            if hold is None:
                want = f"verdict not judged: {image} pid {decoy.pid} started during the run"
                check(drv.returncode == 1 and rp_first(v) == want, f"rp_pair mid-run {tag}: exit 1 and '{want}': exit {drv.returncode}\n{v}\n{out}")
                check(took < 10, f"rp_pair mid-run {tag}: the copies were ended at once, not at the wait's end: {took:.1f} s")
                check(decoy.poll() is None, f"rp_pair mid-run {tag}: the decoy still runs (the driver ends only its own)")
            else:
                check(drv.returncode == 0 and rp_first(v) == "verdict ok" and f"pid {decoy.pid}" not in v,
                      f"rp_pair mid-run {tag}: the run goes on and is ok, as without the decoy, which it does not name: exit "
                      f"{drv.returncode}\n{v}\n{out}")
            pids = rp_pids(runs, name)
            check(len(pids) == 4 and rp_alive(pids) == [], f"rp_pair mid-run {tag}: both copies ended: {pids} alive {rp_alive(pids)}")
            rec, beside = rp_record(v), rp_beside(v) or []
            check(rec is not None and rec[0] == f"quiet pc: {'required' if quiet else 'not required'}" and RP_GAME not in beside
                  and (image in beside or image == RP_GAME),
                  f"rp_pair mid-run {tag}: the verdict file's record lines are in place, 'made beside:' never names the game "
                  f"and names {image} when it is one of the other programs: {rec}\n{v}")
        finally:
            if decoy is not None and decoy.poll() is None:
                decoy.kill()
                decoy.wait()
            if drv.poll() is None:
                drv.kill()
                drv.wait()


def test_rp_pair_quiet_record(root):
    # Task 8 (R123): the record. Every verdict file carries "quiet pc: required" or "quiet pc: not required" and "made beside:
    # <images>" directly after its build line: the other programs seen in ANY of the driver's listings, from main's to the
    # one after the end, in the constant's spelling and order. Through the seam driver "quiet" (the real other programs are
    # hidden, so these lines can be asserted whole), with rows the seam adds to chosen listings (solo: listing 1 is main's,
    # 2 copy 1's launch, 3 the first during the run; a pair's 3 is copy 2's launch; "end" is the listing after the end).
    seam = os.path.join(root, "seam_driver.py")
    with open(seam, "w") as f:
        f.write(RP_SEAM)

    def run(name, scenario, *args, rows=""):
        return rp_run(root, name, scenario, *args, driver=seam, RP_SEAM="quiet", RP_SEAM_ROOT=root, RP_SEAM_ROWS=rows)
    code, out, runs = run("qok", "both quit\n", "--solo", "--quiet-pc")
    v = rp_verdict(runs, "qok")
    check(code == 0 and rp_first(v) == "verdict ok" and rp_record(v) == ("quiet pc: required", "made beside: none"),
          f"rp_pair quiet record: a --quiet-pc run on a quiet PC starts, is ok and says 'quiet pc: required', 'made beside: "
          f"none': exit {code} {rp_record(v)}\n{v}\n{out}")
    code, out, runs = run("qany", "1 wait game.log:audio_mute=true 10\n1 frames 240\n1 quit\n", "--solo",
                          rows="1:777771:ROCKETLEAGUE.EXE;3:777772:Chrome.exe;end:777773:DEADLOCK.EXE")
    v = rp_verdict(runs, "qany")
    check(code == 0 and rp_first(v) == "verdict ok"
          and rp_record(v) == ("quiet pc: not required", "made beside: deadlock.exe, RocketLeague.exe, chrome.exe")
          and not any(p in v for p in ("777771", "777772", "777773")),
          f"rp_pair quiet record: without --quiet-pc a program seen only in main's listing, one seen only during the run and one "
          f"seen only after the end are all named, once, in the constant's spelling and order, and none is a problem: exit "
          f"{code} {rp_record(v)}\n{v}\n{out}")
    code, out, runs = run("qmid", "1 wait game.log:never there 20\n", "--solo", "--quiet-pc", "--timeout", "40",
                          rows="3+:777774:deadlock.exe")
    v = rp_verdict(runs, "qmid")
    check(code == 1 and rp_first(v) == "verdict not judged: deadlock.exe pid 777774 started during the run"
          and rp_record(v) == ("quiet pc: required", "made beside: deadlock.exe"),
          f"rp_pair quiet record: under --quiet-pc a program that appears during the run makes it not judged and is named in "
          f"the record: exit {code} {rp_record(v)}\n{v}\n{out}")
    code, out, runs = run("qfail", "1 wait game.log:never there 2\n", "--solo", "--quiet-pc")
    v = rp_verdict(runs, "qfail")
    check(code == 1 and rp_first(v).startswith("verdict failed: step 1") and rp_record(v) == ("quiet pc: required", "made beside: none"),
          f"rp_pair quiet record: a failed --quiet-pc run's verdict file carries the record: exit {code} {rp_record(v)}\n{v}\n{out}")
    code, out, runs = run("qlate", "both quit\n", "--quiet-pc", rows="3:777775:chrome.exe")
    v = rp_verdict(runs, "qlate")
    started = [n for n in (1, 2) if os.path.exists(os.path.join(runs, f"qlate_{n}", "pid.txt"))]
    check(code == 2 and rp_first(v).startswith("verdict refused: chrome.exe pid 777775 ") and started == [1]
          and rp_record(v) == ("quiet pc: required", "made beside: chrome.exe") and rp_alive(rp_pids(runs, "qlate")) == [],
          f"rp_pair quiet record: chrome.exe before copy 2's launch refuses a --quiet-pc pair after copy 1 started; copy 1 is "
          f"ended and the verdict file carries the record: exit {code} started {started} {rp_record(v)}\n{v}\n{out}")
    code, out, made = rp_refused(root, "qmain", "both quit\n", "--solo", "--quiet-pc", driver=seam, RP_SEAM="quiet",
                                 RP_SEAM_ROOT=root, RP_SEAM_ROWS="1:777776:RocketLeague.exe")
    check(code == 2 and "verdict refused: RocketLeague.exe pid 777776 " in out and "nothing was created or started" in out
          and rp_nothing_made(made, "qmain"),
          f"rp_pair quiet record: refused in main's listing: no verdict file, nothing created: exit {code} {made}\n{out}")


def rp_fs_calls(fn):
    """fn() with ntpath.exists (os.path.exists) and builtins.open recorded process-wide, not the driver module's names: (fn's
    result or 'raised <the exception>', [(call, path)] in order)."""
    import builtins
    import ntpath
    seen = []
    real_exists, real_open = ntpath.exists, builtins.open

    def exists(path, *a, **k):
        seen.append(("exists", str(path)))
        return real_exists(path, *a, **k)

    def opener(path, *a, **k):
        seen.append(("open", str(path)))
        return real_open(path, *a, **k)
    ntpath.exists, builtins.open = exists, opener
    try:
        result = fn()
    except BaseException as e:
        result = f"raised {e!r}"
    finally:
        ntpath.exists, builtins.open = real_exists, real_open
    return result, seen


def test_rp_pair_locale_vars(root):
    # X1 (review of fix round 5; Task 8): argparse looks its messages up through gettext.find, which builds
    # <locale dir>/<LANGUAGE|LC_ALL|LC_MESSAGES|LANG>/LC_MESSAGES/messages.mo, asks exists() and opens the file when it is
    # there. main takes the four variables out of os.environ before its parser is built and puts them back once parse_args
    # has returned or raised, so with any of them set to a folder no file system call of the process touches that folder
    # before stage 1 has run. A folder under this check's own temp folder holds LC_MESSAGES/messages.mo (an empty catalogue
    # gettext reads without error); the variable names it without a drive letter (gettext splits a value at ':').
    import struct as struct_mod
    import signal as sig
    mod = rp_mod()
    lang = os.path.join(root, "langdir")
    os.makedirs(os.path.join(lang, "LC_MESSAGES"))
    with open(os.path.join(lang, "LC_MESSAGES", "messages.mo"), "wb") as f:
        f.write(struct_mod.pack("<7I", 0x950412DE, 0, 0, 28, 28, 0, 0))
    value = os.path.splitdrive(lang)[1]
    names = ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG")
    saved = {k: os.environ.get(k) for k in names}

    def there(calls):
        return [c for c in calls if os.path.normcase(lang) in os.path.normcase(c[1])]

    def set_only(var):
        for k in names:
            os.environ.pop(k, None)
        if var:
            os.environ[var] = value
    old_break = sig.getsignal(sig.SIGBREAK) if hasattr(sig, "SIGBREAK") else None
    try:
        # control: the fixture reaches gettext, and the recorder sees it (zero below means something)
        import gettext
        set_only("LANGUAGE")
        found, calls = rp_fs_calls(lambda: gettext.find("messages"))
        check(found is not None and there(calls) != [] and os.path.samefile(found, os.path.join(lang, "LC_MESSAGES", "messages.mo")),
              f"rp_pair X1: control: with LANGUAGE set to the folder gettext finds its messages.mo, and the recorder sees the "
              f"calls there: {found!r} {there(calls)[:3]}")
        if mod is None:
            check(False, "rp_pair X1: the driver loads")
            return
        scen = os.path.join(root, "x1_scen.txt")
        cases = [(var, ["sub/x", "--exe", RP_FAKE, "--runs", os.path.join(root, "x1runs"), "--scenario", scen], "NAME 'sub/x' is not a plain name")
                 for var in names]
        cases.append(("LANGUAGE", [], "raised SystemExit"))  # parse_args raises (no NAME, no --exe): the variable comes back too
        for var, args, needle in cases:
            set_only(var)
            buf, err = io.StringIO(), io.StringIO()

            def call():
                with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(err):
                    return mod.main(args)
            code, calls = rp_fs_calls(call)
            out = buf.getvalue() + err.getvalue() + str(code)
            check(needle in out and there(calls) == [] and os.environ.get(var) == value,
                  f"rp_pair X1 {var} {'(parse error)' if not args else ''}: main ends as before ({needle!r}), no call names the "
                  f"folder of {var} and {var} has its old value afterwards: {code!r} calls there {there(calls)[:3]} {var}="
                  f"{os.environ.get(var)!r}\n{out}")
            # R126 M1 (a): the restore gives back only what was set: the other three are still absent (a restore that
            # creates them as empty strings would hand empty locale variables to the copies)
            made = {k: os.environ[k] for k in names if k != var and k in os.environ}
            check(made == {}, f"rp_pair X1 {var} {'(parse error)' if not args else ''}: the other three variables are still "
                  f"absent after main: {made!r}")
            if args:
                check(calls == [], f"rp_pair X1 {var}: a refusal in stage 1 comes before any exists() or open() of the process "
                      f"(the README's 'no file system call of any kind'): {calls[:6]}")
        # R126 M1 (b): the real entry, main() with no argument (the command line from sys.argv, as `py rp_pair.py ...` runs
        # it), is protected too, under the recorder; a guard that protects only a list argument leaves it open
        set_only("LANGUAGE")
        old_argv = sys.argv
        sys.argv = [os.path.join(TOOLS, "rp_pair.py"), "sub/x", "--exe", RP_FAKE, "--runs", os.path.join(root, "x1runs"),
                    "--scenario", scen]
        buf, err = io.StringIO(), io.StringIO()

        def call_entry():
            with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(err):
                return mod.main()
        try:
            code, calls = rp_fs_calls(call_entry)
        finally:
            sys.argv = old_argv
        out = buf.getvalue() + err.getvalue() + str(code)
        made = {k: os.environ[k] for k in names if k != "LANGUAGE" and k in os.environ}
        check("NAME 'sub/x' is not a plain name" in out and calls == [] and os.environ.get("LANGUAGE") == value and made == {},
              f"rp_pair X1 main() from sys.argv: the stage 1 refusal, no exists() or open() of the process (none in the folder "
              f"of LANGUAGE), LANGUAGE back and the other three absent: {code!r} calls {calls[:6]} LANGUAGE="
              f"{os.environ.get('LANGUAGE')!r} {made!r}\n{out}")
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        if old_break is not None:
            sig.signal(sig.SIGBREAK, old_break)


def test_rp_pair_lr2c_ping_poke(root):
    # R174 (look-around Task 2c): --ping and --poke are accepted exactly as the game's Number() takes DOA4_RP_PING and
    # DOA4_RP_POKE (src/retail/rp_switch.cpp:34-40: digits only, no leading zero (the single digit 0 is zero), at most 9
    # digits; :171: the ping then 1 to 999). A refused value is a text problem of stage 1: exit 2, the verdict line names that
    # one problem, nothing is created. An accepted edge reaches the copy's variables and its mode line (verdict ok).
    # Excluded wrong versions: the base's [0-9]{1,3} and [0-9]+ (040, 007 and 1234567890 pass), a leading zero allowed, a
    # 10-digit limit, a ping range that loses an edge (0 or 1000 accepted, 1 or 999 refused).
    for name, args, want in (("pp040", ("--ping", "040"), "--ping '040' is not 1 to 999"),
                             ("pp0", ("--ping", "0"), "--ping '0' is not 1 to 999"),
                             ("pp1000", ("--ping", "1000"), "--ping '1000' is not 1 to 999"),
                             ("pk007", ("--poke-copy", "1", "--poke", "007"), "--poke '007' is not a frame number"),
                             ("pk10d", ("--poke-copy", "1", "--poke", "1234567890"), "--poke '1234567890' is not a frame number")):
        code, out, made = rp_refused(root, name, "1 quit\n", "--solo", "--rp", "on", *args)
        lines = out.splitlines()
        check(code == 2 and f"verdict refused: {want}" in lines and "nothing was created or started" in lines
              and rp_nothing_made(made, name),
              f"rp_pair R174 {' '.join(args)}: refused as the one text problem {want!r}, nothing created: exit {code} {made}\n{out}")
    for name, ping, poke in (("pa999", "999", "0"), ("pa1", "1", "999999999")):
        code, out, runs = rp_run(root, name, "1 quit\n", "--solo", "--rp", "on", "--ping", ping, "--poke-copy", "1", "--poke", poke)
        v = rp_verdict(runs, name)
        rep = rp_report(runs, name, 1)
        want = (f"[doa4][RP] DOA4_RP=on: copy 1 name PLAYER1 dir {os.path.join(runs, name + '_meet')} ping {ping} poke {poke} "
                "stats keep answers none")
        check(code == 0 and rp_first(v) == "verdict ok" and rp_field(v, 1, "mode") == want
              and rep.get("env DOA4_RP_PING") == ping and rep.get("env DOA4_RP_POKE") == poke,
              f"rp_pair R174 --ping {ping} --poke {poke}: accepted, the copy gets both as given and its mode line is ok: exit {code} "
              f"{rp_field(v, 1, 'mode')!r} {rep.get('env DOA4_RP_PING')!r} {rep.get('env DOA4_RP_POKE')!r}\nwanted {want!r}\n{out}")


def test_rp_pair_lr2c_xma_trace(root):
    # U4 driver (look-around Task 2c): --xma-trace (no value) appends --xma_trace=true to every copy's game arguments, and
    # command.txt shows it; without the option neither the arguments nor command.txt carry it (nothing else sets the cvar).
    for name, extra, on in (("xmon", ("--xma-trace",), True), ("xmoff", (), False)):
        code, out, runs = rp_run(root, name, "both quit\n", *extra)
        v = rp_verdict(runs, name)
        for copy in (1, 2):
            first = (rp_text(os.path.join(runs, f"{name}_{copy}", "command.txt")).splitlines() or [""])[0]
            args = rp_report(runs, name, copy).get("args", "").split("|")
            got = (first.split(" ").count("--xma_trace=true"), args.count("--xma_trace=true"),
                   args[-1] == "--xma_trace=true", "--audio_mute=true" in args)
            check(code == 0 and rp_first(v) == "verdict ok" and got == ((1, 1, True, True) if on else (0, 0, False, True)),
                  f"rp_pair --xma-trace {'given' if on else 'not given'}: copy {copy}'s command.txt and game arguments carry "
                  f"--xma_trace=true {'once, last' if on else 'not at all'}: exit {code} {got}\n{first}\n{args}\n{out}")


def test_rp_pair_f1_delay(root):
    # F1 Task 4: --delay-1 / --delay-2 VALUE, VALUE auto or 2 to 8 (digits, no leading zero: the game's netplay_delay range;
    # Task 5c: 2-8, the user's word 2026-11-30, so 1 is now refused).
    # Copy k with auto gets --netplay_delay_auto=true; with N, --netplay_delay_auto=false then --netplay_delay=N; without the
    # option, neither. They come right after --cache_path=... and before --xma_trace=true, so command.txt's first line shows
    # them. Any other value is a text problem of stage 1: exit 2, the verdict line names the option and the value, nothing is
    # created. Excluded wrong versions: the copy-2 branch dropped, or both copies given copy 1's value (the copies get
    # different forms in every accepted run with two options); auto taken as a number or a number as auto; the delay placed
    # after --xma_trace=true or anywhere but right after --cache_path=; a range that loses an edge (2 and 8 run, 1 and 9 are
    # refused; 0 too) or takes a leading zero, a case-blind auto, an empty or a negative value.
    auto_t, auto_f, xma = "--netplay_delay_auto=true", "--netplay_delay_auto=false", "--xma_trace=true"

    def after_cache(words):
        """The words after the one --cache_path= word; None when there is not exactly one."""
        at = [i for i, w in enumerate(words) if w.startswith("--cache_path=")]
        return words[at[0] + 1:] if len(at) == 1 else None

    for name, extra, want_1, want_2 in (
            ("dl2a", ("--delay-1", "2", "--delay-2", "auto"), [auto_f, "--netplay_delay=2"], [auto_t]),
            ("dlax", ("--delay-1", "auto", "--delay-2", "8", "--xma-trace"), [auto_t, xma], [auto_f, "--netplay_delay=8", xma]),
            ("dl8", ("--delay-1", "8"), [auto_f, "--netplay_delay=8"], []),
            ("dlno", (), [], [])):
        code, out, runs = rp_run(root, name, "both quit\n", *extra)
        v = rp_verdict(runs, name)
        case = " ".join(extra) or "no --delay option"
        check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair F1 {case}: the run is ok: exit {code}\n{v}\n{out}")
        for copy, want in ((1, want_1), (2, want_2)):
            first = (rp_text(os.path.join(runs, f"{name}_{copy}", "command.txt")).splitlines() or [""])[0].split(" ")
            args = rp_report(runs, name, copy).get("args", "").split("|")
            delays = [w for w in want if w.startswith("--netplay_delay")]
            check(after_cache(args) == want and [w for w in args if w.startswith("--netplay_delay")] == delays,
                  f"rp_pair F1 {case}: copy {copy}'s game arguments after --cache_path= are exactly {want} and carry no other "
                  f"--netplay_delay word: {args}")
            check(after_cache(first) == want and [w for w in first if w.startswith("--netplay_delay")] == delays,
                  f"rp_pair F1 {case}: copy {copy}'s command.txt first line after --cache_path= is exactly {want} and carries no "
                  f"other --netplay_delay word: {first}")
    for name, opt, value in (("dr1", "--delay-1", "1"), ("dr0", "--delay-1", "0"), ("dr9", "--delay-2", "9"),
                             ("dr02", "--delay-1", "02"), ("drx", "--delay-2", "x"), ("drAU", "--delay-1", "AUTO"), ("dre", "--delay-1", ""),
                             ("drm1", "--delay-2", "-1"), ("dr12", "--delay-1", "12"), ("drA2", "--delay-2", "auto2")):
        code, out, made = rp_refused(root, name, "both quit\n", opt, value)
        lines = out.splitlines()
        want = f"{opt} {value!r} is not auto or 2 to 8"
        check(code == 2 and f"verdict refused: {want}" in lines and "nothing was created or started" in lines
              and rp_nothing_made(made, name),
              f"rp_pair F1 {opt} {value!r}: refused as the one text problem {want!r}, no copy folder: exit {code} {made}\n{out}")
    # controller ruling (Task 4 fix): --delay-2 under --solo is refused as --mask-2 is (copy 2 never runs); a valid value, so
    # the solo rule is the one problem
    code, out, made = rp_refused(root, "drsolo", "1 quit\n", "--solo", "--delay-2", "2")
    want = "--delay-2: copy 2 does not run under --solo"
    check(code == 2 and f"verdict refused: {want}" in out.splitlines() and "nothing was created or started" in out.splitlines()
          and rp_nothing_made(made, "drsolo"),
          f"rp_pair F1 --solo --delay-2 2: refused as the one text problem {want!r}, no copy folder: exit {code} {made}\n{out}")
    # review round 1: --delay-1 under --solo is accepted and reaches copy 1
    code, out, runs = rp_run(root, "dlsolo", "1 quit\n", "--solo", "--delay-1", "3")
    v = rp_verdict(runs, "dlsolo")
    args = rp_report(runs, "dlsolo", 1).get("args", "").split("|")
    check(code == 0 and rp_first(v) == "verdict ok" and after_cache(args) == [auto_f, "--netplay_delay=3"],
          f"rp_pair F1 --solo --delay-1 3: the run is ok and copy 1's game arguments after --cache_path= are exactly "
          f"{[auto_f, '--netplay_delay=3']}: exit {code} {args}\n{v}\n{out}")


RP_CVAR_BAD = "is not NAME=VALUE (NAME doa4_ then lower-case letters, digits, _; VALUE letters, digits, _ . - only, no spaces)"


def test_rp_pair_ulp_cvar_args(root):
    # Unlock parity Task 2b: --cvar-k NAME=VALUE (repeatable) gives copy k --NAME=VALUE, in the order given, after the delay
    # arguments and before --xma_trace=true (last); the other copies' command lines are what they are without the option.
    # The wanted lists are written from the brief (rulings, F3, F4, F8). Excluded wrong versions: every copy given copy 1's
    # values, or copy 2's lost; sorted or de-duplicated values, or only the last one kept (argparse store); the cvars before
    # the delay, after --xma_trace=true, or before --cache_path=; NAME and VALUE as two words.
    auto_f, delay_2, xma = "--netplay_delay_auto=false", "--netplay_delay=2", "--xma_trace=true"

    def after_cache(words):
        """The words after the one --cache_path= word; None when there is not exactly one."""
        at = [i for i, w in enumerate(words) if w.startswith("--cache_path=")]
        return words[at[0] + 1:] if len(at) == 1 else None

    def lines_of(runs, name, copy):
        """(the game's argument list, command.txt's first line as words) of a copy, the run's name taken out."""
        first = (rp_text(os.path.join(runs, f"{name}_{copy}", "command.txt")).splitlines() or [""])[0].split(" ")
        args = rp_report(runs, name, copy).get("args", "").split("|")
        return tuple([w.replace(f"{name}_", "NAME_") for w in words] for words in (args, first))

    whole = {}
    for name, extra, want_1, want_2 in (
            ("cvno", (), [], []),
            # (the cvars are given first and not in alphabetical order)
            ("cvall", ("--xma-trace", "--cvar-1", "doa4_photo_format=png_full", "--cvar-1", "doa4_alpha152=true", "--delay-1", "2"),
             [auto_f, delay_2, "--doa4_photo_format=png_full", "--doa4_alpha152=true", xma], [xma]),
            ("cvtwo", ("--cvar-2", "doa4_x_1=-1.5_a-B"), [], ["--doa4_x_1=-1.5_a-B"]),
            ("cvdup", ("--cvar-1", "doa4_alpha152=true", "--cvar-1", "doa4_alpha152=false", "--cvar-1", "doa4_alpha152=true",
                       "--cvar-2", "doa4_alpha152=0"),
             ["--doa4_alpha152=true", "--doa4_alpha152=false", "--doa4_alpha152=true"], ["--doa4_alpha152=0"])):
        code, out, runs = rp_run(root, name, "both quit\n", *extra)
        v = rp_verdict(runs, name)
        case = " ".join(extra) or "no --cvar option"
        check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair cvar {case}: the run is ok: exit {code}\n{v}\n{out}")
        for copy, want in ((1, want_1), (2, want_2)):
            args, first = whole[(name, copy)] = lines_of(runs, name, copy)
            check(after_cache(args) == want, f"rp_pair cvar {case}: copy {copy}'s game arguments after --cache_path= are exactly {want}: {args}")
            check(after_cache(first) == want, f"rp_pair cvar {case}: copy {copy}'s command.txt first line after --cache_path= is exactly {want}: {first}")
            check([w for w in args if w.startswith("--doa4_")] == [w for w in want if w.startswith("--doa4_")],
                  f"rp_pair cvar {case}: copy {copy}'s game arguments carry no other --doa4_ word: {args}")
    check(whole.get(("cvtwo", 1)) == whole.get(("cvno", 1)) and len((whole.get(("cvno", 1)) or ([],))[0]) > 5,
          f"rp_pair cvar --cvar-2 only: copy 1's whole command line is the one without the option:\n{whole.get(('cvtwo', 1))}\n"
          f"{whole.get(('cvno', 1))}")
    code, out, runs = rp_run(root, "cvsolo", "1 quit\n", "--solo", "--cvar-1", "doa4_alpha152=true")
    v = rp_verdict(runs, "cvsolo")
    args, _ = lines_of(runs, "cvsolo", 1)
    check(code == 0 and rp_first(v) == "verdict ok" and after_cache(args) == ["--doa4_alpha152=true"],
          f"rp_pair cvar --solo --cvar-1: the run is ok and copy 1 gets its cvar: exit {code} {args}\n{v}\n{out}")


def test_rp_pair_ulp_cvar_copy3(root):
    # Unlock parity Task 2b: --cvar-3 under --copies 3 reaches copy 3 only (copies 1 and 2 get no --doa4_ word); --ulp-probe
    # gives each of the three copies DOA4_ULP_PROBE=1 under --rp online with the local server
    (code, out, runs), _ = rp_srv_run(root, "cv3", "all quit\n", "--rp", "online", "--copies", "3", "--cvar-3",
                                      "doa4_alpha152=true", "--cvar-3", "doa4_a=1", "--ulp-probe", DOA4_ULP_PROBE="0")
    v = rp_verdict(runs, "cv3")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair cvar copy 3: the run is ok: exit {code}\n{v}\n{out}")
    for copy, want in ((1, []), (2, []), (3, ["--doa4_alpha152=true", "--doa4_a=1"])):
        rep = rp_report(runs, "cv3", copy)
        args = rep.get("args", "").split("|")
        check("--audio_mute=true" in args and [w for w in args if w.startswith("--doa4_")] == want,
              f"rp_pair cvar copy 3: copy {copy}'s --doa4_ arguments are exactly {want}: {args}")
        check(rep.get("env DOA4_ULP_PROBE") == "1",
              f"rp_pair --ulp-probe, --copies 3: copy {copy} gets DOA4_ULP_PROBE=1: {rep.get('env DOA4_ULP_PROBE')!r}")


def test_rp_pair_ulp_cvar_refusals(root):
    # Unlock parity Task 2b (F4, F8): a NAME or a VALUE outside its set, no NAME, no VALUE or no '=' is a text problem of stage
    # 1 that names the option and the whole text; an option of a copy that does not run is one too; nothing is created.
    # (An option argparse does not know exits 2 as well, so each row reads the refusal's own line.)
    for name, opt, value in (("cbsp", "--cvar-1", "doa4_a=x y"), ("cbup", "--cvar-2", "DOA4_X=1"), ("cbno", "--cvar-1", "doa4_=1"),
                             ("cbeq", "--cvar-2", "doa4_alpha152"), ("cbnv", "--cvar-1", "doa4_a="),
                             ("cbot", "--cvar-1", "netplay_port=7300"), ("cbsl", "--cvar-2", "doa4_photo_dir=C:/x"),
                             ("cbe2", "--cvar-1", "doa4_a=b=c")):
        code, out, made = rp_refused(root, name, "both quit\n", opt, value)
        want = f"{opt} {value!r} {RP_CVAR_BAD}"
        check(code == 2 and f"verdict refused: {want}" in out.splitlines() and "nothing was created or started" in out.splitlines()
              and made == [], f"rp_pair cvar {opt} {value!r}: refused as the one text problem {want!r}, nothing created: exit {code} "
                              f"{made}\n{out}")
    for name, scen, args, want in (
            ("cbso", "1 quit\n", ("--solo", "--cvar-2", "doa4_a=1", "--cvar-2", "doa4_b=1"), "--cvar-2: copy 2 does not run under --solo"),
            ("cb3", "both quit\n", ("--cvar-3", "doa4_a=1"), "--cvar-3: copy 3 does not run without --copies 3")):
        code, out, made = rp_refused(root, name, scen, *args)
        check(code == 2 and f"verdict refused: {want}" in out.splitlines() and "nothing was created or started" in out.splitlines()
              and made == [], f"rp_pair cvar {' '.join(args)}: refused as the one text problem {want!r}, nothing created: exit {code} "
                              f"{made}\n{out}")


def test_rp_pair_ulp_cvar_text(root):
    # Unlock parity Task 2b: the rules in process (text_problems), one row per edge of NAME and VALUE, the rows argv cannot
    # carry, several values on one copy, and a namespace made before the options (rp_ns, no such keys: no problem, no raise)
    mod = rp_mod()
    tp = getattr(mod, "text_problems", None)

    def problems(make=rp_ns, **over):
        return rp_try(tp, make(root, **dict({"solo": False}, **over))) if tp else "missing"

    check(problems() == [], f"rp_pair cvar text: a namespace without the new options passes: {problems()}")
    for opt in ("cvar_1", "cvar_2"):
        for good in (None, [], ["doa4_a=1"], ["doa4__=-"], ["doa4_0=."], ["doa4_z9_=_"], ["doa4_a=AZaz09_.-"], ["doa4_a=1", "doa4_a=1"]):
            got = problems(**{opt: good})
            check(got == [], f"rp_pair cvar text: {opt} {good!r} passes: {got}")
        for bad in ("", "=", "=1", "doa4_=1", "doa4_a", "doa4_a=", "doa4a=1", "xdoa4_a=1", " doa4_a=1", "doa4_a =1", "doa4_a= 1",
                    "doa4_a=1 ", "doa4_a=1\n", "doa4_aB=1", "doa4_a-b=1", "doa4_a.b=1", "doa4_\u00e9=1", "doa4_\u0663=1", "doa4_a=\u00e9",
                    "doa4_a=\u0663", "doa4_a=1;b", "doa4_a=a/b", "doa4_a=a\\b", "doa4_a=a:b", "doa4_a=\"b\"", "doa4_a=b=c", "--doa4_a=1"):
            got = problems(**{opt: [bad]})
            want = [f"--{opt.replace('_', '-')} {bad!r} {RP_CVAR_BAD}"]
            check(got == want, f"rp_pair cvar text: {opt} {bad!a} is refused: {got!a}")
    # every value of every copy is read: the second of copy 1 and both of copy 2 are named, in that order
    got = problems(cvar_1=["doa4_a=1", "doa4_B=1"], cvar_2=["x", "y"])
    check(got == [f"--cvar-1 'doa4_B=1' {RP_CVAR_BAD}", f"--cvar-2 'x' {RP_CVAR_BAD}", f"--cvar-2 'y' {RP_CVAR_BAD}"],
          f"rp_pair cvar text: every bad value of both copies is named, in order: {got}")
    # copy 3: its values pass, and are checked, under --copies 3 only
    check(problems(rp3_ns, cvar_3=["doa4_a=1"]) == [], f"rp_pair cvar text: --cvar-3 under --copies 3 passes: {problems(rp3_ns, cvar_3=['doa4_a=1'])}")
    check(problems(rp3_ns, cvar_3=["doa4_a"]) == [f"--cvar-3 'doa4_a' {RP_CVAR_BAD}"],
          f"rp_pair cvar text: a bad --cvar-3 under --copies 3 is refused: {problems(rp3_ns, cvar_3=['doa4_a'])}")
    got = problems(cvar_3=["doa4_a=1", "bad"])
    check(got == ["--cvar-3: copy 3 does not run without --copies 3"], f"rp_pair cvar text: --cvar-3 without --copies 3: one problem: {got}")
    got = problems(solo=True, cvar_1=["doa4_a=1"], cvar_2=["doa4_a=1"])
    check(got == ["--cvar-2: copy 2 does not run under --solo"], f"rp_pair cvar text: under --solo only --cvar-2 is refused: {got}")


def test_rp_pair_ulp_probe(root):
    # Unlock parity Task 2b: --ulp-probe (no value) gives every copy that runs DOA4_ULP_PROBE=1 (src/doa4_suits_hooks.cpp reads
    # it); without the flag a copy gets none, also not the caller's own value (REMOVED_ENV), and the two runs' DOA4_ variables
    # and command.txt differ by that one line only. The caller's DOA4_ULP_PROBE is 0 in every run.
    seen = {}
    for name, extra, on in (("upon", ("--ulp-probe",), True), ("upof", (), False)):
        code, out, runs = rp_run(root, name, "both quit\n", *extra, DOA4_ULP_PROBE="0")
        v = rp_verdict(runs, name)
        check(code == 0 and rp_first(v) == "verdict ok",
              f"rp_pair --ulp-probe {'given' if on else 'not given'}: the run is ok: exit {code}\n{v}\n{out}")
        for copy in (1, 2):
            rep = rp_report(runs, name, copy)
            cmd = rp_text(os.path.join(runs, f"{name}_{copy}", "command.txt")).splitlines()
            got = rep.get("env DOA4_ULP_PROBE")
            listed = [l for l in cmd if l.startswith("DOA4_ULP_PROBE")]
            check(rep != {} and cmd != [] and got == ("1" if on else None) and listed == (["DOA4_ULP_PROBE=1"] if on else []),
                  f"rp_pair --ulp-probe {'given' if on else 'not given'}: copy {copy} gets DOA4_ULP_PROBE "
                  f"{'=1, listed once in command.txt' if on else 'not at all'}: {got!r} {listed}")
            doa4 = {k: val.replace(f"{name}_", "NAME_") for k, val in rep.items()
                    if k.startswith("env DOA4_") and k != "env DOA4_ULP_PROBE"}
            seen[(on, copy)] = ([l.replace(f"{name}_", "NAME_") for l in cmd if l not in listed], doa4)
    for copy in (1, 2):
        on_side, off_side = seen.get((True, copy)), seen.get((False, copy))
        check(on_side is not None and off_side is not None and on_side == off_side and on_side[1] != {},
              f"rp_pair --ulp-probe: copy {copy}'s command.txt and DOA4_ variables differ from a run without it by the "
              f"DOA4_ULP_PROBE line only:\n{on_side}\n{off_side}")
    # the --rp on and --solo forms of a copy's environment carry it too
    code, out, runs = rp_run(root, "upso", "1 quit\n", "--solo", "--rp", "on", "--ulp-probe", DOA4_ULP_PROBE="0")
    v = rp_verdict(runs, "upso")
    got = rp_report(runs, "upso", 1).get("env DOA4_ULP_PROBE")
    check(code == 0 and rp_first(v) == "verdict ok" and got == "1",
          f"rp_pair --ulp-probe --solo --rp on: the run is ok and copy 1 gets DOA4_ULP_PROBE=1: exit {code} {got!r}\n{v}\n{out}")
    # a namespace made before the option (rp_ns, no such key) is a run without it
    mod = rp_mod()
    run_cls = getattr(mod, "Run", None)
    for over, want in (({}, None), ({"ulp_probe": False}, None), ({"ulp_probe": True}, "1")):
        run = rp_try(run_cls, rp_ns(root, **over), []) if run_cls else "missing"
        env = rp_try(run.env_for, run.copies[0]) if run_cls and not isinstance(run, str) else run
        check(isinstance(env, dict) and env.get("DOA4_NP") == "record" and env.get("DOA4_ULP_PROBE") == want,
              f"rp_pair --ulp-probe in process {over}: DOA4_ULP_PROBE is {want!r}: "
              f"{env.get('DOA4_ULP_PROBE') if isinstance(env, dict) else env!r}")


def rp_mw_ns(root, **over):
    """rp_ns for a two-copy --rp online run with the match-wait options (MW plan Task 6), each None unless given."""
    ns = dict(solo=False, rp="online", sim_1=None, sim_2=None, sim_seed=None, match_wait_ms=None, match_repeats=None,
              match_scope=None, freeze_2=None, drop_end_acks=False)
    ns.update(over)
    return rp_ns(root, **ns)


def rp_rpo_env(runs, name, copy):
    """The stand-in's DOA4_RP* variables of that copy ({} when it wrote no report)."""
    return {k[4:]: v for k, v in rp_report(runs, name, copy).items() if k.startswith("env DOA4_RP")}


def test_rp_pair_sim_args_reach_env(root):
    # MW plan Task 6 (D2): --sim-N gives copy N, and no other copy, DOA4_RPO_SIM; --sim-seed gives every copy
    # DOA4_RPO_SIM_SEED; both with and without --server-run-dir, over the caller's values; the caller's two variables are in
    # RPO_PASS (handed on only without --server-run-dir). Excluded wrong versions: copy 1's value for both copies, or the two
    # swapped (the two values differ); the seed to one copy only; the option read only in one of the two branches of
    # env_for; the caller's value winning over the option; a copy without --sim-N given the other's value or an empty one;
    # the caller's simulator handed on under --server-run-dir; copy 3 given a simulator.
    # Task 8b: --drop-end-acks gives every copy that runs DOA4_RPO_SIM_DROP_END_ACKS=1, by the same rules (the caller's 0
    # tells the caller's value from the option's).
    caller = dict(DOA4_RPO_SIM="1,1,1", DOA4_RPO_SIM_SEED="5")
    drop, kept = {"DOA4_RPO_SIM_DROP_END_ACKS": "1"}, {"DOA4_RPO_SIM_DROP_END_ACKS": "0"}
    refs = {"DOA4_RPO_SIM_REFUSE_LOADS": "9,9"}  # --refuse-loads-N: copy N alone, over the caller's value
    base = {"DOA4_RP": "online"}
    for name, args, env, want_1, want_2 in (
            ("small", ("--sim-1", "30,0,10", "--sim-2", "40,5,0", "--sim-seed", "77"), caller,
             {"DOA4_RPO_SIM": "30,0,10", "DOA4_RPO_SIM_SEED": "77"}, {"DOA4_RPO_SIM": "40,5,0", "DOA4_RPO_SIM_SEED": "77"}),
            ("smpass", (), caller, caller, caller),
            ("sm2", ("--sim-2", "40,5,0"), {}, {}, {"DOA4_RPO_SIM": "40,5,0"}),
            ("smmix", ("--sim-1", "30,0,10"), caller, {"DOA4_RPO_SIM": "30,0,10", "DOA4_RPO_SIM_SEED": "5"}, caller),
            ("smdrop", ("--drop-end-acks",), kept, drop, drop), ("smdcall", (), kept, kept, kept),
            ("smref", ("--refuse-loads-2", "4,3"), refs, refs, {"DOA4_RPO_SIM_REFUSE_LOADS": "4,3"}),
            ("smref2", ("--refuse-loads-1", "5,0", "--refuse-loads-2", "4,3"), {}, {"DOA4_RPO_SIM_REFUSE_LOADS": "5,0"},
             {"DOA4_RPO_SIM_REFUSE_LOADS": "4,3"}),
            ("smdes", ("--sim-desync-2", "300"), {"DOA4_RPO_SIM_DESYNC": "9"}, {"DOA4_RPO_SIM_DESYNC": "9"},
             {"DOA4_RPO_SIM_DESYNC": "300"})):
        code, out, runs = rp_run(root, name, "both quit\n", "--rp", "online", *args, **env)
        v = rp_verdict(runs, name)
        check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair sim {name}: the run is ok: exit {code}\n{v}\n{out}")
        for n, want in ((1, want_1), (2, want_2)):
            got = rp_rpo_env(runs, name, n)
            check(got == {**base, **want}, f"rp_pair sim {name}: copy {n}'s DOA4_RP* values: {got}, want {({**base, **want})}")
            cmdtxt = rp_text(os.path.join(runs, f"{name}_{n}", "command.txt")).splitlines()
            check([l for l in cmdtxt if l.startswith("DOA4_RPO_")] == [f"{k}={x}" for k, x in sorted(want.items())],
                  f"rp_pair sim {name}: copy {n}'s command.txt records exactly {want}: {cmdtxt}")
    for name, args, sims in (
            ("smsrv", ("--sim-1", "30,0,10", "--sim-2", "40,5,0", "--sim-seed", "0", "--copies", "3"), ("30,0,10", "40,5,0", None)),
            ("smseed", ("--sim-seed", "999999999"), (None, None)),
            ("smdsrv", ("--drop-end-acks", "--copies", "3"), (None, None, None)),
            ("smrsrv", ("--refuse-loads-2", "4,3", "--copies", "3"), (None, None, None)),
            ("smdesrv", ("--sim-desync-1", "300", "--copies", "3"), (None, None, None)),
            ("smnone", (), (None, None))):
        (code, out, runs), d = rp_srv_run(root, name, "all quit\n", "--rp", "online", "--server-counts-wait", "10", *args,
                                          server_dir=os.path.join(root, "np_runs", name), **caller, **kept, **refs)
        v = rp_verdict(runs, name)
        pub = rp_text(os.path.join(d, "server.pub")).strip()
        check(code == 0 and rp_first(v) == "verdict ok" and pub != "", f"rp_pair sim {name}: the run is ok: exit {code}\n{v}\n{out}")
        for n, sim in enumerate(sims, 1):
            want = {**base, "DOA4_RPO_SERVER": "127.0.0.1:7400", "DOA4_RPO_KEY": pub, "DOA4_RPO_ALLOW_PRIVATE": "1"}
            if sim is not None:
                want["DOA4_RPO_SIM"] = sim
            if "--sim-seed" in args:
                want["DOA4_RPO_SIM_SEED"] = args[args.index("--sim-seed") + 1]
            if "--drop-end-acks" in args:
                want.update(drop)
            if "--refuse-loads-2" in args and n == 2:
                want["DOA4_RPO_SIM_REFUSE_LOADS"] = "4,3"
            if "--sim-desync-1" in args and n == 1:
                want["DOA4_RPO_SIM_DESYNC"] = "300"
            got = rp_rpo_env(runs, name, n)
            check(got == want, f"rp_pair sim {name}, local server: copy {n}'s DOA4_RP* values: {got}, want {want}")


def test_rp_pair_match_cvars_on_command_line(root):
    # MW plan Task 6 (D3): the three match options give every copy that runs --rpo_match_wait_ms=N, --rpo_match_repeats=N and
    # --rpo_match_scope=N, in this order whatever the order they are given in, only those given, right after the delay
    # arguments and before --xma_trace=true, the text as given. Excluded wrong versions: one copy only; the order of the
    # command line; a missing option passed with a default; the arguments before the delay ones or after --xma_trace=true;
    # two options' values swapped (three different values); a 0 value taken as "not given"; copies 1 and 2 only.
    wait, rep, scope = "--rpo_match_wait_ms=", "--rpo_match_repeats=", "--rpo_match_scope="
    delay = "--netplay_delay_auto=false"

    def after_cache(words):
        at = [i for i, w in enumerate(words) if w.startswith("--cache_path=")]
        return words[at[0] + 1:] if len(at) == 1 else None

    for name, args, want_1, want_2 in (
            ("mwall", ("--match-wait-ms", "16", "--match-repeats", "4", "--match-scope", "1", "--delay-1", "3", "--delay-2", "5",
                       "--xma-trace"),
             [delay, "--netplay_delay=3", wait + "16", rep + "4", scope + "1", "--xma_trace=true"],
             [delay, "--netplay_delay=5", wait + "16", rep + "4", scope + "1", "--xma_trace=true"]),
            ("mwrev", ("--match-scope", "0", "--match-repeats", "0", "--match-wait-ms", "0"),
             [wait + "0", rep + "0", scope + "0"], [wait + "0", rep + "0", scope + "0"]),
            ("mwone", ("--match-repeats", "2"), [rep + "2"], [rep + "2"]),
            ("mwtwo", ("--match-scope", "1", "--match-wait-ms", "7"), [wait + "7", scope + "1"], [wait + "7", scope + "1"]),
            ("mwno", (), [], [])):
        code, out, runs = rp_run(root, name, "both quit\n", "--rp", "online", *args)
        v = rp_verdict(runs, name)
        check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair match cvars {name}: the run is ok: exit {code}\n{v}\n{out}")
        for n, want in ((1, want_1), (2, want_2)):
            first = (rp_text(os.path.join(runs, f"{name}_{n}", "command.txt")).splitlines() or [""])[0].split(" ")
            got = rp_report(runs, name, n).get("args", "").split("|")
            cvars = [w for w in want if w.startswith("--rpo_match_")]
            check(after_cache(got) == want and [w for w in got if w.startswith("--rpo_match_")] == cvars,
                  f"rp_pair match cvars {name}: copy {n}'s game arguments after --cache_path= are exactly {want}: {got}")
            check(after_cache(first) == want and [w for w in first if w.startswith("--rpo_match_")] == cvars,
                  f"rp_pair match cvars {name}: copy {n}'s command.txt first line after --cache_path= is exactly {want}: {first}")
    # three copies: each copy that runs (D3), copy 3 too
    (code, out, runs), d = rp_srv_run(root, "mw3", "all quit\n", "--rp", "online", "--copies", "3", "--match-wait-ms", "5",
                                      "--match-repeats", "3", "--match-scope", "1", "--server-counts-wait", "10",
                                      server_dir=os.path.join(root, "np_runs", "mw3"))
    v = rp_verdict(runs, "mw3")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair match cvars mw3: the run is ok: exit {code}\n{v}\n{out}")
    want = [wait + "5", rep + "3", scope + "1"]
    for n in (1, 2, 3):
        first = (rp_text(os.path.join(runs, f"mw3_{n}", "command.txt")).splitlines() or [""])[0].split(" ")
        got = rp_report(runs, "mw3", n).get("args", "").split("|")
        check(after_cache(got) == want and after_cache(first) == want,
              f"rp_pair match cvars mw3: copy {n}'s arguments after --cache_path= are exactly {want}: {got} {first}")


def test_rp_pair_server_build_is_m1_dev5(root):
    # MW plan Task 6 (D5) / Random costume slot Task 5: the local server's start gets --build m1-dev5 without --server-build, and --server-build's id with
    # it; the driver's SERVER_BUILD is the default build's kBuildId (src/retail/rpo_config.h, read here: the non-release
    # branch's literal), and so is tools/rpo_probe.py's --build default. Excluded wrong versions: the id changed in one of
    # the places only; a SERVER_BUILD that wins over --server-build.
    for name, args, want in (("sbd", (), "m1-dev5"), ("sbg", ("--server-build", "m1-dev"), "m1-dev")):
        (code, out, runs), d = rp_srv_run(root, name, "both quit\n", "--rp", "online", "--server-counts-wait", "10", *args,
                                          server_dir=os.path.join(root, "np_runs", name))
        v = rp_verdict(runs, name)
        calls, children = rp_srv_calls(d)
        check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair server build {name}: the run is ok: exit {code}\n{v}\n{out}")
        check([c[0] for c in calls] == ["start", "stop"] and calls[0][1][2:] == ["--build", want],
              f"rp_pair server build {name}: start --run-dir D --build {want}, then stop: {calls}")
    config = rp_text(os.path.join(os.path.dirname(TOOLS), "src", "retail", "rpo_config.h"))
    ids = re.findall('kBuildId = "([^"]*)";', config)
    check(ids == ["m1-dev5"] and getattr(rp_mod(), "SERVER_BUILD", None) == ids[0],
          f"rp_pair server build: SERVER_BUILD is rpo_config.h's one literal kBuildId: {ids} {getattr(rp_mod(), 'SERVER_BUILD', None)!r}")
    probe = rp_text(os.path.join(TOOLS, "rpo_probe.py"))
    check('ap.add_argument("--build", default="m1-dev5",' in probe, "rpo_probe.py: --build's default is m1-dev5")


def test_rp_pair_sim_and_match_refusals(root):
    # MW plan Task 6 (D2, D3, D4, E6-E8): every refusal of the match-wait options is the one problem with its exact text.
    # First in process on text_problems (every row has --rp online but the rows of that rule), with the accepted edges beside
    # the refused ones; then one row per rule through the driver: exit 2, the line, nothing created. Excluded wrong versions:
    # a range that loses an edge; loss under the delay's limit (loss 101 refused, delay 101 accepted) or the delay under the
    # loss's; a field of 6 digits taken, a leading zero refused in --sim-N (SimText takes 030) or taken elsewhere; re.match
    # for fullmatch (a tail, a trailing newline); a Unicode digit taken as one; a value rule that hides the --rp rule or adds
    # a second problem to it; the sim rule of copy 2 skipped, or named as copy 1's; FOR_S equal to a timeout taken.
    mod = rp_mod()
    tp = getattr(mod, "text_problems", None)
    sim = "is not delay_ms,jitter_ms,loss_pct (delay and jitter 0-10000, loss 0-100)"
    seed = "is not a number (0-999999999)"
    frz = "is not AT_S,FOR_S (seconds; AT_S at most 600, FOR_S above 0 and at most 30)"
    arabic = chr(0x0663)  # a digit to Python's str and re, not to the game

    def problems(**over):
        return rp_try(tp, rp_mw_ns(root, **over)) if tp else "missing"

    def flag(opt):
        return "--" + opt.replace("_", "-")
    good = {"sim_1": ("30,0,10", "0,0,0", "10000,10000,100", "030,00000,010", "101,101,0"),
            "sim_2": ("0,0,100", "00000,10000,1"), "sim_seed": ("0", "7", "999999999"),
            "match_wait_ms": ("0", "1", "9", "10", "16"), "match_repeats": ("0", "4"), "match_scope": ("0", "1"),
            "freeze_2": ("0,1", "0.5,1.5", "30,0.1", "400,4.9", "600,1", "007,01")}
    for opt, values in good.items():
        for v in values:
            check(problems(**{opt: v}) == [], f"rp_pair match options: {flag(opt)} {v} is accepted: {problems(**{opt: v})}")
    sims = ("10001,0,0", "0,10001,0", "0,0,101", "100000,0,0", "000000,0,0", "0,0,000000", "30,0", "30,0,10,0", "30,0,", ",0,0", "",
            "30, 0,10", " 30,0,10", "30,0,10 ", "30,0,10\n", "-1,0,0", "+1,0,0", "1.5,0,0", "x,0,0", "30;0;10", arabic + ",0,0")
    bad = {"sim_1": (sims, sim), "sim_2": (sims, sim),
           "sim_seed": (("1000000000", "00", "07", "-1", "+1", "", "x", "7\n", "0x7", arabic), seed),
           "match_wait_ms": (("17", "00", "01", "016", "-1", "+1", "1.0", "", "x", "16\n", "100", arabic), "is not 0 to 16"),
           "match_repeats": (("5", "04", "-1", "", "4\n", "40", arabic), "is not 0 to 4"),
           "match_scope": (("2", "01", "-1", "", "1\n", "true", arabic), "is not 0 or 1"),
           "freeze_2": (("1", "1,2,3", "600.5,1", "1,0", "1,0.0", "1,30.5", "1,31", "-1,2", "1,-2", "+1,2", ".5,2", "1.,2", "1,2.", "1, 2",
                         "1,2\n", "", ",", "x,2", "1e1,2", "nan,2", arabic + ",2", "1," + arabic), frz)}
    for opt, (values, text) in bad.items():
        for v in values:
            want = [f"{flag(opt)} {v!r} {text}"]
            check(problems(**{opt: v}) == want, f"rp_pair match options: {flag(opt)} {v!a} is refused as the one problem "
                                               f"{ascii(want)}: {ascii(problems(**{opt: v}))}")
    ok = {opt: values[0] for opt, values in good.items()}
    for opt, value in ok.items():  # the --rp rule, also over a bad value; with no --rp and with each other --rp
        for rp in (None, "log", "on"):
            check(problems(rp=rp, **{opt: value}) == [f"{flag(opt)} works only with --rp online"]
                  and problems(rp=rp, **{opt: "zz"}) == [f"{flag(opt)} works only with --rp online"],
                  f"rp_pair match options: {flag(opt)} under --rp {rp}: {problems(rp=rp, **{opt: value})}")
        want = ([f"{flag(opt)}: copy 2 does not run under --solo"] if opt in ("sim_2", "freeze_2") else [])
        check(problems(solo=True, **{opt: value}) == want, f"rp_pair match options: {flag(opt)} under --solo: {problems(solo=True, **{opt: value})}")
    for rp in (None, "log", "on"):  # Task 8b: the flag --drop-end-acks has the --rp rule only
        check(problems(rp=rp, drop_end_acks=True) == ["--drop-end-acks works only with --rp online"],
              f"rp_pair match options: --drop-end-acks under --rp {rp}: {problems(rp=rp, drop_end_acks=True)}")
    check(problems(drop_end_acks=True) == [] and problems(drop_end_acks=True, solo=True) == [],
          f"rp_pair match options: --drop-end-acks under --rp online, also with --solo: {problems(drop_end_acks=True, solo=True)}")
    check(problems(drop_end_acks=True, **ok) == [],
          f"rp_pair match options: all eight together pass: {problems(drop_end_acks=True, **ok)}")
    both = problems(sim_1="30,0,101", match_scope="2", freeze_2="1,31")
    check(both == [f"--sim-1 '30,0,101' {sim}", "--match-scope '2' is not 0 or 1", f"--freeze-2 '1,31' {frz}"],
          f"rp_pair match options: three bad options are three problems: {both}")
    for over, want in ((dict(freeze_2="1,5", take_timeout=5.0), ["--freeze-2: FOR_S 5 is not below --take-timeout 5"]),
                       (dict(freeze_2="1,4.9", take_timeout=5.0), []),
                       (dict(freeze_2="1,4", take_timeout=5.0, stall_timeout=3.5), ["--freeze-2: FOR_S 4 is not below --stall-timeout 3.5"]),
                       (dict(freeze_2="9,30", take_timeout=30.0), ["--freeze-2: FOR_S 30 is not below --take-timeout 30"]),
                       (dict(freeze_2="9,30", take_timeout=31.0), [])):
        check(problems(**over) == want, f"rp_pair --freeze-2 against the timeouts {over}: {problems(**over)}, want {want}")
    online = ("--rp", "online")
    for name, args, want in (
            ("mr1", ("--sim-1", "1,1,1"), "--sim-1 works only with --rp online"),
            ("mr2", ("--sim-2", "1,1,1", "--rp", "on"), "--sim-2 works only with --rp online"),
            ("mr3", ("--sim-seed", "1"), "--sim-seed works only with --rp online"),
            ("mr4", ("--match-wait-ms", "1"), "--match-wait-ms works only with --rp online"),
            ("mr5", ("--match-repeats", "1", "--rp", "log"), "--match-repeats works only with --rp online"),
            ("mr6", ("--match-scope", "1"), "--match-scope works only with --rp online"),
            ("mr7", ("--freeze-2", "1,1"), "--freeze-2 works only with --rp online"),
            ("mr8", (*online, "--sim-1", "30,0,101"), f"--sim-1 '30,0,101' {sim}"),
            ("mr9", (*online, "--sim-2", "30,0,10\n"), "--sim-2 " + repr("30,0,10\n") + " " + sim),
            ("mr10", (*online, "--sim-seed", "07"), f"--sim-seed '07' {seed}"),
            ("mr11", (*online, "--match-wait-ms", "17"), "--match-wait-ms '17' is not 0 to 16"),
            ("mr12", (*online, "--match-repeats", "5"), "--match-repeats '5' is not 0 to 4"),
            ("mr13", (*online, "--match-scope", "2"), "--match-scope '2' is not 0 or 1"),
            ("mr14", (*online, "--freeze-2", "1,31"), f"--freeze-2 '1,31' {frz}"),
            ("mr15", (*online, "--freeze-2", "1,5"), "--freeze-2: FOR_S 5 is not below --take-timeout 5"),
            ("mr16", (*online, "--solo", "--sim-2", "1,1,1"), "--sim-2: copy 2 does not run under --solo"),
            ("mr17", (*online, "--solo", "--freeze-2", "1,1"), "--freeze-2: copy 2 does not run under --solo"),
            ("mr18", ("--drop-end-acks",), "--drop-end-acks works only with --rp online"),
            ("mr19", ("--refuse-loads-1", "4,3"), "--refuse-loads-1 works only with --rp online"),
            ("mr20", (*online, "--solo", "--refuse-loads-2", "4,3"), "--refuse-loads-2: copy 2 does not run under --solo"),
            ("mr21", (*online, "--refuse-loads-2", "0,3"), "--refuse-loads-2 '0,3' is not every,tries (1-999,0-999)"),
            ("mr22", (*online, "--refuse-loads-1", "4,1000"), "--refuse-loads-1 '4,1000' is not every,tries (1-999,0-999)"),
            ("mr23", ("--sim-desync-1", "300"), "--sim-desync-1 works only with --rp online"),
            ("mr24", (*online, "--solo", "--sim-desync-2", "300"), "--sim-desync-2: copy 2 does not run under --solo"),
            ("mr25", (*online, "--sim-desync-1", "0"), "--sim-desync-1 '0' is not a tick (1-999999999)")):
        code, out, made = rp_refused(root, name, "1 quit\n", *args)
        lines = out.splitlines()
        check(code == 2 and f"verdict refused: {want}" in lines and "nothing was created or started" in lines
              and rp_nothing_made(made, name),
              f"rp_pair match options {args}: refused as the one problem {want!r}, no copy folder: exit {code} {made}\n{out}")


def rp_beats(runs, name, copy):
    """(stamps, the stamp of the marker line or None) of a copy's heartbeat.txt (FAKE_RP_HEARTBEAT)."""
    stamps, marker = [], None
    for line in rp_text(os.path.join(runs, f"{name}_{copy}", "heartbeat.txt")).splitlines():
        if line.startswith("h "):
            marker = float(line[2:])
        elif line:
            stamps.append(float(line))
    return stamps, marker


def rp_widest(stamps, start, end=float("inf")):
    """(gap, its start) of the widest gap between neighbouring stamps that lie in [start, end]; (0.0, None) for none."""
    s = [x for x in stamps if start <= x <= end]
    return max(((b - a, a) for a, b in zip(s, s[1:])), default=(0.0, None))


def test_rp_pair_freeze(root):
    # MW plan Task 6 (D4, E1-E6): --freeze-2 AT_S,FOR_S suspends copy 2 (the process whose handle the driver holds) AT_S
    # seconds after the first "h " line of copy 2's own fight-hash file and resumes it FOR_S seconds later; the verdict file
    # says what happened after copy 2's lines, and a freeze that did not complete makes an otherwise good run not judged.
    # The copies start without the .cmd wrapper (seam "direct"), so the held handle is the stand-in's own process; the seam
    # writes down each suspend, resume and end_copy call with its pid, in order. Excluded wrong versions: copy 1 (or a wrong
    # handle) frozen; the trigger read from another copy's file, or any line of the file taken (the header line, a match-end
    # line, a line still being written); AT_S ignored; the resume counted from the trigger (a gap shorter than FOR_S); the
    # state set after the suspend call (an interrupt then leaves it suspended); an ending that does not resume first; a
    # freeze that did not happen read as ok, or hiding a failure.
    seam = os.path.join(root, "seam_driver.py")
    with open(seam, "w") as f:
        f.write(RP_SEAM)
    at_s, for_s = 0.7, 1.5

    def freeze(name, scenario, value, *args, **env):
        calls = os.path.join(root, f"{name}_calls.txt")
        code, out, runs = rp_run(root, name, scenario, "--rp", "online", "--freeze-2", value, *args, driver=seam, RP_SEAM="direct",
                                 RP_SEAM_FAKE=os.path.join(HERE, "fake_rp_game.py"), RP_SEAM_PIDS=calls, **env)
        pids = {rp_text(os.path.join(runs, f"{name}_{n}", "pid.txt")).strip(): n for n in (1, 2, 3)}
        told = [(w, pids.get(p, p)) for w, p in (l.split() for l in rp_text(calls).splitlines())]
        v = rp_verdict(runs, name)
        # copy 2's own last line, and the line after it (the freeze line's place, E3)
        lines = v.splitlines()
        last = max((i for i, l in enumerate(lines) if l.startswith("copy 2 ")), default=-1)
        line = lines[last + 1] if 0 <= last < len(lines) - 1 else ""
        check(sum(l.startswith("freeze copy 2: ") for l in lines) == (1 if v else 0) and line.startswith("freeze copy 2: "),
              f"rp_pair freeze {name}: one freeze line, right after copy 2's lines: {line!r}\n{v}\n{out}")
        check(rp_alive(rp_pids(runs, name, (1, 2, 3))) == [], f"rp_pair freeze {name}: every copy is gone")
        return code, out, runs, v, line[len("freeze copy 2: "):], told

    # the whole freeze: only copy 2 writes a hash file, its first h line 1 s after its start
    code, out, runs, v, text, told = freeze("fzok", "both frames 720\nboth quit\n", f"{at_s},{for_s}", FAKE_RP_HASH="_2",
                                            FAKE_RP_HASH_AFTER="1", FAKE_RP_HEARTBEAT="_1,_2")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair freeze: a completed freeze is an ok run: exit {code}\n{v}\n{out}")
    m = re.fullmatch(r"suspended ([0-9]+\.[0-9]) s after the first fight-hash line, resumed ([0-9]+\.[0-9]) s later", text)
    check(bool(m) and at_s <= float(m.group(1)) < at_s + 2 and for_s <= float(m.group(2)) < for_s + 2,
          f"rp_pair freeze: the freeze line has the measured times: {text!r}")
    check(told == [("suspend_copy", 2), ("resume_copy", 2)], f"rp_pair freeze: one suspend and one resume, of copy 2: {told}")
    two, mark = rp_beats(runs, "fzok", 2)
    one, none = rp_beats(runs, "fzok", 1)
    check(len(two) > 100 and len(one) > 100 and mark is not None and none is None,
          f"rp_pair freeze: precondition: both heartbeats, the marker in copy 2's only: {len(one)} {len(two)} {mark} {none}")
    # (these four count whether or not there is a marker: without one each is a FAIL line that says not measured)
    seen = mark is not None and len(two) > 100 and len(one) > 100
    why = "" if seen else " (not measured: no heartbeat or no marker)"
    gap, start = rp_widest(two, mark) if seen else (0.0, None)
    check(seen and for_s <= gap < for_s + 2.0, f"rp_pair freeze: copy 2's widest gap after its first h line is FOR_S: {gap:.3f} s{why}")
    check(seen and start is not None and start - mark >= at_s - 0.2,
          f"rp_pair freeze: that gap starts AT_S after the first h line: {None if start is None else start - mark}{why}")
    other = rp_widest(one, mark, (start or mark) + gap)[0] if seen else 0.0
    check(seen and 0 < other < for_s, f"rp_pair freeze: copy 1 ran on meanwhile (its widest gap {other:.3f} s){why}")
    check(seen and rp_widest(two, 0, mark)[0] < for_s / 2, f"rp_pair freeze: copy 2 was not frozen before its first h line{why}")
    # the run ends before AT_S
    code, out, runs, v, text, told = freeze("fzend", "2 wait out/rp_fight_hash.txt:^h 1 30 10\nboth quit\n", "30,1.5",
                                            FAKE_RP_HASH="_2")
    want = "the run ended before 30 s after the first fight-hash line"
    check(code == 1 and rp_first(v) == f"verdict not judged: --freeze-2 not completed: {want}" and text == want and told == [],
          f"rp_pair freeze, the run ends first: exit {code} {text!r} {told}\n{v}\n{out}")
    # no fight-hash line of copy 2 ever, although copies 1 and 3 write theirs (three copies: the line stands before copy 3's)
    d = os.path.join(root, "np_runs", "fznev")
    code, out, runs, v, text, told = freeze("fznev", "1 wait out/rp_fight_hash.txt:^h 1 60 10\nall frames 60\nall quit\n", "0,1.5",
                                            "--copies", "3", "--server-run-dir", d, "--server-counts-wait", "10",
                                            FAKE_RP_HASH="_1,_3", RP_SEAM_SERVER_TOOL=RP_SERVER_FAKE)
    want = "not reached (no fight-hash line)"
    check(code == 1 and rp_first(v) == f"verdict not judged: --freeze-2 not completed: {want}" and text == want and told == [],
          f"rp_pair freeze, no line of copy 2: exit {code} {text!r} {told}\n{v}\n{out}")
    lines = v.splitlines()
    at = next((i for i, l in enumerate(lines) if l.startswith("freeze copy 2: ")), -1)
    check(0 <= at < len(lines) - 1 and lines[at + 1].startswith("copy 3: index 3"), f"rp_pair freeze: the line stands before copy 3's\n{v}")
    # copy 2 ended by its own quit step before the moment, and the run goes on past it
    code, out, runs, v, text, told = freeze("fzgone", "2 wait out/rp_fight_hash.txt:^h 1 30 10\n2 quit\n1 frames 900\n1 quit\n", "6,1.5",
                                            FAKE_RP_HASH="_2")
    want = "copy 2 had already ended"
    check(code == 1 and rp_first(v) == f"verdict not judged: --freeze-2 not completed: {want}" and text == want and told == [],
          f"rp_pair freeze, copy 2 ended before: exit {code} {text!r} {told}\n{v}\n{out}")
    # a step fails while copy 2 is suspended: it is resumed before any copy is ended, and the failure stays the first line
    # (the wait is for the line that starts the freeze, never a later one, which a slow copy 2 could not write before 0.3 s)
    code, out, runs, v, text, told = freeze("fzsus", "2 wait out/rp_fight_hash.txt:^h 1 0 10\n1 wait game.log:never there 2\n", "0.3,4",
                                            FAKE_RP_HASH="_2")
    check(code == 1 and rp_first(v).startswith("verdict failed: step 2 ") and "--freeze-2 not completed" not in v
          and re.fullmatch(r"ended while suspended, resumed early after [0-3]\.[0-9] s", text) is not None,
          f"rp_pair freeze, a step fails during it: exit {code} {text!r}\n{v}\n{out}")
    check(told == [("suspend_copy", 2), ("resume_copy", 2), ("end_copy", 1), ("end_copy", 2)],
          f"rp_pair freeze, a step fails during it: suspended, resumed, then ended: {told}")
    # an interrupt between the suspend call and whatever the driver does after it
    code, out, runs, v, text, told = freeze("fzint", "both wait game.log:never there 20\n", "0.3,4", FAKE_RP_HASH="_2",
                                            RP_SEAM_INTERRUPT="suspend_copy")
    check(code == 1 and rp_first(v).endswith("interrupted (Ctrl-C)") and text.startswith("ended while suspended, resumed early after ")
          and told == [("suspend_copy", 2), ("resume_copy", 2), ("end_copy", 1), ("end_copy", 2)],
          f"rp_pair freeze, an interrupt at the suspend: exit {code} {text!r} {told}\n{v}\n{out}")
    # a copy that fails while the freeze is unreached: the failure is the verdict, the freeze is only its line
    code, out, runs, v, text, told = freeze("fzcrash", "both frames 600\nboth quit\n", "0,1.5", FAKE_RP_CRASH="_1")
    check(code == 1 and rp_first(v).startswith("verdict failed: ") and "--freeze-2 not completed" not in v
          and text == "not reached (no fight-hash line)" and "suspend_copy" not in [w for w, _ in told],
          f"rp_pair freeze, copy 1 crashes first: exit {code} {text!r} {told}\n{v}\n{out}")
    # another not judged problem while the freeze is unreached: it stays the only one, the freeze is only its line (E4)
    code, out, runs, v, text, told = freeze("fzmute", "both quit\n", "0,1.5", FAKE_RP_NO_MUTE="_2")
    check(code == 1 and rp_first(v).startswith("verdict not judged: ") and "mute" in rp_first(v)
          and "--freeze-2 not completed" not in v and text == "not reached (no fight-hash line)" and told == [],
          f"rp_pair freeze, another not judged problem: exit {code} {text!r} {told}\n{v}\n{out}")
    # in process: what starts it, and a suspend or resume call that fails (NTSTATUS 0xC0000022, as ctypes returns it: negative)
    mod = rp_mod()
    cls = getattr(mod, "Freeze", None)
    folder = os.path.join(root, "fzunit")
    os.makedirs(folder)
    path = os.path.join(folder, "rp_fight_hash.txt")

    def put(text):
        with open(path, "w", newline="\n") as f:
            f.write(text)

    def unit(suspend, resume):
        """(Freeze at 0 s for 0.01 s on a running stand-in copy, its problems)."""
        mod.suspend_copy, mod.resume_copy = (lambda p: suspend), (lambda p: resume)
        problems = []
        copy = types.SimpleNamespace(n=2, out=folder, exit=None, popen=types.SimpleNamespace(poll=lambda: None))
        return cls(copy, 0.0, 0.01, lambda kind, text: problems.append((kind, text))), problems

    def states():
        fz, problems = unit(0, 0)
        out = []
        for text in (None, "", "regions side0 side1 gen\n", "regions side0 side1 gen\nmatch-end 1 winner=0\nraw 1 10 00\nh 1 1"):
            if text is not None:
                put(text)
            fz.step()
            out.append(fz.state)
        put("h 1 10 x\n")  # (shorter than what was read: it starts again)
        fz.step()
        out.append(fz.state)
        time.sleep(0.05)
        fz.step()
        return out + [fz.state, problems]
    got = rp_try(states) if cls else "missing"
    check(got == ["waiting", "waiting", "waiting", "waiting", "suspended", "done", []],
          f"rp_pair Freeze: no file, an empty one, other lines and an unfinished h line start nothing; a shorter rewritten file "
          f"does: {got}")

    def refused():
        put("h 1 10 x\n")
        fz, problems = unit(-1073741790, 0)
        try:
            fz.step()
            raised = None
        except mod.StepFailure as e:
            raised = str(e)
        fz.resume_for_end()
        return raised, fz.text(), fz.state, problems
    got = rp_try(refused) if cls else "missing"
    check(got == ("--freeze-2: copy 2 could not be suspended (NtSuspendProcess 0xc0000022)", "not suspended (NtSuspendProcess 0xc0000022)",
                  "refused", []), f"rp_pair Freeze: a suspend that fails ends the step: {got}")

    # copy 2 ends between the poll and the suspend call: not a failed step (its own NTSTATUS, 0xC000010A, or its handle's
    # exit code; as measured through a held handle, the suspend of an ended process returns 0xC000010A)
    def ended_at_suspend(code, exit_code):
        put("h 1 10 x\n")
        fz, problems = unit(code, -1)  # (a resume call would be a problem)
        fz.copy.popen.poll = lambda: exit_code
        fz.step()
        fz.step()
        fz.resume_for_end()
        return fz.state, fz.text(), problems
    for code_, exit_code in ((0xC000010A - (1 << 32), None), (-1073741790, 0)):
        got = rp_try(ended_at_suspend, code_, exit_code) if cls else "missing"
        check(got == ("ended", "copy 2 had already ended", []),
              f"rp_pair Freeze: copy 2 gone at the suspend call (NTSTATUS {code_ & 0xFFFFFFFF:#x}, exit code {exit_code}): {got}")

    def unresumed():
        put("h 1 10 x\n")
        fz, problems = unit(0, -1073741790)
        fz.step()
        time.sleep(0.05)
        raised = []
        for _ in range(2):
            try:
                fz.step()
            except mod.StepFailure as e:
                raised.append(str(e))
        before = (fz.state, raised, list(problems))
        mod.resume_copy = lambda p: 0
        fz.resume_for_end()
        return before, fz.state, problems
    got = rp_try(unresumed) if cls else "missing"
    why = "--freeze-2: copy 2 could not be resumed (NtResumeProcess 0xc0000022)"
    want = [("failed", why)]
    check(got == (("unresumed", [why], []), "early", []),
          f"rp_pair Freeze: a resume that fails ends the step, with no problem of its own, and the ending tries again: {got}")

    def unresumed_for_good():
        put("h 1 10 x\n")
        fz, problems = unit(0, -1073741790)
        fz.step()
        fz.resume_for_end()
        return fz.state, fz.text(), problems
    got = rp_try(unresumed_for_good) if cls else "missing"
    check(got == ("unresumed", "ended while suspended, not resumed", want),
          f"rp_pair Freeze: the ending's own resume that fails is a problem and has its own text: {got}")

    # copy 2 gone while it is suspended: seen by a step (its exit code), or first by the ending (its handle): not resumed
    def gone(by_handle):
        put("h 1 10 x\n")
        fz, problems = unit(0, -1)  # (a resume call would be a problem)
        fz.step()
        if by_handle:
            fz.copy.popen.poll = lambda: 1
            fz.resume_for_end()
        else:
            fz.copy.exit = 1
            time.sleep(0.05)
            fz.step()
        return fz.state, fz.text(), problems
    for by_handle in (False, True):
        got = rp_try(gone, by_handle) if cls else "missing"
        check(got == ("ended", "copy 2 had already ended", []),
              f"rp_pair Freeze: copy 2 gone while suspended ({'the ending' if by_handle else 'a step'}): {got}")

    # end_all: a resume that raises is one problem line, and the copies are still ended through their handles
    def ending():
        run = mod.Run(rp_mw_ns(root, freeze_2="0,1"), [])
        kills = []

        def broken(popen):
            raise OSError("stand-in: the resume raised")
        mod.resume_copy = broken
        for c in run.copies:
            c.popen = types.SimpleNamespace(pid=4242420 + c.n, poll=lambda: None, wait=lambda timeout=None: 1,
                                            kill=lambda n=c.n: kills.append(n))
        run.freeze.state = "suspended"
        run.end_all()
        return kills[:2], [t for _, t in run.problems if "resume" in t]
    got = rp_try(ending) if cls else "missing"
    check(got == ([1, 2], ["ending the copies: the frozen copy 2 could not be resumed (OSError: stand-in: the resume raised)"]),
          f"rp_pair Freeze: a resume that raises at the ending is one problem, and both copies are still ended: {got}")


def test_rp_pair_t21_extras_request(root):
    # Real online Task 21 (ruling R264): --extras-request (no value) gives each copy DOA4_EXTRAS_REQUEST=<its run
    # folder>\extras_request_none.txt, a file the driver never creates: the game then counts the record copy as standing in
    # for an offline game (np::TestSwitch("DOA4_EXTRAS_REQUEST") != nullptr, src/doa4_suits_hooks.cpp CountCopyStandIn) and
    # its PollExtrasRequest finds no file, so no request is made (src/dead_or_alive_4_app.h PollExtrasRequest). command.txt
    # shows it. Without the option a copy gets none, also not the caller's own value (REMOVED_ENV), and the two runs' DOA4_
    # variables and command.txt differ by that one line only. The caller's value is set in both runs.
    caller = os.path.join(root, "caller_extras.txt")
    seen = {}
    for name, extra, on in (("xron", ("--extras-request",), True), ("xrof", (), False)):
        code, out, runs = rp_run(root, name, "both quit\n", *extra, DOA4_EXTRAS_REQUEST=caller)
        v = rp_verdict(runs, name)
        check(code == 0 and rp_first(v) == "verdict ok",
              f"rp_pair --extras-request {'given' if on else 'not given'}: the run is ok: exit {code}\n{v}\n{out}")
        for copy in (1, 2):
            run = os.path.join(runs, f"{name}_{copy}")
            rep = rp_report(runs, name, copy)
            cmd = rp_text(os.path.join(run, "command.txt")).splitlines()
            got = rep.get("env DOA4_EXTRAS_REQUEST")
            listed = [l for l in cmd if l.startswith("DOA4_EXTRAS_REQUEST=")]
            if on:
                ok = (got is not None and rp_same(os.path.dirname(got), run)
                      and os.path.basename(got) == "extras_request_none.txt" and not rp_same(got, caller))
                check(rep != {} and ok,
                      f"rp_pair --extras-request: copy {copy} gets DOA4_EXTRAS_REQUEST=<its own run folder>\\extras_request_none.txt "
                      f"(not the caller's value): {got!r} (run folder {run})")
                check(listed == [f"DOA4_EXTRAS_REQUEST={got}"],
                      f"rp_pair --extras-request: copy {copy}'s command.txt records the value the copy got, once: {listed} {got!r}")
                check(got is not None and not os.path.lexists(got) and not os.path.lexists(caller),
                      f"rp_pair --extras-request: copy {copy}'s request file does not exist (the driver never makes it): {got!r}")
            else:
                check(rep != {} and got is None and listed == [],
                      f"rp_pair, no --extras-request: copy {copy} gets no DOA4_EXTRAS_REQUEST (the caller's is removed) and "
                      f"command.txt lists none: {got!r} {listed}")
            doa4 = {k: val.replace(f"{name}_", "NAME_") for k, val in rep.items()
                    if k.startswith("env DOA4_") and k != "env DOA4_EXTRAS_REQUEST"}
            seen[(on, copy)] = ([l.replace(f"{name}_", "NAME_") for l in cmd if l not in listed], doa4)
    for copy in (1, 2):
        on_side, off_side = seen.get((True, copy)), seen.get((False, copy))
        check(on_side is not None and off_side is not None and on_side == off_side and on_side[1] != {},
              f"rp_pair --extras-request: copy {copy}'s command.txt and DOA4_ variables differ from a run without it by the "
              f"DOA4_EXTRAS_REQUEST line only:\n{on_side}\n{off_side}")


def test_rp_pair_lr2c_help_images(root):
    # R126 M4: the --quiet-pc help names the user's other programs from the constant OTHER_IMAGES, so the two cannot differ
    mod = rp_mod()
    if mod is None:
        check(False, "rp_pair help: the driver loads")
        return

    def quiet_help():
        text = " ".join(mod.build_parser().format_help().split())
        at = text.find("--quiet-pc ")
        return text[at:] if at >= 0 else ""
    real = quiet_help()
    old = mod.OTHER_IMAGES
    try:
        mod.OTHER_IMAGES = ("one.exe", "two.exe", "three.exe")
        swapped = quiet_help()
    finally:
        mod.OTHER_IMAGES = old
    check("deadlock.exe, RocketLeague.exe or chrome.exe refuses it" in real
          and "one.exe, two.exe or three.exe refuses it" in swapped and "chrome.exe" not in swapped,
          f"rp_pair help: --quiet-pc names OTHER_IMAGES: {real!r} / with the constant swapped: {swapped!r}")


def test_rp_pair_wait_timeout(root):
    # point 2 / Review Focus 4: copy 2 never reaches the title; the wait times out, both copies are ended, exit non-zero,
    # the step is named in NAME_pair.txt
    code, out, runs = rp_run(root, "wt", f"both wait game.log:{RP_TITLE} 3\nboth quit\n", FAKE_RP_NO_TITLE="_2")
    v = rp_verdict(runs, "wt")
    first = rp_first(v)
    check(code == 1 and first.startswith("verdict failed: step 1 (line 1: both wait") and "copy 2" in first and "timed out" in first,
          f"rp_pair wait timeout: exit 1, the verdict names step 1, copy 2 and the timeout: exit {code}\n{v}\n{out}")
    pids = rp_pids(runs, "wt")
    check(len(pids) == 4 and rp_alive(pids) == [], f"rp_pair wait timeout: both copies were ended: {pids} alive {rp_alive(pids)}")
    check("processes at the end: none" in v, f"rp_pair wait timeout: nothing left running\n{v}")
    check((rp_record(v) or ("",))[0] == "quiet pc: not required",
          f"rp_pair wait timeout: a failed verdict file carries the two record lines after its build line: {rp_record(v)}\n{v}")


def test_rp_pair_mute(root):
    for name, env, copy in (("mu_none", {"FAKE_RP_NO_MUTE": "_2"}, 2), ("mu_false", {"FAKE_RP_MUTE_FALSE": "_1"}, 1)):
        code, out, runs = rp_run(root, name, "both quit\n", **env)
        v = rp_verdict(runs, name)
        check(code == 1 and rp_first(v) == "verdict not judged: mute not shown", f"rp_pair {name}: 'not judged: mute not shown': exit {code}\n{v}\n{out}")
        mute = rp_field(v, copy, "mute") or ""
        check(("audio_mute=false" in mute) if copy == 1 else mute.startswith("not shown"), f"rp_pair {name}: copy {copy}'s mute line: {mute!r}")
        check(rp_field(v, 3 - copy, "mute") == "[doa4][RP] audio_mute=true", f"rp_pair {name}: the other copy is fine: {rp_field(v, 3 - copy, 'mute')!r}")


def test_rp_pair_socket(root):
    code, out, runs = rp_run(root, "so", "both quit\n", "--rp", "on", FAKE_RP_NO_SOCKET="_2")
    v = rp_verdict(runs, "so")
    check(code == 1 and rp_first(v) == "verdict not judged: no socket line for copy 2", f"rp_pair socket: copy 2 has none: exit {code}\n{v}\n{out}")
    # the socket line names the copy's index and port (7300 + index), so swapped indexes swap the lines
    code, out, runs = rp_run(root, "sw", "both quit\n", "--rp", "on", "--index-1", "2", "--index-2", "1")
    v = rp_verdict(runs, "sw")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair socket: swapped indexes run well: exit {code}\n{v}\n{out}")
    check(rp_field(v, 1, "socket") == "[doa4][RP] socket: copy 2 guest 10.99.0.2:1000 host 127.0.0.1:7302"
          and rp_field(v, 2, "socket") == "[doa4][RP] socket: copy 1 guest 10.99.0.1:1000 host 127.0.0.1:7301",
          f"rp_pair socket: copy 1 has index 2 and port 7302: {rp_field(v, 1, 'socket')!r} / {rp_field(v, 2, 'socket')!r}")


def test_rp_pair_switch(root):
    # R24: with --rp log or on, each game.log must say the DOA ONLINE block is lifted; the refusal line is quoted
    code, out, runs = rp_run(root, "sr", "both quit\n", "--rp", "log", FAKE_RP_REFUSE="_1")
    v = rp_verdict(runs, "sr")
    check(code == 1 and rp_first(v) == "verdict not judged: switch not applied for copy 1", f"rp_pair switch refused: exit {code}\n{v}\n{out}")
    check("[doa4][RP] switch refused: " in (rp_field(v, 1, "switch") or ""), f"rp_pair switch refused: the line is quoted: {rp_field(v, 1, 'switch')!r}")
    code, out, runs = rp_run(root, "sn", "both quit\n", "--rp", "on", FAKE_RP_NOT_OPENED="_2")
    v = rp_verdict(runs, "sn")
    check(code == 1 and rp_first(v) == "verdict not judged: switch not applied for copy 2", f"rp_pair log not opened: exit {code}\n{v}\n{out}")
    check("[doa4][RP] live_calls.log not opened: " in (rp_field(v, 2, "switch") or ""), f"rp_pair log not opened: quoted: {rp_field(v, 2, 'switch')!r}")


def test_rp_pair_online(root):
    # Real online Task 12 (PR-12f): --rp online gives each copy DOA4_RP=online and no DOA4_RP_INDEX, _NAME or _DIR; the
    # caller's DOA4_RPO_* settings (removed with every other DOA4_ variable otherwise) reach the copy; the copy's mode line
    # is the online one and the lifted line is wanted as for log and on. A caller's DOA4_RP_INDEX is still removed.
    code, out, runs = rp_run(root, "ol", "both quit\n", "--solo", "--rp", "online", DOA4_RPO_SERVER="127.0.0.1:7400",
                             DOA4_RPO_UDP_PORT="7241", DOA4_RP_INDEX="2", DOA4_RPO_OTHER="x")
    v = rp_verdict(runs, "ol")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair online: the run is ok: exit {code}\n{v}\n{out}")
    rep = rp_report(runs, "ol", 1)
    got = {k[4:]: val for k, val in rep.items() if k.startswith("env DOA4_RP")}
    check(got == {"DOA4_RP": "online", "DOA4_RPO_SERVER": "127.0.0.1:7400", "DOA4_RPO_UDP_PORT": "7241"},
          f"rp_pair online: the copy's DOA4_RP* values are DOA4_RP=online and the passed settings only: {got}")
    mode = rp_field(v, 1, "mode") or ""
    check(mode.startswith("[doa4][RP] DOA4_RP=online: rpo.log ") and "server DOA4_RPO_SERVER" in mode and mode.endswith("udp port 7241"),
          f"rp_pair online: the copy's mode line is the online one: {mode!r}")
    check(rp_field(v, 1, "switch") == "[doa4][RP] the DOA ONLINE block is lifted", f"rp_pair online: lifted: {rp_field(v, 1, 'switch')!r}")
    cmdtxt = rp_text(os.path.join(runs, "ol_1", "command.txt"))
    check("DOA4_RPO_SERVER=127.0.0.1:7400\n" in cmdtxt and "DOA4_RP_INDEX" not in cmdtxt,
          f"rp_pair online: command.txt records what the copy got: {cmdtxt!r}")
    # without the settings set: none is passed (the built-in server)
    code, out, runs = rp_run(root, "ob", "both quit\n", "--solo", "--rp", "online")
    v = rp_verdict(runs, "ob")
    rep = rp_report(runs, "ob", 1)
    got = {k[4:]: val for k, val in rep.items() if k.startswith("env DOA4_RP")}
    check(code == 0 and rp_first(v) == "verdict ok" and got == {"DOA4_RP": "online"},
          f"rp_pair online, built-in server: ok with DOA4_RP=online alone: exit {code} {got}\n{v}\n{out}")
    # under --rp on the DOA4_RPO_* settings are not passed
    code, out, runs = rp_run(root, "oo", "both quit\n", "--solo", "--rp", "on", DOA4_RPO_SERVER="127.0.0.1:7400")
    rep = rp_report(runs, "oo", 1)
    check(code == 0 and not any(k.startswith("env DOA4_RPO_") for k in rep), f"rp_pair on: no DOA4_RPO_ value: {sorted(rep)}")
    # rpo.log not opened: the switch is not applied (the refusal quoted), as for live_calls.log
    code, out, runs = rp_run(root, "on2", "both quit\n", "--solo", "--rp", "online", FAKE_RP_NOT_OPENED="_1")
    v = rp_verdict(runs, "on2")
    check(code == 1 and rp_first(v) == "verdict not judged: switch not applied for copy 1"
          and "[doa4][RP] rpo.log not opened: " in (rp_field(v, 1, "switch") or ""),
          f"rp_pair online, rpo.log not opened: not judged, quoted: exit {code}\n{v}\n{out}")
    # the other mode's line under online: not judged (the mode line is checked as for log and on)
    code, out, runs = rp_run(root, "om", "both quit\n", "--solo", "--rp", "online", FAKE_RP_MODE_OTHER="_1")
    v = rp_verdict(runs, "om")
    check(code == 1 and rp_first(v) == "verdict not judged: mode not shown for copy 1", f"rp_pair online, other mode line: exit {code}\n{v}\n{out}")
    # --diag is refused with online (the copy ignores DOA4_RP_DIAG)
    code, out, made = rp_refused(root, "od", "both quit\n", "--solo", "--rp", "online", "--diag")
    check(code == 2 and "--diag works only with --rp log or --rp on" in out and rp_nothing_made(made, "od"),
          f"rp_pair online --diag: refused before anything: exit {code}\n{out}")


def test_rp_pair_online_board_test(root):
    # M1 B3 Task 7 (R349): the board test switch DOA4_RPO_BOARD_TEST (src/retail/rp_live.cpp Install, read from the
    # environment under DOA4_RP=online, R334) is one of the caller's settings --rp online passes to the copy (RPO_PASS), its
    # value byte for byte (the colon of "delay:3000" kept), recorded in command.txt; under --server-run-dir none of the
    # caller's RPO_PASS values reaches the copy, this one included (the local server's settings only).
    code, out, runs = rp_run(root, "bt", "1 quit\n", "--solo", "--rp", "online", DOA4_RPO_BOARD_TEST="delay:3000")
    v = rp_verdict(runs, "bt")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair board test: the run is ok: exit {code}\n{v}\n{out}")
    got = {k[4:]: val for k, val in rp_report(runs, "bt", 1).items() if k.startswith("env DOA4_RP")}
    check(got == {"DOA4_RP": "online", "DOA4_RPO_BOARD_TEST": "delay:3000"},
          f"rp_pair board test: the copy got DOA4_RP=online and DOA4_RPO_BOARD_TEST=delay:3000 only: {got}")
    cmdtxt = rp_text(os.path.join(runs, "bt_1", "command.txt"))
    check("DOA4_RPO_BOARD_TEST=delay:3000\n" in cmdtxt, f"rp_pair board test: command.txt records it: {cmdtxt!r}")
    (code, out, runs), d = rp_srv_run(root, "bs", "1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "5",
                                      DOA4_RPO_BOARD_TEST="fail")
    v = rp_verdict(runs, "bs")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair board test, local server: the run is ok: exit {code}\n{v}\n{out}")
    rep = rp_report(runs, "bs", 1)
    check(bool(rep) and "env DOA4_RPO_SERVER" in rep and "env DOA4_RPO_BOARD_TEST" not in rep,
          f"rp_pair board test, local server: the copy reported its settings, DOA4_RPO_BOARD_TEST not among them: {sorted(rep)}")
    cmdtxt = rp_text(os.path.join(runs, "bs_1", "command.txt"))
    check(cmdtxt != "" and "DOA4_RPO_BOARD_TEST" not in cmdtxt,
          f"rp_pair board test, local server: command.txt holds no DOA4_RPO_BOARD_TEST: {cmdtxt!r}")


# Real online Task 18 (R177-R192): the local server mode. The driver runs its SERVER_TOOL (tools/rpo_server.py) as
# `<python> -I SERVER_TOOL start|stop --run-dir D ...`; these checks replace it with the stand-in fake_rpo_server.py
# (which binds no port and starts no server) through RP_SERVER_SEAM, the way RP_SEAM replaces the driver's attributes.
# D always lies under <test temp>/np_runs (the driver refuses a D without an np_runs path element).
RP_SERVER_FAKE = os.path.join(HERE, "fake_rpo_server.py")
RP_SERVER_SEAM = """import importlib.util, os, sys
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("rp_pair", os.path.join(os.environ["RP_SEAM_TOOLS"], "rp_pair.py"))
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
mod.SERVER_TOOL = os.environ["RP_SEAM_SERVER_TOOL"]
sys.exit(mod.main(sys.argv[1:]))
"""
RP_SERVER_PART = ", server DOA4_RPO_SERVER, key DOA4_RPO_KEY, "  # R190: what a copy that took both variables prints


def rp_srv_run(root, name, scenario, *args, server_dir=None, **env):
    """((exit, output, runs), D): rp_run through RP_SERVER_SEAM with --server-run-dir D (default <root>/np_runs/srv;
    server_dir=False: no --server-run-dir). The fake server's bad days come in **env (FAKE_RPO_*)."""
    wrapper = os.path.join(root, "rp_server_seam.py")
    if not os.path.exists(wrapper):
        with open(wrapper, "w", encoding="utf-8") as f:
            f.write(RP_SERVER_SEAM)
    d = os.path.join(root, "np_runs", "srv") if server_dir is None else server_dir
    extra = ("--server-run-dir", d) if d else ()
    return rp_run(root, name, scenario, *extra, *args, driver=wrapper, RP_SEAM_SERVER_TOOL=RP_SERVER_FAKE, **env), d


def rp_srv_calls(d):
    """The fake server's calls in D/fake_calls.txt: [(verb, [args])], 'child' lines left out; and the child pids."""
    calls, children = [], []
    for line in rp_text(os.path.join(d, "fake_calls.txt")).splitlines():
        verb, _, rest = line.partition(" ")
        if verb == "child":
            children.append(int(rest))
        else:
            calls.append((verb, rest.split("|") if rest else []))
    return calls, children


def rp_srv_line(text, key):
    """The value of the verdict file's line '<key>: <value>' (server, server counts, server log), or None."""
    prefix = key + ": "
    return next((l[len(prefix):] for l in text.splitlines() if l.startswith(prefix)), None)


def rp_srv_gone(pids, wait=5.0):
    """The pids of `pids` still alive after up to `wait` seconds (a job closing ends its members a moment later)."""
    end = time.monotonic() + wait
    while rp_alive(pids) and time.monotonic() < end:
        time.sleep(0.1)
    return rp_alive(pids)


def test_rp_pair_server_env(root):
    # R177, R185 (item 2): --rp online with D: each copy gets DOA4_RP=online, DOA4_RPO_SERVER=127.0.0.1:7400, DOA4_RPO_KEY =
    # D/server.pub's text after the start, DOA4_RPO_ALLOW_PRIVATE=1, and none of the caller's RPO_PASS values; the
    # server is started once (--build m1-dev5, no delay) and stopped once, its output in NAME_server.txt, its log copied
    caller_key = "ab" * 32
    (code, out, runs), d = rp_srv_run(root, "se", "both quit\n", "--rp", "online", "--server-counts-wait", "10",
                                      DOA4_RPO_SERVER="10.1.2.3:9", DOA4_RPO_KEY=caller_key, DOA4_RPO_UDP_PORT="7241",
                                      DOA4_RPO_ALLOW_PRIVATE="0", DOA4_RPO_BLOCK_DIRECT="1")
    v = rp_verdict(runs, "se")
    pub = rp_text(os.path.join(d, "server.pub")).strip()
    check(re.fullmatch(r"[0-9a-f]{64}", pub) is not None and pub != caller_key,
          f"rp_pair server env: precondition: the fake wrote a 64-hex key unlike the caller's: {pub!r}")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair server env: the run is ok: exit {code}\n{v}\n{out}")
    for n in (1, 2):
        rep = rp_report(runs, "se", n)
        got = {k[4:]: val for k, val in rep.items() if k.startswith("env DOA4_RP")}
        check(got == {"DOA4_RP": "online", "DOA4_RPO_SERVER": "127.0.0.1:7400", "DOA4_RPO_KEY": pub, "DOA4_RPO_ALLOW_PRIVATE": "1"},
              f"rp_pair server env: copy {n}'s DOA4_RP* values are the driver's four, none of the caller's: {got}")
        cmdtxt = rp_text(os.path.join(runs, f"se_{n}", "command.txt"))
        check(f"DOA4_RPO_KEY={pub}\n" in cmdtxt and "DOA4_RPO_SERVER=127.0.0.1:7400\n" in cmdtxt
              and "DOA4_RPO_ALLOW_PRIVATE=1\n" in cmdtxt and "DOA4_RPO_UDP_PORT" not in cmdtxt,
              f"rp_pair server env: copy {n}'s command.txt records the values: {cmdtxt!r}")
        check(RP_SERVER_PART in (rp_field(v, n, "mode") or ""), f"rp_pair server env: copy {n}'s mode line: {rp_field(v, n, 'mode')!r}")
    calls, children = rp_srv_calls(d)
    check([c[0] for c in calls] == ["start", "stop"] and len(children) == 1,
          f"rp_pair server env: one start, then one stop, one server child: {calls} {children}")
    check(calls != [], "rp_pair server env: the fake server was called (fix round 1, F4: the argument checks below need it)")
    if calls:
        a = calls[0][1]
        check(len(a) == 4 and a[0] == "--run-dir" and rp_same(a[1], d) and a[2:] == ["--build", "m1-dev5"],
              f"rp_pair server env: start --run-dir D --build m1-dev5, no delay: {a}")
    if len(calls) == 2:
        check(calls[1][1][:1] == ["--run-dir"] and rp_same(calls[1][1][1], d) and len(calls[1][1]) == 2,
              f"rp_pair server env: stop --run-dir D: {calls[1][1]}")
    srv = rp_srv_line(v, "server") or ""
    check(srv.startswith("rpo_server: pid ") and srv.endswith(f"server public key {pub}"),
          f"rp_pair server env: the verdict's server line is the start's rpo_server line: {srv!r}")
    counts = rp_srv_line(v, "server counts") or ""
    log = rp_text(os.path.join(d, "server.log"))
    check(counts.startswith("counts fake_t=") and any(l.endswith(counts) for l in log.splitlines()),
          f"rp_pair server env: the counts line is one of the server log's counts lines, from 'counts' on: {counts!r}")
    txt = rp_text(os.path.join(runs, "se_server.txt"))
    check(srv in txt and "rpo_server: pid " in txt and " ended" in txt,
          f"rp_pair server env: NAME_server.txt holds the start's and the stop's output: {txt!r}")
    copied = rp_text(os.path.join(runs, "se_server.log"))
    check(copied != "" and copied == log and "listening tcp 127.0.0.1:7400" in copied,
          f"rp_pair server env: D/server.log is copied to NAME_server.log after the stop: {len(copied)} vs {len(log)} chars")
    pids = rp_pids(runs, "se") + children
    check(len(pids) == 5 and rp_srv_gone(pids) == [] and "processes at the end: none" in v,
          f"rp_pair server env: the copies and the server child are gone: {pids} alive {rp_alive(pids)}\n{v}")


def test_rp_pair_server_block_direct(root):
    # Phase 6 Task 24b (ruling F10): --block-direct-copy N under --server-run-dir sets DOA4_RPO_BLOCK_DIRECT=1 in copy N's
    # environment and in no other copy's; nothing else of the caller's RPO_PASS reaches either copy (the caller's own
    # DOA4_RPO_BLOCK_DIRECT=0 and DOA4_RPO_UDP_PORT included). Run for N = 1 and N = 2, so "always copy 1" and "both
    # copies" are both excluded.
    for n_blocked in (1, 2):
        name = f"bd{n_blocked}"
        (code, out, runs), d = rp_srv_run(root, name, "both quit\n", "--rp", "online", "--block-direct-copy", str(n_blocked),
                                          "--server-counts-wait", "10", server_dir=os.path.join(root, "np_runs", name),
                                          DOA4_RPO_SERVER="10.1.2.3:9", DOA4_RPO_UDP_PORT="7241",
                                          DOA4_RPO_BLOCK_DIRECT="0")
        v = rp_verdict(runs, name)
        pub = rp_text(os.path.join(d, "server.pub")).strip()
        check(code == 0 and rp_first(v) == "verdict ok" and re.fullmatch(r"[0-9a-f]{64}", pub) is not None,
              f"rp_pair block direct {n_blocked}: the run is ok: exit {code}\n{v}\n{out}")
        for n in (1, 2):
            rep = rp_report(runs, name, n)
            got = {k[4:]: val for k, val in rep.items() if k.startswith("env DOA4_RP")}
            want = {"DOA4_RP": "online", "DOA4_RPO_SERVER": "127.0.0.1:7400", "DOA4_RPO_KEY": pub, "DOA4_RPO_ALLOW_PRIVATE": "1"}
            if n == n_blocked:
                want["DOA4_RPO_BLOCK_DIRECT"] = "1"
            check(got == want, f"rp_pair block direct {n_blocked}: copy {n}'s DOA4_RP* values: {got}, want {want}")
            cmdtxt = rp_text(os.path.join(runs, f"{name}_{n}", "command.txt"))
            check(("DOA4_RPO_BLOCK_DIRECT=1\n" in cmdtxt) == (n == n_blocked) and "DOA4_RPO_BLOCK_DIRECT=0" not in cmdtxt,
                  f"rp_pair block direct {n_blocked}: copy {n}'s command.txt: {cmdtxt!r}")
        check(rp_srv_gone(rp_pids(runs, name) + rp_srv_calls(d)[1]) == [],
              f"rp_pair block direct {n_blocked}: every process is gone")


def test_rp_pair_server_norp(root):
    # R185 (item 2): D without --rp: the copies get no DOA4_RP* at all (as a plain run), the server is still started (with
    # --server-delay-ms passed on as --debug-delay-ms) and stopped
    (code, out, runs), d = rp_srv_run(root, "sn", "both quit\n", "--server-delay-ms", "3000", "--server-counts-wait", "10",
                                      DOA4_RPO_SERVER="127.0.0.1:7400", DOA4_RP="online")
    v = rp_verdict(runs, "sn")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair server, no --rp: the run is ok: exit {code}\n{v}\n{out}")
    for n in (1, 2):
        rep = rp_report(runs, "sn", n)
        got = sorted(k for k in rep if k.startswith("env DOA4_RP"))
        check(rep != {} and got == [], f"rp_pair server, no --rp: copy {n} gets no DOA4_RP* value: {got}")
    calls, children = rp_srv_calls(d)
    check([c[0] for c in calls] == ["start", "stop"] and calls[0][1][2:] == ["--build", "m1-dev5", "--debug-delay-ms", "3000"],
          f"rp_pair server, no --rp: start with --debug-delay-ms 3000, then stop: {calls}")
    check(rp_srv_gone(rp_pids(runs, "sn") + children) == [], "rp_pair server, no --rp: every process is gone")


def test_rp_pair_server_build(root):
    # release plan Task 2 (i): --server-build ID is passed to the server's start as --build ID (a local-server pair of a
    # release-option exe, whose build id is the version); without it the start keeps --build m1-dev5 (test_rp_pair_server_env).
    # With --rp online (review Important 1), so the copies are pointed at the local server
    (code, out, runs), d = rp_srv_run(root, "sb", "both quit\n", "--rp", "online", "--server-build", "0.3.9",
                                      "--server-delay-ms", "3000", "--server-counts-wait", "10")
    v = rp_verdict(runs, "sb")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair --server-build: the run is ok: exit {code}\n{v}\n{out}")
    for n in (1, 2):
        rep = rp_report(runs, "sb", n)
        check(rep.get("env DOA4_RP") == "online" and rep.get("env DOA4_RPO_SERVER") == "127.0.0.1:7400",
              f"rp_pair --server-build: copy {n} runs online against the local server: {rep}")
    calls, children = rp_srv_calls(d)
    check([c[0] for c in calls] == ["start", "stop"] and calls[0][1][2:] == ["--build", "0.3.9", "--debug-delay-ms", "3000"],
          f"rp_pair --server-build 0.3.9: start --run-dir D --build 0.3.9 --debug-delay-ms 3000, then stop: {calls}")
    check(rp_srv_gone(rp_pids(runs, "sb") + children) == [], "rp_pair --server-build: every process is gone")


def test_rp_pair_server_refusals(root):
    # R177, R180 (items 1 and 6): refused before anything is made or started, the server tool never called
    d = os.path.join(root, "np_runs", "srv")
    cases = [
        ("son", "both quit\n", ("--server-run-dir", d, "--rp", "on"), "--server-run-dir works only with --rp online or without --rp (not --rp on)"),
        ("slog", "both quit\n", ("--server-run-dir", d, "--rp", "log"), "--server-run-dir works only with --rp online or without --rp (not --rp log)"),
        ("sdl", "both quit\n", ("--server-delay-ms", "100"), "--server-delay-ms works only with --server-run-dir"),
        ("scw", "both quit\n", ("--server-counts-wait", "5"), "--server-counts-wait works only with --server-run-dir"),
        ("sdn", "both quit\n", ("--server-run-dir", d, "--server-delay-ms", "-1"), "--server-delay-ms '-1' is not a whole number of 0 or more"),
        ("sdx", "both quit\n", ("--server-run-dir", d, "--server-delay-ms", "1.5"), "--server-delay-ms '1.5' is not a whole number of 0 or more"),
        ("scz", "both quit\n", ("--server-run-dir", d, "--server-counts-wait", "0"), "--server-counts-wait 0 is not a finite number of seconds above 0"),
        # Phase 6 Task 24b (F10): --block-direct-copy needs --server-run-dir, and names a copy that runs
        ("sbd", "both quit\n", ("--rp", "online", "--block-direct-copy", "1"), "--block-direct-copy works only with --server-run-dir"),
        ("sbv", "both quit\n", ("--server-run-dir", d, "--rp", "online", "--block-direct-copy", "3"),
         "--block-direct-copy '3' is not a copy that runs (1 or 2; 1 with --solo)"),
        ("sbs", "1 quit\n", ("--server-run-dir", d, "--rp", "online", "--solo", "--block-direct-copy", "2"),
         "--block-direct-copy '2' is not a copy that runs (1 or 2; 1 with --solo)"),
        # release plan Task 2 (audit S1): --server-build needs --server-run-dir, and is a build id the server's argv takes;
        # each row but sbr passes --rp online, so only the rule it names refuses it
        ("sbn", "both quit\n", ("--rp", "online", "--server-build", "0.3.9"), "--server-build works only with --server-run-dir"),
        # Task 2 review Important 1: without --rp the copies get no DOA4_RP, and a release-option exe then starts online
        # against its built-in server (the droplet), not the local one: --server-build needs --rp online
        ("sbr", "both quit\n", ("--server-run-dir", d, "--server-build", "0.3.9"),
         "--server-build works only with --rp online (not without --rp)"),
        ("sbe", "both quit\n", ("--server-run-dir", d, "--rp", "online", "--server-build", ""),
         "--server-build '' is not a build id (letters, digits, '.', '_' and '-', not starting with '-')"),
        ("sbh", "both quit\n", ("--server-run-dir", d, "--rp", "online", "--server-build=-0.3.9"),
         "--server-build '-0.3.9' is not a build id (letters, digits, '.', '_' and '-', not starting with '-')"),
        ("sbc", "both quit\n", ("--server-run-dir", d, "--rp", "online", "--server-build", "0.3.9 x"),
         "--server-build '0.3.9 x' is not a build id (letters, digits, '.', '_' and '-', not starting with '-')"),
        # a trailing line break: refused by a whole-string match, passed by a match anchored with $ (which allows one)
        ("sbl", "both quit\n", ("--server-run-dir", d, "--rp", "online", "--server-build", "0.3.9\n"),
         "--server-build '0.3.9\\n' is not a build id (letters, digits, '.', '_' and '-', not starting with '-')"),
        ("sstep", "1 quit\nserver stop\n", ("--solo",), "line 2: a server stop step needs --server-run-dir"),
        ("spar", "server start\n1 quit\n", ("--solo", "--server-run-dir", d), "line 1: a server step is 'server stop' and nothing else"),
    ]
    for name, scen, args, needle in cases:
        (code, out, runs), _ = rp_srv_run(root, name, scen, *args, server_dir=False)
        made = sorted(os.listdir(runs)) if os.path.isdir(runs) else []
        check(code == 2 and "verdict refused: " in out and needle in out and "nothing was created or started" in out
              and rp_nothing_made(made, name) and not os.path.exists(d),
              f"rp_pair server refusal {name}: refused naming {needle!r}, nothing made, the server tool not called: exit {code} "
              f"{made}\n{out}")
    # R192: a NAME_server.txt or NAME_server.log already under --runs refuses the run (like NAME_pair.txt)
    for suffix in ("_server.txt", "_server.log"):
        runs = os.path.join(root, "rruns")
        os.makedirs(runs, exist_ok=True)
        left = os.path.join(runs, "sx" + suffix)
        with open(left, "w") as f:
            f.write("an earlier run's\n")
        (code, out, runs), _ = rp_srv_run(root, "sx", "1 quit\n", "--solo", "--rp", "online")
        check(code == 2 and f"the server file {left} exists" in out and not os.path.exists(d)
              and not os.path.exists(os.path.join(runs, "sx_1")),
              f"rp_pair server refusal: an existing NAME{suffix} refuses the run before anything: exit {code}\n{out}")
        os.remove(left)


def test_rp_pair_server_parse(root):
    # R180, R177 (in process, no disk): the `server stop` step and the np_runs rule of --server-run-dir
    mod = rp_mod()
    parse = getattr(mod, "parse_scenario", None)
    if parse is None:
        check(False, "rp_pair server parse: parse_scenario exists")
        return
    steps, errors = parse("1 frames 30\nserver stop\n1 quit\n", True)
    check(errors == [] and len(steps) == 3 and steps[1].verb == "server_stop" and steps[1].copies == () and steps[1].line == 2,
          f"rp_pair server parse: 'server stop' is a step of its own: {errors} {[(s.verb, s.copies) for s in steps]}")
    for text in ("server start\n", "server stop now\n", "server\n", "server STOP\n", "server wait game.log:x 5\n"):
        steps, errors = parse(text, False)
        check(any(e.startswith("line 1: a server step is 'server stop' and nothing else") for e in errors),
              f"rp_pair server parse: {text.strip()!r} is refused at line 1: {errors}")
    tp = getattr(mod, "text_problems", None)
    rows = [("C:/x/np_runs/srv", "online", 0), ("C:\\x\\np_runs", "online", 0), ("C:/x/np_runs/srv", None, 0),
            ("C:/x/np_runs_old/srv", "online", 1), ("C:/x/NP_RUNS/srv", "online", 1), ("C:/x/my_np_runs/srv", "online", 1),
            ("C:/x/srv", "online", 1)]
    for value, rp, want in rows:
        got = tp(rp_ns(root, rp=rp, server_run_dir=value)) if tp else ["missing"]
        hits = [p for p in got if "has no path element named np_runs" in p]
        check(len(hits) == want and len(got) == want, f"rp_pair server parse: --server-run-dir {value} gives {want} np_runs refusal: {got}")


def test_rp_pair_server_start_fail(root):
    # R178 (item 3): a failed start is a refusal naming the cause and the tool's last line; no copy starts; the stop runs
    # when D/server.pid names the server this start launched (the real tool leaves a server running when its ready line is
    # late; review T2: test_rp_pair_server_start_other has the start that launched nothing), and only then
    (code, out, runs), d = rp_srv_run(root, "sfl", "1 quit\n", "--solo", "--rp", "online", FAKE_RPO_START_FAIL="late")
    v = rp_verdict(runs, "sfl")
    calls, children = rp_srv_calls(d)
    check(code == 2 and rp_first(v).startswith("verdict refused: the local server did not start (rpo_server.py start exit 1): "
                                               "rpo_server: no 'listening' line from pid "),
          f"rp_pair server start late: refused naming the cause and the last line: exit {code}\n{v}\n{out}")
    check(not os.path.exists(os.path.join(runs, "sfl_1", "pid.txt")) and rp_report(runs, "sfl", 1) == {},
          "rp_pair server start late: no copy was launched")
    check([c[0] for c in calls] == ["start", "stop"] and len(children) == 1 and rp_srv_gone(children) == [],
          f"rp_pair server start late: the stop ran (server.pid existed) and the child is gone: {calls} {children}")
    check(" ended" in rp_text(os.path.join(runs, "sfl_server.txt")), "rp_pair server start late: the stop's output is recorded")
    (code, out, runs), d = rp_srv_run(root, "sfb", "1 quit\n", "--solo", "--rp", "online", server_dir=os.path.join(root, "np_runs", "srvb"),
                                      FAKE_RPO_START_FAIL="bound")
    v = rp_verdict(runs, "sfb")
    calls, children = rp_srv_calls(d)
    check(code == 2 and rp_first(v) == "verdict refused: the local server did not start (rpo_server.py start exit 1): "
          "rpo_server: refused: TCP and UDP 7400 is bound on this PC (another server or game run?)",
          f"rp_pair server start bound: refused: exit {code}\n{v}\n{out}")
    check([c[0] for c in calls] == ["start"] and children == [], f"rp_pair server start bound: no server.pid, so no stop: {calls}")
    (code, out, runs), d = rp_srv_run(root, "sfp", "1 quit\n", "--solo", "--rp", "online", server_dir=os.path.join(root, "np_runs", "srvp"),
                                      FAKE_RPO_BAD_PUB="1")
    v = rp_verdict(runs, "sfp")
    calls, children = rp_srv_calls(d)
    check(code == 2 and rp_first(v).startswith("verdict refused: the local server's key ") and "is not 64 hex digits" in rp_first(v)
          and "rpo_server: pid " in rp_first(v),
          f"rp_pair server bad key: refused naming the key and the start's last line: exit {code}\n{v}\n{out}")
    check([c[0] for c in calls] == ["start", "stop"] and rp_srv_gone(children) == [] and rp_report(runs, "sfp", 1) == {},
          f"rp_pair server bad key: stopped, no copy launched: {calls} {children}")


def test_rp_pair_server_start_other(root):
    # review T2 (R195 M3): a start refused because a server started from D still runs (another driver's; here a process of
    # this test named in D/server.pid, which the stand-in's start finds running) stops nothing, neither after the start
    # nor at the end: no stop call, that process still runs, its server.pid stays
    d = os.path.join(root, "np_runs", "srvo")
    os.makedirs(d)
    other = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(120)"], stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        pid_file = os.path.join(d, "server.pid")
        with open(pid_file, "w", encoding="ascii") as f:
            f.write(f"{other.pid}\n")
        (code, out, runs), _ = rp_srv_run(root, "sfo", "1 quit\n", "--solo", "--rp", "online", server_dir=d)
        v = rp_verdict(runs, "sfo")
        calls, children = rp_srv_calls(d)
        check(code == 2 and rp_first(v).startswith("verdict refused: the local server did not start (rpo_server.py start exit 1): "
                                                   "rpo_server: a server started from ")
              and rp_first(v).endswith(f" still runs (pid {other.pid}); stop it first"),
              f"rp_pair server start, another run's server: refused naming it: exit {code}\n{v}\n{out}")
        check([c[0] for c in calls] == ["start"] and children == [],
              f"rp_pair server start, another run's server: no stop call (the server is not this run's): {calls} {children}")
        check(other.poll() is None and rp_text(pid_file).strip() == str(other.pid),
              f"rp_pair server start, another run's server: it still runs and its server.pid stays: exit "
              f"{other.poll()} {rp_text(pid_file)!r}")
    finally:
        other.kill()
        other.wait()
    # server_ours in process, every combination of (the file now, its text before the start, the pid the start's output
    # named): ours only when the file exists and changed, or names the pid the start says it left running
    run_cls = getattr(rp_mod(), "Run", None)
    d2 = os.path.join(root, "np_runs", "srvu")
    os.makedirs(d2)
    rows = [(None, None, None, False), (None, "5", "5", False), ("5", "5", None, False), ("5", None, None, True),
            ("6", "5", None, True), ("5", "5", "5", True), ("5", "5", "6", False)]
    for now, before, launched, want in rows:
        pid_path = os.path.join(d2, "server.pid")
        if now is None:
            if os.path.exists(pid_path):
                os.remove(pid_path)
        else:
            with open(pid_path, "w", encoding="ascii") as f:
                f.write(now + "\n")
        got = "missing"
        if run_cls is not None:
            run = run_cls(rp_ns(root, rp="online", server_run_dir=d2), [])
            run.server_pid_before, run.server_launched = before, launched
            ours = getattr(run, "server_ours", None)
            got = ours() if ours else "missing"
        check(got is want, f"rp_pair server_ours: file {now!r}, before {before!r}, named {launched!r}: {want}: {got!r}")


def test_rp_pair_same_identity(root):
    # review T3: under --rp online a pair whose two save sources hold online/identity with equal bytes would sign in as one
    # player; it is refused (disk stage) unless --same-identity. Rows: equal bytes in one source and in two sources refuse;
    # different bytes, a missing file on either side, --same-identity, --rp on and --solo do not
    mod = rp_mod()
    dp = getattr(mod, "disk_problems", None)
    _, ud, _ = rp_setup(root)

    def save(name, ident):
        s = os.path.join(root, name)
        shutil.copytree(ud, s)
        if ident is not None:
            os.makedirs(os.path.join(s, "online"))
            with open(os.path.join(s, "online", "identity"), "wb") as f:
                f.write(ident)
        return s

    a1, a2 = save("id_a1", b"identity A " * 4), save("id_a2", b"identity A " * 4)
    b, none = save("id_b", b"identity B " * 4), save("id_none", None)
    msg = "copies 1 and 2 would sign in as one player: "
    rows = [("one source with an identity, both copies", dict(userdata=a1), True),
            ("two sources, equal identity bytes", dict(userdata_1=a1, userdata_2=a2), True),
            ("two sources, different identities", dict(userdata_1=a1, userdata_2=b), False),
            ("one source without an identity", dict(userdata=none), False),
            ("only copy 1's source has one", dict(userdata_1=a1, userdata_2=none), False),
            ("only copy 2's source has one", dict(userdata_1=none, userdata_2=a1), False),
            ("--same-identity", dict(userdata=a1, same_identity=True), False),
            ("--rp on", dict(userdata=a1, rp="on"), False),
            ("--solo", dict(userdata=a1, solo=True), False)]
    for label, over, want in rows:
        ns = dict(solo=False, rp="online")
        ns.update(over)
        got = dp(rp_ns(root, **ns), []) if dp else ["missing"]
        hits = [p for p in got if p.startswith(msg)]
        check(len(hits) == (1 if want else 0) and len(got) == len(hits),
              f"rp_pair same identity: {label}: refused = {want}: {got}")
    # through main: refused before anything with the shared save; --same-identity runs the pair
    code, out, runs = rp_run(root, "sid", "both quit\n", "--rp", "online", "--userdata", a1)
    made = sorted(os.listdir(runs)) if os.path.isdir(runs) else []
    check(code == 2 and f"verdict refused: {msg}" in out and "nothing was created or started" in out and rp_nothing_made(made, "sid"),
          f"rp_pair same identity: a pair from one save with an identity is refused before anything: exit {code} {made}\n{out}")
    code, out, runs = rp_run(root, "sio", "both quit\n", "--rp", "online", "--userdata", a1, "--same-identity")
    v = rp_verdict(runs, "sio")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair same identity: --same-identity runs the pair: exit {code}\n{v}\n{out}")


class RpoPortReached(Exception):
    """Raised by the checks' stand-in for rpo_server.port_in_use: start() got as far as its port check (which would bind
    127.0.0.1:7400), so nothing before it refused."""


def rpo_server_start(srv, run_dir, go):
    """rpo_server.start in this process with port_in_use replaced (RpoPortReached; nothing is bound, built or started):
    the SystemExit text of a refusal, or 'port check reached', or 'returned' / 'raised ...'."""
    import types

    def reached(*_a, **_k):
        raise RpoPortReached()

    srv.port_in_use = reached
    try:
        srv.start(types.SimpleNamespace(run_dir=run_dir, exe=None, go=go, build=["m1-dev"], debug_delay_ms=0))
        return "returned"
    except SystemExit as e:
        return str(e.code)
    except RpoPortReached:
        return "port check reached"
    except Exception as e:
        return f"raised {type(e).__name__}: {e}"



# --- room-cap trial Task 1 (ledger RC-0, RC-U1): a third copy in rp_pair, a room cap in rpo_server ---------------------------
# Every check below names its rule in the brief np_runs/ro/rc/task-1-brief.md (I1-I4) and its audit's amendments (A1-A14).

def rp_try(fn, *args, **kw):
    """fn(*args, **kw), or the text 'raised <type>: <message>' (a missing parameter or attribute is a FAIL line, not the end of
    the check function: T1.7)."""
    try:
        return fn(*args, **kw)
    except Exception as e:
        return f"raised {type(e).__name__}: {e}"


def rpo_server_cfg(root, room_cap=None, run_name="srvrun", make=True, sets=None):
    """rpo_server.start in this process as far as the server's launch (A6): port_in_use answers [] (no bind, no netstat),
    --exe is a stand-in file, server.key is made first in the run folder when `make` (no keygen run), and the module's
    subprocess is a stand-in whose Popen records its argument list and raises (nothing is started) and whose run raises
    (nothing is built). (outcome, d4ro.json bytes or None, the run folder, [launch argument lists]); outcome is the
    SystemExit text of a refusal, 'launched' or 'raised ...'. room_cap None: the namespace has no room_cap attribute at all
    (as rpo_server_start's and every caller's before Task 1)."""
    srv = load("rpo_server")
    run = os.path.join(root, run_name)
    exe = os.path.join(root, "stand_in_d4ro_server.exe")
    if not os.path.exists(exe):
        open(exe, "wb").close()
    if make:
        os.makedirs(run, exist_ok=True)
        with open(os.path.join(run, "server.key"), "wb") as f:
            f.write(b"stand-in key")
    launched = []

    class Launched(Exception):
        pass

    def popen(args, **_k):
        launched.append(list(args))
        raise Launched()

    def no_run(*_a, **_k):
        raise AssertionError("rpo_server ran a program (a build or keygen) in a check that gives --exe and server.key")
    srv.port_in_use = lambda: []
    srv.subprocess = types.SimpleNamespace(Popen=popen, run=no_run, STARTUPINFO=subprocess.STARTUPINFO,
                                           STARTF_USESHOWWINDOW=subprocess.STARTF_USESHOWWINDOW, DEVNULL=subprocess.DEVNULL,
                                           SubprocessError=subprocess.SubprocessError)
    ns = types.SimpleNamespace(run_dir=run, exe=exe, go=None, build=["m1-dev"], debug_delay_ms=0)
    if room_cap is not None:
        ns.room_cap = room_cap
    if sets is not None:  # server limits Task 13 (SL-T13d): the --set values as argparse's append gives them; None: no attribute
        ns.set = list(sets)
    try:
        srv.start(ns)
        outcome = "returned"
    except SystemExit as e:
        outcome = str(e.code)
    except Launched:
        outcome = "launched"
    except Exception as e:
        outcome = f"raised {type(e).__name__}: {e}"
    cfg = os.path.join(run, "d4ro.json")
    data = None
    if os.path.exists(cfg):
        with open(cfg, "rb") as f:
            data = f.read()
    return outcome, data, run, launched


def rpo_expected_cfg(run):
    """The bytes rpo_server.start wrote into d4ro.json before Task 1 for --build m1-dev and no delay, as a literal (A6, R3:
    checked once against the unchanged module of f573f45, git show f573f45:tools/rpo_server.py, by the implementer): key
    order listen_tcp, listen_udp, data_dir, key_file, builds, debug_delay_ms; indent 1; a final line break; text mode, so
    the platform's line ends."""
    import json
    text = ('{\n "listen_tcp": "127.0.0.1:7400",\n "listen_udp": "127.0.0.1:7400",\n "data_dir": '
            + json.dumps(os.path.join(run, "data")) + ',\n "key_file": ' + json.dumps(os.path.join(run, "server.key"))
            + ',\n "builds": [\n  {\n   "id": "m1-dev",\n   "refuse_text": ""\n  }\n ],\n "debug_delay_ms": 0\n}\n')
    return text.replace("\n", os.linesep).encode("utf-8")


def test_rpo_server_room_cap_write(root):
    # I1 (a), A6, R1, R3: start --room-cap N writes "room_cap": N (an int) into d4ro.json, after every other key; without it
    # the file is byte for byte the one written before Task 1 (no room_cap key: the server keeps its default 2,
    # server/internal/app/app.go:92); a value that is not 1..16 written as [1-9][0-9]? is refused as start()'s first act:
    # the exact text, and the run folder is not made
    import json
    outcome, data, run, launched = rpo_server_cfg(root, None, "nocap")
    want = rpo_expected_cfg(run)
    check(outcome == "launched" and len(launched) == 1, f"rpo_server room cap: without --room-cap the start reaches the launch: {outcome} {launched}")
    check(data == want, f"rpo_server room cap: without --room-cap d4ro.json is byte for byte the old file:\n{data!r}\nwant\n{want!r}")
    base = json.loads(data.decode("utf-8")) if data else {}
    for text, value in (("4", 4), ("1", 1), ("9", 9), ("10", 10), ("16", 16)):
        outcome, data, run, launched = rpo_server_cfg(root, text, f"cap{text}")
        got = rp_try(json.loads, data.decode("utf-8")) if data else None
        ok = isinstance(got, dict) and type(got.get("room_cap")) is int and got.get("room_cap") == value
        rest = {k: v for k, v in got.items() if k != "room_cap"} if isinstance(got, dict) else None
        moved = {k: v for k, v in base.items() if k not in ("data_dir", "key_file")}
        check(outcome == "launched" and ok, f"rpo_server room cap {text}: d4ro.json has \"room_cap\": {value} (an int): {outcome} {got}")
        check(rest is not None and {k: v for k, v in rest.items() if k not in ("data_dir", "key_file")} == moved
              and list(got)[-1] == "room_cap",
              f"rpo_server room cap {text}: every other key is as without it, room_cap last: {got}")
        check(len(launched) == 1 and launched[0][1:] == ["-config", os.path.join(run, "d4ro.json")],
              f"rpo_server room cap {text}: the server is launched with that file: {launched}")
    for text in ("0", "17", "x", "4.5", "-1", "04", "+4", "", "4\n", " 4", chr(0x0664), "100", "1e1", "inf", "nan", "016"):
        outcome, data, run, launched = rpo_server_cfg(root, text, "refused", make=False)
        want = f"rpo_server: refused: --room-cap {text} is not a whole number from 1 to 16"
        check(outcome == want and not os.path.exists(run) and launched == [],
              f"rpo_server room cap {text!a}: refused with the exact text, the run folder not made, nothing launched: "
              f"{outcome!a} exists={os.path.exists(run)} {launched}")  # (!a: the row of an Arabic-Indic digit prints)
    # through main(): --room-cap is a string option, so non-number text gets the same refusal (not argparse's usage, exit 2)
    exe = os.path.join(root, "stand_in_d4ro_server.exe")
    for text in ("x", "17"):
        run = os.path.join(root, f"main_{'x' if text == 'x' else 'n'}")
        r = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "rpo_server.py"), "start", "--run-dir", run, "--exe", exe,
                            "--room-cap", text], capture_output=True, text=True, creationflags=RP_NO_WINDOW, timeout=60)
        check(r.returncode == 1 and f"rpo_server: refused: --room-cap {text} is not a whole number from 1 to 16" in r.stderr
              and not os.path.exists(run),
              f"rpo_server room cap through main {text!r}: exit 1 with the refusal, nothing made: {r.returncode} {r.stdout!r} {r.stderr!r}")


# --- server limits Task 13 (plan 2026-12-03-server-limits-gamertag, rulings SL-T13a..h): rpo_server.py start --set KEY=N,
# rp_pair.py --server-set KEY=N passed through. The key list is written out here (not read from either module), so a key
# missing from a module's SET_KEYS shows in the refusal text and in the good rows.
SL_SET_KEYS = ("tcp_conns", "tcp_conns_per_addr", "handshakes_per_addr", "handshakes", "refuse_slots",
               "new_players_per_addr_burst", "new_players_per_addr_per_h", "new_players_burst", "new_players_per_h",
               "relay_bytes_per_player_day", "max_rooms_per_addr")
SL_SET_RULE = (f"is not KEY=N with KEY one of {', '.join(SL_SET_KEYS)} and N a whole number from 1 written without sign or "
               "leading zero")
# the refused --set texts of SL-T13d (4): bad key, bad number, no '=', empty sides, signs, a fraction, upper case, 11 digits,
# room_cap (it has --room-cap), a trailing space, an Arabic-Indic digit
SL_SET_BAD = ("bogus=1", "tcp_conns=0", "tcp_conns=01", "tcp_conns", "tcp_conns=", "=1", "tcp_conns=-1", "tcp_conns=+1",
              "tcp_conns=1.5", "TCP_CONNS=1", "tcp_conns=12345678901", "room_cap=4", "tcp_conns=1 ", "tcp_conns=" + chr(0x0664))


def sl_cfg_json(data):
    import json
    return rp_try(json.loads, data.decode("utf-8")) if data else None


def test_rpo_server_set_write(root):
    # SL-T13a, SL-T13b, SL-T13d (1)-(3), (6): --set KEY=N writes "KEY": N (an int) after every other key (after room_cap when
    # given), in the order given; every other key as without --set; without --set the file is the old one byte for byte
    outcome, data, run, launched = rpo_server_cfg(root, None, "noset", sets=None)
    check(outcome == "launched" and data == rpo_expected_cfg(run),
          f"rpo_server set: sets=None (no attribute): d4ro.json is byte for byte the old file: {outcome}\n{data!r}")
    base = sl_cfg_json(data) or {}
    same = {k: v for k, v in base.items() if k not in ("data_dir", "key_file")}

    def others(got, drop):
        return {k: v for k, v in got.items() if k not in ("data_dir", "key_file") + drop} if isinstance(got, dict) else None
    rows = [("two", None, ["tcp_conns=1", "new_players_per_addr_burst=1"], [("tcp_conns", 1), ("new_players_per_addr_burst", 1)]),
            ("cap", "4", ["tcp_conns=2"], [("room_cap", 4), ("tcp_conns", 2)]),
            ("relay", None, ["relay_bytes_per_player_day=4000000000"], [("relay_bytes_per_player_day", 4000000000)]),
            ("all", None, [f"{k}={i + 7}" for i, k in enumerate(reversed(SL_SET_KEYS))],
             [(k, i + 7) for i, k in enumerate(reversed(SL_SET_KEYS))])]
    for label, cap, sets, want in rows:
        outcome, data, run, launched = rpo_server_cfg(root, cap, f"set_{label}", sets=sets)
        got = sl_cfg_json(data)
        tail = list(got.items())[-len(want):] if isinstance(got, dict) else None
        check(outcome == "launched" and tail == want and all(type(v) is int for _, v in tail),
              f"rpo_server set {label}: the last keys are {want}, ints, in that order: {outcome} {got}")
        check(others(got, tuple(k for k, _ in want)) == same,
              f"rpo_server set {label}: every other key is as without --set: {got}")
        check(len(launched) == 1 and launched[0][1:] == ["-config", os.path.join(run, "d4ro.json")],
              f"rpo_server set {label}: the server is launched with that file: {launched}")
    # an empty list (argparse never gives one, a caller may): the old file
    outcome, data, run, launched = rpo_server_cfg(root, None, "emptyset", sets=[])
    check(outcome == "launched" and data == rpo_expected_cfg(run), f"rpo_server set: sets=[]: the old file: {outcome} {data!r}")


def test_rpo_server_set_refused(root):
    # SL-T13a, SL-T13d (4), (5), (7): a bad --set is refused as start()'s first act with the exact text: the run folder is not
    # made (make=False: it did not exist before), nothing launched; the first bad value in argv order is the one named
    # each row its own run folder name (a row whose refusal is missing makes its folder; that must not fail the next rows)
    for i, text in enumerate(SL_SET_BAD):
        outcome, data, run, launched = rpo_server_cfg(root, None, f"refused_{i}", make=False, sets=[text])
        want = f"rpo_server: refused: --set {text} {SL_SET_RULE}"
        check(outcome == want and not os.path.exists(run) and launched == [],
              f"rpo_server set {text!a}: refused with the exact text, the run folder not made, nothing launched: "
              f"{outcome!a} exists={os.path.exists(run)} {launched}")
    for j, (sets, want) in enumerate(((["tcp_conns=1", "tcp_conns=2"], "rpo_server: refused: --set tcp_conns is given twice"),
                       (["tcp_conns=1", "handshakes=2", "tcp_conns=1"], "rpo_server: refused: --set tcp_conns is given twice"),
                       (["tcp_conns=1", "bogus=1", "handshakes=0"], f"rpo_server: refused: --set bogus=1 {SL_SET_RULE}"))):
        outcome, data, run, launched = rpo_server_cfg(root, None, f"refused2_{j}", make=False, sets=sets)
        check(outcome == want and not os.path.exists(run) and launched == [],
              f"rpo_server set {sets}: refused with {want!r}, nothing made: {outcome!r} exists={os.path.exists(run)} {launched}")
    # a bad --room-cap and a bad --set: the room-cap refusal stays first (as before Task 13)
    outcome, data, run, launched = rpo_server_cfg(root, "17", "refused3", make=False, sets=["bogus=1"])
    check(outcome == "rpo_server: refused: --room-cap 17 is not a whole number from 1 to 16" and not os.path.exists(run),
          f"rpo_server set: --room-cap 17 with --set bogus=1 refuses the room cap first: {outcome!r}")
    # through main(): --set is a string option (append); a bad one exits 1 with the refusal, nothing made
    exe = os.path.join(root, "stand_in_d4ro_server.exe")
    open(exe, "wb").close()
    run = os.path.join(root, "main_set")
    r = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "rpo_server.py"), "start", "--run-dir", run, "--exe", exe,
                        "--set", "tcp_conns=1", "--set", "bogus=1"], capture_output=True, text=True,
                       creationflags=RP_NO_WINDOW, timeout=60)
    check(r.returncode == 1 and f"rpo_server: refused: --set bogus=1 {SL_SET_RULE}" in r.stderr and not os.path.exists(run),
          f"rpo_server set through main: exit 1 with the refusal, nothing made: {r.returncode} {r.stdout!r} {r.stderr!r}")


def test_rp_pair_server_set_same_rule(root):
    # SL-T13c (11): rp_pair keeps its own copies of rpo_server's SET_KEYS and SET_RE; they are equal, and equal to the plan's list
    srv, mod = load("rpo_server"), rp_mod()
    a, b = getattr(srv, "SET_KEYS", None), getattr(mod, "SET_KEYS", None)
    check(a == SL_SET_KEYS and b == SL_SET_KEYS, f"rp_pair server set: SET_KEYS in both tools are the plan's tuple: {a} {b}")
    ra, rb = getattr(srv, "SET_RE", None), getattr(mod, "SET_RE", None)
    check(ra is not None and rb is not None and ra.pattern == rb.pattern == r"([a-z_]+)=([1-9][0-9]{0,9})"
          and ra.flags == rb.flags, f"rp_pair server set: SET_RE equal in both tools: {ra} {rb}")


def test_rp_pair_server_set_text(root):
    # SL-T13c, SL-T13d (8) (in process, no disk): --server-set's text rules through text_problems
    mod = rp_mod()
    tp = getattr(mod, "text_problems", None)
    d = os.path.join(root, "np_runs", "srv")

    def problems(sets, server=True):
        ns = rp_ns(root, solo=False, server_set=sets, **({"server_run_dir": d} if server else {}))
        return rp_try(tp, ns) if tp else "missing"
    goods = [["tcp_conns=1"], ["max_rooms_per_addr=4"], ["relay_bytes_per_player_day=4000000000"], ["handshakes=9999999999"],
             [f"{k}={i + 1}" for i, k in enumerate(SL_SET_KEYS)], None]
    for sets in goods:
        check(problems(sets) == [], f"rp_pair server set text: {sets} with --server-run-dir passes: {problems(sets)}")
    check(rp_try(tp, rp_ns(root, solo=False, rp="online", copies="3", server_run_dir=d, server_set=["max_rooms_per_addr=2"],
                           server_room_cap="3")) == [],
          "rp_pair server set text: with --copies 3 and --server-room-cap it passes")
    for text in SL_SET_BAD:
        check(problems(["handshakes=2", text]) == [f"--server-set {text!r} {SL_SET_RULE}"],
              f"rp_pair server set text {text!a}: refused: {ascii(problems(['handshakes=2', text]))}")
    check(problems(["tcp_conns=1", "tcp_conns=2"]) == ["--server-set tcp_conns is given twice"],
          f"rp_pair server set text: a repeat is refused: {problems(['tcp_conns=1', 'tcp_conns=2'])}")
    check(problems(["tcp_conns=1"], server=False) == ["--server-set works only with --server-run-dir"],
          f"rp_pair server set text: without --server-run-dir: {problems(['tcp_conns=1'], server=False)}")


def test_rp_pair_server_set_run(root):
    # SL-T13c, SL-T13d (9): against the fake server tool: --server-set values go to the start as --set KEY=N, last, in the
    # given order (after --room-cap when given); the verdict's "server sets:" line follows "server:" (or the room-cap line);
    # no such line without --server-set
    (code, out, runs), d = rp_srv_run(root, "ss", "both quit\n", "--rp", "online", "--server-counts-wait", "10",
                                      "--server-set", "tcp_conns=1", "--server-set", "handshakes=2")
    v = rp_verdict(runs, "ss")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair server set run: the run is ok: exit {code}\n{v}\n{out}")
    calls, children = rp_srv_calls(d)
    check([c[0] for c in calls] == ["start", "stop"], f"rp_pair server set run: one start, one stop: {calls}")
    if calls:
        a = calls[0][1]
        check(len(a) == 8 and a[0] == "--run-dir" and rp_same(a[1], d)
              and a[2:] == ["--build", "m1-dev5", "--set", "tcp_conns=1", "--set", "handshakes=2"],
              f"rp_pair server set run: start --run-dir D --build m1-dev5 --set tcp_conns=1 --set handshakes=2: {a}")
    lines = v.splitlines()
    at = [i for i, l in enumerate(lines) if l.startswith("server sets: ")]
    check(rp_srv_line(v, "server sets") == "tcp_conns=1 handshakes=2" and len(at) == 1 and at[0] > 0
          and lines[at[0] - 1].startswith("server: "),
          f"rp_pair server set run: one 'server sets: tcp_conns=1 handshakes=2' line after 'server:': {at}\n{v}")
    pids = rp_pids(runs, "ss", (1, 2)) + children
    check(rp_srv_gone(pids) == [], f"rp_pair server set run: every process is gone: {pids} alive {rp_alive(pids)}")
    # with --server-room-cap 3 (a start that fails: fast, the arguments recorded): --room-cap 3 then the --set pairs
    (code, out, runs), d2 = rp_srv_run(root, "sc", "both quit\n", "--rp", "online", "--server-room-cap", "3",
                                       "--server-set", "max_rooms_per_addr=4", "--server-set", "tcp_conns_per_addr=1",
                                       server_dir=os.path.join(root, "np_runs", "srv2"), FAKE_RPO_START_FAIL="bound")
    v = rp_verdict(runs, "sc")
    calls, _ = rp_srv_calls(d2)
    check(code == 2 and len(calls) >= 1 and calls[0][1][2:] == ["--build", "m1-dev5", "--room-cap", "3", "--set",
                                                                "max_rooms_per_addr=4", "--set", "tcp_conns_per_addr=1"],
          f"rp_pair server set run: the --set pairs come after --room-cap 3: exit {code} {calls}\n{out}")
    check(rp_srv_line(v, "server sets") == "max_rooms_per_addr=4 tcp_conns_per_addr=1 (server not started)",
          f"rp_pair server set run: the line of a start that failed: {rp_srv_line(v, 'server sets')!r}\n{v}")
    # without --server-set: no --set on the start, no "server sets:" line
    (code, out, runs), d3 = rp_srv_run(root, "sn", "both quit\n", "--rp", "online", "--server-room-cap", "3",
                                       server_dir=os.path.join(root, "np_runs", "srv3"), FAKE_RPO_START_FAIL="bound")
    v = rp_verdict(runs, "sn")
    calls, _ = rp_srv_calls(d3)
    check(code == 2 and len(calls) >= 1 and calls[0][1][2:] == ["--build", "m1-dev5", "--room-cap", "3"]
          and not any(l.startswith("server sets") for l in v.splitlines()),
          f"rp_pair server set run: without --server-set no --set and no line: exit {code} {calls}\n{v}\n{out}")


def test_rp_pair_server_set_refusals(root):
    # SL-T13c, SL-T13d (10), through main: a bad --server-set refuses the run before anything is made or started, the server
    # tool not called (as the room-cap row c3k of test_rp_pair_copies3_refusals)
    d = os.path.join(root, "np_runs", "srv")
    cases = [("sk", ("--server-set", "bogus=1", "--server-run-dir", d), f"--server-set 'bogus=1' {SL_SET_RULE}"),
             ("sz", ("--server-set", "tcp_conns=0", "--server-run-dir", d), f"--server-set 'tcp_conns=0' {SL_SET_RULE}"),
             ("st", ("--server-set", "tcp_conns=1", "--server-set", "tcp_conns=2", "--server-run-dir", d),
              "--server-set tcp_conns is given twice"),
             ("sd", ("--server-set", "tcp_conns=1"), "--server-set works only with --server-run-dir")]
    for name, args, needle in cases:
        (code, out, runs), _ = rp_srv_run(root, name, "both quit\n", *args, server_dir=False)
        made = sorted(os.listdir(runs)) if os.path.isdir(runs) else []
        check(code == 2 and "verdict refused: " in out and needle in out and "nothing was created or started" in out
              and rp_nothing_made(made, name) and not os.path.exists(d),
              f"rp_pair server set refusal {name}: refused naming {needle!r}, nothing made, the server tool not called: "
              f"exit {code} {made}\n{out}")


def rp3_ns(root, **over):
    """rp_ns of a three-copy run that passes every text rule: --copies 3, --rp online, --server-run-dir <root>/np_runs/srv."""
    ns = dict(solo=False, rp="online", copies="3", server_run_dir=os.path.join(root, "np_runs", "srv"))
    ns.update(over)
    return rp_ns(root, **ns)


def test_rp_pair_copies3_text(root):
    # I2, I3 (c), A5, A14c-e, R1 (in process, no disk): the text rules of --copies, --server-room-cap and the copy-3 options;
    # each refusal is one line with its own text, and the row's control (the same options with a good value) has none
    mod = rp_mod()
    tp = getattr(mod, "text_problems", None)

    def problems(**over):
        return rp_try(tp, rp3_ns(root, **over)) if tp else "missing"
    check(problems() == [], f"rp_pair copies3 text: a three-copy online run with a local server passes: {problems()}")
    check(rp_try(tp, rp_ns(root, solo=False)) == [], "rp_pair copies3 text: a two-copy run without the new options passes")
    for v in ("4", "1", "0", "03", " 3", "3\n", "three", ""):
        check(problems(copies=v) == [f"--copies {v} is not 2 or 3"], f"rp_pair copies3 text: --copies {v!r}: {problems(copies=v)}")
    check(rp_try(tp, rp_ns(root, solo=False, copies="2")) == [], "rp_pair copies3 text: --copies 2 is a two-copy run")
    rows = [("--solo", dict(solo=True), "--copies 3 does not work with --solo"),
            ("no --rp", dict(rp=None), "--copies 3 works only with --rp online (not without --rp)"),
            ("--rp log", dict(rp="log", server_run_dir=None), "--copies 3 works only with --rp online (not --rp log)"),
            ("no server", dict(server_run_dir=None), "--copies 3 works only with --server-run-dir")]
    for label, over, needle in rows:
        got = problems(**over)
        check(isinstance(got, list) and needle in got, f"rp_pair copies3 text: {label}: refused with {needle!r}: {got}")
    # --server-room-cap: [1-9][0-9]? within 1..16 (R1), with --server-run-dir; refused text names the value as given
    for v in ("1", "2", "4", "10", "16"):
        check(problems(server_room_cap=v) == [], f"rp_pair copies3 text: --server-room-cap {v} passes: {problems(server_room_cap=v)}")
        check(rp_try(tp, rp_ns(root, solo=False, server_run_dir=os.path.join(root, "np_runs", "srv"), server_room_cap=v)) == [],
              f"rp_pair copies3 text: --server-room-cap {v} with two copies and no --rp passes (A14e)")
    for v in ("0", "17", "04", "+4", "-1", "4.5", "x", "", "4\n", chr(0x0664), "100", "inf"):
        check(problems(server_room_cap=v) == [f"--server-room-cap {v!r} is not a whole number from 1 to 16"],
              f"rp_pair copies3 text: --server-room-cap {v!a} is refused: {ascii(problems(server_room_cap=v))}")
    check(rp_try(tp, rp_ns(root, solo=False, server_room_cap="4")) == ["--server-room-cap works only with --server-run-dir"],
          "rp_pair copies3 text: --server-room-cap without --server-run-dir is refused")
    # the copy-3 options: same values as -1/-2 under --copies 3; refused without it (as --mask-2 under --solo)
    check(problems(mask_3="0x3", delay_3="auto") == [] and problems(delay_3="8") == [],
          "rp_pair copies3 text: --mask-3 and --delay-3 take the -1/-2 forms' values under --copies 3")
    check(problems(mask_3="zz") == ["--mask-3 'zz' is not a CPU mask (e.g. 0x3)"], f"rp_pair copies3 text: --mask-3 zz: {problems(mask_3='zz')}")
    check(problems(delay_3="9") == ["--delay-3 '9' is not auto or 2 to 8"], f"rp_pair copies3 text: --delay-3 9: {problems(delay_3='9')}")
    for opt, value in (("mask_3", "0x3"), ("delay_3", "auto"), ("userdata_3", os.path.join(root, "pristine"))):
        got = rp_try(tp, rp_ns(root, solo=False, **{opt: value}))
        want = f"--{opt.replace('_', '-')}: copy 3 does not run without --copies 3"
        check(got == [want], f"rp_pair copies3 text: --{opt} without --copies 3: {got}")
    # --block-direct-copy: 3 only under --copies 3 (text of the two-copy rule unchanged, A5 (2))
    check(problems(block_direct_copy="3") == [], "rp_pair copies3 text: --block-direct-copy 3 under --copies 3 passes")
    check(problems(block_direct_copy="4") == ["--block-direct-copy '4' is not a copy that runs (1, 2 or 3)"],
          f"rp_pair copies3 text: --block-direct-copy 4 under --copies 3: {problems(block_direct_copy='4')}")
    got = rp_try(tp, rp_ns(root, solo=False, rp="online", server_run_dir=os.path.join(root, "np_runs", "srv"), block_direct_copy="3"))
    check(got == ["--block-direct-copy '3' is not a copy that runs (1 or 2; 1 with --solo)"],
          f"rp_pair copies3 text: --block-direct-copy 3 without --copies 3 keeps today's text: {got}")
    # A4: the index/name rules still cover copies 1 and 2 only (not widened, not dropped)
    got = problems(index_1="1", index_2="1")
    check(isinstance(got, list) and len(got) == 1 and got[0].startswith("--index-1 and --index-2 are both 1: equal indexes"),
          f"rp_pair copies3 text: --index-1 1 --index-2 1 is refused by the equal-index rule under --copies 3: {got}")


def test_rp_pair_copies3_parse(root):
    # I4, A10 (in process): who-words 3 and all; both stays copies 1 and 2; 3 without --copies 3 is an error (solo or not);
    # the unknown-word text names the new words; the old two-argument call keeps working
    mod = rp_mod()
    parse = getattr(mod, "parse_scenario", None)

    def copies_of(text, *args):
        got = rp_try(parse, text, *args) if parse else "missing"
        if not isinstance(got, tuple):
            return got
        steps, errors = got
        return [s.copies for s in steps], errors
    check(copies_of("all quit\n", False, 3) == ([(1, 2, 3)], []), f"rp_pair copies3 parse: all = 1, 2, 3 in that order: {copies_of('all quit', False, 3)}")
    check(copies_of("both quit\n", False, 3) == ([(1, 2)], []), f"rp_pair copies3 parse: both = 1 and 2 under --copies 3: {copies_of('both quit', False, 3)}")
    check(copies_of("3 quit\n", False, 3) == ([(3,)], []), f"rp_pair copies3 parse: 3 = copy 3: {copies_of('3 quit', False, 3)}")
    check(copies_of("1 quit\n2 quit\n", False, 3) == ([(1,), (2,)], []), "rp_pair copies3 parse: 1 and 2 keep their meaning")
    check(copies_of("all quit\n", False) == ([(1, 2)], []), f"rp_pair copies3 parse: all = 1, 2 in a two-copy run: {copies_of('all quit', False)}")
    check(copies_of("all quit\n", True) == ([(1,)], []), f"rp_pair copies3 parse: all = 1 under --solo: {copies_of('all quit', True)}")
    check(copies_of("both quit\n", False) == ([(1, 2)], []), "rp_pair copies3 parse: both in a two-copy run (old call)")
    for args in ((False,), (True,), (False, 2)):
        got = copies_of("1 frames 5\n3 quit\n", *args)
        check(got == ([(1,)], ["line 2: a step for copy 3 without --copies 3 (3 quit)"]),
              f"rp_pair copies3 parse: a step for copy 3 without --copies 3 is an error {args}: {got}")
    got = copies_of("2 quit\n", True)
    check(got == ([], ["line 1: a step for copy 2 under --solo (only copy 1 runs) (2 quit)"]), f"rp_pair copies3 parse: the --solo text for 2 stays: {got}")
    got = copies_of("4 quit\n", False, 3)
    check(got == ([], ["line 1: '4' is not a copy (1, 2, 3, both or all) (4 quit)"]), f"rp_pair copies3 parse: unknown who-word text: {got}")


def test_rp_pair_copies3_owned(root):
    # I3 (d), A8: in a three-copy run copy 3's process is the driver's own (owned), so a listing that shows it as
    # dead_or_alive_4.exe names no foreign game; the control: a game process the driver did not start is still named
    mod = rp_mod()
    run_cls, fp = getattr(mod, "Run", None), getattr(mod, "foreign_processes", None)
    run = rp_try(run_cls, rp3_ns(root), []) if run_cls else "missing"
    if isinstance(run, str):
        check(False, f"rp_pair copies3 owned: a three-copy Run is made: {run}")
        return
    check([c.n for c in run.copies] == [1, 2, 3], f"rp_pair copies3 owned: the run's copies are 1, 2, 3: {[c.n for c in run.copies]}")
    two = rp_try(run_cls, rp_ns(root, solo=False), [])
    check(not isinstance(two, str) and [c.n for c in two.copies] == [1, 2], "rp_pair copies3 owned: a two-copy run's copies are 1, 2")
    game = getattr(mod, "GAME_IMAGE", "dead_or_alive_4.exe")
    for c, pid in zip(run.copies, (40001, 40002, 40003)):
        c.popen = types.SimpleNamespace(pid=pid)
    procs = [(40001, 1, game), (40002, 1, game), (40003, 1, game), (40999, 1, game)]
    got = rp_try(fp, procs, run.owned(), False) if fp else "missing"
    check(got == [(40999, game)], f"rp_pair copies3 owned: only the game the driver did not start is foreign (copy 3's pid is owned): {got}")
    c3 = run.copies[-1] if run.copies else None
    check(c3 is not None and c3.index == 3 and c3.name == "PLAYER3" and rp_same(c3.run, os.path.join(root, "uruns", "u_3")),
          f"rp_pair copies3 owned: copy 3's index 3, name PLAYER3, run folder NAME_3 (A3 (3)): "
          f"{(c3.index, c3.name, c3.run) if c3 else None}")


def test_rp_pair_copies3_same_identity(root):
    # I3 (e), A9 (in process): every pair of the three saves is compared; an unreadable identity drops that copy from the
    # comparisons and does not end the check; one line per equal pair, naming its two copies; --same-identity lifts all
    mod = rp_mod()
    dp = getattr(mod, "disk_problems", None)
    _, ud, _ = rp_setup(root)

    def save(name, ident):
        s = os.path.join(root, name)
        shutil.copytree(ud, s)
        if ident is not None:
            os.makedirs(os.path.join(s, "online"))
            with open(os.path.join(s, "online", "identity"), "wb") as f:
                f.write(ident)
        return s
    A, A2, B, C = (save("i3_a", b"identity A " * 4), save("i3_a2", b"identity A " * 4), save("i3_b", b"identity B " * 4),
                   save("i3_c", b"identity C " * 4))
    N = save("i3_none", None)
    rows = [("A,B,A", (A, B, A2), [(1, 3)]), ("A,A,B", (A, A2, B), [(1, 2)]), ("B,A,A", (B, A, A2), [(2, 3)]),
            ("A,B,C", (A, B, C), []), ("A,-,A", (A, N, A2), [(1, 3)]), ("-,A,A", (N, A, A2), [(2, 3)]),
            ("A,A,A", (A, A2, A), [(1, 2), (1, 3), (2, 3)])]
    for label, (s1, s2, s3), pairs in rows:
        got = rp_try(dp, rp3_ns(root, userdata_1=s1, userdata_2=s2, userdata_3=s3), []) if dp else "missing"
        files = {1: s1, 2: s2, 3: s3}
        want = [f"copies {i} and {j} would sign in as one player: {os.path.join(files[i], 'online', 'identity')} and "
                f"{os.path.join(files[j], 'online', 'identity')} hold the same online identity " for i, j in pairs]
        check(isinstance(got, list) and len(got) == len(want) and all(g.startswith(w) for g, w in zip(got, want)),
              f"rp_pair copies3 same identity {label}: refused for exactly {pairs}: {got}")
    got = rp_try(dp, rp3_ns(root, userdata_1=A, userdata_2=A2, userdata_3=A, same_identity=True), []) if dp else "missing"
    check(got == [], f"rp_pair copies3 same identity: --same-identity lifts every pair: {got}")


def test_rp_pair_copies3_run(root):
    # I2, I3 (b), I4, A7, A8: a three-copy --rp online run against the fake local server: three judged copies in NAME_1..3,
    # launched 1, 2, 3, each with the driver's four server variables (copy 3 also DOA4_RPO_BLOCK_DIRECT=1 from
    # --block-direct-copy 3), none of the caller's; the start gets --room-cap 4 after --build; the verdict's "server room
    # cap: 4" line sits between "server:" and "server counts:"; all = 1, 2, 3, both = 1, 2, 3 = 3 in the step lines; every
    # process ends (pids: the two-copy run's 5 = 2 per copy + the server child, so 7 here)
    caller_key = "ab" * 32
    scen = "all wait game.log:audio_mute=true 20\n3 frames 30\nboth frames 30\nall quit\n"
    (code, out, runs), d = rp_srv_run(root, "c3", scen, "--rp", "online", "--copies", "3", "--server-room-cap", "4",
                                      "--block-direct-copy", "3", "--server-counts-wait", "10",
                                      DOA4_RPO_SERVER="10.1.2.3:9", DOA4_RPO_KEY=caller_key, DOA4_RPO_UDP_PORT="7241",
                                      DOA4_RPO_ALLOW_PRIVATE="0", DOA4_RPO_BLOCK_DIRECT="0")
    v = rp_verdict(runs, "c3")
    pub = rp_text(os.path.join(d, "server.pub")).strip()
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair copies3 run: the run is ok: exit {code}\n{v}\n{out}")
    starts = []
    for n in (1, 2, 3):
        rep = rp_report(runs, "c3", n)
        got = {k[4:]: val for k, val in rep.items() if k.startswith("env DOA4_RP")}
        want = {"DOA4_RP": "online", "DOA4_RPO_SERVER": "127.0.0.1:7400", "DOA4_RPO_KEY": pub, "DOA4_RPO_ALLOW_PRIVATE": "1"}
        if n == 3:
            want["DOA4_RPO_BLOCK_DIRECT"] = "1"
        check(re.fullmatch(r"[0-9a-f]{64}", pub) is not None and got == want,
              f"rp_pair copies3 run: copy {n}'s DOA4_RP* values are the driver's: {got}, want {want}")
        cmdtxt = rp_text(os.path.join(runs, f"c3_{n}", "command.txt"))
        check(f"DOA4_RPO_KEY={pub}\n" in cmdtxt and "DOA4_RPO_SERVER=127.0.0.1:7400\n" in cmdtxt
              and "DOA4_RPO_ALLOW_PRIVATE=1\n" in cmdtxt and "DOA4_RPO_UDP_PORT" not in cmdtxt,
              f"rp_pair copies3 run: copy {n}'s command.txt records the values: {cmdtxt!r}")
        check(RP_SERVER_PART in (rp_field(v, n, "mode") or ""), f"rp_pair copies3 run: copy {n}'s mode line: {rp_field(v, n, 'mode')!r}")
        check((rp_field(v, n, "judge") or "").startswith("ok") and (rp_field(v, n, "exit") or "") == "0",
              f"rp_pair copies3 run: copy {n} is judged ok and quit with exit 0: {rp_field(v, n, 'judge')!r} {rp_field(v, n, 'exit')!r}")
        check(os.path.isdir(os.path.join(runs, f"c3_{n}", "ud")) and os.path.isdir(os.path.join(runs, f"c3_{n}", "out")),
              f"rp_pair copies3 run: NAME_{n} holds ud and out")
        try:
            starts.append(os.path.getmtime(os.path.join(runs, f"c3_{n}", "pid.txt")))
        except OSError:
            starts.append(None)
    check(None not in starts and starts == sorted(starts), f"rp_pair copies3 run: launched in the order 1, 2, 3 (pid.txt times): {starts}")
    first = f"copy 3: index 3 name PLAYER3 run {os.path.join(runs, 'c3_3')}"
    check(first in v.splitlines(), f"rp_pair copies3 run: copy 3's first verdict line as copies 1 and 2's: {first!r}")
    calls, children = rp_srv_calls(d)
    check([c[0] for c in calls] == ["start", "stop"] and len(children) == 1, f"rp_pair copies3 run: one start, one stop: {calls}")
    if calls:
        a = calls[0][1]
        check(len(a) == 6 and a[0] == "--run-dir" and rp_same(a[1], d) and a[2:] == ["--build", "m1-dev5", "--room-cap", "4"],
              f"rp_pair copies3 run: start --run-dir D --build m1-dev5 --room-cap 4: {a}")
    check(rp_srv_line(v, "server room cap") == "4", f"rp_pair copies3 run: the verdict's server room cap line: {rp_srv_line(v, 'server room cap')!r}")
    lines = v.splitlines()
    keys = [next((i for i, l in enumerate(lines) if l.startswith(k + ": ")), None)
            for k in ("server", "server room cap", "server counts", "server log")]
    check(None not in keys and keys == sorted(keys) and keys[1] == keys[0] + 1 and sum(l.startswith("server room cap: ") for l in lines) == 1,
          f"rp_pair copies3 run: server, server room cap, server counts, server log in that order, the cap line once: {keys}")
    srv = rp_srv_line(v, "server") or ""
    check(srv.startswith("rpo_server: pid "), f"rp_pair copies3 run: the server key still names the start's line: {srv!r}")
    steps = rp_steps(v)

    def step_copies(i):
        return sorted({int(m.group(1)) for m in (re.match(rf"step {i} line {i} copy (\d+): ", l) for l in steps) if m})
    check([step_copies(i) for i in (1, 2, 3, 4)] == [[1, 2, 3], [3], [1, 2], [1, 2, 3]],
          f"rp_pair copies3 run: all, 3, both, all reach copies 123, 3, 12, 123: {[step_copies(i) for i in (1, 2, 3, 4)]}\n{steps}")
    pids = rp_pids(runs, "c3", (1, 2, 3)) + children
    check(len(pids) == 7 and rp_srv_gone(pids) == [] and "processes at the end: none" in v,
          f"rp_pair copies3 run: the three copies and the server child are gone: {pids} alive {rp_alive(pids)}\n{v}")


def test_rp_pair_copies3_cap_refused_start(root):
    # I2, A7: with two copies and --server-room-cap 3 the start gets --room-cap 3 last; when that start fails the verdict
    # file's line reads "server room cap: 3 (server not started)"
    (code, out, runs), d = rp_srv_run(root, "cr", "both quit\n", "--rp", "online", "--server-room-cap", "3",
                                      "--server-delay-ms", "3000", FAKE_RPO_START_FAIL="bound")
    v = rp_verdict(runs, "cr")
    calls, children = rp_srv_calls(d)
    check(code == 2 and rp_first(v).startswith("verdict refused: the local server did not start"),
          f"rp_pair copies3 cap refused start: the run is refused by the start: exit {code}\n{v}\n{out}")
    check(len(calls) >= 1 and calls[0][1][2:] == ["--build", "m1-dev5", "--debug-delay-ms", "3000", "--room-cap", "3"],
          f"rp_pair copies3 cap refused start: --room-cap 3 comes after --debug-delay-ms: {calls}")
    check(rp_srv_line(v, "server room cap") == "3 (server not started)",
          f"rp_pair copies3 cap refused start: {rp_srv_line(v, 'server room cap')!r}\n{v}")
    check((rp_srv_line(v, "server") or "").startswith("not started: "), "rp_pair copies3 cap refused start: the server line")


def test_rp_pair_copies3_refusals(root):
    # I3 (c), I4, A3 (1), A3 (2), A14d (through main): each refused before anything is made or started, the server tool not
    # called; the three-copy guard on --userdata-3 (a source that CONTAINS the user's save, H, as the hr2 row of
    # test_rp_pair_source_guard), and NAME_3 as one of the run's own folders only in a three-copy run (P)
    d = os.path.join(root, "np_runs", "srv")
    on3 = ("--copies", "3", "--rp", "online", "--server-run-dir", d)
    cases = [
        ("c3s", "1 quit\n", ("--copies", "3", "--rp", "online", "--server-run-dir", d, "--solo"), "--copies 3 does not work with --solo"),
        ("c3r", "all quit\n", ("--copies", "3", "--server-run-dir", d), "--copies 3 works only with --rp online (not without --rp)"),
        ("c3d", "all quit\n", ("--copies", "3", "--rp", "online"), "--copies 3 works only with --server-run-dir"),
        ("c3v", "all quit\n", ("--copies", "4"), "--copies 4 is not 2 or 3"),
        ("c3w", "3 quit\n", (), "line 1: a step for copy 3 without --copies 3 (3 quit)"),
        ("c3u", "7 quit\n", on3, "line 1: '7' is not a copy (1, 2, 3, both or all) (7 quit)"),
        ("c3m", "all quit\n", ("--mask-3", "0x3"), "--mask-3: copy 3 does not run without --copies 3"),
        ("c3k", "all quit\n", ("--server-room-cap", "17", "--server-run-dir", d), "--server-room-cap '17' is not a whole number from 1 to 16"),
        ("c3i", "all quit\n", on3 + ("--index-1", "1", "--index-2", "1"), "--index-1 and --index-2 are both 1: equal indexes"),
    ]
    for name, scen, args, needle in cases:
        (code, out, runs), _ = rp_srv_run(root, name, scen, *args, server_dir=False)
        made = sorted(os.listdir(runs)) if os.path.isdir(runs) else []
        check(code == 2 and "verdict refused: " in out and needle in out and "nothing was created or started" in out
              and rp_nothing_made(made, name) and not os.path.exists(d),
              f"rp_pair copies3 refusal {name}: refused naming {needle!r}, nothing made, the server tool not called: exit {code} "
              f"{made}\n{out}")
    # H on --userdata-3 (SOURCE_OPTIONS): a source holding the user's save is refused naming --userdata-3
    hroot = os.path.join(root, "hp3", "doa4root")
    planted = os.path.join(hroot, "userdata", "B13EBABEBABEBABE", "users_own_h3.bin")
    os.makedirs(os.path.dirname(planted))
    with open(planted, "wb") as f:
        f.write(b"the user's save")
    # (through the fake server's seam with --server-run-dir given: a guard that let the run through starts no real server)
    (code, out, runs), _ = rp_srv_run(root, "c3h", "all quit\n", *on3, "--userdata-3", hroot, server_dir=False, doa4_root=hroot)
    made = sorted(os.listdir(runs)) if os.path.isdir(runs) else []
    check(code == 2 and f"--userdata-3 {hroot}: " in out and "contains the user's save folder" in out
          and "nothing was created or started" in out and rp_nothing_made(made, "c3h") and not os.path.exists(d),
          f"rp_pair copies3 refusal c3h: --userdata-3 holding the user's save is refused: exit {code} {made}\n{out}")
    # P: NAME_3 under --runs is one of the run's own folders in a three-copy run only (A3 (2)); the two-copy control is
    # stopped by a scenario error (stage 3) so it creates nothing: the own-folder rule (stage 2) must not fire there
    runs = os.path.join(root, "rruns")
    for name, args, scen, needle, absent in (("o3", on3, "all quit\n", "a folder of this run", None),
                                              ("o2", (), "bogus quit\n", "line 1: 'bogus' is not a copy", "a folder of this run")):
        src = os.path.join(runs, f"{name}_3", "ud")
        shutil.copytree(os.path.join(root, "pristine"), src)
        (code, out, _), _ = rp_srv_run(root, name, scen, *args, "--userdata", src, server_dir=False)
        check(code == 2 and needle in out and (absent is None or absent not in out) and "nothing was created or started" in out,
              f"rp_pair copies3 refusal {name}: a save source in NAME_3: {needle!r}"
              f"{'' if absent is None else f', not {absent!r}'}: exit {code}\n{out}")
    # stage 3: an existing NAME_3 refuses a three-copy run like an existing NAME_1 (disk_problems covers copy 3)
    left = os.path.join(runs, "e3_3")
    os.makedirs(left)
    (code, out, _), _ = rp_srv_run(root, "e3", "all quit\n", *on3, server_dir=False)
    check(code == 2 and f"the run folder {left} exists" in out and "nothing was created or started" in out
          and not os.path.exists(os.path.join(runs, "e3_1")) and not os.path.exists(d),
          f"rp_pair copies3 refusal e3: an existing NAME_3 refuses the run before anything: exit {code}\n{out}")


def names_a_user_folder(text):
    # Task 26 M4: a "c:/users/" path, or the account name of whoever runs the tests (the home folder's basename, built
    # at run time so no tracked file holds it; skipped when empty)
    account = os.path.basename(os.path.normpath(os.path.expanduser("~"))).lower()
    low = text.lower()
    return "c:/users/" in low.replace("\\", "/") or (account != "" and account in low)


def test_rpo_tools_go_binary(root):
    # review T4: rpo_server.py and rpo_probe.py hold no user's path; the go binary is D4RO_GO when set and not empty, else go
    # on PATH (shutil.which), else none, which each tool refuses before running anything (in process: nothing is started)
    gobin, nobin = os.path.join(root, "gobin"), os.path.join(root, "nobin")
    os.makedirs(gobin)
    os.makedirs(nobin)
    fake_go = os.path.join(gobin, "go.exe")
    open(fake_go, "wb").close()
    saved = {k: os.environ.get(k) for k in ("D4RO_GO", "PATH")}

    def env(go, path):
        if go is None:
            os.environ.pop("D4RO_GO", None)
        else:
            os.environ["D4RO_GO"] = go
        os.environ["PATH"] = path

    try:
        for name in ("rpo_server", "rpo_probe"):
            text = rp_text(os.path.join(TOOLS, name + ".py"))
            check(text != "" and not names_a_user_folder(text), f"{name}.py: names no user's folder")
            mod = load(name)
            dg = getattr(mod, "default_go", None)
            got = {}
            for label, go, path in (("set", "X:/tools/go/bin/go.exe", gobin), ("unset", None, gobin), ("empty", "", gobin),
                                    ("none", None, nobin)):
                env(go, path)
                got[label] = dg() if dg else "missing"
            check(got["set"] == "X:/tools/go/bin/go.exe", f"{name}: D4RO_GO wins over PATH: {got}")
            check(isinstance(got["unset"], str) and os.path.normcase(got["unset"]) == os.path.normcase(fake_go)
                  and got["empty"] == got["unset"], f"{name}: without D4RO_GO (or with it empty), go on PATH: {got}")
            check(got["none"] is None, f"{name}: no D4RO_GO and no go on PATH: none: {got}")
        # the call sites, with no go anywhere: each tool refuses before running or binding anything
        env(None, nobin)
        probe = load("rpo_probe")
        buf = io.StringIO()
        rc = "not called: rpo_probe has no default_go (a tool without it would run its built-in go path)"
        if getattr(probe, "default_go", None) is not None:
            with contextlib.redirect_stdout(buf):
                try:
                    rc = probe.main(["--host", "127.0.0.1", "--port", "1", "--key", "a" * 64])
                except Exception as e:
                    rc = f"raised {type(e).__name__}: {e}"
        check(rc == 1 and buf.getvalue().startswith("probe failed: no go binary"),
              f"rpo_probe: no go binary: refused before running go: {rc!r} {buf.getvalue()!r}")
        run_dir = os.path.join(root, "np_runs", "go")
        got = rpo_server_start(load("rpo_server"), run_dir, None)
        check(got.startswith("rpo_server: no go binary") and not os.path.exists(run_dir),
              f"rpo_server start: no go binary: refused before anything: {got!r}")
    finally:
        for k, val in saved.items():
            if val is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = val


def test_make_bundle_go_binary(root):
    # Task 26 sweep (#0881, ruling P6-R31): server/deploy/make_bundle.py holds no user's path; the go binary is --go when
    # given, else D4RO_GO when set and not empty, else go on PATH (shutil.which), else none, which main() refuses before it
    # reads the key or writes anything
    path = os.path.join(os.path.dirname(TOOLS), "server", "deploy", "make_bundle.py")
    text = rp_text(path)
    check(text != "" and not names_a_user_folder(text), "make_bundle.py: names no user's folder")
    spec = importlib.util.spec_from_file_location("make_bundle", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    gobin, nobin = os.path.join(root, "gobin"), os.path.join(root, "nobin")
    os.makedirs(gobin)
    os.makedirs(nobin)
    fake_go = os.path.join(gobin, "go.exe")
    open(fake_go, "wb").close()
    saved = {k: os.environ.get(k) for k in ("D4RO_GO", "PATH")}
    old_argv = sys.argv

    def env(go, path_value):
        if go is None:
            os.environ.pop("D4RO_GO", None)
        else:
            os.environ["D4RO_GO"] = go
        os.environ["PATH"] = path_value

    try:
        rg = getattr(mod, "resolve_go", None)
        got = {}
        for label, arg, go, path_value in (("arg", "Y:/go/bin/go.exe", "X:/tools/go/bin/go.exe", gobin),
                                           ("set", None, "X:/tools/go/bin/go.exe", gobin), ("unset", None, None, gobin),
                                           ("empty", None, "", gobin), ("none", None, None, nobin)):
            env(go, path_value)
            got[label] = rg(arg) if rg else "missing"
        check(got["arg"] == "Y:/go/bin/go.exe", f"make_bundle: --go wins over D4RO_GO and PATH: {got}")
        check(got["set"] == "X:/tools/go/bin/go.exe", f"make_bundle: D4RO_GO wins over PATH: {got}")
        check(isinstance(got["unset"], str) and os.path.normcase(got["unset"]) == os.path.normcase(fake_go)
              and got["empty"] == got["unset"], f"make_bundle: without D4RO_GO (or with it empty), go on PATH: {got}")
        check(got["none"] is None, f"make_bundle: no --go, no D4RO_GO, no go on PATH: none: {got}")
        # nothing resolves: main() refuses with a clear message before reading the key (a key path that does not exist)
        # or writing --out
        env(None, nobin)
        out = os.path.join(root, "bundle.tar.gz")
        sys.argv = [path, "--key", os.path.join(root, "no-such.key"), "--out", out]
        try:
            mod.main()
            rc = "returned"
        except SystemExit as e:
            rc = e.code
        except Exception as e:
            rc = f"raised {type(e).__name__}: {e}"
        check(isinstance(rc, str) and rc.startswith("make_bundle: no go binary") and not os.path.exists(out),
              f"make_bundle: no go binary: refused before anything: {rc!r}")
    finally:
        sys.argv = old_argv
        for k, val in saved.items():
            if val is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = val


def test_rpo_server_run_dir_in_repo(root):
    # review T5: a server run folder inside this checkout is refused (the private key server.key is written into it): by the
    # driver's text rules (rows; a sibling folder whose name starts with the checkout's, and the real run folders beside the
    # checkout, are not) and by rpo_server.py start before it makes or binds anything; .gitignore covers server.key and
    # /np_runs/
    repo = os.path.dirname(TOOLS)
    mod = rp_mod()
    tp = getattr(mod, "text_problems", None)
    rows = [(os.path.join(repo, "np_runs", "x"), 1), (repo.upper() + "\\np_runs\\x", 1),
            (repo.replace("\\", "/") + "/server/np_runs", 1), (repo + "-other\\np_runs\\x", 0),
            (os.path.join(os.path.dirname(repo), "np_runs", "ro", "x"), 0)]
    for value, want in rows:
        got = tp(rp_ns(root, rp="online", server_run_dir=value)) if tp else ["missing"]
        hits = [p for p in got if "is inside this checkout" in p]
        check(len(hits) == want and len(got) == want, f"rp_pair --server-run-dir {value}: {want} inside-checkout refusal: {got}")
    np_runs = os.path.join(repo, "np_runs")
    existed = os.path.exists(np_runs)
    target = os.path.join(np_runs, f"t5_check_{os.getpid()}")
    check(not os.path.exists(target), f"rpo_server run dir in repo: precondition: {target} does not exist")
    try:
        got = rpo_server_start(load("rpo_server"), target, "X:/tools/go/bin/go.exe")
    finally:
        made = os.path.exists(target)
        if made:
            shutil.rmtree(target, ignore_errors=True)
        if not existed and os.path.isdir(np_runs) and not os.listdir(np_runs):
            os.rmdir(np_runs)
    check(got.startswith("rpo_server: refused: --run-dir ") and "is inside this checkout" in got and not made,
          f"rpo_server start: a run dir inside the checkout is refused before anything is made: {got!r} made={made}")
    outside = os.path.join(root, "np_runs", "srv")
    got = rpo_server_start(load("rpo_server"), outside, "X:/tools/go/bin/go.exe")
    check(got == "port check reached", f"rpo_server start: control: a run dir outside the checkout gets as far as the port check: {got!r}")
    lines = [l.strip() for l in rp_text(os.path.join(repo, ".gitignore")).splitlines()]
    check("server.key" in lines and "/np_runs/" in lines, f".gitignore: server.key and /np_runs/ are ignored: {lines}")


def test_rp_pair_server_counts(root):
    # R179 (item 5) and A1 (R191): the counts line written after the copies ended is read (end_all leaves the server
    # alone); none within the wait is not judged; an old counts line that does not grow is not taken
    (code, out, runs), d = rp_srv_run(root, "ca", "1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "15",
                                      server_dir=os.path.join(root, "np_runs", "srva"), FAKE_RPO_COUNTS_EVERY="6")
    v = rp_verdict(runs, "ca")
    counts = rp_srv_line(v, "server counts") or ""
    m = re.match(r"counts fake_t=([0-9.]+) ", counts)
    ended = os.path.getmtime(os.path.join(runs, "ca_1", "game.log")) if os.path.exists(os.path.join(runs, "ca_1", "game.log")) else None
    check(code == 0 and rp_first(v) == "verdict ok" and m is not None and ended is not None and float(m.group(1)) > ended,
          f"rp_pair server counts after the copies: a counts line written after the copy's last log line is read: {counts!r} "
          f"copy ended {ended}\n{v}\n{out}")
    (code, out, runs), d = rp_srv_run(root, "cn", "1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "2",
                                      server_dir=os.path.join(root, "np_runs", "srvn"), FAKE_RPO_NO_COUNTS="1")
    v = rp_verdict(runs, "cn")
    check(code == 1 and rp_first(v) == "verdict not judged: no server counts line within 2 s"
          and rp_srv_line(v, "server counts") == "none within 2 s",
          f"rp_pair server no counts: not judged: exit {code}\n{v}\n{out}")
    (code, out, runs), d = rp_srv_run(root, "cg", "1 frames 360\n1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "2",
                                      server_dir=os.path.join(root, "np_runs", "srvg"), FAKE_RPO_COUNTS_MAX="1")
    v = rp_verdict(runs, "cg")
    old = [l for l in rp_text(os.path.join(d, "server.log")).splitlines() if "counts " in l]
    check(len(old) == 1, f"rp_pair server counts growth: precondition: the log holds exactly one old counts line: {old}")
    check(code == 1 and rp_first(v) == "verdict not judged: no server counts line within 2 s",
          f"rp_pair server counts growth: a counts line from before the copies ended is not taken: exit {code}\n{v}\n{out}")


def test_rp_pair_server_step(root):
    # R180 (item 6): a `server stop` step stops the server at that point, once (no stop at the end), and the counts are
    # not read; the step line is in the step-line form
    (code, out, runs), d = rp_srv_run(root, "ss", "1 frames 30\nserver stop\n1 frames 30\n1 quit\n", "--solo", "--rp", "online",
                                      "--server-counts-wait", "5")
    v = rp_verdict(runs, "ss")
    calls, children = rp_srv_calls(d)
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair server step: the run is ok: exit {code}\n{v}\n{out}")
    check([c[0] for c in calls] == ["start", "stop"], f"rp_pair server step: stopped exactly once: {calls}")
    check(rp_srv_line(v, "server counts") == "not read (stopped by step 2)", f"rp_pair server step: counts not read: {rp_srv_line(v, 'server counts')!r}")
    steps = rp_steps(v)
    check(any(re.fullmatch(r"step 2 line 2 server: stop: rpo_server: pid \d+ ended", s) for s in steps),
          f"rp_pair server step: the step line: {steps}")
    check(rp_text(os.path.join(runs, "ss_server.log")) == rp_text(os.path.join(d, "server.log")) != "",
          "rp_pair server step: the server log is copied")
    check(rp_srv_gone(rp_pids(runs, "ss", (1,)) + children) == [], "rp_pair server step: every process is gone")


def test_rp_pair_server_ends(root):
    # R178 (item 4): a copy crash still stops the server exactly once; a stop that fails is a failure and its server
    # child shows in the listing of what was left running (and ends with the driver's job)
    (code, out, runs), d = rp_srv_run(root, "sc", "1 frames 600\n1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "5",
                                      FAKE_RP_CRASH="_1")
    v = rp_verdict(runs, "sc")
    calls, children = rp_srv_calls(d)
    check(code == 1 and rp_first(v).startswith("verdict failed: ") and "copy 1 ended (exit 3)" in rp_first(v),
          f"rp_pair server crash: the run failed on the crash: exit {code}\n{v}\n{out}")
    check([c[0] for c in calls] == ["start", "stop"] and rp_srv_gone(children) == [] and "processes at the end: none" in v,
          f"rp_pair server crash: stopped exactly once, nothing left: {calls}\n{v}")
    (code, out, runs), d = rp_srv_run(root, "sf", "1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "5",
                                      server_dir=os.path.join(root, "np_runs", "srvf"), FAKE_RPO_STOP_FAIL="1")
    v = rp_verdict(runs, "sf")
    calls, children = rp_srv_calls(d)
    listing = next((l for l in v.splitlines() if l.startswith("processes at the end: ")), "")
    check(code == 1 and re.fullmatch(r"verdict failed: server stop failed: rpo_server: pid \d+ still runs 10 s after taskkill", rp_first(v)) is not None,
          f"rp_pair server stop fails: failed naming the stop's last line: exit {code}\n{v}\n{out}")
    check(len(children) == 1 and f"pid {children[0]} " in listing, f"rp_pair server stop fails: the child is named as left running: {listing!r}")
    check(rp_srv_gone(children) == [], f"rp_pair server stop fails: the child ended with the driver's job: {children}")


def test_rp_pair_server_mode(root):
    # R190 (item 8): with D the online mode line must show that the copy took both variables; without D the prefix rule
    # is unchanged (the same built-in line passes)
    (code, out, runs), d = rp_srv_run(root, "sm", "1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "5",
                                      FAKE_RP_RPO_BUILTIN="_1")
    v = rp_verdict(runs, "sm")
    check(code == 1 and rp_first(v) == "verdict not judged: mode line shows a built-in server or key for copy 1"
          and "server built-in, key built-in" in (rp_field(v, 1, "mode") or ""),
          f"rp_pair server mode line: a built-in server or key is not judged: exit {code}\n{v}\n{out}")
    code, out, runs = rp_run(root, "smc", "1 quit\n", "--solo", "--rp", "online", DOA4_RPO_SERVER="127.0.0.1:7400",
                             FAKE_RP_RPO_BUILTIN="_1")
    v = rp_verdict(runs, "smc")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair server mode line: control without D: ok: exit {code}\n{v}\n{out}")


def test_rp_pair_rpo_log_wait(root):
    # R181 (item 7): ud/online/rpo.log is a wait file (the copy's user-data root), read with the per-copy positions; fix
    # round 1 (F1, R194a): only the lines after this copy's own start line ("rpo.log: start at <iso>, pid <the pid the
    # driver started>, appended") count, so the start line itself is never matched
    code, out, runs = rp_run(root, "rw", "1 wait ud/online/rpo.log:^2 f=0 rpo start: offline: 10\n1 quit\n", "--solo", "--rp", "online")
    v = rp_verdict(runs, "rw")
    steps = rp_steps(v)
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair rpo.log wait: ok: exit {code}\n{v}\n{out}")
    check(any(s.startswith("step 1 line 1 copy 1: matched ud/online/rpo.log line 2 after ") for s in steps),
          f"rp_pair rpo.log wait: line 2 matched: {steps}")
    code, out, runs = rp_run(root, "rs", "1 wait ud/online/rpo.log:rpo\\.log: start at 2\n1 quit\n", "--solo", "--rp", "online")
    v = rp_verdict(runs, "rs")
    check(code == 1 and "timed out after 2 s" in rp_first(v),
          f"rp_pair rpo.log wait: the copy's own start line opens the window and is not itself matched: exit {code}\n{v}\n{out}")
    code, out, runs = rp_run(root, "rt", "1 wait ud/online/rpo.log:rpo start: online as 2\n1 quit\n", "--solo", "--rp", "online")
    v = rp_verdict(runs, "rt")
    check(code == 1 and rp_first(v) == "verdict failed: step 1 (line 1: 1 wait ud/online/rpo.log:rpo start: online as 2): "
          "copy 1 timed out after 2 s waiting for ud/online/rpo.log:rpo start: online as",
          f"rp_pair rpo.log wait: a line that never comes times out: exit {code}\n{v}\n{out}")
    # re-review RR1 (R222): the game opens rpo.log and live_calls.log only through the shared-read open (rp_log.cpp, the
    # T1 game half); a call site put back to _wfopen_s (a merge, a rebase) would deny the waits' reads again while the
    # OpenSharedLog test itself stays green. rp_log.cpp opens no other file, so no fopen of any spelling may appear.
    log_src = rp_text(os.path.normpath(os.path.join(HERE, "..", "..", "src", "retail", "rp_log.cpp")))
    check(log_src != "" and log_src.count("rpo::live::OpenSharedLog(") == 2 and "fopen" not in log_src,
          f"rp_log.cpp: both game logs open through rpo::live::OpenSharedLog and nothing through fopen/_wfopen_s "
          f"(read {len(log_src)} chars, OpenSharedLog calls {log_src.count('rpo::live::OpenSharedLog(')}, "
          f"fopen {log_src.count('fopen')})")
    # review T1 (R199): read_lines reports a read that failed (its result's `error`), and a good read reports none
    mod = rp_mod()
    rl = getattr(mod, "read_lines", None)
    missing = rl(os.path.join(root, "no_such.log"), 0) if rl else None
    good_path = os.path.join(root, "good.log")
    with open(good_path, "wb") as f:
        f.write(b"a\n")
    good = rl(good_path, 0) if rl else None
    check(missing == [] and isinstance(getattr(missing, "error", None), FileNotFoundError),
          f"rp_pair read_lines: a file that cannot be read gives no lines and its error: {missing!r} "
          f"{getattr(missing, 'error', 'no error attribute')!r}")
    check(good == [(2, "a")] and hasattr(good, "error") and good.error is None,
          f"rp_pair read_lines: a good read gives its lines and no error: {good!r} {getattr(good, 'error', 'no error attribute')!r}")
    # review T1 (R199): a copy that holds rpo.log open without read sharing (the stand-in opens it as the game's
    # rp_log.cpp:181 did before the fix, ucrtbase _wfopen_s "ab", and keeps it open) makes the wait time out naming why;
    # the control "rv" is the same wait on a readable file, which matches
    scen = "1 wait ud/online/rpo.log:rpo start: offline 2\n1 quit\n"
    code, out, runs = rp_run(root, "rv", scen, "--solo", "--rp", "online")
    v = rp_verdict(runs, "rv")
    check(code == 0 and rp_first(v) == "verdict ok",
          f"rp_pair rpo.log unshared: control: the same wait on a readable rpo.log matches: exit {code}\n{v}\n{out}")
    code, out, runs = rp_run(root, "ru", scen, "--solo", "--rp", "online", FAKE_RP_RPO_NOSHARE="_1")
    v = rp_verdict(runs, "ru")
    held = rp_text(os.path.join(runs, "ru_1", "ud", "online", "rpo.log"))
    check(re.search(r"^2 f=0 rpo start: offline: ", held, re.M) is not None,
          f"rp_pair rpo.log unshared: precondition: the stand-in wrote the line the wait looks for, so only the read "
          f"failed: {held!r}")
    check(code == 1 and rp_first(v).startswith(
              "verdict failed: step 1 (line 1: 1 wait ud/online/rpo.log:rpo start: offline 2): copy 1 timed out after 2 s "
              "waiting for ud/online/rpo.log:rpo start: offline (copy 1's last read: not readable: [Errno 13] ")
          and rp_first(v).endswith(")"),
          f"rp_pair rpo.log unshared: the timeout names the refused read: exit {code}\n{v}\n{out}")


def rp_carried_rpo(root, lines):
    """The test's save source (rp_setup) with online/rpo.log holding `lines`, as a copy of an earlier run's user data has
    it; returns the file's size."""
    _, ud, _ = rp_setup(root)
    os.makedirs(os.path.join(ud, "online"), exist_ok=True)
    path = os.path.join(ud, "online", "rpo.log")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("".join(l + "\n" for l in lines))
    return os.path.getsize(path)


def test_rp_pair_rpo_log_carry(root):
    # fix round 1 (F1, R194a; review I1): a save that carries an earlier start's rpo.log (gate run 5). Only lines after this
    # copy's own start line count: a start line of another pid never opens the window, and a file the game cuts (shrinks)
    # at its open is searched again for the copy's own start line, never read from its start into old lines.
    rp_carried_rpo(root, ["1 f=0 rpo.log: start at 2026-11-25T10:00:00, pid 1, appended", "2 f=0 rpo start: online as OLDRUN"])
    code, out, runs = rp_run(root, "rc", "1 wait ud/online/rpo.log:rpo start: online as 3\n1 quit\n", "--solo", "--rp", "online")
    v = rp_verdict(runs, "rc")
    check(code == 1 and rp_first(v).startswith("verdict failed: step 1 ") and "timed out after 3 s" in rp_first(v),
          f"rp_pair rpo.log carry: a line only an earlier start wrote (after another pid's start line) does not satisfy the "
          f"wait: exit {code}\n{v}\n{out}")
    rp_carried_rpo(root, ["1 f=0 rpo.log: start at 2026-11-25T10:00:00, pid 1, appended", "2 f=0 rpo start: offline: OLD"])
    code, out, runs = rp_run(root, "rn", "1 wait ud/online/rpo.log:^[0-9]+ f=0 rpo start: offline: 10\n1 quit\n", "--solo", "--rp", "online")
    v = rp_verdict(runs, "rn")
    steps = rp_steps(v)
    check(code == 0 and any(s.startswith("step 1 line 1 copy 1: matched ud/online/rpo.log line 4 after ")
                            and s.endswith("Restart the game to try again.") for s in steps),
          f"rp_pair rpo.log carry: the new line after the copy's own start line matches, not the carried one: exit {code} {steps}\n{v}")
    old = [f"{i} f=0 rpo start: offline: OLD {i:04d}" for i in range(1, 60)]
    size = rp_carried_rpo(root, ["1 f=0 rpo.log: start at 2026-11-25T10:00:00, pid 1, appended"] + old)
    code, out, runs = rp_run(root, "rk", "1 wait ud/online/rpo.log:^[0-9]+ f=0 rpo start: offline: 10\n1 quit\n", "--solo", "--rp", "online",
                             FAKE_RP_RPO_KEEP="400", FAKE_RP_RPO_DELAY="1.5")
    v = rp_verdict(runs, "rk")
    steps = rp_steps(v)
    after = os.path.getsize(os.path.join(runs, "rk_1", "ud", "online", "rpo.log")) if os.path.exists(os.path.join(runs, "rk_1", "ud", "online", "rpo.log")) else 0
    check(0 < after < size, f"rp_pair rpo.log cut: precondition: the stand-in cut the carried file ({size} bytes) at its open: {after}")
    check(code == 0 and any(s.startswith("step 1 line 1 copy 1: matched ud/online/rpo.log line ") and s.endswith("Restart the game to try again.")
                            for s in steps),
          f"rp_pair rpo.log cut: after the cut the copy's own start line is found again and the new line matches, no carried "
          f"one: exit {code} {steps}\n{v}")


def test_rp_pair_server_died(root):
    # fix round 1 (F2, R194b; review M1): after a good start, a stop (the end's or a step's) that finds the server not
    # running is a failure, though the tool exits 0
    mod = rp_mod()
    gone = getattr(mod, "server_gone_line", None)
    texts = [(["rpo_server: pid 77 is not a running d4ro-server: nothing ended, server.pid removed"], True),
             (["rpo_server: no server.pid in C:\\x\\np_runs\\srv: nothing to stop"], True),
             (["rpo_server: pid 77 ended"], False), ([], False)]
    for lines, want in texts:
        got = gone(lines) if gone else "missing"
        check((got == lines[0]) if want else got is None, f"rp_pair server died: the stop's output {lines} is read as not running "
              f"= {want}: {got!r}")
    (code, out, runs), d = rp_srv_run(root, "sd", "1 frames 360\nserver stop\n1 quit\n", "--solo", "--rp", "online",
                                      FAKE_RPO_CHILD_DIES="1")
    v = rp_verdict(runs, "sd")
    check(code == 1 and re.fullmatch(r"verdict failed: server ended before its stop \(rpo_server: pid \d+ is not a running "
                                     r"d4ro-server: nothing ended, server\.pid removed\)", rp_first(v)) is not None,
          f"rp_pair server died before a stop step: failed: exit {code}\n{v}\n{out}")
    (code, out, runs), d = rp_srv_run(root, "se2", "1 frames 360\n1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "2",
                                      server_dir=os.path.join(root, "np_runs", "srvd"), FAKE_RPO_CHILD_DIES="1")
    v = rp_verdict(runs, "se2")
    check(code == 1 and re.search(r"^problem: failed: server ended before its stop \(rpo_server: pid \d+ is not a running "
                                  r"d4ro-server: nothing ended, server\.pid removed\)$", v, re.M) is not None,
          f"rp_pair server died before the end's stop: a failure among the problems: exit {code}\n{v}\n{out}")


def test_rp_pair_server_log_lost(root):
    # fix round 1 (F3, R194b; review M4): a server log that cannot be copied to NAME_server.log is 'not judged'
    (code, out, runs), d = rp_srv_run(root, "sl", "1 quit\n", "--solo", "--rp", "online", "--server-counts-wait", "5",
                                      FAKE_RPO_STOP_RM_LOG="1")
    v = rp_verdict(runs, "sl")
    check(code == 1 and rp_first(v).startswith("verdict not judged: server log not copied: ")
          and (rp_srv_line(v, "server log") or "").startswith("not copied (")
          and not os.path.exists(os.path.join(runs, "sl_server.log")),
          f"rp_pair server log lost: not judged, said in the server log line: exit {code}\n{v}\n{out}")


def test_rp_pair_online_two_leave(root):
    # R183 (item 9): the new scenario parses: 13 steps in this order
    mod = rp_mod()
    path = os.path.join(TOOLS, "np_scripts", "rp", "online_two_leave.scn")
    text = rp_text(path)
    parse = getattr(mod, "parse_scenario", None)
    steps, errors = parse(text, False) if parse and text else ([], ["missing"])
    got = [(s.verb, s.copies) for s in steps]
    want = [("pad", (1,)), ("pad", (2,)), ("wait", (2,)), ("pad", (2,)), ("pad", (1,)), ("wait", (1, 2)), ("shot", (1, 2)),
            ("pad", (1, 2)), ("pad", (2,)), ("frames", (2,)), ("pad", (1,)), ("frames", (1,)), ("quit", (1, 2))]
    check(errors == [] and got == want, f"rp_pair online_two_leave.scn: 13 steps in order: {errors} {got}")
    # Task 18 Step 3 (L18ab): run 1 played it, so the header no longer says UNRUN ("UNRUN under" holds "RUN under": the
    # pin is the word's absence plus run 1b's own reference) and says how to run it, with R198's saves and timeout
    check("UNRUN" not in text and "Task 18 Step 2 run 1, np_runs/ro/t18/runs/ro18_r1b, verdict ok" in text
          and "run with: --rp online --server-run-dir <D> --mask-1 0x0005 --mask-2 0xffff" in text
          and "--userdata-1 np_runs/rp/saves/with_lobby --userdata-2 np_phase0/ud_pristine --timeout 2400" in text,
          "rp_pair online_two_leave.scn: the header says it was run (run 1b) and how to run it (R198's saves, timeout)")
    if len(steps) == 13:
        check(steps[5].file == "out/rp_fight_hash.txt" and steps[5].regex.pattern == "^match-end 2 winner="
              and steps[8].pad_text.count("DOWN") == 29 and steps[8].pad_text == steps[10].pad_text,
              "rp_pair online_two_leave.scn: both wait for match-end 2; both leave with the 29-DOWN Quit Session lines")
    # review T6 (text only; the scenario stays byte for byte as gate run 1 played it): the README says it was run, that its
    # leave tail does not leave and nothing checks the leave, and no longer that the driver never reads rpo.log
    readme = " ".join(rp_text(os.path.join(TOOLS, "np_scripts", "rp", "README.txt")).split())
    check(readme != "" and "UNRUN" not in readme and "The driver does not read the copies' rpo.log" not in readme
          and "online_two_leave.scn (Task 18; run under --rp online in Task 18 Step 2 run 1, verdict ok)" in readme
          and "Its leave tail does not leave the room" in readme and "nothing checks the leave" in readme,
          "rp_pair README: online_two_leave.scn was run, its leave tail does not leave, nothing checks it; waits read rpo.log")
    # re-review R226: the README names no real user's folder (it ships with the tools); a placeholder such as
    # C:/Users/<you>/... (the rules section) is fine
    users = re.findall("[a-z]:/users/[^</ ]+", readme.replace(chr(92), "/").lower())
    check(readme != "" and users == [], f"rp_pair README: no path under a real user's folder: {users}")


def test_rp_pair_room_match_wait_scenario_parses(root):
    # MW plan Task 6 (D8, E13): room_match_wait.scn parses for a two-copy run; its header lists its transitions T1, T2, ... in
    # order (copies, file, what), and the file has one wait step per listed transition, in that order, on those copies and
    # that file; the presses that depend on the other copy or the server come after their wait (the create before the search,
    # the search's answer before the join, the room before its menu, both entries before Start Game); the waits sum to less
    # than the --timeout of the header; the result screen's two steps and the quit are last, and nothing else follows the
    # match end. Its RED is the file absent (a parse only).
    mod = rp_mod()
    text = rp_text(os.path.join(TOOLS, "np_scripts", "rp", "room_match_wait.scn"))
    parse = getattr(mod, "parse_scenario", None)
    steps, errors = parse(text, False, 2) if parse and text else ([], ["missing"])
    check(errors == [] and steps != [], f"rp_pair room_match_wait.scn: parses with two copies: {errors}")
    header = [l for l in text.splitlines() if l.startswith("#")]
    listed = [m.groups() for m in (re.match(r"#   T([0-9]+) (both|copy 1|copy 2): ([a-z0-9_./]+),", l) for l in header) if m]
    check([n for n, _, _ in listed] == [str(i) for i in range(1, 12)], f"rp_pair room_match_wait.scn: 11 transitions listed: {listed}")
    who = {"both": (1, 2), "copy 1": (1,), "copy 2": (2,)}
    waits = [s for s in steps if s.verb == "wait"]
    check(listed != [] and [(s.copies, s.file) for s in waits] == [(who[w], f) for _, w, f in listed],
          f"rp_pair room_match_wait.scn: one wait per listed transition: {[(s.copies, s.file) for s in waits]} {listed}")
    # (the frame-like text in the patterns: only the hash file's own fight frame 240)
    needles = ["signed in", "members 1", "search kept", "members 2", "0xee", "00040201", "0xee", "start:", "start:", "^h 1 240 ",
               "^match-end 1 "]
    check(len(waits) == len(needles) and all(x in s.regex.pattern for x, s in zip(needles, waits)),
          f"rp_pair room_match_wait.scn: the waits' events in order: {[s.regex.pattern for s in waits]}")
    total = sum(s.seconds for s in waits)
    limits = [int(x) for x in re.findall("--timeout ([0-9]+)", " ".join(header))]
    check(limits != [] and 0 < total < min(limits) and waits[-1].seconds >= 300,
          f"rp_pair room_match_wait.scn: the waits sum to {total} s, below the header's --timeout {limits}; the match end has 300 s or more")
    tail = [(s.verb, s.copies, s.text.split(None, 2)[2:]) for s in steps[-4:]]
    check(tail == [("wait", (1, 2), ["out/rp_fight_hash.txt:^match-end 1 winner= 480"]), ("pad", (1, 2), ["600 -; shot"]),
                   ("frames", (1, 2), ["720"]), ("quit", (1, 2), [])],
          f"rp_pair room_match_wait.scn: the match end, the result screen's pad and frames, the quit: {tail}")
    check([s.verb for s in steps].count("frames") == 1 and [s.verb for s in steps].count("quit") == 1,
          "rp_pair room_match_wait.scn: no other step counts frames, and one quit")
    order = [(s.verb, s.copies) for s in steps]
    check(order == [("pad", (1,)), ("pad", (2,)), ("wait", (1, 2)), ("wait", (1,)), ("pad", (2,)), ("wait", (2,)), ("pad", (2,)),
                    ("wait", (1, 2)), ("pad", (2,)), ("wait", (2,)), ("wait", (1,)), ("pad", (1,)), ("wait", (2,)), ("pad", (2,)),
                    ("wait", (1, 2)), ("pad", (1,)), ("pad", (2,)), ("wait", (1, 2)), ("pad", (1,)), ("wait", (1, 2)), ("pad", (1,)),
                    ("pad", (2,)), ("wait", (1, 2)), ("pad", (1, 2)), ("frames", (1, 2)), ("quit", (1, 2))],
          f"rp_pair room_match_wait.scn: the steps in order: {order}")
    pads = {i: s.pad_text.count("A" + chr(10)) for i, s in enumerate(steps) if s.verb == "pad"}
    check(pads == {0: 3, 1: 2, 4: 1, 6: 1, 8: 2, 11: 2, 13: 2, 15: 1, 16: 1, 18: 0, 20: 0, 21: 0, 23: 0},
          f"rp_pair room_match_wait.scn: the A presses per pad step (step index: count): {pads}")
    for needle in ("NOT RUN", "--rp online --server-run-dir", "--copies 2", "--mask-1 0x0005 --mask-2 0xffff",
                   "--userdata-1 np_runs/rp/saves/with_lobby --userdata-2 np_phase0/ud_pristine"):
        check(any(needle in l for l in header), f"rp_pair room_match_wait.scn: the header says {needle!r}")


# An answers file with every line class of the README's grammar (fix round 2, F): 3 skip lines, 4 result lines, derived by
# hand line by line: "# answers" nothing / "skip 1 2" skip / "" nothing / "result 3" result / "  skip" skip (outer spaces) /
# "   " nothing / "  # indented note" nothing / "skipper 4" result (first word is not skip) / "SKIP 5" result (skip is
# lower case) / "skip\t6" skip / "win 7" result. The counts differ (3, 4) so swapped counts cannot pass.
RP_ANSWERS = "# answers\nskip 1 2\n\nresult 3\n  skip\n   \n  # indented note\nskipper 4\nSKIP 5\nskip\t6\nwin 7\n"
RP_ANSWERS_LINE = "[doa4][RP] answers: 3 skip, 4 result"


def test_rp_pair_diag_answers(root):
    # R32 (fix round 2, F): --diag sets DOA4_RP_DIAG=1 for every copy and wants "[doa4][RP] diagnostics on"; --answers FILE
    # copies the file into each run folder as answers.txt, sets DOA4_RP_ANSWERS to that copy's own file and wants the line
    # with the driver's own counts; both lines go into the copy's block of the verdict file
    answers = os.path.join(root, "my_answers.txt")
    with open(answers, "wb") as f:
        f.write(RP_ANSWERS.replace("\n", "\r\n").encode())  # (CRLF, as a file typed in Notepad)
    mod = rp_mod()
    counts = getattr(mod, "answer_counts", None)
    try:
        got = counts(RP_ANSWERS.replace("\n", "\r\n").encode()) if counts else "missing"
    except Exception as e:
        got = f"raised {e!r}"
    check(got == (3, 4), f"rp_pair answer_counts: 3 skip lines and 4 result lines, NOT (4, 3) or (3, 5): {got}")
    code, out, runs = rp_run(root, "da", "both quit\n", "--rp", "on", "--diag", "--answers", answers)
    v = rp_verdict(runs, "da")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair --diag --answers: the run is ok: exit {code}\n{v}\n{out}")
    for n in (1, 2):
        rep = rp_report(runs, "da", n)
        own = os.path.join(runs, f"da_{n}", "answers.txt")
        check(rep.get("env DOA4_RP_DIAG") == "1", f"rp_pair --diag: copy {n} gets DOA4_RP_DIAG=1: {rep.get('env DOA4_RP_DIAG')!r}")
        check(rp_same(rep.get("env DOA4_RP_ANSWERS"), own), f"rp_pair --answers: copy {n}'s DOA4_RP_ANSWERS is its own run folder's "
              f"answers.txt: {rep.get('env DOA4_RP_ANSWERS')!r}")
        try:
            same = open(own, "rb").read() == open(answers, "rb").read()
        except OSError as e:
            same = repr(e)
        check(same is True, f"rp_pair --answers: copy {n}'s answers.txt is the file, byte for byte: {same}")
        check(rp_field(v, n, "diag") == "[doa4][RP] diagnostics on", f"rp_pair --diag: copy {n}'s diag line: {rp_field(v, n, 'diag')!r}")
        check(rp_field(v, n, "answers") == RP_ANSWERS_LINE, f"rp_pair --answers: copy {n}'s answers line: {rp_field(v, n, 'answers')!r}")
    # --diag under --rp log; without --answers there is no answers variable and no answers line
    code, out, runs = rp_run(root, "dl", "both quit\n", "--rp", "log", "--diag")
    v = rp_verdict(runs, "dl")
    check(code == 0 and rp_first(v) == "verdict ok" and rp_field(v, 1, "diag") == "[doa4][RP] diagnostics on"
          and rp_field(v, 1, "answers") is None and "env DOA4_RP_ANSWERS" not in rp_report(runs, "dl", 1),
          f"rp_pair --diag under --rp log: ok, a diag line, no answers line or variable: exit {code}\n{v}\n{out}")
    # without --diag: no variable, no line (the copy's whole DOA4_ set is pinned by test_rp_pair_env)
    code, out, runs = rp_run(root, "dn", "both quit\n", "--rp", "on")
    v = rp_verdict(runs, "dn")
    check(code == 0 and rp_field(v, 1, "diag") is None and "env DOA4_RP_DIAG" not in rp_report(runs, "dn", 1),
          f"rp_pair without --diag: no diag line and no DOA4_RP_DIAG: exit {code}\n{v}\n{out}")
    # a copy that does not show the lines: not judged, naming the copy; the verdict quotes the expected answers line
    for name, env, args, first, copy, field, needle in (
            ("dg2", {"FAKE_RP_NO_DIAG": "_2"}, ("--diag",), "verdict not judged: diagnostics not shown for copy 2", 2, "diag",
             "not shown (no diagnostics line in the game log)"),
            ("an1", {"FAKE_RP_NO_ANSWERS": "_1"}, ("--answers", answers), "verdict not judged: answers not applied for copy 1", 1,
             "answers", f"not shown (wanted '{RP_ANSWERS_LINE}')"),
            ("an2", {"FAKE_RP_ANSWERS_OFF": "_2"}, ("--answers", answers), "verdict not judged: answers not applied for copy 2", 2,
             "answers", f"not shown (wanted '{RP_ANSWERS_LINE}', found '[doa4][RP] answers: 3 skip, 5 result')")):
        code, out, runs = rp_run(root, name, "both quit\n", "--rp", "on", *args, **env)
        v = rp_verdict(runs, name)
        check(code == 1 and rp_first(v) == first, f"rp_pair {name}: exit 1 and '{first}': exit {code}\n{v}\n{out}")
        check(rp_field(v, copy, field) == needle, f"rp_pair {name}: copy {copy}'s {field} line is {needle!r}: {rp_field(v, copy, field)!r}")
        good = "[doa4][RP] diagnostics on" if field == "diag" else RP_ANSWERS_LINE
        check(rp_field(v, 3 - copy, field) == good, f"rp_pair {name}: the other copy's {field} line is fine: {rp_field(v, 3 - copy, field)!r}")


# An answers file with every byte kind the driver accepts (fix round 3, L): tabs, CRLF and LF ends mixed, indented lines, an
# indented comment, a blank line of a tab and a space, '~' (126) and a last line without a line end. Derived by hand line by
# line: "# answers ..." nothing / "skip<TAB>signin ~" skip / "<TAB>result 1" result / "  # an indented comment" nothing /
# "<TAB> " nothing / "  skip 2" skip / "SKIP 3" result / "last line 4" result: 2 skip, 3 result.
RP_ANSWERS_BYTES = b"# answers, every accepted byte kind\r\nskip\tsignin ~\n\tresult 1\r\n  # an indented comment\n\t \r\n  skip 2\nSKIP 3\r\nlast line 4"


def test_rp_pair_answers_bytes(root):
    # L (fix round 3, M3): an answers file is plain text. The driver's count and the stand-in's own count (its splitlines,
    # an independent reading kept on purpose) agree on every accepted byte kind; an empty file is 0 and 0; each refused
    # kind (a byte-order mark, a CR without LF, a form feed, DEL, a byte above 126, a NUL) is refused before anything,
    # naming the line and the byte's value
    mod = rp_mod()
    counts = getattr(mod, "answer_counts", None)
    try:
        got = counts(RP_ANSWERS_BYTES) if counts else "missing"
    except Exception as e:
        got = f"raised {e!r}"
    check(got == (2, 3), f"rp_pair answer_counts: the mixed fixture has 2 skip lines and 3 result lines: {got}")
    mixed = os.path.join(root, "mixed_answers.txt")
    with open(mixed, "wb") as f:
        f.write(RP_ANSWERS_BYTES)
    code, out, runs = rp_run(root, "ab", "both quit\n", "--rp", "on", "--answers", mixed)
    v = rp_verdict(runs, "ab")
    check(code == 0 and rp_first(v) == "verdict ok"
          and all(rp_field(v, n, "answers") == "[doa4][RP] answers: 2 skip, 3 result" for n in (1, 2)),
          f"rp_pair answers bytes: the stand-in's count agrees with the driver's on every accepted byte kind: exit {code}\n{v}\n{out}")
    empty = os.path.join(root, "empty_answers.txt")
    open(empty, "wb").close()
    code, out, runs = rp_run(root, "ae", "both quit\n", "--solo", "--rp", "on", "--answers", empty)
    v = rp_verdict(runs, "ae")
    check(code == 0 and rp_first(v) == "verdict ok" and rp_field(v, 1, "answers") == "[doa4][RP] answers: 0 skip, 0 result",
          f"rp_pair answers bytes: an empty file is accepted as 0 and 0: exit {code}\n{v}\n{out}")
    for name, data, line, byte in (("abom", b"\xef\xbb\xbfskip a\n", 1, 239), ("acr", b"skip a\rresult b\n", 1, 13),
                                   ("acrend", b"skip a\nresult b\r", 2, 13), ("aff", b"skip a\n\x0cresult b\n", 2, 12),
                                   ("adel", b"skip a\nresult\x7f\n", 2, 127), ("ahigh", b"skip a\r\nresult \xe9\n", 2, 233),
                                   ("anul", b"skip a\nresult b\n\x00\n", 3, 0)):
        path = os.path.join(root, f"{name}.txt")
        with open(path, "wb") as f:
            f.write(data)
        code, out, made = rp_refused(root, name, "both quit\n", "--rp", "on", "--answers", path)
        check(code == 2 and "verdict refused: " in out and f"--answers {path}: line {line} has the byte {byte} " in out
              and "nothing was created or started" in out,
              f"rp_pair answers bytes {name}: refused naming line {line} and the byte {byte}: exit {code}\n{out}")
        check(rp_nothing_made(made, name), f"rp_pair answers bytes {name}: nothing created: {made}")


def test_rp_pair_copy_ends(root):
    # a copy that ends early, one that ignores quit, one that exits non-zero, a scenario that never quits: never ok, all ended
    code, out, runs = rp_run(root, "cr", "both wait game.log:never there 30\n", FAKE_RP_CRASH="_2")
    v = rp_verdict(runs, "cr")
    check(code == 1 and rp_first(v).startswith("verdict failed: ") and "copy 2 ended (exit 3)" in v and rp_field(v, 2, "exit") == "3",
          f"rp_pair crash: copy 2's early end fails the run: exit {code}\n{v}\n{out}")
    check(rp_alive(rp_pids(runs, "cr")) == [] and len(rp_pids(runs, "cr")) == 4, "rp_pair crash: copy 1 was ended too")
    code, out, runs = rp_run(root, "iq", "both quit\n", "--quit-grace", "2", FAKE_RP_IGNORE_QUIT="_1")
    v = rp_verdict(runs, "iq")
    check(code == 1 and rp_first(v).startswith("verdict failed: step 1 (line 1: both quit)") and "copy 1 did not end" in v,
          f"rp_pair ignore quit: exit {code}\n{v}\n{out}")
    check(rp_alive(rp_pids(runs, "iq")) == [] and len(rp_pids(runs, "iq")) == 4, "rp_pair ignore quit: both copies ended")
    code, out, runs = rp_run(root, "bx", "both quit\n", FAKE_RP_BADEXIT="_2")
    v = rp_verdict(runs, "bx")
    check(code == 1 and rp_first(v).startswith("verdict failed: ") and rp_field(v, 2, "exit") == "5" and "copy 2 exit 5" in v,
          f"rp_pair exit 5 after a good quit: exit {code}\n{v}\n{out}")
    code, out, runs = rp_run(root, "nq", "both frames 10\n")
    v = rp_verdict(runs, "nq")
    check(code == 1 and "still running after the last step" in v, f"rp_pair no quit step: the run fails: exit {code}\n{v}\n{out}")
    check(rp_alive(rp_pids(runs, "nq")) == [] and len(rp_pids(runs, "nq")) == 4, "rp_pair no quit step: both copies ended")
    # np_run.judge alone fails a copy that quit and exited 0 but logged a WARN line
    code, out, runs = rp_run(root, "wn", "both frames 60\nboth quit\n", FAKE_RP_WARN="_1")
    v = rp_verdict(runs, "wn")
    check(code == 1 and rp_first(v).startswith("verdict failed: copy 1 judge: WARN keep-alive") and rp_field(v, 1, "exit") == "0"
          and (rp_field(v, 2, "judge") or "").startswith("ok "), f"rp_pair judge: a WARN line fails copy 1 only: exit {code}\n{v}\n{out}")
    # R6: the fixes= line is the copy's own (out/rec.d4r), not the option; a recording without one fails the run
    code, out, runs = rp_run(root, "fx", "both quit\n", FAKE_RP_NO_FIXES="_2", FAKE_RP_FIXES_TEXT="canonical")
    v = rp_verdict(runs, "fx")
    check(rp_field(v, 1, "fixes") == "fixes=canonical (out/rec.d4r)", f"rp_pair fixes: copy 1 quotes its own line: {rp_field(v, 1, 'fixes')!r}")
    check(code == 1 and rp_first(v) == "verdict failed: copy 2 has no fixes= line in out/rec.d4r", f"rp_pair fixes: none on copy 2: exit {code}\n{v}\n{out}")
    # I1: a copy's own child (a member of the driver's job, not a copy) is ended by the driver before the final listing
    code, out, runs = rp_run(root, "ch", "both quit\n", FAKE_RP_CHILD="_1")
    v = rp_verdict(runs, "ch")
    child = rp_report(runs, "ch", 1).get("child", "")
    check(code == 0 and rp_first(v) == "verdict ok" and child.isdigit() and "processes at the end: none" in v,
          f"rp_pair: a copy's child is ended through the driver's job before the listing (child {child}): exit {code}\n{v}\n{out}")
    check(child.isdigit() and rp_alive([int(child)]) == [], f"rp_pair: the copy's child is gone: {child}")


def test_rp_pair_stall(root):
    # M3 (review of Task 3): a `frames` step fails when the copy's shown frame (out/digest.d4d) has not advanced for
    # --stall-timeout seconds, long before the overall --timeout; a copy whose frames advance is not stopped by it
    t = time.monotonic()
    code, out, runs = rp_run(root, "st", "1 frames 100000\n1 quit\n", "--solo", "--stall-timeout", "2", "--timeout", "30",
                             FAKE_RP_STALL="_1")
    took = time.monotonic() - t
    v = rp_verdict(runs, "st")
    check(code == 1 and rp_first(v).startswith("verdict failed: step 1 (line 1: 1 frames 100000): ") and "has not advanced for 2 s" in rp_first(v),
          f"rp_pair stall: the frames step fails on the stall limit: exit {code}\n{v}\n{out}")
    check(took < 20, f"rp_pair stall: the driver returned well before --timeout 30: {took:.1f} s")
    check(rp_alive(rp_pids(runs, "st", (1,))) == [] and "processes at the end: none" in v, "rp_pair stall: the copy was ended")
    code, out, runs = rp_run(root, "sa", "1 frames 300\n1 quit\n", "--solo", "--stall-timeout", "2")
    v = rp_verdict(runs, "sa")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair stall: a copy whose frames advance passes a 2 s stall limit (control): exit {code}\n{v}\n{out}")
    help_text = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "rp_pair.py"), "--help"], capture_output=True, text=True,
                               creationflags=RP_NO_WINDOW).stdout
    check("--stall-timeout" in help_text and "default 60" in " ".join(help_text.split()),
          f"rp_pair stall: --stall-timeout is an option with the default 60 s\n{help_text}")


RP_SEAM = """import importlib.util, os, sys
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("rp_pair", os.path.join(os.environ["RP_SEAM_TOOLS"], "rp_pair.py"))
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
seam = os.environ["RP_SEAM"]
if seam == "launch":  # the process is created, then an interrupt lands before the driver can record it
    real = mod.LAUNCH
    def launch(*a, **k):
        p = real(*a, **k)
        with open(os.environ["RP_SEAM_PIDS"], "a") as f:
            f.write(str(p.pid) + chr(10))
        raise KeyboardInterrupt
    mod.LAUNCH = launch
elif seam == "interrupt":  # Ctrl-C in the middle of a wait
    real_sleep = mod.sleep
    calls = [0]
    def sleep(s):
        calls[0] += 1
        if calls[0] == 30:
            raise KeyboardInterrupt
        real_sleep(s)
    mod.sleep = sleep
elif seam == "exception":
    def boom(*a, **k):
        raise RuntimeError("seam: the frame source failed")
    mod.session_frame = boom
elif seam == "nomask":  # the mask cannot be read back
    mod.process_mask = lambda popen: None
elif seam == "noterminate":  # ending a job member does nothing (a process the driver cannot end)
    mod.terminate_pid = lambda pid: None
    if hasattr(mod, "OwnJob"):
        mod.OwnJob.end_member = lambda self, pid: False
    mod.END_WAIT_S = 2
elif seam == "endraise":  # ending a copy raises (review of Task 3, M1; end_tree is the name before the fix)
    def end_raises(*a, **k):
        raise OSError("seam: the copy could not be ended")
    for fn in ("end_copy", "end_tree"):
        setattr(mod, fn, end_raises)
elif seam == "listraise":  # the listing after the end raises
    def leftovers_raise(self):
        raise OSError("seam: the listing failed")
    mod.Run.leftovers = leftovers_raise
elif seam == "judgeraise":  # np_run.judge raises
    def judge_raises(*a, **k):
        raise ValueError("seam: the judge failed")
    mod.np_run.judge = judge_raises
elif seam == "writeraise":  # the verdict file cannot be written
    def write_raises(path, text):
        raise OSError("seam: the verdict file cannot be written")
    mod.write_verdict = write_raises
elif seam == "sigend":  # a second Ctrl-C (a real SIGINT to the driver) arrives while the copies are being ended
    import signal
    for fn in ("end_copy", "end_tree"):
        real_fn = getattr(mod, fn, None)
        if real_fn is not None:
            def interrupted(*a, _real=real_fn, **k):
                signal.raise_signal(signal.SIGINT)
                return _real(*a, **k)
            setattr(mod, fn, interrupted)
elif seam == "jobfail":  # the driver's job cannot be queried once the run is over
    failing = [False]
    real_members = mod.OwnJob.members
    real_end_all = mod.Run.end_all
    def members(self):
        if failing[0]:
            raise OSError("seam: the job query failed")
        return real_members(self)
    def end_all(self):
        failing[0] = True
        return real_end_all(self)
    mod.OwnJob.members = members
    mod.Run.end_all = end_all
elif seam == "foreignend":  # a dead_or_alive_4.exe the driver did not start (pid 999999) appears only by the final listing
    real_list = mod.list_processes
    real_left = mod.Run.leftovers
    late = [False]
    def listing():
        rows = real_list()
        return rows + [(999999, 4, "dead_or_alive_4.exe")] if late[0] else rows
    def leftovers(self):
        late[0] = True
        return real_left(self)
    mod.list_processes = listing
    mod.Run.leftovers = leftovers
elif seam == "countlist":  # every process listing is written down: when, and which function of the driver asked for it
    import time
    real_list = mod.list_processes
    def listing():
        with open(os.environ["RP_SEAM_PIDS"], "a") as f:
            f.write(f"{time.monotonic():.3f} {sys._getframe(1).f_code.co_name}" + chr(10))
        return real_list()
    mod.list_processes = listing
elif seam == "linkafterwalk":  # a junction appears in the save source after the walk passed it, before the copy (I)
    # (its target, a folder of the test's save, comes in a DOA4_ variable: one the copies never get, so the rule for the
    # variables handed on to them, fix round 4, has nothing to refuse)
    import _winapi
    def make_link():
        _winapi.CreateJunction(os.environ["DOA4_SEAM_LINK_TARGET"], os.environ["RP_SEAM_LINK"])
    real_walk = getattr(mod, "source_problem", None)
    if real_walk is None:  # (a driver without the walk: the link is there from the start)
        make_link()
    else:
        def walk(*a, **k):
            why = real_walk(*a, **k)
            if why is None and not os.path.lexists(os.environ["RP_SEAM_LINK"]):
                make_link()
            return why
        mod.source_problem = walk
elif seam == "quiet":  # Task 8: a quiet PC. Every listing drops the rows of the user's other programs (named here, not taken
    # from the driver) unless their exe lies under RP_SEAM_ROOT (the checks' own decoys), and adds the rows of RP_SEAM_ROWS:
    # "<when>:<pid>:<image>" separated by ";", when = N (listing N only, not the one after the end), N+ (listing N and every
    # later one) or end (the listing after the end only)
    real_list = mod.list_processes
    real_left = mod.Run.leftovers
    top = os.path.normcase(os.path.abspath(os.environ["RP_SEAM_ROOT"])) + os.sep
    others = ("deadlock.exe", "rocketleague.exe", "chrome.exe")
    adds = [r.split(":") for r in os.environ.get("RP_SEAM_ROWS", "").split(";") if r]
    calls = [0]
    late = [False]
    def keep(row):
        return row[2].lower() not in others or os.path.normcase(mod.process_path(row[0])).startswith(top)
    def due(when, n):
        if when == "end":
            return late[0]
        if when.endswith("+"):
            return n >= int(when[:-1])
        return n == int(when) and not late[0]
    def listing():
        calls[0] += 1
        rows = [r for r in real_list() if keep(r)]
        return rows + [(int(pid), 4, image) for when, pid, image in adds if due(when, calls[0])]
    def leftovers(self):
        late[0] = True
        return real_left(self)
    mod.list_processes = listing
    mod.Run.leftovers = leftovers
elif seam == "direct":  # MW plan Task 6 (E1): the copies without the .cmd wrapper, so that the handle the driver holds is the
    # stand-in's own process (a suspended cmd.exe would leave its child running); each suspend_copy, resume_copy and end_copy
    # call is written down with its pid, in order; RP_SEAM_INTERRUPT: that call is made, then a Ctrl-C lands
    import subprocess
    def direct(args, **k):
        return subprocess.Popen([sys.executable, "-I", os.environ["RP_SEAM_FAKE"], *args[1:]], **k)
    mod.LAUNCH = direct
    def told(what, fn):
        def call(popen):
            with open(os.environ["RP_SEAM_PIDS"], "a") as f:
                f.write(f"{what} {popen.pid}" + chr(10))
            result = fn(popen)
            if what == os.environ.get("RP_SEAM_INTERRUPT"):
                raise KeyboardInterrupt
            return result
        return call
    for what in ("suspend_copy", "resume_copy", "end_copy"):
        if hasattr(mod, what):
            setattr(mod, what, told(what, getattr(mod, what)))
    if os.environ.get("RP_SEAM_SERVER_TOOL"):
        mod.SERVER_TOOL = os.environ["RP_SEAM_SERVER_TOOL"]
elif seam.startswith("foreign"):  # from listing N on, a dead_or_alive_4.exe the driver did not start runs (pid 999999)
    real_list = mod.list_processes
    first = int(seam[len("foreign"):])
    calls = [0]
    def listing():
        calls[0] += 1
        rows = real_list()
        return rows + [(999999, 4, "dead_or_alive_4.exe")] if calls[0] >= first else rows
    mod.list_processes = listing
sys.exit(mod.main(sys.argv[1:]))
"""


def test_rp_pair_exits(root):
    # point 2: the overall timeout, a refusal after copy 1 started, an exception, Ctrl-C, and (point 1) an interrupt between
    # creating a copy and recording it: every path ends every copy and the verdict file says what was left running
    code, out, runs = rp_run(root, "ot", "both wait game.log:never there 60\n", "--timeout", "4")
    v = rp_verdict(runs, "ot")
    check(code == 1 and "overall timeout" in rp_first(v), f"rp_pair overall timeout: exit {code}\n{v}\n{out}")
    check(rp_alive(rp_pids(runs, "ot")) == [] and len(rp_pids(runs, "ot")) == 4 and "processes at the end: none" in v,
          "rp_pair overall timeout: both copies ended")
    code, out, runs = rp_run(root, "lr", "both quit\n", "--mask-2", "0x8000000000000000")
    v = rp_verdict(runs, "lr")
    check(code == 2 and rp_first(v).startswith("verdict refused: ") and "copy 2" in rp_first(v) and "mask" in rp_first(v),
          f"rp_pair refusal after copy 1 started (Windows refuses copy 2's mask): exit {code}\n{v}\n{out}")
    pids = rp_pids(runs, "lr")
    check(len(pids) >= 2 and rp_alive(pids) == [] and "processes at the end: none" in v, f"rp_pair late refusal: copy 1 (and copy 2) ended: {pids}")
    check((rp_record(v) or ("",))[0] == "quiet pc: not required",
          f"rp_pair late refusal: the verdict file of a refusal after copy 1 started carries the two record lines: {rp_record(v)}\n{v}")
    seam = os.path.join(root, "seam_driver.py")
    with open(seam, "w") as f:
        f.write(RP_SEAM)
    # (each scenario first waits for the mute line, so the copies have started for certain: a copy ended before it printed
    # anything would make the verdict 'not judged: mute not shown' instead, and the check would depend on timing)
    for kind, scenario, needle in (("exception", "both wait game.log:audio_mute=true 10\nboth frames 10\nboth quit\n",
                                    "verdict failed: step 2 (line 2: both frames 10): driver error: RuntimeError: seam: the frame source failed"),
                                   ("interrupt", "both wait game.log:audio_mute=true 10\nboth wait game.log:never there 60\n",
                                    "verdict failed: step 2 (line 2: both wait game.log:never there 60): interrupted")):
        name = "s" + kind[:3]
        code, out, runs = rp_run(root, name, scenario, driver=seam, RP_SEAM=kind)
        v = rp_verdict(runs, name)
        check(code == 1 and rp_first(v).startswith(needle), f"rp_pair {kind}: exit 1, the verdict says so: exit {code}\n{v}\n{out}")
        pids = rp_pids(runs, name)
        check(len(pids) == 4 and rp_alive(pids) == [] and "processes at the end: none" in v, f"rp_pair {kind}: both copies ended: {pids}")
    pidfile = os.path.join(root, "seam_pids.txt")
    code, out, runs = rp_run(root, "sla", "both quit\n", driver=seam, RP_SEAM="launch", RP_SEAM_PIDS=pidfile)
    v = rp_verdict(runs, "sla")
    seam_pids = [int(x) for x in rp_text(pidfile).split()]
    check(code == 1 and "interrupted" in rp_first(v) and len(seam_pids) == 1, f"rp_pair launch then interrupt: exit {code}, pids {seam_pids}\n{v}\n{out}")
    time.sleep(0.5)  # the stand-in behind the .cmd may still be writing its report
    every = seam_pids + rp_pids(runs, "sla")
    check(rp_alive(every) == [] and "processes at the end: none" in v,
          f"rp_pair launch then interrupt: the copy the driver never got back was ended before the verdict: {every} alive {rp_alive(every)}\n{v}")
    # M9 (review of Task 3): the verdict says that copy was started and ended by the driver, not "not started"
    exit_line = rp_field(v, 1, "exit") or ""
    check(exit_line.startswith("started and ended by the driver") and str(seam_pids[0] if seam_pids else "none") in exit_line
          and "copy 1 was ended by the driver" in v,
          f"rp_pair launch then interrupt: copy 1's exit line says it was started and ended by the driver, naming pid {seam_pids}: {exit_line!r}\n{v}")
    # Task 11 fix round, B1: that copy's verdict also names its game log's files (the stand-in may or may not have
    # written game.log before it was ended, so either whole form; the line itself must be there)
    check(rp_field(v, 1, "game log") in ("0 files", "1 file, oldest first: game.log"),
          f"rp_pair launch then interrupt: copy 1 (started and ended by the driver) has its game-log line: "
          f"{rp_field(v, 1, 'game log')!r}\n{v}")
    # a game the driver did not start appears after the first listing: refused before copy 1 (listing 2) or before copy 2
    # (listing 3, a refusal after copy 1 started); the verdict names it and copy 1 is ended
    for name, seam_kind in (("sf2", "foreign2"), ("sf3", "foreign3")):
        code, out, runs = rp_run(root, name, "both quit\n", driver=seam, RP_SEAM=seam_kind)
        v = rp_verdict(runs, name)
        check(code == 2 and rp_first(v).startswith("verdict refused: dead_or_alive_4.exe pid 999999"),
              f"rp_pair {seam_kind}: refused naming the game and its pid: exit {code}\n{v}\n{out}")
        pids = rp_pids(runs, name)
        started = [n for n in (1, 2) if os.path.exists(os.path.join(runs, f"{name}_{n}", "pid.txt"))]
        check(started == ([] if seam_kind == "foreign2" else [1]) and rp_alive(pids) == [],
              f"rp_pair {seam_kind}: copies started {started}, all ended: {pids} alive {rp_alive(pids)}")
    # a game the driver did not start that appears only by the final listing fails an otherwise good run, and is named
    # (the seam adds it at the final listing itself: since M7 every wait lists the games, so a count of listings no longer
    # says which one is the last)
    code, out, runs = rp_run(root, "sf4", "both quit\n", driver=seam, RP_SEAM="foreignend")
    v = rp_verdict(runs, "sf4")
    check(code == 1 and rp_first(v).startswith("verdict failed: a dead_or_alive_4.exe the driver did not start ran at the end: pid 999999")
          and "dead_or_alive_4.exe pid 999999" in (next((l for l in v.splitlines() if l.startswith("processes at the end: ")), "")),
          f"rp_pair: a foreign game at the end fails the run and is listed: exit {code}\n{v}\n{out}")
    # point 2: a process of the run that outlives the ending fails an otherwise good run and is named in the verdict file;
    # the driver's own job still ends it when the driver exits
    code, out, runs = rp_run(root, "snt", "both quit\n", driver=seam, RP_SEAM="noterminate", FAKE_RP_CHILD="_1")
    v = rp_verdict(runs, "snt")
    child = rp_report(runs, "snt", 1).get("child", "")
    listing = next((l for l in v.splitlines() if l.startswith("processes at the end: ")), "")
    check(code == 1 and rp_first(v).startswith("verdict failed: still running after the end: ") and child.isdigit() and f"pid {child} " in listing,
          f"rp_pair: a leftover process fails the run and is named (child {child}): exit {code}\n{v}\n{out}")
    time.sleep(0.5)
    check(child.isdigit() and rp_alive([int(child)]) == [], f"rp_pair: the driver's job ended the leftover when the driver exited: {child}")
    code, out, runs = rp_run(root, "snm", "both quit\n", driver=seam, RP_SEAM="nomask")
    v = rp_verdict(runs, "snm")
    check(code == 1 and rp_first(v) == "verdict failed: copy 1's CPU mask was never read back" and rp_field(v, 1, "mask") == "not read",
          f"rp_pair: a mask that cannot be read back fails the run: exit {code}\n{v}\n{out}")
    # M1 (review of Task 3): an error in any phase of the ending (ending the copies, listing, judging, writing) becomes a
    # problem line; NAME_pair.txt is written on every path after a launch (the writing phase can only print its own error)
    for name, kind, scenario, needle in (("ser", "endraise", "both wait game.log:audio_mute=true 10\nboth frames 10\n", "seam: the copy could not be ended"),
                                         ("slr", "listraise", "both quit\n", "seam: the listing failed"),
                                         ("sjr", "judgeraise", "both quit\n", "seam: the judge failed"),
                                         ("sjf", "jobfail", "both quit\n", "seam: the job query failed")):
        code, out, runs = rp_run(root, name, scenario, driver=seam, RP_SEAM=kind)
        v = rp_verdict(runs, name)
        problems = [l for l in v.splitlines() if l.startswith("problem: failed: ") and needle in l]
        check(code == 1 and rp_first(v).startswith("verdict failed: ") and problems != [] and "verdict failed: " in out,
              f"rp_pair {kind}: exit 1, the verdict file is written and names the error as a problem: exit {code}\n{v}\n{out}")
        time.sleep(0.5)
        pids = rp_pids(runs, name)
        check(len(pids) == 4 and rp_alive(pids) == [], f"rp_pair {kind}: every copy is gone after the driver exits: {pids} alive {rp_alive(pids)}")
    v = rp_verdict(runs, "sjf")
    check("processes at the end: none" not in v, f"rp_pair jobfail: a failed job query is never read as 'nothing left'\n{v}")
    # A (fix round 2): a job query that fails while the copies still run: each copy is ended through its handle FIRST, the
    # failed query is a problem line of the ending, and no copy the driver holds a handle of is left running at the listing
    # (the stand-in behind each .cmd is a job member: it ends when the driver exits and its job closes)
    code, out, runs = rp_run(root, "sjr2", "both wait game.log:audio_mute=true 10\nboth frames 10\n", driver=seam, RP_SEAM="jobfail")
    v = rp_verdict(runs, "sjr2")
    listing = next((l for l in v.splitlines() if l.startswith("processes at the end: ")), "")
    held = [rp_text(os.path.join(runs, f"sjr2_{n}", "pid.txt")).strip() for n in (1, 2)]
    check(code == 1 and "still running after the last step" in v
          and any(l.startswith("problem: failed: ending the copies: the driver's job could not be queried") and "seam: the job query failed" in l
                  for l in v.splitlines())
          and not any(l.startswith("problem: failed: ending the copies: driver error") for l in v.splitlines()),
          f"rp_pair jobfail with running copies: the failed query is the ending's own problem line, not a driver error: exit {code}\n{v}\n{out}")
    check(all(h.isdigit() for h in held) and all((rp_field(v, n, "exit") or "").endswith("(ended by the driver)")
                                                and rp_field(v, n, "exit") != "None (ended by the driver)" for n in (1, 2))
          and not any(f"pid {h} " in listing for h in held),
          f"rp_pair jobfail with running copies: both copies were ended through their handles before the listing: {held}\n{listing}\n{v}")
    time.sleep(0.5)
    pids = rp_pids(runs, "sjr2")
    check(len(pids) == 4 and rp_alive(pids) == [], f"rp_pair jobfail with running copies: every process is gone after the driver exits: {pids} alive {rp_alive(pids)}")
    # B (fix round 2): during the run the processes are listed at most once a second (the 0.1 s poll still reads files and
    # requests), and still about once a second: a 4 s wait has its listings from tick at least 1 s apart, 3 or more of them
    listfile = os.path.join(root, "seam_listings.txt")
    t = time.monotonic()
    code, out, runs = rp_run(root, "scl", "1 wait game.log:never there 4\n", "--solo", driver=seam, RP_SEAM="countlist", RP_SEAM_PIDS=listfile)
    took = time.monotonic() - t
    rows = [l.split() for l in rp_text(listfile).splitlines() if len(l.split()) == 2]
    ticks = [float(s) for s, who in rows if who == "tick"]
    gaps = [b - a for a, b in zip(ticks, ticks[1:])]
    check(code == 1 and "timed out after 4 s" in rp_first(rp_verdict(runs, "scl")) and len(rows) >= 4
          and {"main", "launch", "leftovers"} <= {who for _, who in rows},
          f"rp_pair listing: the run and its listings were recorded (fixture precondition): exit {code}, {len(rows)} listings {rows[:12]}\n{out}")
    check(len(ticks) >= 3 and gaps != [] and min(gaps) >= 0.9 and len(ticks) <= took + 1,
          f"rp_pair listing: during a 4 s wait the poll lists the processes at most once a second, and at least 3 times: "
          f"{len(ticks)} listings in {took:.1f} s, gaps {[round(g, 2) for g in gaps[:12]]}")
    code, out, runs = rp_run(root, "swr", "both quit\n", driver=seam, RP_SEAM="writeraise")
    check(code == 1 and "verdict failed: " in out and "seam: the verdict file cannot be written" in out
          and not os.path.exists(os.path.join(runs, "swr_pair.txt")),
          f"rp_pair writeraise: exit 1, and the printed verdict names the write error: exit {code}\n{out}")
    # a second Ctrl-C while the copies are ended changes nothing: interrupts are ignored from the top of the final block
    code, out, runs = rp_run(root, "ssg", "both wait game.log:audio_mute=true 10\nboth frames 10\n", driver=seam, RP_SEAM="sigend")
    v = rp_verdict(runs, "ssg")
    check(code == 1 and rp_first(v).startswith("verdict failed: ") and "still running after the last step" in v
          and "interrupt" not in v.lower(), f"rp_pair sigend: the ending is not interrupted: exit {code}\n{v}\n{out}")
    pids = rp_pids(runs, "ssg")
    check(len(pids) == 4 and rp_alive(pids) == [] and "processes at the end: none" in v, f"rp_pair sigend: both copies ended: {pids}")
    # the Ctrl-Break handler turns a console break into the same interrupt
    import signal as sig
    mod = rp_mod()
    install = getattr(mod, "install_break_handler", None)
    if install is not None and hasattr(sig, "SIGBREAK"):
        old = sig.getsignal(sig.SIGBREAK)
        try:
            install()
            handler = sig.getsignal(sig.SIGBREAK)
            try:
                handler(sig.SIGBREAK, None)
                raised = False
            except KeyboardInterrupt:
                raised = True
            check(raised, "rp_pair install_break_handler: Ctrl-Break raises KeyboardInterrupt")
        finally:
            sig.signal(sig.SIGBREAK, old)
    else:
        check(False, "rp_pair install_break_handler exists")


def test_rp_pair_requests(root):
    # point 3: a request the copy never takes fails the step; the copy's own refusal of pad lines or of a shot fails it
    # (each scenario first waits for both mute lines: a step that fails within a fraction of a second could otherwise end
    # copy 2 before it printed its mute line, and "not judged: mute not shown" would outrank the step failure; the probe of
    # fix round 1 met that race once)
    mute = "both wait game.log:audio_mute=true 10\n"
    for name, scenario, env, needle in (("nt", mute + "1 shot\nboth quit\n", {"FAKE_RP_NEVER_TAKE": "_1"}, "np_shot.on was not taken"),
                                        ("sf", mute + "1 shot\nboth quit\n", {"FAKE_RP_SHOT_FAIL": "_1"}, "no guest output yet"),
                                        ("pe", mute + "1 pad bogus\nboth quit\n", {}, "unknown command 'bogus'")):
        code, out, runs = rp_run(root, name, scenario, "--take-timeout", "2", **env)
        v = rp_verdict(runs, name)
        check(code == 1 and rp_first(v).startswith("verdict failed: step 2 (line 2: 1 ") and needle in rp_first(v),
              f"rp_pair request {name}: step 2 fails with {needle!r}: exit {code}\n{v}\n{out}")
        check(rp_alive(rp_pids(runs, name)) == [], f"rp_pair request {name}: both copies ended")
    mod = rp_mod()
    hand = getattr(mod, "hand_over", None)
    out_dir = os.path.join(root, "req")
    os.makedirs(out_dir)
    with open(os.path.join(out_dir, "np_shot.on"), "w") as f:
        f.write("OLD")
    try:
        hand(out_dir, "np_shot.on", "shot\n", 0.5, lambda: time.sleep(0.05))
        refused = None
    except Exception as e:
        refused = e
    check(refused is not None and type(refused).__name__ == "StepFailure" and "not taken" in str(refused),
          f"rp_pair hand_over: a request the copy has not taken is not replaced: {refused!r}")
    check(rp_text(os.path.join(out_dir, "np_shot.on")) == "OLD", "rp_pair hand_over: the untaken request keeps its text")
    try:
        hand(out_dir, "np_pad.on", "60 -\n4 A\n", 0.5, lambda: time.sleep(0.05))
        ok = True
    except Exception as e:
        ok = repr(e)
    check(ok is True and rp_text(os.path.join(out_dir, "np_pad.on")) == "60 -\n4 A\n" and sorted(os.listdir(out_dir)) == ["np_pad.on", "np_shot.on"],
          f"rp_pair hand_over: the request is written whole, no temp file left: {ok} {sorted(os.listdir(out_dir))}")
    # M2 (review of Task 3): the request's own name is created only by the rename of a finished sibling temp file: the file
    # is never opened under its own name, and at the rename the temp file already holds the whole text and the name is free
    target = os.path.join(out_dir, "np_ctl.on")
    opened, renamed = [], []
    real_rename = os.rename

    def spy_open(path, mode="r", *a, **k):
        opened.append((os.path.normcase(os.path.abspath(path)), mode))
        return open(path, mode, *a, **k)

    def spy_rename(src, dst, *a, **k):
        renamed.append((os.path.normcase(os.path.dirname(os.path.abspath(src))), os.path.normcase(os.path.abspath(dst)),
                        os.path.exists(dst), rp_text(src)))
        return real_rename(src, dst, *a, **k)
    result = None
    if hand is not None:
        mod.open = spy_open
        os.rename = spy_rename
        try:
            hand(out_dir, "np_ctl.on", "quit\n", 0.5, lambda: time.sleep(0.05))
            result = True
        except Exception as e:
            result = repr(e)
        finally:
            os.rename = real_rename
            del mod.open
    on_target = [m for p, m in opened if p == os.path.normcase(target)]
    check(result is True and on_target == [] and len(opened) >= 1, f"rp_pair hand_over: the request's own name is never opened: {result} {opened}")
    check(renamed == [(os.path.normcase(out_dir), os.path.normcase(target), False, "quit\n")] and rp_text(target) == "quit\n",
          f"rp_pair hand_over: one rename of a whole sibling temp file onto a free name: {renamed}")


def test_rp_pair_positions(root):
    # R15 and point 4: the first wait on a file reads it from the start; each later wait reads only after the line its
    # previous successful wait matched (a repeated line can be waited for twice, a line already passed cannot);
    # `frames n` counts the copy's own frames (digest.d4d); R9: --solo runs copy 1 only and `both` means copy 1
    scenario = ("1 frames 90\n"
                "1 wait game.log:audio_mute=true 5\n"
                "1 wait game.log:\\[doa4\\]\\[Prof\\] 10\n"
                "1 wait game.log:\\[doa4\\]\\[Prof\\] 10\n"
                "both shot\n"
                "both quit\n")
    code, out, runs = rp_run(root, "po", scenario, "--solo")
    v = rp_verdict(runs, "po")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair positions: exit 0, ok: exit {code}\n{v}\n{out}")
    steps = rp_steps(v)
    lines = [int(m.group(1)) for m in (re.search(r"matched game\.log line (\d+)", s) for s in steps) if m]
    check(len(lines) == 3 and lines[0] < lines[1] < lines[2], f"rp_pair positions: mute, then two different Prof lines: {lines}\n{v}")
    fr = [re.search(r"frame (-?\d+) -> (\d+) \(digest\.d4d\)", s) for s in steps]
    fr = [m for m in fr if m]
    check(len(fr) == 1 and int(fr[0].group(2)) - int(fr[0].group(1)) >= 90, f"rp_pair frames: the frame source advanced by 90 or more: {[m.group(0) for m in fr]}")
    check(not os.path.exists(os.path.join(runs, "po_2")) and rp_field(v, 2, "exit") is None and rp_field(v, 1, "exit") == "0",
          "rp_pair --solo: copy 2 never existed, `both` meant copy 1")
    shots = os.path.join(runs, "po_1", "out", "shots")
    check(os.path.isdir(shots) and len(os.listdir(shots)) == 1, "rp_pair --solo: `both shot` reached copy 1")
    code, out, runs = rp_run(root, "pb", f"1 wait game.log:\\[doa4\\]\\[Prof\\] 10\n1 wait game.log:{RP_TITLE} 2\n1 quit\n", "--solo")
    v = rp_verdict(runs, "pb")
    check(code == 1 and rp_first(v).startswith("verdict failed: step 2 (line 2: 1 wait") and "timed out" in rp_first(v),
          f"rp_pair positions: the title line (frame 20) lies before the Prof line (frame 60), so the second wait times out: exit {code}\n{v}")
    code, out, runs = rp_run(root, "pc", "1 wait out/live_calls.log:NetDll_XNetStartup 5\n1 wait out/rp_fight_hash.txt:^h 1 \\d+ 5\n1 quit\n",
                             "--solo", "--rp", "log", FAKE_RP_HASH="_1")
    v = rp_verdict(runs, "pc")
    check(code == 0 and rp_first(v) == "verdict ok" and rp_field(v, 1, "socket") is None,
          f"rp_pair waits on live_calls.log and rp_fight_hash.txt; --rp log needs no socket line: exit {code}\n{v}\n{out}")


def test_rp_pair_shorter_file(root):
    # M8 (review of Task 3): a read position past the end of a file that became shorter (rewritten) reads again from the
    # file's start, and a wait's line count starts again with it
    mod = rp_mod()
    rl = getattr(mod, "read_lines", None)
    path = os.path.join(root, "w.txt")
    with open(path, "wb") as f:
        f.write(b"aaa\nbbb\nccc\n")
    first = rl(path, 0) if rl else []
    end = first[-1][0] if first else None
    with open(path, "wb") as f:
        f.write(b"x\n")
    again = rl(path, end) if rl and end is not None else None
    check(end == 12 and again == [(2, "x")], f"rp_pair read_lines: past the end of a shorter file, from its start: {first} then {again}")
    with open(path, "ab") as f:
        f.write(b"y\nzz")
    check(rl is not None and rl(path, 2) == [(4, "y")], "rp_pair read_lines: an appended file reads on from the position (a partial line waits)")
    # through a wait: the first wait leaves its position after line 3 of game.log; the log is rewritten with one line; the
    # next wait finds that line as line 1 (without the reset it would time out)
    parse = getattr(mod, "parse_scenario", None)
    run_cls = getattr(mod, "Run", None)
    got = None
    if parse is not None and run_cls is not None:
        steps, errors = parse("1 wait game.log:^ccc$ 2\n1 wait game.log:^x$ 2\n", True)
        run = run_cls(rp_ns(root), steps)
        c = run.copies[0]
        os.makedirs(c.run)
        with open(os.path.join(c.run, "game.log"), "wb") as f:
            f.write(b"aaa\nbbb\nccc\n")
        run.deadline = time.monotonic() + 20
        try:
            run.do_wait(1, steps[0])
            with open(os.path.join(c.run, "game.log"), "wb") as f:
                f.write(b"x\n")
            run.do_wait(2, steps[1])
            got = run.step_lines
        except Exception as e:
            got = f"raised {e!r}"
    check(isinstance(got, list) and len(got) == 2 and "matched game.log line 3 " in got[0] and "matched game.log line 1 " in got[1],
          f"rp_pair do_wait: after a rewrite the next wait reads the file from its start: {got}")


def rp_log_folder(root, name, files):
    """A folder under the test's temp folder holding `files` ({name: text}; a value None makes a folder of that name)."""
    folder = os.path.join(root, name)
    os.makedirs(folder)
    for n, text in files.items():
        if text is None:
            os.makedirs(os.path.join(folder, n))
        else:
            with open(os.path.join(folder, n), "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
    return folder


def test_rp_pair_game_logs(root):
    # Task 11 round 2 (R142 (5)): the game's log rolls over at its size limit (the SDK's rotating sink, spdlog
    # rotating_file_sink: game.log becomes game.1.log and each game.<N>.log becomes game.<N+1>.log, so the HIGHEST number is
    # the oldest); the driver reads all of a copy's log files, oldest first, as one list of lines
    mod = rp_mod()
    files = getattr(mod, "game_log_files", None)
    lines = getattr(mod, "game_log_lines", None)
    check(files is not None and lines is not None, "rp_pair: game_log_files and game_log_lines exist")
    if files is None or lines is None:
        return

    def both(folder):
        try:
            return files(folder), lines(folder)
        except Exception as e:  # reported by the check that reads the result
            return f"raised {e!r}", None
    one = rp_log_folder(root, "one", {"game.log": "a\nb\n"})
    check(both(one) == (["game.log"], (["game.log"], ["a", "b"])), f"rp_pair game logs: one file: {both(one)}")
    two = rp_log_folder(root, "two", {"game.log": "c\n", "game.1.log": "a\nb\n"})
    check(both(two) == (["game.1.log", "game.log"], (["game.1.log", "game.log"], ["a", "b", "c"])),
          f"rp_pair game logs: game.1.log is older than game.log: {both(two)}")
    # 2 and 10 sort wrongly as text (game.1, game.10, game.2); the contents read a b c d e only in the right order
    many = rp_log_folder(root, "many", {"game.log": "e\n", "game.1.log": "d\n", "game.2.log": "c\n", "game.10.log": "a\nb\n"})
    want = ["game.10.log", "game.2.log", "game.1.log", "game.log"]
    check(both(many) == (want, (want, ["a", "b", "c", "d", "e"])), f"rp_pair game logs: by number, highest first: {both(many)}")
    # names of a similar shape that the rotating sink never writes, and a folder with a rolled log's name: not read
    similar = rp_log_folder(root, "similar", {"game.log": "z\n", "game.1.log": "y\n", "game.log.bak": "x\n", "game.01.log": "x\n",
                                               "game.0.log": "x\n", "game.x.log": "x\n", "game.1.txt": "x\n", "game1.log": "x\n",
                                               "Xgame.2.log": "x\n", "game.2.log.tmp": "x\n", "game.3.log": None})
    check(both(similar) == (["game.1.log", "game.log"], (["game.1.log", "game.log"], ["y", "z"])),
          f"rp_pair game logs: only game.log and game.<N>.log files (N from 1, no leading zero): {both(similar)}")
    # a rolled file with no game.log beside it (the copy wrote no line after the roll) is still read
    only_rolled = rp_log_folder(root, "only_rolled", {"game.1.log": "a\n"})
    check(both(only_rolled) == (["game.1.log"], (["game.1.log"], ["a"])), f"rp_pair game logs: a rolled file alone: {both(only_rolled)}")
    none = rp_log_folder(root, "none", {"stdout.txt": "x\n"})
    check(both(none) == ([], ([], [])), f"rp_pair game logs: none at all: {both(none)}")
    check(both(os.path.join(root, "missing")) == ([], ([], [])), f"rp_pair game logs: a folder that is not there: {both(os.path.join(root, 'missing'))}")


def test_rp_pair_rolled_log(root):
    # Task 11 round 2: a copy whose log rolled over during the run (its start-up lines only in game.1.log) is judged from all
    # its files (before the repair: "not judged: mute not shown"); the verdict file names the files read, in order. The
    # test rolls each copy's log as the SDK's sink does (a rename; the stand-in opens the log for each line, so its next
    # line starts a new game.log), once the copy's title line is there and while the scenario's frames run.
    cmd, env, runs = rp_cmd(root, "roll", "both frames 600\nboth quit\n", "--rp", "on", "--diag")
    p = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, creationflags=RP_NO_WINDOW)
    rolled, end = set(), time.monotonic() + 60
    while len(rolled) < 2 and time.monotonic() < end and p.poll() is None:
        for n in (1, 2):
            log = os.path.join(runs, f"roll_{n}", "game.log")
            if n not in rolled and "PRESS START on screen" in rp_text(log):
                try:
                    os.rename(log, os.path.join(runs, f"roll_{n}", "game.1.log"))
                    rolled.add(n)
                except OSError:  # the stand-in has the file open for a line: the next pass
                    pass
        time.sleep(0.01)
    try:
        out, _ = p.communicate(timeout=180)
    except subprocess.TimeoutExpired:
        p.kill()
        out = "the driver did not return within 180 s"
    v = rp_verdict(runs, "roll")
    for n in (1, 2):
        old = rp_text(os.path.join(runs, f"roll_{n}", "game.1.log"))
        new = rp_text(os.path.join(runs, f"roll_{n}", "game.log"))
        # fixture: the start-up lines (mute, switch, mode, socket, diagnostics, the self-test) are in the rolled file only,
        # and the copy wrote on into a new game.log
        check(n in rolled and "audio_mute=true" in old and "dot products: canonical NaN on" in old and "diagnostics on" in old
              and "audio_mute" not in new and "dot products" not in new and "quit at frame" in new,
              f"rp_pair rolled log: copy {n}'s start-up lines are only in game.1.log (fixture): rolled {sorted(rolled)}, "
              f"game.log starts {new[:200]!r}")
        check(rp_field(v, n, "game log") == "2 files, oldest first: game.1.log, game.log",
              f"rp_pair rolled log: copy {n}'s verdict line names both files in order: {rp_field(v, n, 'game log')!r}")
        check(rp_field(v, n, "mute") == "[doa4][RP] audio_mute=true" and (rp_field(v, n, "judge") or "").startswith("ok "),
              f"rp_pair rolled log: copy {n}'s mute line and np_run's judge (the self-test line) come from game.1.log: "
              f"{rp_field(v, n, 'mute')!r} {rp_field(v, n, 'judge')!r}")
    check(p.returncode == 0 and rp_first(v) == "verdict ok", f"rp_pair rolled log: the run is judged ok: exit {p.returncode}\n{v}\n{out}")
    # one file: the run ends as before, and its verdict file has the line too; each copy is started with the log limit
    code, out, runs = rp_run(root, "unrolled", "both quit\n", "--rp", "on")
    v = rp_verdict(runs, "unrolled")
    check(code == 0 and rp_first(v) == "verdict ok", f"rp_pair one log file: ok as before: exit {code}\n{v}\n{out}")
    for n in (1, 2):
        check(rp_field(v, n, "game log") == "1 file, oldest first: game.log",
              f"rp_pair one log file: copy {n}'s verdict line: {rp_field(v, n, 'game log')!r}")
        args = rp_report(runs, "unrolled", n).get("args", "").split("|")
        check("--log_max_file_size_mb=64" in args, f"rp_pair log limit: copy {n} received --log_max_file_size_mb=64: {args}")
        first = rp_text(os.path.join(runs, f"unrolled_{n}", "command.txt")).split("\n")[0].split(" ")
        check("--log_max_file_size_mb=64" in first, f"rp_pair log limit: copy {n}'s command.txt names it: {first}")


def test_rp_pair_scenario(root):
    mod = rp_mod()
    parse = getattr(mod, "parse_scenario", None)

    def run(text, solo=False):
        if parse is None:
            return None, ["rp_pair.parse_scenario is missing"]
        try:
            return parse(text, solo)
        except Exception as e:
            return None, [f"raised {e!r}"]
    steps, errors = run("1 pad 60 -; 4 A\n\n# a note\n2 wait game.log:a b: c 12\nboth shot\nboth frames 30\n1 quit\n")
    check(errors == [] and steps is not None and [s.line for s in steps] == [1, 4, 5, 6, 7], f"rp_pair scenario: five steps on their lines: {errors}")
    if steps and len(steps) == 5:
        check(steps[0].copies == (1,) and steps[0].verb == "pad" and steps[0].pad_text == "60 -\n4 A\n", f"rp_pair scenario: pad {steps[0].pad_text!r}")
        check(steps[1].copies == (2,) and steps[1].file == "game.log" and steps[1].regex.pattern == "a b: c" and steps[1].seconds == 12,
              f"rp_pair scenario: wait file, regex with spaces and a colon, seconds: {steps[1].file} {steps[1].regex.pattern!r} {steps[1].seconds}")
        check(steps[2].copies == (1, 2) and steps[3].frames == 30 and steps[4].verb == "quit", "rp_pair scenario: both, frames, quit")
    steps, errors = run("both shot\n", solo=True)
    check(errors == [] and steps and steps[0].copies == (1,), "rp_pair scenario: under --solo `both` is copy 1")
    bad = [("1 shot\n1 jump\n", 2, "unknown"), ("3 shot\n", 1, "copy"), ("x shot\n", 1, "copy"), ("shot\n", 1, "copy"),
           ("1 frames\n", 1, "frames"), ("1 frames 0\n", 1, "frames"), ("1 frames x\n", 1, "frames"),
           ("1 wait game.log:abc\n", 1, "seconds"), ("1 wait 10\n", 1, "wait"), ("1 wait np_log.txt:abc 10\n", 1, "np_log.txt"),
           ("1 wait game.log:( 10\n", 1, "regex"), ("1 wait game.log: 10\n", 1, "regex"), ("1 wait game.log:x 0\n", 1, "seconds"),
           ("1 pad\n", 1, "pad"), ("1 pad ;\n", 1, "pad"), ("1 shot now\n", 1, "shot"), ("1 quit now\n", 1, "quit"), ("1\n", 1, "verb")]
    for text, line, word in bad:
        steps, errors = run(text)
        check(any(e.startswith(f"line {line}: ") for e in errors) and word in " ".join(errors),
              f"rp_pair scenario: {text.strip()!r} is refused at line {line} naming {word!r}: {errors}")
    steps, errors = run("1 shot\n2 shot\n", solo=True)
    check(any(e.startswith("line 2: ") for e in errors), f"rp_pair scenario: a copy 2 step under --solo is refused at its line: {errors}")
    steps, errors = run("# nothing\n\n")
    check(errors != [], f"rp_pair scenario: a scenario without a step is refused: {errors}")


def test_rp_pair_frame_source(root):
    # point 4: the copy's frame is the frame number of the last whole row of out/digest.d4d (np_session.cpp WriteRows)
    mod = rp_mod()
    sf = getattr(mod, "session_frame", None)
    out = os.path.join(root, "fs")
    os.makedirs(out)
    path = os.path.join(out, "digest.d4d")
    regions = [("game_obj", 0x8320D110, 0x63B0), ("frame_ctr", 0x831013E4, 4)]
    head = b"D4NPDIG1" + struct.pack("<II", 1, len(regions)) + b"".join(
        struct.pack("<II", a, l) + n.encode().ljust(24, bytes(1)) for n, a, l in regions)

    def row(f):
        return struct.pack("<II", f, 0) + struct.pack("<2Q", f + 1, f + 2)

    def frame_of(data):
        with open(path, "wb") as f:
            f.write(data)
        try:
            return sf(out) if sf else "missing"
        except Exception as e:
            return f"raised {e!r}"
    check(sf is not None and sf(out) is None, "rp_pair session_frame: no digest yet is None")
    check(frame_of(head[:20]) is None and frame_of(head) is None, "rp_pair session_frame: a header (or part of one) and no row is None")
    check(frame_of(head + row(0) + row(1) + row(2) + row(3)[:13]) == 2, "rp_pair session_frame: the last WHOLE row counts")
    check(frame_of(head + row(500) + row(501)) == 501, "rp_pair session_frame: the row's own frame number, not the row count")


def test_rp_pair_decide(root):
    # point 7: one decision from one list of problems; exit 0 only for ok, 2 for a refusal
    mod = rp_mod()
    decide = getattr(mod, "decide", None)
    check(decide is not None and decide([]) == ("verdict ok", 0), "rp_pair decide: no problem is ok")
    if decide is None:
        return
    for kind, code in (("refused", 2), ("not judged", 1), ("failed", 1)):
        check(decide([(kind, "x")]) == (f"verdict {kind}: x", code), f"rp_pair decide: one {kind} problem: {decide([(kind, 'x')])}")
    check(decide([("failed", "a"), ("not judged", "b"), ("not judged", "c")]) == ("verdict not judged: b", 1), "rp_pair decide: not judged before failed, first of its kind")
    check(decide([("failed", "a"), ("not judged", "b"), ("refused", "r")]) == ("verdict refused: r", 2), "rp_pair decide: refused first")


def test_rp_pair_helpers_hidden(root):
    # point 6 and I1 (review of Task 3): the ending starts no helper process at all (so none can open a window) and walks no
    # tree by parent pid: a running copy is ended through the process handle the driver holds, every other process only
    # through the driver's job (end_member). All in this process with stand-ins: no real process is ended here.
    mod = rp_mod()
    calls = []

    class Shim:
        def __getattr__(self, name):
            return getattr(subprocess, name)

        def run(self, cmd, **kw):
            calls.append((cmd, kw))
            return subprocess.CompletedProcess(cmd, 0, "", "")

        def Popen(self, cmd, **kw):  # noqa: N802
            calls.append((cmd, kw))
            raise OSError("the shim starts nothing")

    class Handle:  # a copy's process handle, running until it is killed
        pid = 4242424

        def __init__(self):
            self.killed = 0
            self.code = None

        def poll(self):
            return self.code

        def kill(self):
            self.killed += 1
            self.code = 1

        def wait(self, timeout=None):
            return self.code

    class Job:  # the driver's job: one member that is not a copy, until end_member ends it
        def __init__(self):
            self.left = [5151512]
            self.ended = []

        def members(self):
            return list(self.left)

        def end_member(self, pid):
            self.ended.append(pid)
            self.left = [p for p in self.left if p != pid]
            return True
    result = None
    run_cls = getattr(mod, "Run", None)
    if run_cls is not None:
        real = mod.subprocess
        unsafe = getattr(mod, "terminate_pid", None)
        mod.subprocess = Shim()
        if unsafe is not None:
            mod.terminate_pid = lambda pid: calls.append((["terminate_pid", pid], {}))  # (the code before the fix ends by pid)
        try:
            run = run_cls(rp_ns(root), [])
            c = run.copies[0]
            c.popen = Handle()
            run.job = Job()
            run.end_all()
            result = (c.popen.killed, c.ended_by_driver, run.job.ended)
        except Exception as e:
            result = f"raised {e!r}"
        finally:
            mod.subprocess = real
            if unsafe is not None:
                mod.terminate_pid = unsafe
    check(calls == [], f"rp_pair end_all starts no helper process and ends nothing by pid alone: {calls}")
    check(result == (1, True, [5151512]), f"rp_pair end_all: the copy is ended by its handle (kill once), the other job member "
          f"through the job: (kills, ended_by_driver, members ended) = {result}")
    src = rp_text(os.path.join(TOOLS, "rp_pair.py"))
    check(src != "" and "taskkill" not in src.lower() and mod is not None and not hasattr(mod, "end_tree"),
          "rp_pair: no taskkill and no tree ending (end_tree) left in the driver")


def test_rp_pair_end_order(root):
    # A and D (fix round 2), in this process with stand-ins (no real process is ended here):
    # A: end_all ends the copies through their handles BEFORE it asks the job anything; a job query that fails is a problem
    #    line, never an exception that leaves a copy running.
    # D: the label of an interrupted launch names only new job members whose parent is the driver: a child of copy 1 that
    #    appeared while copy 2 was being launched is not named as copy 2; with no such member the line says the launch began
    #    and no process of it was found, never "not started".
    mod = rp_mod()
    run_cls = getattr(mod, "Run", None)
    me = os.getpid()

    class Handle:  # a copy's process handle, running until it is killed
        def __init__(self, pid):
            self.pid = pid
            self.killed = 0
            self.code = None

        def poll(self):
            return self.code

        def kill(self):
            self.killed += 1
            self.code = 1

        def wait(self, timeout=None):
            return self.code

    class BrokenJob:  # the driver's job, whose every query fails
        asked = 0

        def members(self):
            BrokenJob.asked += 1
            raise OSError("stand-in: the job query failed")

        def end_member(self, pid):
            return False

    class Job:  # the driver's job with a fixed set of members, until end_member ends them
        def __init__(self, pids):
            self.left = list(pids)
            self.ended = []

        def members(self):
            return list(self.left)

        def end_member(self, pid):
            self.ended.append(pid)
            self.left = [p for p in self.left if p != pid]
            return True

    def make_run(**over):
        run = run_cls(rp_ns(root, **over), [])
        run.copies[0].popen = Handle(4242424)
        return run
    # A: a failed query while copy 1 still runs
    result = None
    if run_cls is not None:
        try:
            run = make_run()
            run.job = BrokenJob()
            try:
                run.end_all()
                raised = None
            except Exception as e:
                raised = repr(e)
            result = (raised, run.copies[0].popen.killed, run.copies[0].ended_by_driver,
                      [t for k, t in run.problems if k == "failed" and "could not be queried" in t and "stand-in: the job query failed" in t] != [])
        except Exception as e:
            result = f"raised {e!r}"
    check(result == (None, 1, True, True), f"rp_pair end_all: a failed job query raises nothing, the running copy is killed once "
          f"through its handle and the query is a failed problem: (raised, kills, ended_by_driver, problem) = {result}")
    # K (fix round 3, M2): ending copy 1 through its handle raises; copy 2 is still ended through its handle, the job's
    # members are still ended, and the failure is one problem line naming copy 1
    class RefusingHandle(Handle):
        def kill(self):
            self.killed += 1
            raise OSError("stand-in: the handle refused the kill")
    result = None
    if run_cls is not None:
        try:
            run = make_run(solo=False)
            run.copies[0].popen = RefusingHandle(4242424)
            run.copies[1].popen = Handle(4343434)
            run.job = Job([5151512])
            try:
                run.end_all()
                raised = None
            except Exception as e:
                raised = repr(e)
            named = [t for k, t in run.problems if k == "failed" and "copy 1" in t and "stand-in: the handle refused the kill" in t]
            result = (raised, run.copies[0].popen.killed, run.copies[1].popen.killed, run.job.ended, len(named), len(run.problems))
        except Exception as e:
            result = f"raised {e!r}"
    check(result == (None, 1, 1, [5151512], 1, 1), f"rp_pair end_all: a copy whose handle ending raises does not stop the ending: "
          f"copy 2 killed through its handle, the job's member ended, one problem naming copy 1: "
          f"(raised, kills 1, kills 2, members ended, problems naming copy 1, problems) = {result}")
    # D: two copies; copy 1 (pid 4242424) runs; its child 5252525 appeared during copy 2's launch; copy 2's own process 6262626
    # (parent: the driver) was created but its handle never recorded
    real_list = getattr(mod, "list_processes", None)
    empty_run = rp_log_folder(root, "eo_run_empty", {})
    rolled_run = rp_log_folder(root, "eo_run_rolled", {"game.log": "b\n", "game.1.log": "a\n"})
    log_lines = {}
    rows = [(4242424, me, "fake_rp_game.cmd"), (5252525, 4242424, "python.exe"), (6262626, me, "fake_rp_game.cmd"), (me, 1, "python.exe")]
    labels = None
    if run_cls is not None and real_list is not None:
        mod.list_processes = lambda: list(rows)
        try:
            run = make_run(solo=False)
            c2 = run.copies[1]
            c2.launch_before = {4242424}
            run.job = Job([4242424, 5252525, 6262626])
            run.end_all()
            c2.run = empty_run  # Task 11 fix round, B1: a run folder with no game log
            judged = "\n".join(run.judge_copy(c2))
            labels = (c2.unrecorded, rp_field(judged, 2, "exit"))
            log_lines["ended"] = rp_field(judged, 2, "game log")
        except Exception as e:
            labels = f"raised {e!r}"
        finally:
            mod.list_processes = real_list
    check(isinstance(labels, tuple) and labels[0] == [6262626] and "pid 6262626" in (labels[1] or "") and "5252525" not in (labels[1] or ""),
          f"rp_pair interrupted launch: copy 2's label names its own process 6262626 (parent: the driver), NOT copy 1's child 5252525: {labels}")
    # D: copy 2's launch began, but no new member with the driver as parent exists at the end (it ended before the ending)
    labels = None
    if run_cls is not None and real_list is not None:
        mod.list_processes = lambda: [r for r in rows if r[0] != 6262626]
        try:
            run = make_run(solo=False)
            c2 = run.copies[1]
            c2.launch_before = {4242424}
            run.job = Job([4242424, 5252525])
            run.end_all()
            c2.run = rolled_run  # Task 11 fix round, B1: a run folder whose game log rolled once
            judged = "\n".join(run.judge_copy(c2))
            labels = (c2.unrecorded, rp_field(judged, 2, "exit"))
            log_lines["unknown"] = rp_field(judged, 2, "game log")
        except Exception as e:
            labels = f"raised {e!r}"
        finally:
            mod.list_processes = real_list
    check(isinstance(labels, tuple) and labels[0] == [] and (labels[1] or "").startswith("unknown (its launch began")
          and "5252525" not in (labels[1] or ""),
          f"rp_pair interrupted launch: a launch whose process is gone by the end reads 'unknown (its launch began...', NOT 'not started': {labels}")
    # Task 11 fix round, B1 (R147 (2), R149 (1)): both early paths of judge_copy carry the copy's game-log line, the same
    # line as a judged copy's: the whole "0 files" form for a folder with none, and the files oldest first otherwise
    check(log_lines == {"ended": "0 files", "unknown": "2 files, oldest first: game.1.log, game.log"},
          f"rp_pair interrupted launch: the started-and-ended and the unknown copy each have their game-log line: {log_lines}")


def test_rp_pair_end_steps(root):
    # R (fix round 4, M-c): no exception raised by one step of end_all skips another step. In this process with stand-ins
    # (no real process is ended here): each case makes ONE step raise an exception that is not an OSError and asks that the
    # steps after it still ran, that end_all itself raised nothing, and that the failure is a problem line of the ending.
    # The steps: per copy poll and kill; the job query; the look for an interrupted launch; per member its ending; the job
    # query again; per copy wait, the exit code and closing stdout.txt.
    mod = rp_mod()
    run_cls = getattr(mod, "Run", None)

    class Handle:  # a copy's process handle, running until it is killed; `bad` names the call that raises
        def __init__(self, pid, bad=None):
            self.pid, self.bad, self.killed, self.code, self.waited = pid, bad, 0, None, 0

        def poll(self):
            if self.bad == "poll" or (self.bad == "poll after the kill" and self.killed):
                raise RuntimeError("stand-in: the handle refused the poll")
            return self.code

        def kill(self):
            self.killed += 1
            self.code = 1

        def wait(self, timeout=None):
            self.waited += 1
            if self.bad == "wait":
                raise RuntimeError("stand-in: the handle refused the wait")
            return self.code

    class Out:  # a copy's stdout.txt
        def __init__(self, bad=False):
            self.bad, self.closed = bad, 0

        def close(self):
            self.closed += 1
            if self.bad:
                raise RuntimeError("stand-in: stdout.txt refused the close")

    class Job:  # the driver's job: its members until end_member ends them; bad_query (True: every query, "again": every
        # query after the first) and bad_pid name what raises
        def __init__(self, pids, bad_query=False, bad_pid=None):
            self.left, self.ended, self.bad_query, self.bad_pid, self.asked = list(pids), [], bad_query, bad_pid, 0

        def members(self):
            self.asked += 1
            if self.bad_query is True or (self.bad_query == "again" and self.asked > 1):
                raise RuntimeError("stand-in: the job query failed")
            return list(self.left)

        def end_member(self, pid):
            if pid == self.bad_pid:
                raise RuntimeError("stand-in: the member refused its ending")
            self.ended.append(pid)
            self.left = [p for p in self.left if p != pid]
            return True

    def ending(bad1=None, out1_bad=False, job=None, pending2=False, bad_listing=False):
        """end_all on a pair whose copy 1 misbehaves as told: what happened, as a dict (or 'raised ...' for a harness error).
        pending2: copy 2's launch began and its handle was never recorded (the look for it lists the processes)."""
        if run_cls is None:
            return "missing"
        real_list, real_wait = mod.list_processes, mod.END_WAIT_S
        try:
            run = run_cls(rp_ns(root, solo=False), [])
            c1, c2 = run.copies
            c1.popen, c1.stdout = Handle(4242424, bad1), Out(out1_bad)
            if pending2:
                c2.launch_before = set()
            else:
                c2.popen = Handle(4343434)
            c2.stdout = Out()
            run.job = job if job is not None else Job([5151512])
            mod.END_WAIT_S = 0.4
            if bad_listing:
                def listing():
                    raise RuntimeError("stand-in: the listing failed")
                mod.list_processes = listing
            try:
                run.end_all()
                raised = None
            except BaseException as e:
                raised = repr(e)
            texts = [t for k, t in run.problems]
            return {"raised": raised, "kills": (c1.popen.killed, c2.popen.killed if c2.popen else None), "ended": run.job.ended,
                    "closed": (c1.stdout.closed, c2.stdout.closed), "exits": (c1.exit, c2.exit),
                    "waited": (c1.popen.waited, c2.popen.waited if c2.popen else None), "problems": texts,
                    "all failed": all(k == "failed" and t.startswith("ending the copies: ") for k, t in run.problems)}
        except Exception as e:
            return f"raised {e!r}"
        finally:
            mod.list_processes, mod.END_WAIT_S = real_list, real_wait

    def named(got, needle):
        return [t for t in got["problems"] if needle in t] if isinstance(got, dict) else []

    def ran(got, **want):
        return isinstance(got, dict) and got["raised"] is None and got["all failed"] and all(got[k] == v for k, v in want.items())
    # copy 1's poll raises (it cannot even say whether it runs): copy 2 is still killed, the job's member still ended, both
    # stdout files closed; two problem lines name copy 1 (the poll before the kill, the exit code after the wait)
    got = ending(bad1="poll")
    check(ran(got, kills=(0, 1), ended=[5151512], closed=(1, 1), exits=(None, 1))
          and len(named(got, "copy 1")) == len(named(got, "stand-in: the handle refused the poll")) == len(got["problems"]) == 2,
          f"rp_pair end_all: a copy whose poll raises does not stop the ending (copy 2 killed, the member ended, both stdout "
          f"files closed, two problems naming copy 1): {got}")
    # the job query raises something that is not an OSError: a problem line, both copies killed first, waited for and closed
    got = ending(job=Job([5151512], bad_query=True))
    check(ran(got, kills=(1, 1), closed=(1, 1), exits=(1, 1), waited=(1, 1))
          and len(named(got, "could not be queried")) == len(named(got, "stand-in: the job query failed")) == len(got["problems"]) == 1,
          f"rp_pair end_all: a job query that raises anything is a problem line, never an exception that cuts the ending short: {got}")
    # the job query raises only when it is asked again, after the members were ended: a problem line of its own, the member
    # ended before it stays ended, and the copies are still waited for, read and closed
    got = ending(job=Job([5151512], bad_query="again"))
    check(ran(got, kills=(1, 1), ended=[5151512], closed=(1, 1), exits=(1, 1), waited=(1, 1))
          and len(named(got, "while its members were ended")) == len(named(got, "stand-in: the job query failed")) == len(got["problems"]) == 1,
          f"rp_pair end_all: a job query that raises anything after the members' ending is a problem line, and the copies are "
          f"still waited for and closed: {got}")
    # the look for an interrupted launch raises (the process listing fails with something that is not an OSError): the job's
    # members are still ended and the stdout files closed
    got = ending(pending2=True, bad_listing=True)
    check(ran(got, ended=[5151512], closed=(1, 1), exits=(1, None)) and len(named(got, "stand-in: the listing failed")) == len(got["problems"]) == 1,
          f"rp_pair end_all: a failed look for an interrupted launch does not stop the members' ending: {got}")
    # ending one member raises: the next member is still ended, and the failure is ONE problem line naming the pid (the
    # ending tries that member again until its time is up)
    got = ending(job=Job([601, 602], bad_pid=601))
    check(ran(got, kills=(1, 1), ended=[602], closed=(1, 1), exits=(1, 1))
          and len(named(got, "pid 601")) == len(named(got, "stand-in: the member refused its ending")) == len(got["problems"]) == 1,
          f"rp_pair end_all: a member whose ending raises does not stop the next member's ending: {got}")
    # copy 1's wait raises: its exit code is still read, its stdout closed, and copy 2 waited for, read and closed
    got = ending(bad1="wait")
    check(ran(got, kills=(1, 1), closed=(1, 1), exits=(1, 1), waited=(1, 1))
          and len(named(got, "copy 1")) == len(named(got, "stand-in: the handle refused the wait")) == len(got["problems"]) == 1,
          f"rp_pair end_all: a wait that raises does not skip the copy's exit code, its stdout or the other copy: {got}")
    # copy 1's exit code cannot be read after the kill: its stdout is still closed, copy 2 waited for, read and closed
    got = ending(bad1="poll after the kill")
    check(ran(got, kills=(1, 1), closed=(1, 1), exits=(None, 1), waited=(1, 1))
          and len(named(got, "copy 1")) == len(named(got, "stand-in: the handle refused the poll")) == len(got["problems"]) == 1,
          f"rp_pair end_all: an exit code that cannot be read does not skip the copy's stdout or the other copy: {got}")
    # copy 1's stdout.txt cannot be closed: copy 2 is still waited for, read and closed
    got = ending(out1_bad=True)
    check(ran(got, kills=(1, 1), closed=(1, 1), exits=(1, 1), waited=(1, 1))
          and len(named(got, "copy 1")) == len(named(got, "stand-in: stdout.txt refused the close")) == len(got["problems"]) == 1,
          f"rp_pair end_all: a stdout.txt that cannot be closed does not skip the other copy: {got}")


def test_rp_pair_job_members(root):
    # I1 and M4 (review of Task 3): end_member ends a pid only after IsProcessInJob confirms that the opened process is a member
    # of the driver's job; a process outside the job is never ended; a pid that is gone is not ended; a job that cannot be
    # queried raises (a problem in the verdict), never "no members". A job of the test's own, the test process NOT in it.
    import ctypes
    mod = rp_mod()
    own = getattr(mod, "OwnJob", None)
    ping = os.path.join(os.environ.get("SystemRoot", "C:/Windows"), "System32", "PING.EXE")
    inside = subprocess.Popen([ping, "-n", "60", "127.0.0.1"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL, creationflags=RP_NO_WINDOW)
    outside = subprocess.Popen([ping, "-n", "60", "127.0.0.1"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, creationflags=RP_NO_WINDOW)
    job = None
    try:
        try:
            job = own(join=False) if own else None
        except Exception as e:
            print("rp_pair OwnJob(join=False):", repr(e))
        check(job is not None, "rp_pair OwnJob(join=False): a job without the calling process in it")

        def call(fn, *a):  # (every check below is counted whatever the job does: a RED run keeps the count)
            try:
                return fn(*a) if job is not None else "no job"
            except Exception as e:
                return f"raised {e!r}"
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.AssignProcessToJobObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        assigned = job is not None and k32.AssignProcessToJobObject(job.handle, int(inside._handle))
        members = call(lambda: job.members())
        # (the decoy is a console program: the console host Windows starts for it can land in the job too when the assign
        # wins the race against its start, so the precondition is "inside is a member, outside is not"; the probe met it once)
        names = {pid: image for pid, _, image in (mod.list_processes() if mod else [])}
        check(assigned and isinstance(members, list) and inside.pid in members and outside.pid not in members,
              f"rp_pair OwnJob.members: the assigned process is a member, the other is not (fixture precondition): {assigned} "
              f"{[(p, names.get(p)) for p in members] if isinstance(members, list) else members}")
        r_out = call(lambda: job.end_member(outside.pid))
        time.sleep(0.3)
        check(r_out is False and outside.poll() is None, f"rp_pair end_member: a process outside the job is not ended: {r_out} {outside.poll()}")
        r_in = call(lambda: job.end_member(inside.pid))
        try:
            inside.wait(5)
        except subprocess.TimeoutExpired:
            pass
        check(r_in is True and inside.poll() is not None, f"rp_pair end_member: the member is ended: {r_in} {inside.poll()}")
        check(call(lambda: job.end_member(inside.pid)) is False, "rp_pair end_member: a member that is gone is not ended again")
        call(lambda: job.close())
        raised = call(lambda: job.members())
        check(isinstance(raised, str) and raised.startswith(("raised OSError", "raised PermissionError")),
              f"rp_pair OwnJob.members: a job that cannot be queried raises OSError: {raised!r}")
        # a query Windows refuses (the handle is a process, not a job) raises too, never "no members"
        if job is not None:
            job.handle = int(outside._handle)
        refused = call(lambda: job.members())
        if job is not None:
            job.handle = None  # (never closed through the job: the handle is outside's own)
        check(isinstance(refused, str) and refused.startswith(("raised OSError", "raised PermissionError")),
              f"rp_pair OwnJob.members: a query Windows refuses raises OSError: {refused!r}")
    finally:
        if job is not None:
            job.close()
        for p in (inside, outside):
            p.kill()
            p.wait()


# ---------------------------------------------------------------------------------------------------------------------
# rp_save: the retail online proof's save reader tools/rp_save.py (Task 6, ruling R72), run as a process on files built in
# the test's temp folder. rs_run returns a default instead of raising when tools/rp_save.py is missing, so a RED run keeps
# every check of this section counted. Each check names its line of the Task 6 brief's table (m1 ... g2); i6 is extra.
# ---------------------------------------------------------------------------------------------------------------------
RS_TOOL = os.path.join(TOOLS, "rp_save.py")
RS_MONEY_AT = 0x108E4  # the brief's offset (unlock_findings.md:31, file offset = 0x7968 + P offset); 10000 there in the harness save
RS_SIZE = 0x108EC  # 67820: the money word and 8 bytes past it


def rs_run(*args, cwd=None):
    """(exit code, stdout, stderr) of `py -3 -I tools/rp_save.py ARGS`; (None, "", why) when the tool is missing or did not end."""
    if not os.path.isfile(RS_TOOL):
        return None, "", "tools/rp_save.py is missing"
    try:
        p = subprocess.run([sys.executable, "-I", RS_TOOL, *args], capture_output=True, text=True, encoding="utf-8",
                           errors="replace", timeout=60, cwd=cwd, creationflags=RP_NO_WINDOW)
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired as e:
        return None, "", f"did not end within 60 s: {e}"


def rs_file(root, name, size, patches=(), base=None):
    """A file of `size` bytes (zeros, or the bytes of `base`) with each (offset, bytes) of `patches` written over it; its path."""
    data = bytearray(base if base is not None else bytes(size))
    assert len(data) == size, (len(data), size)
    for at, b in patches:
        data[at:at + len(b)] = b
    assert len(data) == size, (len(data), size)
    path = os.path.join(root, name)
    with open(path, "wb") as f:
        f.write(bytes(data))
    return path


def rs_done(r, out, what):
    """The command did its work: exit 0, exactly `out` on stdout, nothing on stderr."""
    check(r[0] == 0 and r[1] == out and r[2] == "", f"rp_save {what}: wanted exit 0 and stdout {out!r}, got {r!r}")


def rs_refused(r, needle, what):
    """A refusal: exit 2, nothing on stdout, one stderr line that starts `rp_save: ` and names what is wrong (`needle`)."""
    err = r[2]
    check(r[0] == 2 and r[1] == "" and err.startswith("rp_save: ") and err.endswith("\n") and err.count("\n") == 1
          and needle in err, f"rp_save {what}: wanted a refusal naming {needle!r}, got {r!r}")


def rs_name_file(root, name, units, size=40, xuid=bytes(8)):
    """A file with `xuid` at 0 and the UTF-16BE code units `units` from offset 8, zeros elsewhere."""
    return rs_file(root, name, size, [(0, xuid), (8, b"".join(u.to_bytes(2, "big") for u in units))])


def test_rp_save_money(root):
    # m1: the neighbours of the money word hold other values, so an offset 4 early (0x108E0 -> 286331153) or late
    # (0x108E8 -> 572662306) and a little-endian read (0x10270000 = 270991360) each print another number than 10000.
    m1 = rs_file(root, "m1.dat", RS_SIZE, [(0x108E0, b"\x11\x11\x11\x11"), (RS_MONEY_AT, b"\x00\x00\x27\x10"),
                                          (0x108E8, b"\x22\x22\x22\x22")])
    rs_done(rs_run("money", m1), "10000\n", "m1: money at 0x108E4, big-endian")
    # m2: the shortest file money accepts (0x108E8 bytes: a length test off by one towards refusing fails here), and the
    # top bit set, so a signed read prints -2147483647 instead of 2147483649.
    m2 = rs_file(root, "m2.dat", 0x108E8, [(RS_MONEY_AT, b"\x80\x00\x00\x01")])
    rs_done(rs_run("money", m2), "2147483649\n", "m2: unsigned, at the shortest accepted length")
    # m3: one byte shorter is refused (a length test off by one towards accepting reads 3 bytes).
    m3 = rs_file(root, "m3.dat", 0x108E7, [(RS_MONEY_AT, b"\x00\x00\x27")])
    rs_refused(rs_run("money", m3), "needs at least", "m3: a file of 0x108E7 bytes")
    # m4: a path that does not exist; a folder
    rs_refused(rs_run("money", os.path.join(root, "nothing.dat")), "does not exist", "m4: a missing file")
    folder = os.path.join(root, "afolder")
    os.makedirs(folder)
    rs_refused(rs_run("money", folder), "is a folder", "m4: a folder")


def test_rp_save_id(root):
    # i1: the shortest file id accepts (40 bytes); the name ends at its first zero unit although units follow it
    # (a reader that does not stop there prints \u0000ZZ...); a little-endian name prints 倀... for 'P'.
    i1 = rs_name_file(root, "i1.dat", [ord(c) for c in "PLAYER1"] + [0] + [ord(c) for c in "ZZ"],
                      xuid=bytes([0x00, 0x09, 0, 0, 0, 0, 0, 0x01]))
    rs_done(rs_run("id", i1), 'xuid 0009000000000001\nname "PLAYER1"\n', "i1: xuid and a name ended by a zero unit")
    # i2: 16 units and no zero unit, then 8 non-zero bytes: the bound is 16 (15 drops the P, 17 reads 0x4142 as a unit);
    # the xuid's hex letters are upper case.
    i2 = rs_file(root, "i2.dat", 48, [(0, bytes([0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF])),
                                      (8, "ABCDEFGHIJKLMNOP".encode("utf-16-be")), (40, b"ABCDEFGH")])
    rs_done(rs_run("id", i2), 'xuid 0123456789ABCDEF\nname "ABCDEFGHIJKLMNOP"\n', "i2: 16 units at most")
    # i3: a unit above 0x7E and the double quote are escaped as \u and four upper-case hex digits
    i3 = rs_name_file(root, "i3.dat", [ord("c"), ord("a"), ord("f"), 0x00E9, 0x0022, 0])
    rs_done(rs_run("id", i3), 'xuid 0000000000000000\nname "caf\\u00E9\\u0022"\n', "i3: escapes")
    # i4: the name's first unit is zero
    i4 = rs_name_file(root, "i4.dat", [0, ord("X")])
    rs_done(rs_run("id", i4), 'xuid 0000000000000000\nname ""\n', "i4: an empty name")
    # i5: 39 bytes are refused
    i5 = rs_file(root, "i5.dat", 39, [(8, "AB".encode("utf-16-be"))])
    rs_refused(rs_run("id", i5), "needs at least", "i5: a file of 39 bytes")
    # i6 (extra): the printable range's edges, 0x20 and 0x7E printed, 0x1F and 0x7F escaped; the backslash escaped; a
    # unit above 0xFF keeps four digits.
    i6 = rs_name_file(root, "i6.dat", [0x20, 0x7E, 0x1F, 0x7F, 0x5C, 0x41, 0xFFFF, 0])
    rs_done(rs_run("id", i6), 'xuid 0000000000000000\nname " ~\\u001F\\u007F\\u005CA\\uFFFF"\n', "i6: the edges of the escape rule")


def rs_base(size=RS_SIZE):
    """Bytes with no two neighbours equal and no zero runs (a flipped byte always differs)."""
    return bytes((i * 7 + 3) % 251 for i in range(size))


def rs_flip(data, offsets):
    out = bytearray(data)
    for o in offsets:
        out[o] ^= 0xFF
    return bytes(out)


def test_rp_save_diff(root):
    base = rs_base()
    old = rs_file(root, "old.dat", RS_SIZE, base=base)
    # d1: two equal files
    d1 = rs_file(root, "d1.dat", RS_SIZE, base=base)
    rs_done(rs_run("diff", old, d1), "equal\n", "d1: equal files")
    # d2: two separate runs, in ascending order, upper-case hex without padding
    d2 = rs_file(root, "d2.dat", RS_SIZE, base=rs_flip(base, [0x10, 0x11, 0x12, 0x108E4, 0x108E5, 0x108E6, 0x108E7]))
    rs_done(rs_run("diff", old, d2), "0x10 3\n0x108E4 4\n", "d2: two runs")
    # d3: one equal byte between two differing bytes separates two runs
    d3 = rs_file(root, "d3.dat", RS_SIZE, base=rs_flip(base, [0x20, 0x22]))
    rs_done(rs_run("diff", old, d3), "0x20 1\n0x22 1\n", "d3: runs not merged across one equal byte")
    # d4: the first and the last offset (a run still open at the end of the file is printed)
    d4 = rs_file(root, "d4.dat", RS_SIZE, base=rs_flip(base, [0, RS_SIZE - 1]))
    rs_done(rs_run("diff", old, d4), "0x0 1\n0x108EB 1\n", "d4: offset 0 and the last offset")
    # d5: NEW is OLD plus 5 bytes: no run, the size line, and not `equal`
    d5 = rs_file(root, "d5.dat", RS_SIZE + 5, base=base + b"\x01\x02\x03\x04\x05")
    rs_done(rs_run("diff", old, d5), "size 67820 67825\n", "d5: lengths differ, bytes equal")
    # d6: as d5 and two differing bytes
    d6 = rs_file(root, "d6.dat", RS_SIZE + 5, base=rs_flip(base, [0x30, 0x31]) + b"\x01\x02\x03\x04\x05")
    rs_done(rs_run("diff", old, d6), "0x30 2\nsize 67820 67825\n", "d6: a run, then the size line")
    # d7: OLD missing; NEW missing; NEW a folder (extra)
    missing = os.path.join(root, "nothing.dat")
    rs_refused(rs_run("diff", missing, d1), "does not exist", "d7: OLD missing")
    rs_refused(rs_run("diff", old, missing), "does not exist", "d7: NEW missing")
    folder = os.path.join(root, "afolder")
    os.makedirs(folder)
    rs_refused(rs_run("diff", old, folder), "is a folder", "d7: NEW a folder")


def test_rp_save_usage(root):
    # g1: no arguments; an unknown command; a wrong number of files for each command
    f = rs_file(root, "g1.dat", RS_SIZE, [(RS_MONEY_AT, b"\x00\x00\x27\x10")])
    rs_refused(rs_run(), "no command", "g1: no arguments")
    rs_refused(rs_run("price", f), "unknown command", "g1: price FILE")
    rs_refused(rs_run("money"), "takes", "g1: money with no file")
    rs_refused(rs_run("diff", f), "takes", "g1: diff with one file")
    rs_refused(rs_run("money", f, f), "takes", "g1: money with two files")
    rs_refused(rs_run("id"), "takes", "g1: id with no file")


def rs_snapshot(folder):
    """Every entry under `folder`: relative path, size, modification time and sha256 (files), or 'dir'."""
    seen = {}
    for d, dirs, fs in os.walk(folder):
        for x in dirs:
            seen[os.path.relpath(os.path.join(d, x), folder)] = "dir"
        for x in fs:
            p = os.path.join(d, x)
            st = os.stat(p)
            with open(p, "rb") as fh:
                seen[os.path.relpath(p, folder)] = (st.st_size, st.st_mtime_ns, hashlib.sha256(fh.read()).hexdigest())
    return seen


def test_rp_save_reads_only(root):
    # g2: one call of each command, run in the inputs' own folder, leaves every input's bytes and times as they were and
    # the folder with no new entry; the calls did their work (exit 0), so the absence is not that of a tool that never ran.
    folder = os.path.join(root, "g2")
    os.makedirs(folder)
    base = rs_base()
    old = rs_file(folder, "old.dat", RS_SIZE, [(RS_MONEY_AT, b"\x00\x00\x27\x10")], base=base)
    with open(old, "rb") as fh:
        new = rs_file(folder, "new.dat", RS_SIZE, base=rs_flip(fh.read(), [0x40]))
    before = rs_snapshot(folder)
    rs = [rs_run("money", old, cwd=folder), rs_run("id", old, cwd=folder), rs_run("diff", old, new, cwd=folder)]
    after = rs_snapshot(folder)
    check([r[0] for r in rs] == [0, 0, 0] and rs[0][1] == "10000\n" and rs[2][1] == "0x40 1\n" and len(before) == 2
          and after == before, f"rp_save g2: the inputs and their folder are unchanged after money, id and diff: {rs!r} "
          f"{before!r} {after!r}")


# ---------------------------------------------------------------------------------------------------------------------
# rp_compare: the retail online proof's fight-hash comparer tools/rp_compare.py (Task 8, ruling R116; the requirement is
# notes/plans/2026-11-12-doa4-retail-online-proof/rp-fight-hash-format.md), run as a process on files built in the test's
# temp folder. rc_run returns a default instead of raising when tools/rp_compare.py is missing, so a RED run keeps every
# check of this section counted. Each check names its row of the Task 8 round 3 brief's table (s1 ... g); a row marked
# "extra" is this section's own (a choice the format leaves, or a fixture on which a likely wrong reading differs).
# Stdout is compared as bytes, LF line ends (the tool writes LF on every platform).
# ---------------------------------------------------------------------------------------------------------------------
RC_TOOL = os.path.join(TOOLS, "rp_compare.py")
RC_REGIONS = ("side0", "side1", "gen")
RC_MATCHES = ((1, 10, 409), (2, 10, 209))  # (match, first frame, last frame): 400 + 200 hashed frames
RC_ENDS = (((1, 200), "end 1 1 winner=0 life=120,0 timer=1500"),
           ((1, 409), "end 1 2 winner=0 life=80,0 timer=2400"),
           ((1, 409), "match-end 1 winner=0 frames=420"),
           ((2, 100), "end 2 1 winner=1 life=0,95 timer=900"),
           ((2, 209), "end 2 2 winner=1 life=0,60 timer=1300"),
           ((2, 209), "match-end 2 winner=1 frames=220"))  # each written after the h line of its (match, frame)
RC_SYNC = "in sync: 600 frames in 2 matches, end checks 6 of 6 equal"


def rc_run(*args, cwd=None):
    """(exit code, stdout bytes, stderr text) of `py -3 -I tools/rp_compare.py ARGS`; (None, b"", why) when the tool is
    missing or did not end."""
    if not os.path.isfile(RC_TOOL):
        return None, b"", "tools/rp_compare.py is missing"
    try:
        p = subprocess.run([sys.executable, "-I", RC_TOOL, *args], capture_output=True, timeout=60, cwd=cwd,
                           creationflags=RP_NO_WINDOW)
        return p.returncode, p.stdout, p.stderr.decode("utf-8", "replace")
    except subprocess.TimeoutExpired as e:
        return None, b"", f"did not end within 60 s: {e}"


def rc_hash(match, frame, col, salt=0):
    """16 lowercase hex digits, a fixed function of (match, frame, column); salt 1 is the "differs" token."""
    h = hashlib.sha256(f"rc {match} {frame} {col} {salt}".encode("ascii")).hexdigest()[:16]
    if salt:
        assert h != rc_hash(match, frame, col), (match, frame, col)
    return h


def rc_lines(diff=None, keys="", drop=(), ends=RC_ENDS, regions=RC_REGIONS, matches=RC_MATCHES, raw_after=0):
    """The lines (no LF) of a file built from the base pair B: `diff` maps (match, frame) to the columns ("total" or a
    region name) whose token differs; `keys` is appended to every h line; frames in `drop` have no h line (the end lines
    anchored there are still written); `raw_after` puts a raw line after each of the first that many h lines."""
    diff = diff or {}
    drop = set(drop)
    lines = ["regions " + " ".join(regions)]
    written = 0
    for m, lo, hi in matches:
        for f in range(lo, hi + 1):
            if (m, f) not in drop:
                toks = [rc_hash(m, f, c, 1 if c in diff.get((m, f), ()) else 0) for c in ("total",) + tuple(regions)]
                lines.append(f"h {m} {f} " + " ".join(toks) + keys)
                written += 1
                if written <= raw_after:
                    lines.append("raw 1 10 00ff 00ff")
            lines.extend(text for anchor, text in ends if anchor == (m, f))
    return lines


def rc_ends(*changes, ends=RC_ENDS):
    """RC_ENDS with each (old text, new text) applied; new text None deletes the line. Each old text occurs once."""
    out = list(ends)
    for old, new in changes:
        at = [i for i, (_, t) in enumerate(out) if t == old]
        assert len(at) == 1, (old, at)
        if new is None:
            del out[at[0]]
        else:
            out[at[0]] = (out[at[0]][0], new)
    return tuple(out)


def rc_frames(match, lo, hi):
    return {(match, f) for f in range(lo, hi + 1)}


def rc_write(folder, name, lines, last_lf=True, tail=b"", eol="\n"):
    """Write `lines` in binary mode, each ended by `eol`; without the final one when `last_lf` is False; then `tail`."""
    data = "".join(line + eol for line in lines).encode("ascii")
    if not last_lf:
        assert data.endswith(eol.encode("ascii"))
        data = data[:-len(eol)]
    path = os.path.join(folder, name)
    with open(path, "wb") as f:
        f.write(data + tail)
    return path


def rc_pair(root, row, lines1, lines2, kw1=None, kw2=None, cwd=None):
    """Write the two files of a row (names from the row id) and run the tool on them."""
    f1 = rc_write(root, f"{row}_1.txt", lines1, **(kw1 or {}))
    f2 = rc_write(root, f"{row}_2.txt", lines2, **(kw2 or {}))
    return rc_run(f1, f2, cwd=cwd)


def rc_f(i, a, x, e):
    return f"file {i}: {a} hashed frames in {x} matches, {e} end lines"


RC_F1 = rc_f(1, 600, 2, 6)
RC_F2 = rc_f(2, 600, 2, 6)


def rc_expect(r, lines, code, what):
    """The whole of stdout is `lines` (LF ends), the exit code is `code`, stderr is empty."""
    want = "".join(line + "\n" for line in lines).encode("ascii")
    check(r[0] == code and r[1] == want and r[2] == "",
          f"rp_compare {what}: wanted exit {code} and stdout {want!r}, got {r[0]!r} {r[1][:600]!r} {r[2][:300]!r}")


def test_rp_compare_sync(root):
    # Fixture preconditions of B: neighbouring frames and the four columns all carry different tokens.
    b = rc_lines()
    assert len(b) == 1 + 600 + 6 and b[0] == "regions side0 side1 gen", len(b)
    toks = [line.split(" ")[3:] for line in b if line.startswith("h ")]
    assert all(len(set(t)) == 4 for t in toks) and all(toks[i][c] != toks[i + 1][c] for i in range(599) for c in range(4))
    # s1: B on both sides
    rc_expect(rc_pair(root, "s1", b, b), [RC_SYNC, RC_F1, RC_F2], 0, "s1: B on both sides")
    # s2: key tokens on h lines differ, raw lines on one side only, a match-end's frames and an extra end key differ:
    # none of them is compared (a reader comparing every key, or counting raw lines, says otherwise).
    one = rc_lines(keys=" nm0=1 g=0", raw_after=5, ends=rc_ends(("end 1 1 winner=0 life=120,0 timer=1500",
                                                                  "end 1 1 winner=0 life=120,0 timer=1500 rounds=1")))
    two = rc_lines(keys=" nm0=2", ends=rc_ends(("match-end 1 winner=0 frames=420", "match-end 1 winner=0 frames=421")))
    assert sum(line.startswith("raw ") for line in one) == 5
    rc_expect(rc_pair(root, "s2", one, two), [RC_SYNC, RC_F1, RC_F2], 0, "s2: keys, raw lines and extra end keys not compared")
    # extra: a raw line is skipped whatever follows its word (nothing that would pass any other line's checks)
    junk = b[:3] + ["raw zz ZZ = =x  ~", "raw"] + b[3:]
    rc_expect(rc_pair(root, "s3", junk, b), [RC_SYNC, RC_F1, RC_F2], 0, "s3 (extra): raw lines skipped without a check")


RC_LIFE79 = ("end 1 2 winner=0 life=80,0 timer=2400", "end 1 2 winner=0 life=79,0 timer=2400")


def test_rp_compare_differ(root):
    b = rc_lines()
    # d1: side1 and gen differ on match 1 frames 400 to 409; an end check differs
    d1 = {k: {"side1", "gen"} for k in rc_frames(1, 400, 409)}
    rc_expect(rc_pair(root, "d1", b, rc_lines(diff=d1, ends=rc_ends(RC_LIFE79))),
              ["first difference: match 1 frame 400 region side1",
               "region side1 differs on 10 of the 10 common frames of match 1 from frame 400 on", RC_F1, RC_F2], 1,
              "d1: two regions differ at the end of match 1, an end check differs")
    # d2: on the first differing frame only gen differs; side0 differs later (frame 405) and comes first in the list,
    # so a reader naming the first region that differs anywhere prints side0.
    d2 = {k: {"gen"} for k in rc_frames(1, 400, 409)}
    for k in rc_frames(1, 401, 409):
        d2[k].add("side1")
    d2[(1, 405)].add("side0")
    rc_expect(rc_pair(root, "d2", b, rc_lines(diff=d2, ends=rc_ends(RC_LIFE79))),
              ["first difference: match 1 frame 400 region gen",
               "region gen differs on 10 of the 10 common frames of match 1 from frame 400 on", RC_F1, RC_F2], 1,
              "d2: the region named is the first differing one on the first differing frame")
    # d3: one poked frame in each match: d counts match 1 only (2 when counted over every match), c is 300..409
    rc_expect(rc_pair(root, "d3", b, rc_lines(diff={(1, 300): {"side0"}, (2, 20): {"side0"}}, ends=rc_ends(RC_LIFE79))),
              ["first difference: match 1 frame 300 region side0",
               "region side0 differs on 1 of the 110 common frames of match 1 from frame 300 on", RC_F1, RC_F2], 1,
              "d3: d and c over the first difference's match only")
    # d4: only <total> differs
    rc_expect(rc_pair(root, "d4", b, rc_lines(diff={k: {"total"} for k in rc_frames(2, 50, 59)},
                                              ends=rc_ends(("end 2 1 winner=1 life=0,95 timer=900",
                                                            "end 2 1 winner=1 life=0,95 timer=901")))),
              ["first difference: match 2 frame 50 region total",
               "region total differs on 10 of the 160 common frames of match 2 from frame 50 on", RC_F1, RC_F2], 1,
              "d4: total alone differs")
    # d5: no end line in either file (K = 0): row 9, not row 8
    rc_expect(rc_pair(root, "d5", rc_lines(ends=()), rc_lines(ends=(), diff={k: {"side0"} for k in rc_frames(2, 10, 209)})),
              ["first difference: match 2 frame 10 region side0",
               "region side0 differs on 200 of the 200 common frames of match 2 from frame 10 on",
               rc_f(1, 600, 2, 0), rc_f(2, 600, 2, 0)], 1, "d5: K = 0 gives row 9")
    # r1: as d1 with every end line equal: row 8
    rc_expect(rc_pair(root, "r1", b, rc_lines(diff=d1)),
              ["state differs without changing the result: first difference: match 1 frame 400 region side1; "
               "end checks 6 of 6 equal",
               "region side1 differs on 10 of the 10 common frames of match 1 from frame 400 on", RC_F1, RC_F2], 1,
              "r1: hashes differ, every end check equal")


def test_rp_compare_broken(root):
    b = rc_lines()

    def broken(row, changes, at, ends=RC_ENDS):
        rc_expect(rc_pair(root, row, rc_lines(ends=ends), rc_lines(ends=rc_ends(*changes, ends=ends))),
                  [f"instrument broken: hashes equal, end check differs at {at}", RC_F1, RC_F2], 1,
                  f"{row}: an end check differs at {at}")

    broken("b1", [("end 1 2 winner=0 life=80,0 timer=2400", "end 1 2 winner=1 life=80,0 timer=2400")], "match 1 round 2")
    broken("b2", [("end 2 1 winner=1 life=0,95 timer=900", "end 2 1 winner=1 life=0,94 timer=900")], "match 2 round 1")
    broken("b3", [("end 1 1 winner=0 life=120,0 timer=1500", "end 1 1 winner=0 life=120,0 timer=1501")], "match 1 round 1")
    broken("b4", [("match-end 2 winner=1 frames=220", "match-end 2 winner=0 frames=220")], "match 2 match-end")
    broken("b5", [("match-end 1 winner=0 frames=420", "match-end 1 winner=1 frames=420"),
                  ("end 2 1 winner=1 life=0,95 timer=900", "end 2 1 winner=0 life=0,95 timer=900")], "match 1 match-end")
    broken("b6", [("end 1 2 winner=0 life=80,0 timer=2400", "end 1 2 winner=1 life=80,0 timer=2400"),
                  ("match-end 1 winner=0 frames=420", "match-end 1 winner=1 frames=420")], "match 1 round 2")
    # extra (b7): in B the file order of the end lines equals the check order, so these move lines in both files (the
    # format puts no order on end lines) and make two checks differ: the first by match, then round, then match-end wins,
    # not the first in the file.
    moved = tuple(((1, 50), t) if t.startswith("end 2 1 ") else (a, t) for a, t in RC_ENDS)
    broken("b7a", [("end 2 1 winner=1 life=0,95 timer=900", "end 2 1 winner=0 life=0,95 timer=900"),
                   ("end 1 1 winner=0 life=120,0 timer=1500", "end 1 1 winner=1 life=120,0 timer=1500")],
           "match 1 round 1", ends=moved)
    moved = tuple(((1, 100), t) if t.startswith("end 1 2 ") else (a, t) for a, t in RC_ENDS)
    broken("b7b", [("end 1 2 winner=0 life=80,0 timer=2400", "end 1 2 winner=1 life=80,0 timer=2400"),
                   ("end 1 1 winner=0 life=120,0 timer=1500", "end 1 1 winner=1 life=120,0 timer=1500")],
           "match 1 round 1", ends=moved)
    moved = tuple(((1, 150), t) if t.startswith("match-end 1 ") else (a, t) for a, t in RC_ENDS)
    broken("b7c", [("match-end 1 winner=0 frames=420", "match-end 1 winner=1 frames=420"),
                   ("end 1 2 winner=0 life=80,0 timer=2400", "end 1 2 winner=1 life=80,0 timer=2400")],
           "match 1 round 2", ends=moved)
    assert b == rc_lines()


RC_C1_ENDS = rc_ends(("end 2 2 winner=1 life=0,60 timer=1300", None), ("match-end 2 winner=1 frames=220", None))


def test_rp_compare_common(root):
    b = rc_lines()
    # c1: file 2 stops at match 2 frame 149, without match 2's last end lines
    c1 = rc_lines(drop=rc_frames(2, 150, 209), ends=RC_C1_ENDS)
    rc_expect(rc_pair(root, "c1", b, c1),
              ["in sync: 540 frames in 2 matches, end checks 4 of 4 equal (common frames only: file 1 has 600, file 2 has 540)",
               RC_F1, rc_f(2, 540, 2, 4)], 0, "c1: file 2 shorter")
    # c2: file 1 lacks match 1's first ten frames, file 2 lacks match 2 (positional pairing differs on every frame)
    rc_expect(rc_pair(root, "c2", rc_lines(drop=rc_frames(1, 10, 19)), rc_lines(matches=RC_MATCHES[:1], ends=RC_ENDS[:3])),
              ["in sync: 390 frames in 1 matches, end checks 3 of 3 equal (common frames only: file 1 has 590, file 2 has 400)",
               rc_f(1, 590, 2, 6), rc_f(2, 400, 1, 3)], 0, "c2: each file lacks frames the other has")
    # c3: c1's file 2 with a poke on its last frame and an end check differing: c counts only frames file 2 has
    c3 = rc_lines(drop=rc_frames(2, 150, 209), diff={(2, 149): {"side0"}},
                  ends=rc_ends(("end 2 1 winner=1 life=0,95 timer=900", "end 2 1 winner=0 life=0,95 timer=900"), ends=RC_C1_ENDS))
    rc_expect(rc_pair(root, "c3", b, c3),
              ["first difference: match 2 frame 149 region side0",
               "region side0 differs on 1 of the 1 common frames of match 2 from frame 149 on", RC_F1, rc_f(2, 540, 2, 4)], 1,
              "c3: a difference on the last common frame")
    # c4: one frame missing in the middle (positional pairing differs from frame 300 on)
    rc_expect(rc_pair(root, "c4", b, rc_lines(drop={(1, 300)})),
              ["in sync: 599 frames in 2 matches, end checks 6 of 6 equal (common frames only: file 1 has 600, file 2 has 599)",
               RC_F1, rc_f(2, 599, 2, 6)], 0, "c4: one frame missing in the middle")


def test_rp_compare_incomplete(root):
    b = rc_lines()
    i1 = rc_lines(drop={(2, 209)}, ends=RC_C1_ENDS)
    want = ["in sync: 599 frames in 2 matches, end checks 4 of 4 equal (common frames only: file 1 has 600, file 2 has 599)",
            RC_F1, rc_f(2, 599, 2, 4), "file 2: incomplete last line dropped"]
    # i1: a cut-off h line at the end of file 2; i2: two bytes that are no line kind at all
    rc_expect(rc_pair(root, "i1", b, i1, kw2={"tail": b"h 2 209 0123"}), want, 0, "i1: a cut-off h line dropped")
    rc_expect(rc_pair(root, "i2", b, i1, kw2={"tail": b"zz"}), want, 0, "i2: a cut-off junk line dropped")
    # i3: a complete-looking match-end line without its LF is dropped in both files
    rc_expect(rc_pair(root, "i3", b, b, kw1={"last_lf": False}, kw2={"last_lf": False}),
              ["in sync: 600 frames in 2 matches, end checks 5 of 5 equal", rc_f(1, 600, 2, 5), rc_f(2, 600, 2, 5),
               "file 1: incomplete last line dropped", "file 2: incomplete last line dropped"], 0,
              "i3: complete-looking last lines without LF dropped")


def test_rp_compare_not_judged(root):
    b = rc_lines()
    no_h = ["regions side0 side1 gen"] + [t for _, t in RC_ENDS]
    for row, one, two in [("n1a", b, no_h), ("n1b", no_h, b), ("n1c", b, ["regions side0 side1 gen"])]:
        rc_expect(rc_pair(root, row, one, two), ["not judged: no hashed frames"], 2, f"{row}: a file without h lines")
    rc_expect(rc_pair(root, "n2a", b, rc_lines(regions=("side0", "gen", "side1"))), ["not judged: region lists differ"], 2,
              "n2a: the same names in another order")
    rc_expect(rc_pair(root, "n2b", b, rc_lines(regions=("side0", "side1"))), ["not judged: region lists differ"], 2,
              "n2b: one name fewer")
    m1 = rc_lines(matches=RC_MATCHES[:1], ends=RC_ENDS[:3])
    m2 = rc_lines(matches=RC_MATCHES[1:], ends=RC_ENDS[3:])
    rc_expect(rc_pair(root, "n3", m1, m2), ["not judged: no common hashed frames"], 2, "n3: no common frame")
    # extra: the order of rows 3, 4 and 5 where two of their conditions hold at once
    rc_expect(rc_pair(root, "n4", b, ["regions side0 gen side1"] + [t for _, t in RC_ENDS]), ["not judged: no hashed frames"], 2,
              "n4 (extra): no h lines and other regions: row 3 first")
    rc_expect(rc_pair(root, "n5", m1, rc_lines(matches=RC_MATCHES[1:], ends=RC_ENDS[3:], regions=("side0", "gen", "side1"))),
              ["not judged: region lists differ"], 2, "n5 (extra): other regions and no common frame: row 4 first")
    # extra: an empty file (a copy that never wrote) has no hashed frames; it is not a malformed file
    rc_expect(rc_pair(root, "n6", b, []), ["not judged: no hashed frames"], 2, "n6 (extra): an empty file 2")


def rc_find(lines, prefix):
    at = [i for i, line in enumerate(lines) if line.startswith(prefix)]
    assert len(at) == 1, (prefix, at)
    return at[0]


def rc_bad(root, row, which, lines, n, what, kw=None):
    """File `which` is `lines`, the other file is B: one stdout line `not judged: file <which> line <n>: <text>`, exit 2."""
    b = rc_lines()
    pair = (lines, b) if which == 1 else (b, lines)
    r = rc_pair(root, row, *pair, kw1=kw if which == 1 else None, kw2=kw if which == 2 else None)
    prefix = f"not judged: file {which} line {n}: ".encode("ascii")
    out = r[1]
    check(r[0] == 2 and out.startswith(prefix) and out.endswith(b"\n") and out.count(b"\n") == 1
          and len(out) > len(prefix) + 1 and r[2] == "",
          f"rp_compare {row}: {what}: wanted exit 2 and one line starting {prefix!r}, got {r[0]!r} {out[:300]!r} {r[2][:300]!r}")


def rc_with(lines, at, text, insert=False):
    """A copy of `lines` with line index `at` replaced by `text`, or `text` inserted before it."""
    out = list(lines)
    if insert:
        out.insert(at, text)
    else:
        out[at] = text
    return out


def rc_tok(line, i, tok):
    """`line` with its token i replaced by `tok` (or `tok` appended when i is None)."""
    toks = line.split(" ")
    if i is None:
        toks.append(tok)
    else:
        toks[i] = tok
    return " ".join(toks)


def test_rp_compare_malformed(root):
    b = rc_lines()
    h10 = rc_find(b, "h 1 10 ")  # index 1, line 2
    h19 = rc_find(b, "h 1 19 ")
    h50 = rc_find(b, "h 1 50 ")
    h100 = rc_find(b, "h 1 100 ")
    h2_10 = rc_find(b, "h 2 10 ")
    e11 = rc_find(b, "end 1 1 ")
    e12 = rc_find(b, "end 1 2 ")
    me1 = rc_find(b, "match-end 1 ")
    me2 = rc_find(b, "match-end 2 ")
    shapes = [
        ("m01", 1, b[1:], 1, "no regions line (the file starts with an h line)"),
        ("m02", 2, rc_with(b, 5, "regions side0 side1 gen", insert=True), 6, "a second regions line"),
        ("m03", 1, rc_with(b, 0, "regions side0 total gen"), 1, "a region named total"),
        ("m04", 2, rc_with(b, h19, " ".join(b[h19].split(" ")[:-1])), h19 + 1, "an h line with two hashes"),
        ("m05", 1, rc_with(b, h50, rc_tok(b[h50], None, "0123456789abcdef")), h50 + 1, "an h line with four hashes"),
        ("m06", 2, rc_with(b, h100, rc_tok(b[h100], 3, "xyz")), h100 + 1, "a total xyz"),
        ("m07", 1, rc_with(b, h19, rc_tok(b[h19], 4, "0123456789ABCDEF")), h19 + 1, "a hash with upper-case digits"),
        ("m08", 2, rc_with(b, h50, rc_tok(b[h50], 6, "0123456789abcdef0")), h50 + 1, "a hash of 17 digits"),
        ("m09", 1, rc_with(b, h100 + 1, b[h100], insert=True), h100 + 2, "an h line repeating the frame before it"),
        ("m10", 2, rc_with(b, h100 + 1, "h 1 50 " + " ".join(rc_hash(1, 50, c) for c in ("total",) + RC_REGIONS), insert=True),
         h100 + 2, "an h line with a lower frame"),
        ("m11", 1, rc_with(b, h2_10 + 1, "h 1 500 " + " ".join(rc_hash(1, 500, c) for c in ("total",) + RC_REGIONS),
                           insert=True), h2_10 + 2, "an h line with a lower match (and a higher frame)"),
        ("m12", 2, rc_with(b, h10, rc_tok(b[h10], 1, "0")), h10 + 1, "match 0"),
        ("m13", 1, rc_with(b, h10, rc_tok(b[h10], 2, "-1")), h10 + 1, "frame -1"),
        ("m14", 2, rc_with(b, h19, rc_tok(b[h19], 2, "1x")), h19 + 1, "frame 1x"),
        ("m15", 1, rc_with(b, e12 + 1, b[e11], insert=True), e12 + 2, "a second end 1 1"),
        ("m16", 2, rc_with(b, me1 + 1, b[me1], insert=True), me1 + 2, "a second match-end 1"),
        ("m17", 1, rc_with(b, e11, "end 1 1 winner=0 life=120,0"), e11 + 1, "an end without timer"),
        ("m18", 2, rc_with(b, me2, "match-end 2 frames=220"), me2 + 1, "a match-end without winner"),
        ("m19", 1, rc_with(b, e12, "end 1 2 winner=0 life=80,0 timer=2400 winner=0"), e12 + 1, "winner=0 twice on an end line"),
        ("m20", 2, rc_with(b, 3, "hh 1 10 0 0 0 0", insert=True), 4, "a line hh"),
        ("m21", 1, rc_with(b, 300, "", insert=True), 301, "an empty line in the middle"),
        # extra shapes
        ("m22", 2, rc_with(b, h50, b[h50] + " nm0=1 abc"), h50 + 1, "(extra) a token after a key that is not key=value"),
        ("m23", 1, rc_with(b, e11, "end 1 1  winner=0 life=120,0 timer=1500"), e11 + 1, "(extra) two spaces between tokens"),
        ("m24", 2, rc_with(b, 7, "raw 1 10 00\rff", insert=True), 8, "(extra) a CR inside a raw line"),
        ("m25", 1, rc_with(b, e11, "end 1 0 winner=0 life=120,0 timer=1500"), e11 + 1, "(extra) round 0"),
        ("m26", 2, rc_with(b, h50, b[h50] + " Nm0=1"), h50 + 1, "(extra) an upper-case key"),
        ("m27", 1, rc_with(b, h50, b[h50] + " "), h50 + 1, "(extra) a trailing space"),
    ]
    for row, which, lines, n, what in shapes:
        rc_bad(root, row, which, lines, n, what)
    # a file with CRLF line ends: line 1 already carries a CR
    rc_bad(root, "m28", 2, b, 1, "a file with CRLF line ends", kw={"eol": "\r\n"})
    # m2: both files malformed, file 1 at line 9 and file 2 at line 3: file 1 is reported
    r = rc_pair(root, "m2", rc_with(b, 8, "hh 1 17 0 0 0 0"), rc_with(b, 2, "hh 1 11 0 0 0 0"))
    check(r[0] == 2 and r[1].startswith(b"not judged: file 1 line 9: ") and r[1].count(b"\n") == 1,
          f"rp_compare m2: file 1's malformed line first: got {r[0]!r} {r[1][:300]!r} {r[2][:300]!r}")


def test_rp_compare_usage(root):
    b = rc_lines()
    f = rc_write(root, "u.txt", b)
    folder = os.path.join(root, "afolder")
    os.makedirs(folder)
    missing = os.path.join(root, "nothing.txt")
    for row, args in [("u1 no argument", ()), ("u2 one", (f,)), ("u3 three", (f, f, f)), ("u4 file 1 missing", (missing, f)),
                      ("u5 file 2 missing", (f, missing)), ("u6 file 2 a folder", (f, folder))]:
        r = rc_run(*args)
        err = r[2]
        check(r[0] == 2 and r[1] == b"" and err.startswith("rp_compare: ") and err.endswith("\n") and err.count("\n") == 1,
              f"rp_compare {row}: wanted exit 2, empty stdout and one stderr line starting 'rp_compare: ', got {r!r}")


def test_rp_compare_reads_only(root):
    # g: s1, d1 and n1 run in the inputs' own folder leave every input's bytes and times as they were and the folder with
    # no new entry; the runs gave their verdicts (exits 0, 1, 2), so the absence is not that of a tool that never ran.
    folder = os.path.join(root, "g")
    os.makedirs(folder)
    b = rc_lines()
    d1 = rc_lines(diff={k: {"side1", "gen"} for k in rc_frames(1, 400, 409)}, ends=rc_ends(RC_LIFE79))
    no_h = ["regions side0 side1 gen"] + [t for _, t in RC_ENDS]
    names = []
    for row, two in [("s1", b), ("d1", d1), ("n1", no_h)]:
        names.append((rc_write(folder, f"{row}_1.txt", b), rc_write(folder, f"{row}_2.txt", two)))
    before = rs_snapshot(folder)
    rs = [rc_run(one, two, cwd=folder) for one, two in names]
    after = rs_snapshot(folder)
    check([r[0] for r in rs] == [0, 1, 2] and rs[0][1].startswith(b"in sync: ") and rs[1][1].startswith(b"first difference: ")
          and rs[2][1] == b"not judged: no hashed frames\n" and len(before) == 6 and after == before,
          f"rp_compare g: the inputs and their folder are unchanged after s1, d1 and n1: {[r[:2] for r in rs]!r} "
          f"{sorted(before)!r} {sorted(after)!r}")


# The real-online wire codec's vector table (Task 8): tests/host/rpo_wire_vectors.inc is generated from the Go side's
# server/testdata/wire_vectors.json by tools/rpo_vectors_to_inc.py. Module-level paths, so a single-check driver can
# point the check at an altered copy (its positive control).
RPO_VECTORS_JSON = os.path.normpath(os.path.join(HERE, "..", "..", "server", "testdata", "wire_vectors.json"))
RPO_WIRE_INC = os.path.normpath(os.path.join(HERE, "..", "host", "rpo_wire_vectors.inc"))


def test_rpo_wire_vectors_inc(root):
    # The .inc in the tree equals a fresh generation from the vector file (the C++ codec's table and the Go side's
    # vectors cannot drift); a CRLF and an LF copy of the vector file give the same bytes (a Windows checkout may turn
    # LF into CRLF, ledger R8); the command line writes exactly the file it is given; a vector file without its
    # handshake entry is refused and writes nothing.
    gen = load("rpo_vectors_to_inc")
    with open(RPO_VECTORS_JSON, "rb") as f:
        raw = f.read()
    with open(RPO_WIRE_INC, "rb") as f:
        tree = f.read().replace(b"\r\n", b"\n")  # a checkout with core.autocrlf writes the .inc with CRLF
    fresh = gen.generate(raw).encode("ascii")
    check(tree == fresh, f"rpo_wire_vectors.inc: {RPO_WIRE_INC} differs from a fresh generation from {RPO_VECTORS_JSON} "
          f"({len(tree)} and {len(fresh)} bytes); regenerate with tools/rpo_vectors_to_inc.py")
    lf = raw.replace(b"\r\n", b"\n")
    crlf = lf.replace(b"\n", b"\r\n")
    check(b"\r" not in lf and crlf.count(b"\r\n") == lf.count(b"\n") > 100,
          "rpo_wire_vectors.inc: the LF and CRLF copies of the vector file are what they claim to be")
    check(gen.generate(crlf).encode("ascii") == gen.generate(lf).encode("ascii") == fresh,
          "rpo_wire_vectors.inc: the CRLF and the LF vector file give the same .inc")
    check(b'\n    {"handshake.ping_frame", 0x43, 1, 41,\n' in fresh and b'{"handshake", ' not in fresh
          and fresh.count(b"\n    {\"") == 77 + 2,
          "rpo_wire_vectors.inc: the handshake entry is the two frame rows, not a message row (77 message rows)")
    folder = os.path.join(root, "gen")
    os.makedirs(folder)
    src = os.path.join(folder, "v.json")
    with open(src, "wb") as f:
        f.write(crlf)
    out = os.path.join(folder, "out.inc")
    tool = os.path.join(TOOLS, "rpo_vectors_to_inc.py")
    r = subprocess.run([sys.executable, "-I", "-B", tool, src, out], capture_output=True)
    with open(out, "rb") as f:
        written = f.read()
    check(r.returncode == 0 and written == fresh and sorted(os.listdir(folder)) == ["out.inc", "v.json"],
          f"rpo_vectors_to_inc.py: exit 0 and the .inc written, nothing else in the folder: {r.returncode} {r.stderr!r} "
          f"{sorted(os.listdir(folder))!r}")
    bad = os.path.join(folder, "bad.json")
    entries = [e for e in gen.json.loads(raw) if e["name"] != "handshake"]
    with open(bad, "wb") as f:
        f.write(gen.json.dumps(entries).encode("ascii"))
    out2 = os.path.join(folder, "out2.inc")
    r2 = subprocess.run([sys.executable, "-I", "-B", tool, bad, out2], capture_output=True)
    check(r2.returncode == 1 and b"no handshake entry" in r2.stderr and not os.path.exists(out2),
          f"rpo_vectors_to_inc.py: a vector file without the handshake entry is refused, nothing written: "
          f"{r2.returncode} {r2.stderr!r}")


def main():
    # The temp folder spelled in full: a GitHub Windows runner's TEMP is C:\Users\RUNNER~1\..., an 8.3 short name, and the
    # drivers refuse any path component with ~ (rp_pair.py TILDE). realpath gives the long name; the tests' own folders
    # and every program they start (TEMP, TMP) use it.
    long_temp = os.path.realpath(tempfile.gettempdir())
    tempfile.tempdir = long_temp
    if os.name == "nt":
        os.environ["TEMP"] = os.environ["TMP"] = long_temp
    tests = [(n, f) for n, f in sorted(globals().items()) if n.startswith("test_") and callable(f)]
    only = os.environ.get("NP_TOOLS_ONLY")  # a probe's fast route: run the tests whose name contains this text (the full run is the default)
    if only:
        tests = [(n, f) for n, f in tests if only in n]
        print(f"NP_TOOLS_ONLY={only}: {len(tests)} tests")
    shard = os.environ.get("NP_TOOLS_SHARD")  # CI parallel shards: "K/N" (1 <= K <= N), round-robin over sorted tests
    if shard:
        parts = shard.split("/")
        if len(parts) != 2 or not all(p.isdigit() for p in parts):
            print(f"FAIL invalid NP_TOOLS_SHARD={shard!r} (expected K/N)")
            sys.exit(1)
        idx, total = int(parts[0]), int(parts[1])
        if total < 1 or idx < 1 or idx > total:
            print(f"FAIL invalid NP_TOOLS_SHARD={shard!r} (need 1 <= K <= N)")
            sys.exit(1)
        tests = [t for i, t in enumerate(tests) if i % total == idx - 1]
        print(f"NP_TOOLS_SHARD={idx}/{total}: {len(tests)} tests", flush=True)
    subshard = os.environ.get("NP_TOOLS_SUBSHARD")
    if subshard:
        parts = subshard.split("/")
        if len(parts) != 2 or not all(p.isdigit() for p in parts):
            print(f"FAIL invalid NP_TOOLS_SUBSHARD={subshard!r} (expected K/N)")
            sys.exit(1)
        sidx, stotal = int(parts[0]), int(parts[1])
        if stotal < 1 or sidx < 1 or sidx > stotal:
            print(f"FAIL invalid NP_TOOLS_SUBSHARD={subshard!r} (need 1 <= K <= N)")
            sys.exit(1)
        tests = [t for i, t in enumerate(tests) if i % stotal == sidx - 1]
    jobs_raw = os.environ.get("NP_TOOLS_JOBS", "").strip()
    jobs = 1
    if jobs_raw:
        if not jobs_raw.isdigit() or int(jobs_raw) < 1:
            print(f"FAIL invalid NP_TOOLS_JOBS={jobs_raw!r} (need integer >= 1)")
            sys.exit(1)
        jobs = int(jobs_raw)
    if jobs > 1 and not subshard and len(tests) > 1:
        import concurrent.futures
        workers = min(jobs, len(tests))
        print(f"NP_TOOLS_JOBS={workers}: running {len(tests)} tests across {workers} workers", flush=True)

        def _run_worker(k):
            wtmp = tempfile.mkdtemp(prefix=f"np_tools_w{k}_", dir=long_temp)
            env = dict(os.environ, NP_TOOLS_JOBS="1", NP_TOOLS_SUBSHARD=f"{k}/{workers}", TEMP=wtmp, TMP=wtmp)
            try:
                p = subprocess.run([sys.executable, "-I", os.path.abspath(__file__)],
                                   capture_output=True, text=True, encoding="utf-8", errors="replace", env=env)
                return k, p.returncode, p.stdout + p.stderr
            finally:
                shutil.rmtree(wtmp, ignore_errors=True)

        total_checks = 0
        total_failures = 0
        bad_rc = False
        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
            for k, rc, out in pool.map(_run_worker, range(1, workers + 1)):
                m = None
                for line in reversed(out.splitlines()):
                    m = re.fullmatch(r"(\d+) checks, (\d+) failures", line.strip())
                    if m:
                        break
                if m:
                    total_checks += int(m.group(1))
                    total_failures += int(m.group(2))
                else:
                    total_failures += 1
                    bad_rc = True
                if rc != 0 or (m and int(m.group(2)) > 0):
                    bad_rc = True
                    print(f"--- worker {k}/{workers} (exit {rc}) ---\n{out}", flush=True)
        print(f"{total_checks} checks, {total_failures} failures")
        if total_checks == 0:
            print("FAIL no checks ran")
            sys.exit(1)
        sys.exit(1 if (total_failures or bad_rc) else 0)
    for name, fn in tests:
        root = tempfile.mkdtemp(prefix="np_tools_")
        try:
            fn(root)
        except Exception:
            global failures
            failures += 1
            print("FAIL", name, "raised:")
            traceback.print_exc()
        finally:
            shutil.rmtree(root, ignore_errors=True)
    print(f"{checks} checks, {failures} failures")
    if checks == 0:
        print("FAIL no checks ran")
        sys.exit(1)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()

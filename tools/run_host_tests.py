"""Runs the host tests (tests/host/run_*_test.bat) and judges each by its own summary line.

  py -3 -I tools/run_host_tests.py [--only NAME ...] [--dir FOLDER] [--timeout SECONDS] [--jobs N]

NAME is a runner's middle part (run_np_files_test.bat -> np_files). --dir (tests: another folder of runners) defaults
to this repository's tests/host.
--timeout is the limit for each runner (default 600 s): a runner still running then is stopped with its child
processes and reported "did not run (timed out after N s)", which fails the run.
--jobs (-j) is how many runners to run at once (default 1: one after another; >1 gives each runner its own TEMP/TMP
subdirectory so parallel runners never collide on shared output folders such as %TEMP%\\doa4_suitconv_test).
When Visual Studio's developer environment is already loaded in this process (VSCMD_VER, INCLUDE and LIB all set),
DOA4_VSDEVCMD is pointed at a no-op batch file for child runners so 140 runners do not re-run VsDevCmd.bat 140 times.
Each runner runs as `cmd /d /c <runner>` in its own folder with no input; never through `start /wait`, which hides the
exit code (observation 0354). A runner passes only if its summary line says it passed, with at least one check, AND
it exits 0. A runner that prints no summary line never passes ("did not run"). Its summary line is the last line of
its output in its test's own shape (SUMMARY_SHAPES below, checked against the test sources by
tests/tools/test_release_tools.py); a runner not named there prints "PASSED: N checks, 0 failures" / "FAILED: ...".
The submit_snapshot entry is the SDK's test, not this repository's: it is pinned by test_linux_sdk_list, not by
test_table_matches_sources.
Prints one line per runner, "<name>: passed N" (N = its check count; a summary without a count prints
"<name>: passed"), "<name>: FAILED (<summary line>; exit N)" or "<name>: did not run (no summary line; exit N)",
then, for a runner that did not pass, the last 40 lines of its output, and for one that passed, its lines that say
SKIPPED (a group that did not run, such as one whose game folder is not set); at the end a count line. Exit 0 only if
every runner passed. The environment passes through to the runners (REXSDK_DIR, DOA4_VSDEVCMD, DOA4_LLVM_BIN, DOA4_CI,
DOA4_NP_GAME_DIR ...).
"""
import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
TAIL = 40
DEFAULT_TIMEOUT = 600  # seconds per runner
# Longest runners submitted first when --jobs > 1 so slow tests do not become tail stragglers.
SLOW_FIRST = (
    "np_online", "suitconv_job", "doa2u_runtime", "suitconv_convert", "extras_copies",
    "rpo_live_stats", "rpo_live_rooms", "suitconv_golden", "rpo_live_start", "suitconv_fixes_posix",
    "colourgen", "rpo_live_qos", "rpo_client", "rpo_name_field", "rpo_carrier",
    "colour_costumes", "suitconv_slim", "np_exec", "np_link", "np_live",
)
# Timing-sensitive runners that assert tight real-time budgets (e.g. rp_meet's 20 ms rename retry window) and must run
# alone after the parallel pool so concurrent compiles do not preempt them on 4-vCPU CI runners.
SERIAL_ONLY = ("rp_meet",)

DEFAULT = (re.compile(r"PASSED: (\d+) checks, 0 failures"), re.compile(r"FAILED: \d+ checks, \d+ failures"))
# Runners whose tests print "<name>: all checks passed" / "N check(s) failed" (no check count).
ALL_CHECKS_PASSED = ("afs_overlay", "backup", "costumes", "extras", "gamefiles", "graphics", "photo", "photo_service", "photo_watch",
                     "photo_win", "setup_flow", "setup_win", "suits", "suits_bust", "suits_labels", "suits_manifest", "toml_upsert", "tweaks",
                     "unlocks", "xdvdfs")
SPECIAL = {
    # speakers_host_test.cpp
    "speakers": (re.compile(r"all speakers checks passed"), re.compile(r"\d+ FAILED")),
    # dpps_host_test.cpp prints hashes and this verdict line (its exit code also needs the control lane)
    "dpps": (re.compile(r"canonical NaN results all 0xFFC00000 and the redirect agrees with the SDK function: yes"),
             re.compile(r"canonical NaN results all 0xFFC00000 and the redirect agrees with the SDK function: NO")),
    # the SDK's tests, not this repository's: rexglue-sdk tests/host/, which the Linux job
    # runs from tests/host/posix_sdk_manifest.txt (tools/run_host_tests_posix.py --repo <SDK>)
    "submit_snapshot": (re.compile(r"submit_snapshot host test: (\d+) checks, 0 failures"),
                        re.compile(r"submit_snapshot host test: \d+ checks, [1-9]\d* failures")),
    "upload_segment": (re.compile(r"upload_segment host test: (\d+) checks, 0 failures"),
                       re.compile(r"upload_segment host test: \d+ checks, [1-9]\d* failures")),
}


def shape_kind(name):
    """'speakers' / 'dpps' / 'submit_snapshot' / 'all_checks' / 'default': which summary line runner `name` prints."""
    if name in SPECIAL:
        return name
    if name in ALL_CHECKS_PASSED:
        return "all_checks"
    return "default"


def summary_shapes(name):
    """(pass regex, fail regex) for runner `name`; a pass regex's group 1, if any, is the check count."""
    kind = shape_kind(name)
    if kind in SPECIAL:
        return SPECIAL[kind]
    if kind == "all_checks":
        return re.compile(re.escape(name) + r": all checks passed"), re.compile(r"\d+ check\(s\) failed")
    return DEFAULT


def judge(name, output, code):
    """('passed', count or None, line) / ('FAILED', None, why) / ('did not run', None, why)."""
    pass_re, fail_re = summary_shapes(name)
    last = None
    for line in output.splitlines():
        line = line.strip()
        if pass_re.fullmatch(line) or fail_re.fullmatch(line):
            last = line
    if last is None:
        return "did not run", None, f"no summary line; exit {code}"
    m = pass_re.fullmatch(last)
    if not m:
        return "FAILED", None, f"{last}; exit {code}"
    count = int(m.group(1)) if m.groups() else None
    if count == 0:
        return "FAILED", None, f"{last} (no check ran); exit {code}"
    if code != 0:
        return "FAILED", None, f"{last}; exit {code}"
    return "passed", count, last


def runners(folder):
    """{name: path} of every run_<name>_test.bat in `folder`."""
    out = {}
    for f in sorted(os.listdir(folder)):
        m = re.fullmatch(r"run_(\w+)_test\.bat", f, re.IGNORECASE)
        if m:
            out[m.group(1)] = os.path.join(folder, f)
    return out


def run_one(path, timeout=DEFAULT_TIMEOUT, env=None):
    """(output, exit code); exit code None when the runner was still running after `timeout` seconds (it and its child
    processes are then killed, and the output so far is returned)."""
    flags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0  # a hidden console: no window on the user's desktop
    p = subprocess.Popen(["cmd.exe", "/d", "/c", path], cwd=os.path.dirname(path), stdin=subprocess.DEVNULL,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, creationflags=flags)
    try:
        out, _ = p.communicate(timeout=timeout)
        return out.decode("utf-8", errors="replace"), p.returncode
    except subprocess.TimeoutExpired:
        # kill the whole tree: the runner's compiler and test exe are children of cmd, and keep the pipe open
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                       creationflags=flags)
        try:
            out, _ = p.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            out = b""
        return out.decode("utf-8", errors="replace"), None


def _schedule_order(names):
    """Slowest known runners first (longest-processing-time scheduling), then the rest alphabetically."""
    rank = {n: i for i, n in enumerate(SLOW_FIRST)}
    return sorted(names, key=lambda n: (rank.get(n, len(SLOW_FIRST)), n))


def select_shard(names, shard_spec):
    """Round-robin partition of _schedule_order(names) for 'K/N' (1 <= K <= N), balancing SLOW_FIRST across shards."""
    parts = (shard_spec or "").split("/")
    if len(parts) != 2 or not all(p.isdigit() for p in parts):
        raise ValueError(f"invalid shard {shard_spec!r} (expected K/N)")
    idx, total = int(parts[0]), int(parts[1])
    if total < 1 or idx < 1 or idx > total:
        raise ValueError(f"invalid shard {shard_spec!r} (need 1 <= K <= N)")
    ordered = _schedule_order(names)
    return [n for i, n in enumerate(ordered) if i % total == idx - 1]


def _append_lld_cl(env):
    """Append -fuse-ld=lld -Qunused-arguments to _CL_ so clang-cl links via lld-link instead of MSVC link.exe."""
    out = dict(env)
    cur = out.get("_CL_", "").strip()
    add = "-fuse-ld=lld -Qunused-arguments"
    out["_CL_"] = f"{cur} {add}".strip() if cur else add
    return out


def _prepare_vsdev_noop(scratch_dir):
    """When Visual Studio's environment is already loaded in this process, point DOA4_VSDEVCMD at a no-op batch file so
    140 runners do not each re-run VsDevCmd.bat."""
    if os.name != "nt":
        return None
    if not (os.environ.get("VSCMD_VER") and os.environ.get("INCLUDE") and os.environ.get("LIB")):
        return None
    noop = os.path.join(scratch_dir, "noop_vsdev.bat")
    with open(noop, "w", encoding="ascii", newline="\r\n") as f:
        f.write("@exit /b 0\n")
    return noop


def main(argv=None):
    ap = argparse.ArgumentParser(description="Runs the host tests and judges each by its own summary line.")
    ap.add_argument("--only", nargs="+", metavar="NAME", help="run only these runners (run_<NAME>_test.bat)")
    ap.add_argument("--dir", default=os.path.join(REPO, "tests", "host"), help="the runners' folder (tests: another one)")
    ap.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT, help="seconds each runner may take (default 600)")
    ap.add_argument("-j", "--jobs", type=int, default=1, help="runners to run in parallel (default 1)")
    ap.add_argument("--shard", default=None, help="run shard K/N (1 <= K <= N); falls back to HOST_TESTS_SHARD env")
    ap.add_argument("--lld", action="store_true", help="link via lld-link (_CL_=-fuse-ld=lld -Qunused-arguments)")
    a = ap.parse_args(argv)
    if a.jobs < 1:
        print(f"run_host_tests: --jobs must be at least 1 (got {a.jobs})")
        return 1
    found = runners(a.dir) if os.path.isdir(a.dir) else {}
    if not found:
        print(f"run_host_tests: no runner (run_*_test.bat) in {a.dir}")
        return 1
    names = sorted(found)
    if a.only:
        unknown = [n for n in a.only if n not in found]
        if unknown:
            print(f"run_host_tests: no runner named {', '.join(unknown)} in {a.dir}")
            return 1
        names = [n for n in names if n in a.only]
    shard_spec = a.shard if a.shard is not None else os.environ.get("HOST_TESTS_SHARD")
    if shard_spec:
        try:
            names = select_shard(names, shard_spec)
        except ValueError as e:
            print(f"run_host_tests: {e}")
            return 1
        print(f"run_host_tests: shard {shard_spec}: {len(names)} runners", flush=True)
    use_lld = a.lld or os.environ.get("DOA4_HOST_TESTS_LLD") == "1"
    tally = {"passed": 0, "FAILED": 0, "did not run": 0}
    long_temp = os.path.realpath(tempfile.gettempdir())
    scratch = tempfile.mkdtemp(prefix="doa4_host_tests_", dir=long_temp)
    try:
        noop_vsdev = _prepare_vsdev_noop(scratch)
        base_env = None
        if noop_vsdev is not None or (use_lld and os.name == "nt"):
            base_env = dict(os.environ)
            if noop_vsdev is not None:
                base_env["DOA4_VSDEVCMD"] = noop_vsdev
            if use_lld and os.name == "nt":
                base_env = _append_lld_cl(base_env)
        lock = threading.Lock()

        def exec_one(name):
            sub_temp = None
            env = base_env
            if a.jobs > 1:
                sub_temp = os.path.join(scratch, f"t_{name}")
                os.makedirs(sub_temp, exist_ok=True)
                env = dict(base_env if base_env is not None else os.environ)
                env["TEMP"] = env["TMP"] = sub_temp
            try:
                output, code = run_one(found[name], a.timeout, env=env)
            finally:
                if sub_temp is not None:
                    shutil.rmtree(sub_temp, ignore_errors=True)
            if code is None:  # a hung runner never passes, whatever it printed before it hung
                verdict, count, why = "did not run", None, f"timed out after {a.timeout:g} s"
            else:
                verdict, count, why = judge(name, output, code)
            with lock:
                tally[verdict] += 1
                if verdict == "passed":
                    print(f"{name}: passed" + (f" {count}" if count is not None else ""))
                    for line in output.splitlines():
                        if "SKIPPED" in line:
                            print(f"    | {line.rstrip()}")
                    sys.stdout.flush()
                else:
                    print(f"{name}: {verdict} ({why})", flush=True)
                    lines = output.splitlines()
                    earlier_fails = [l for l in lines[:-TAIL] if "FAIL" in l]
                    for line in earlier_fails[:20]:
                        print(f"    | {line.rstrip()}")
                    for line in lines[-TAIL:]:
                        print(f"    | {line.rstrip()}")
                    sys.stdout.flush()

        if a.jobs == 1 or len(names) <= 1:
            for name in names:
                exec_one(name)
        else:
            serial = [n for n in names if n in SERIAL_ONLY]
            parallel = _schedule_order([n for n in names if n not in SERIAL_ONLY])
            if parallel:
                with concurrent.futures.ThreadPoolExecutor(max_workers=min(a.jobs, len(parallel))) as pool:
                    futs = [pool.submit(exec_one, name) for name in parallel]
                    for fut in futs:
                        fut.result()
            for name in serial:
                exec_one(name)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print(f"run_host_tests: {len(names)} runners: {tally['passed']} passed, {tally['FAILED']} failed, "
          f"{tally['did not run']} did not run")
    return 0 if tally["passed"] == len(names) else 1


if __name__ == "__main__":
    sys.exit(main())

"""The pair driver of the retail DOA ONLINE proof (Task 3): starts one, two or three copies of the game as scripted record
sessions, steps them through a scenario file by what each copy reports, ends every copy it started and writes a verdict.

  py -3 -I tools/rp_pair.py NAME --exe EXE --runs DIR --scenario FILE [--solo] [--rp log|on|online] [--fix LIST] [--ping MS]
      [--poke-copy 1|2 --poke FRAME] [--stats-copy N=empty] [--userdata DIR] [--userdata-1 DIR] [--userdata-2 DIR]
      [--same-identity] [--mask-1 M] [--mask-2 M] [--index-1 1|2] [--index-2 1|2] [--name-1 NAME] [--name-2 NAME] [--cache DIR]
      [--timeout S] [--take-timeout S] [--quit-grace S] [--stall-timeout S] [--diag] [--answers FILE] [--quiet-pc]
      [--xma-trace] [--extras-request] [--server-run-dir D [--server-delay-ms N] [--server-counts-wait S]
      [--block-direct-copy 1|2|3] [--server-build ID] [--server-room-cap N] [--server-set KEY=N]...]
      [--delay-1 auto|N] [--delay-2 auto|N] [--cvar-1 NAME=VALUE]... [--cvar-2 NAME=VALUE]... [--ulp-probe]
      [--sim-1 D,J,L] [--sim-2 D,J,L] [--sim-seed N] [--match-wait-ms N] [--match-repeats N] [--match-scope N]
      [--freeze-2 AT_S,FOR_S] [--drop-end-acks]
      [--copies 2|3 [--userdata-3 DIR] [--mask-3 M] [--delay-3 auto|N] [--cvar-3 NAME=VALUE]...]

Room-cap trial (RC-0): --copies 3 (with --rp online and --server-run-dir only, never --solo) runs a third copy, NAME_3, like
copies 1 and 2 under --rp online with the local server (launched 1, 2, 3; every per-copy guard, ending and judging covers
it; it has no --index-3 or --name-3: its verdict line says index 3 name PLAYER3, which online never uses), and the
scenario's who-words 3 (copy 3) and all (every copy that runs); `both` stays copies 1 and 2. --server-room-cap N passes
--room-cap N to the server's start (the members a room holds, 1 to 16; the server's default is 2). Without --copies 3 and
--server-room-cap nothing of a run changes. Server limits Task 13: --server-set KEY=N (repeatable, with --server-run-dir
only) passes --set KEY=N to the server's start after --room-cap, in the order given (KEY and N as rpo_server.py refuses
them, each key once); the verdict file then has the line "server sets: KEY=N ...".

Match wait (MW plan Task 6; all with --rp online only): --sim-N D,J,L gives copy N (1 or 2) DOA4_RPO_SIM=D,J,L (the game's
test-only network simulator: delay ms, jitter ms, loss per cent) and --sim-seed N gives every copy DOA4_RPO_SIM_SEED=N,
with and without --server-run-dir; --match-wait-ms, --match-repeats and --match-scope give every copy the game's cvars
rpo_match_wait_ms, rpo_match_repeats and rpo_match_scope; --freeze-2 AT_S,FOR_S suspends copy 2's process AT_S seconds
after the first fight-hash line of copy 2 and resumes it FOR_S seconds later, through the process handle the driver holds
(class Freeze); --drop-end-acks (Task 8b) gives every copy DOA4_RPO_SIM_DROP_END_ACKS=1, with and without --server-run-dir
(the copy loses the first end acknowledgement it sends at each match end). Nothing in the verdict proves that the game
applied the simulator, the drop or the cvars (README).

Run folders <DIR>/NAME_1 and <DIR>/NAME_2 (only NAME_1 with --solo; also NAME_3 with --copies 3), each with ud (a copy of the save), out (the session's
folder, DOA4_NP_DIR), game.log (and game.<N>.log if the game's log rolled over at its size limit; the verdict reads them all,
oldest first), command.txt, start.txt, pid.txt, stdout.txt (and answers.txt with --answers; with --extras-request each copy's
DOA4_EXTRAS_REQUEST names extras_request_none.txt in its run folder, which is never created); the meeting
folder <DIR>/NAME_meet (created
empty, DOA4_RP_DIR of both copies); the verdict <DIR>/NAME_pair.txt, whose first line is the verdict (written as
NAME_pair.txt.tmp and renamed when whole; it names the build, snapshot.txt beside the exe, and each copy's mode line). Exit 0 only for the
verdict "ok"; 1 for a run that is not ok ("failed: ..." or "not judged: ..."); 2 for a refusal ("refused: ..."). A refusal
found before anything is created prints the verdict and writes nothing, so the same command can run once the cause is gone.
Such refusals come in three stages, each ending the run before the next (refuse first, look later): the text of the options
(NAME is a plain name: letters, digits, _ . -; no file system call is made); then the guard of the user's save; only then
what the disk shows through the options (the scenario, the exe, the save sources, an existing NAME_1, NAME_2, NAME_pair.txt
or NAME_pair.txt.tmp, a NAME_meet that is not empty).

The scenario grammar, what a wait reads (R15), the frame source of `frames`, the request hand-over and the verdict file are
described in tools/np_scripts/rp/README.txt.

Process safety: the driver puts itself into a job object of its own with JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE before it
starts anything, so every process it creates is a member of that job from the moment Windows creates it (an interrupt
between creating a copy and recording its handle cannot leave the copy behind), and a driver that is itself killed takes its
copies with it. It ends a copy through the process handle it holds (Popen.kill, TerminateProcess on that handle) first, before
it asks its job anything; a copy whose launch was interrupted before its handle was recorded, and every other process (a
copy's children), it ends only as a member of its own job: each member pid is opened and ended only after IsProcessInJob
confirms that the opened process belongs to the driver's job. It never ends a process by image name or by parent pid, and
starts no helper process to end one. Before every launch, and at most once a second during the run (the 0.1 s poll reads
only files and the copies' handles in between), it lists running processes (Toolhelp, no helper process): before a launch a
dead_or_alive_4.exe it did not start (GAME_IMAGE) refuses the run; during the run one that appears ends the copies within
about a second ("not judged: <image> pid <n> started during the run"). The user's other programs (OTHER_IMAGES: deadlock.exe,
RocketLeague.exe, chrome.exe) do the same only to a run given --quiet-pc (one that needs a quiet PC); any other run goes on
beside them and is judged as if they were absent (the user's rule of 2026-11-16, Task 8). Every verdict file says which kind
of run it was and which of them any listing of the run saw ("quiet pc: ...", "made beside: ..."). Copies start directly from
the exe with an argument list, minimized without activation (np_run.hidden_startupinfo()).

The local server (real online Task 18, rulings R177-R192): with --server-run-dir D (a folder with a path element named
np_runs, outside this checkout; with --rp online or without --rp) the driver runs `<python> -I SERVER_TOOL start
--run-dir D --build m1-dev5 [--debug-delay-ms N]` (tools/rpo_server.py, hidden, waited for, its output in NAME_server.txt;
--server-build ID, release plan Task 2, with --rp online only, puts ID in place of m1-dev5: a pair of a release-option
exe, whose build id is DOA4_NETPLAY_VERSION, gives that version; ID is letters, digits, '.', '_' and '-', not starting
with '-')
after every refusal and before the first launch; a start that fails, or after which D/server.pub is not 64 hex digits,
refuses the run (and runs `stop` when D/server.pid names a server that start launched, server_ours). Under --rp online
each copy then gets DOA4_RPO_SERVER=127.0.0.1:7400, DOA4_RPO_KEY=<the key in D/server.pub> and DOA4_RPO_ALLOW_PRIVATE=1 instead of the caller's DOA4_RPO_* values, and with --block-direct-copy N (Phase 6 Task 24b) copy N alone also DOA4_RPO_BLOCK_DIRECT=1. The server it starts is a
member of the driver's job: the ending (end_all) leaves exactly the pid in D/server.pid alone, then the driver waits up to
--server-counts-wait seconds for a new `counts` line in D/server.log, then runs `SERVER_TOOL stop --run-dir D` (the one
helper process the driver starts to end a process: by the pid the tool recorded, never by image name; once, unless a
`server stop` step ran it) and copies D/server.log to NAME_server.log, and only then lists what is left running.
"""
import argparse
import ctypes
import math
import os
import re
import shutil
import signal
import stat
import struct
import subprocess
import sys
import time
import traceback
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # py -3 -I does not put the script's folder on the path
sys.dont_write_bytecode = True  # importing np_run must not leave a __pycache__ in the tools folder
import np_run  # noqa: E402  (hidden_startupinfo, limit_cpus, judge, DOA4_ROOT, GAME_DIR, SDL_PADS)

# The images the driver looks for in every process listing. The game: one the driver did not start refuses every run before a
# launch and ends it during the run (the user's own game or another session's test game; R14). The user's other programs
# (the user's rule of 2026-11-16, Task 8): they refuse or end only a run given --quiet-pc; every verdict file names the ones
# seen ("made beside:"). Compared without regard to case.
GAME_IMAGE = "dead_or_alive_4.exe"
OTHER_IMAGES = ("deadlock.exe", "RocketLeague.exe", "chrome.exe")
# X1 (review of fix round 5): the variables gettext reads to find argparse's message catalogue; main takes them out of the
# environment while it builds and runs its parser, so no value of theirs can steer a file system call before stage 1.
LOCALE_VARS = ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG")
# R174: a number as the game's Number() takes DOA4_RP_PING and DOA4_RP_POKE (src/retail/rp_switch.cpp:34-40): ASCII digits
# only, no leading zero (the single digit 0 is zero), at most 9 digits.
GAME_NUMBER = r"0|[1-9][0-9]{0,8}"

# The request files a record session reads from its out folder every 15 frames and deletes when it takes them
# (src/net/np_session.cpp PollRequests, Take).
REQUESTS = {"pad": "np_pad.on", "shot": "np_shot.on", "quit": "np_ctl.on"}
# (Task 18, R181: ud/online/rpo.log is the copy's rpo.log under DOA4_RP=online, <user data root>/online/rpo.log,
# src/retail/rpo_live.cpp:159; the copy's user data root is <run>/ud)
WAIT_FILES = ("game.log", "out/live_calls.log", "out/rp_fight_hash.txt", "ud/online/rpo.log")
RPO_WAIT_FILE = "ud/online/rpo.log"
# Fix round 1 (F1, R194a): the first line of a start in rpo.log, "<seq> f=<frame> rpo.log: start at <ISO local>, pid <pid>,
# appended" (src/retail/rp_log.cpp OnlineStartLine / StartLine, <pid> = the game's _getpid(): the process the driver
# started). A wait on rpo.log reads only the lines after the start line carrying this copy's pid.
RPO_START_RE = re.compile(r"(?:^|\s)rpo\.log: start at \S+, pid ([0-9]+), appended$")
# The game's log (--log_file) and its rolled files (game_log_files). A copy is started with the log's size limit raised
# (sdk src/core/logging.cpp: the cvar log_max_file_size_mb, default 5, range 1 to 100, read once at start) so that a
# two-match run under --diag does not roll; the verdict reads every file anyway, so a run that rolls is still judged.
GAME_LOG = "game.log"
ROLLED_LOG_RE = re.compile(r"game\.([1-9][0-9]*)\.log")
LOG_LIMIT_ARG = "--log_max_file_size_mb=64"
# U4 (look-around): the SDK's XMA trace switch (cvar xma_trace, off by default; "[xma_trace] ..." lines in game.log), set
# for every copy by --xma-trace and by nothing else (never in the shared np_runs/rp/bin toml).
XMA_TRACE_ARG = "--xma_trace=true"
# F1 (input delay pairs): --delay-k VALUE gives copy k the game's two input delay cvars, netplay_delay_auto (bool) and
# netplay_delay (2 to 8): auto -> --netplay_delay_auto=true; N -> --netplay_delay_auto=false --netplay_delay=N. VALUE is auto
# or one digit 2 to 8 (no leading zero, no sign, case as written; Task 5c: the user's 2-8, 2026-11-30); anything else is a
# text problem of stage 1.
DELAY_VALUE_RE = r"auto|[2-8]"


def delay_args(value):
    """The game arguments of a --delay-k value that passed DELAY_VALUE_RE; [] for None (the option not given)."""
    if value is None:
        return []
    if value == "auto":
        return ["--netplay_delay_auto=true"]
    return ["--netplay_delay_auto=false", f"--netplay_delay={value}"]


# Unlock parity Task 2b: --cvar-k NAME=VALUE (repeatable) gives copy k one of the game's own cvars (doa4_...) as
# --NAME=VALUE, in the order given. VALUE is one argv value (no spaces); the whole text is CVAR_RE or a text problem of
# stage 1.
CVAR_RE = r"doa4_[a-z0-9_]+=[A-Za-z0-9_.-]+"


def cvar_args(values):
    """The game arguments of a copy's --cvar-k values that passed CVAR_RE; [] for None (the option not given)."""
    return [f"--{value}" for value in values or []]


# Match wait (MW plan Task 6): --sim-1 / --sim-2 D,J,L as the game reads DOA4_RPO_SIM (src/retail/rp_switch.cpp SimText:
# three unsigned decimal fields of 1 to 5 digits joined by commas; delay and jitter at most 10000, loss at most 100).
SIM_RE = r"([0-9]{1,5}),([0-9]{1,5}),([0-9]{1,5})"
SIM_MAX = (10000, 10000, 100)
# The game's match cvars: (option, cvar, the largest value, the range as a refusal names it); the game clamps, the driver
# passes the text as given. One or two digits, no leading zero.
MATCH_OPTIONS = (("match_wait_ms", "rpo_match_wait_ms", 16, "0 to 16"), ("match_repeats", "rpo_match_repeats", 4, "0 to 4"),
                 ("match_scope", "rpo_match_scope", 1, "0 or 1"))
MATCH_VALUE_RE = r"0|[1-9][0-9]?"
# --freeze-2 AT_S,FOR_S: two whole or decimal numbers of seconds; AT_S at most FREEZE_AT_MAX, FOR_S above 0 and at most
# FREEZE_FOR_MAX.
FREEZE_RE = r"([0-9]+(?:\.[0-9]+)?),([0-9]+(?:\.[0-9]+)?)"
FREEZE_AT_MAX = 600.0
FREEZE_FOR_MAX = 30.0
PROCESS_IS_TERMINATING = 0xC000010A  # NtSuspendProcess' NTSTATUS for a process that has ended (measured, review6 M1)


def sim_ok(value):
    """Whether the game takes `value` as DOA4_RPO_SIM (SimText's rule)."""
    m = re.fullmatch(SIM_RE, value)
    return bool(m) and all(int(x) <= top for x, top in zip(m.groups(), SIM_MAX))


def match_args(a):
    """The game arguments of the match options given (MATCH_OPTIONS' order); [] for none."""
    return [f"--{cvar}={getattr(a, opt)}" for opt, cvar, _, _ in MATCH_OPTIONS if getattr(a, opt, None) is not None]


def freeze_times(value):
    """(AT_S, FOR_S) of a --freeze-2 value, or None when it is not one (AT_S at most FREEZE_AT_MAX, FOR_S above 0 and at
    most FREEZE_FOR_MAX)."""
    m = re.fullmatch(FREEZE_RE, value)
    if not m:
        return None
    at_s, for_s = float(m.group(1)), float(m.group(2))
    return (at_s, for_s) if at_s <= FREEZE_AT_MAX and 0 < for_s <= FREEZE_FOR_MAX else None


VERBS = ("pad", "wait", "shot", "frames", "quit")
START_SCRIPT = "connect 0 1\n"  # the copy's start script: user 0 connected, no input (the scenario's pad lines follow)
SEED = "7"
PORT_BASE = 7300  # the host socket of copy index i is 127.0.0.1:(7300 + i) under DOA4_RP=on
NAME_RE = re.compile(r"[A-Z0-9]{1,15}")
RUN_NAME_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]*")

# What the game prints (src/retail/rp_log.cpp AtStart), from the tag on; the socket line is Task 5's.
RP_TAG = "[doa4][RP]"
MUTE_PREFIX = "[doa4][RP] audio_mute="
MUTE_LINE = "[doa4][RP] audio_mute=true"
LIFTED_LINE = "[doa4][RP] the DOA ONLINE block is lifted"
SWITCH_PROBLEMS = ("[doa4][RP] switch refused: ", "[doa4][RP] live_calls.log not opened: ",
                   # real online Task 12 (DOA4_RP=online, src/retail/rp_log.cpp AtStart)
                   "[doa4][RP] rpo.log not opened: ", "[doa4][RP] DOA4_RP=online refused in a session process")
# Real online Task 12: under --rp online a copy gets DOA4_RP=online and, from the caller's environment (which REMOVED_ENV
# otherwise keeps from the copies), these settings when set (src/retail/rp_switch.h); no DOA4_RP_INDEX, _NAME or _DIR.
# M1 B3 Task 7 (R349): also the board test switch DOA4_RPO_BOARD_TEST (src/retail/rp_live.cpp Install reads it from the
# environment under DOA4_RP=online, R334; rpo_live.h SetBoardTest). Under --server-run-dir none of these is passed.
# MW plan Task 6: also the network simulator's two (--sim-N and --sim-seed override them, and work under --server-run-dir);
# Task 8b: and the end-ack drop (--drop-end-acks, the same way).
RPO_PASS = ("DOA4_RPO_SERVER", "DOA4_RPO_KEY", "DOA4_RPO_UDP_PORT", "DOA4_RPO_ALLOW_PRIVATE", "DOA4_RPO_BLOCK_DIRECT",
            "DOA4_RPO_BOARD_TEST", "DOA4_RPO_SIM", "DOA4_RPO_SIM_SEED", "DOA4_RPO_SIM_DROP_END_ACKS",
            "DOA4_RPO_SIM_REFUSE_LOADS", "DOA4_RPO_SIM_DESYNC",
            "DOA4_RPO_ROLLBACK", "DOA4_RPO_ROLLBACK_WINDOW")
# The mode line, printed once live_calls.log is open: "[doa4][RP] DOA4_RP=log: Live calls logged, nothing answered" or
# "[doa4][RP] DOA4_RP=on: copy <i> name <NAME> dir <dir> ping <ms> poke <frame|none> stats <keep|empty> answers <file|none>".
MODE_PREFIX = "[doa4][RP] DOA4_RP="
SOCKET_PREFIX = "[doa4][RP] socket: "
SOCKET_LINE = "[doa4][RP] socket: copy {n} guest 10.99.0.{n}:1000 host 127.0.0.1:{port}"
# Task 5's lines for the options of R32: --diag (DOA4_RP_DIAG=1) and --answers (DOA4_RP_ANSWERS=<run>/answers.txt).
DIAG_LINE = "[doa4][RP] diagnostics on"
ANSWERS_PREFIX = "[doa4][RP] answers: "
ANSWERS_LINE = "[doa4][RP] answers: {skip} skip, {result} result"

POLL = 0.1
LIST_EVERY = 1.0  # seconds between two process listings during the run (B: a listing costs about 5 ms)
END_WAIT_S = 15
CREATE_SUSPENDED = 0x00000004
RANKS = ("refused", "not judged", "failed")
# The caller's variables a copy never gets: the switches of this driver's own runs (DOA4_) and the game's log settings
# (REX_, SPDLOG_: sdk src/core/logging.cpp reads REX_LOG_LEVEL and SPDLOG_LEVEL, which can hide the info lines the verdict
# needs, and REX_LOG_CS, REX_LOG_LAZY_OBJECTS, REX_PRESENT_CALL_LOG change what it logs).
REMOVED_ENV = ("DOA4_", "REX_", "SPDLOG_")
# Real online Task 21 (R264): with --extras-request each copy gets DOA4_EXTRAS_REQUEST=<its run folder>\EXTRAS_REQUEST_FILE,
# a file the driver never creates. A record copy (np::Active()) with the switch set stands in for an offline game: the
# costume-count raise and the save's count sync run (src/doa4_suits_hooks.cpp CountCopyOffline, src/dead_or_alive_4_app.h
# SyncCostumeCounts) and the language dropdown takes its pick (src/doa4_language_hooks.cpp SessionActive); the game's
# PollExtrasRequest finds no file there and makes no request.
EXTRAS_REQUEST_FILE = "extras_request_none.txt"
# The folder that holds this repository's worktree (tools/ is in the worktree): its userdata is the user's save whatever
# DOA4_ROOT says (R12).
REPO_PARENT = os.path.dirname(os.path.dirname(HERE))

# Seams for the checks (tests/tools/test_np_tools.py, section rp_pair): how a copy is created and how the driver waits.
LAUNCH = subprocess.Popen
sleep = time.sleep
# Real online Task 18 (R178): the tool that starts and stops the local server, run as `<python> -I SERVER_TOOL start|stop
# --run-dir D ...`. A seam for the checks (they put tests/tools/fake_rpo_server.py here); no option or variable sets it.
SERVER_TOOL = os.path.join(HERE, "rpo_server.py")
# The build id the local server serves when --server-build is not given: the default and test builds' kBuildId
# (src/retail/rpo_config.h, ledger R60). The release build's kBuildId is DOA4_NETPLAY_VERSION (release plan Task 1):
# a pair of a release-option exe passes --server-build <that version> (release plan Task 2).
SERVER_BUILD = "m1-dev5"
SERVER_BUILD_RE = re.compile(r"[A-Za-z0-9._][A-Za-z0-9._-]*")  # --server-build: one argv value for rpo_server.py --build
# room-cap trial (RC-0, ruling R1): --server-room-cap, the whole text, then 1..16 (server/internal/rooms/rooms.go:64 MaxCap;
# tools/rpo_server.py refuses the same values)
ROOM_CAP_RE = re.compile(r"[1-9][0-9]?")
ROOM_CAP_MAX = 16
# server limits Task 13 (SL-T13c): --server-set KEY=N, passed to rpo_server.py start as --set KEY=N; copies of rpo_server.py's
# SET_KEYS and SET_RE (this tool does not import it; a check compares the two)
SET_KEYS = ("tcp_conns", "tcp_conns_per_addr", "handshakes_per_addr", "handshakes", "refuse_slots",
            "new_players_per_addr_burst", "new_players_per_addr_per_h", "new_players_burst", "new_players_per_h",
            "relay_bytes_per_player_day", "max_rooms_per_addr")
SET_RE = re.compile(r"([a-z_]+)=([1-9][0-9]{0,9})")
SERVER_ADDR = "127.0.0.1:7400"  # where rpo_server.py's server listens (rpo_server.py HOST, PORT)
SERVER_COUNTS_WAIT = 75.0  # --server-counts-wait's default, seconds (the server writes a counts line once a minute)
SERVER_STOP_TIMEOUT = 120.0  # seconds the stop tool may take (rpo_server.py stop waits up to 10 s for the pid to end)
SERVER_KEY_RE = re.compile(r"[0-9A-Fa-f]{64}")  # D/server.pub's text after strip (rp_switch.cpp KeyText: 64 hex digits)
# review T2: the start's line for a server it launched and left running (rpo_server.py start: "no 'listening' line from
# pid N within 15 s (it is left running; run stop)")
SERVER_LATE_RE = re.compile(r"no 'listening' line from pid ([0-9]+) ")
SERVER_COUNTS = "counts "  # a server.log counts line holds this (server/internal/logx/logx.go Tick: "<date> <time> counts a=1 ...")
# R190: what the online mode line holds when the copy took both variables (src/retail/rp_log.cpp:265-267 prints the
# variables' names, never their values)
SERVER_MODE_PART = ", server DOA4_RPO_SERVER, key DOA4_RPO_KEY, "
CREATE_NO_WINDOW = 0x08000000
# Fix round 1 (F2, R194b): the stop tool's two exit-0 texts for a server that was not running (tools/rpo_server.py:140-148)
SERVER_GONE_RE = re.compile(r"rpo_server: (no server\.pid in .*: nothing to stop|pid [0-9]+ is not a running d4ro-server: "
                            r"nothing ended, server\.pid removed)")


def server_gone_line(lines):
    """The stop tool's output line that says the server was not running (SERVER_GONE_RE, the whole line), else None."""
    return next((l.strip() for l in lines if SERVER_GONE_RE.fullmatch(l.strip())), None)


class StepFailure(Exception):
    """A step (or the run) cannot go on: the run fails with this text."""


class Refusal(Exception):
    """The run is refused (after something was created): the verdict is 'refused: <text>'."""


class NotJudged(Exception):
    """The run cannot be judged (a watched game started during it): the verdict is 'not judged: <text>'."""


# --- the scenario -----------------------------------------------------------------------------------------------------

class Step:
    def __init__(self, line, text, copies, verb):
        self.line = line
        self.text = text
        self.copies = copies
        self.verb = verb
        self.pad_text = None
        self.file = None
        self.regex = None
        self.seconds = None
        self.frames = None

    def label(self, index):
        return f"step {index} (line {self.line}: {self.text})"


def parse_scenario(text, solo, copies=2):
    """(steps, errors): one step per line `1|2|3|both|all <verb> ...`; blank lines and lines starting with # are skipped.
    Every error is 'line N: ...'. Under --solo `both` is copy 1 and a step for copy 2 is an error. Room-cap trial: `copies`
    is the run's --copies (2 or 3); `all` is every copy that runs (1 under --solo, else 1 to copies, in that order), `3` is
    copy 3 and an error unless copies is 3 (solo or not), `both` is copies 1 and 2 in every run.
    Task 18 (R180): the line `server stop` (the who-word server, the one verb stop, nothing after it) is a step of its own
    (verb server_stop, no copy); any other line starting with the word server is an error. Whether the run has a server
    (--server-run-dir) is read_inputs' rule."""
    steps, errors = [], []
    for no, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue

        def bad(why):
            errors.append(f"line {no}: {why} ({line})")
        parts = line.split(None, 2)
        who = parts[0]
        if who == "server":
            if parts[1:] != ["stop"]:
                bad("a server step is 'server stop' and nothing else")
                continue
            steps.append(Step(no, line, (), "server_stop"))
            continue
        if who not in ("1", "2", "3", "both", "all"):
            bad(f"'{who}' is not a copy (1, 2, 3, both or all)")
            continue
        if len(parts) < 2:
            bad("no verb (pad, wait, shot, frames or quit)")
            continue
        verb, arg = parts[1], (parts[2].strip() if len(parts) > 2 else "")
        if verb not in VERBS:
            bad(f"unknown verb '{verb}' (pad, wait, shot, frames or quit)")
            continue
        if who == "2" and solo:
            bad("a step for copy 2 under --solo (only copy 1 runs)")
            continue
        if who == "3" and copies < 3:
            bad("a step for copy 3 without --copies 3")
            continue
        if who in ("1", "2", "3"):
            ns = (int(who),)
        elif solo:
            ns = (1,)
        else:
            ns = (1, 2) if who == "both" else tuple(range(1, copies + 1))
        step = Step(no, line, ns, verb)
        if verb == "pad":
            lines = [l.strip() for l in arg.split(";") if l.strip()]
            if not lines:
                bad("pad needs script lines: pad <line>; <line>...")
                continue
            step.pad_text = "\n".join(lines) + "\n"
        elif verb in ("shot", "quit"):
            if arg:
                bad(f"{verb} takes no argument")
                continue
        elif verb == "frames":
            if not re.fullmatch(r"[0-9]+", arg) or int(arg) < 1:
                bad("frames needs a frame count of 1 or more: frames <n>")
                continue
            step.frames = int(arg)
        else:
            tokens = arg.rsplit(None, 1)
            if len(tokens) != 2 or ":" not in tokens[0]:
                bad("wait needs <file>:<regex> <seconds>")
                continue
            body, seconds = tokens
            name, _, regex = body.partition(":")
            if name not in WAIT_FILES:
                bad(f"wait reads {', '.join(WAIT_FILES)}, not '{name}'")
                continue
            if not regex:
                bad("wait has an empty regex")
                continue
            try:
                step.regex = re.compile(regex)
            except re.error as e:
                bad(f"wait has a bad regex '{regex}': {e}")
                continue
            if not re.fullmatch(r"[0-9]+(\.[0-9]+)?", seconds) or float(seconds) <= 0:
                bad(f"wait needs seconds above 0 as its last word, not '{seconds}'")
                continue
            step.file, step.seconds = name, float(seconds)
        steps.append(step)
    if not steps and not errors:
        errors.append("line 1: the scenario has no step")
    return steps, errors


# --- refusals before anything -----------------------------------------------------------------------------------------

def valid_name(name):
    """DOA4_RP_NAME's rule (src/retail/rp_switch.cpp ValidName): A-Z, 0-9, 1 to 15 characters."""
    return isinstance(name, str) and NAME_RE.fullmatch(name) is not None


def _key(path):
    return os.path.normcase(os.path.abspath(path))


FILE_ATTRIBUTE_REPARSE_POINT = 0x400
LINK_TAGS = (0xA000000C, 0xA0000003)  # IO_REPARSE_TAG_SYMLINK, IO_REPARSE_TAG_MOUNT_POINT (a junction)
LONG_PREFIX = "\\\\?\\"


def _one_link(path):
    """`path` with its first ancestor (or itself) that is a symbolic link or junction replaced by the link's target; None if
    no component is a link. Only the components of `path` are opened (lstat, readlink), never a link's target."""
    drive, rest = os.path.splitdrive(path)
    parts = [p for p in re.split(r"[\\/]+", rest) if p]
    prefix = drive + os.sep
    for i, part in enumerate(parts):
        prefix = os.path.join(prefix, part)
        try:
            st = os.lstat(prefix)
        except OSError:
            return None
        if getattr(st, "st_file_attributes", 0) & FILE_ATTRIBUTE_REPARSE_POINT and getattr(st, "st_reparse_tag", 0) in LINK_TAGS:
            target = os.readlink(prefix)
            if target.startswith(LONG_PREFIX) and re.match(r"[A-Za-z]:", target[len(LONG_PREFIX):]):
                target = target[len(LONG_PREFIX):]  # (a link to a UNC or device path keeps its two slashes: refused)
            target = os.path.join(os.path.dirname(prefix), target)
            return os.path.abspath(os.path.join(target, *parts[i + 1:]))
    return None


def two_slashes(value):
    """True for a path that starts with two slashes of either kind: a UNC or device spelling (//?/, //./, //host/share/),
    which the text comparison below cannot tell apart from the user's folder. The driver has no use for one."""
    return isinstance(value, str) and re.match(r"[\\/]{2}", value) is not None


TWO_SLASHES = "starts with two slashes (a UNC or device path such as //?/C:/..., //./C:/... or //localhost/C$/...; refused before anything is touched)"
COLON = ("has a colon after the drive (a stream name such as userdata::$INDEX_ALLOCATION opens the folder itself; refused "
         "before anything is touched)")
TILDE = "has a path component with ~ (an 8.3 short name such as DOA4~1 can name any folder; refused before anything is touched)"
TRAILING = ("has a path component that ends in a dot or a space (Windows drops them: userdata. is userdata; refused before "
            "anything is touched)")
# Every option that names a path (R12, rule E of fix round 2): each is checked before anything is read, created or started.
PATH_OPTIONS = ("exe", "scenario", "answers", "userdata", "userdata_1", "userdata_2", "userdata_3", "runs", "cache",
                "server_run_dir")  # (userdata_3: room-cap trial; an option not given is skipped by every reader)


def spelling_problem(value):
    """None when the text of `value` is the one spelling the guard can compare with the protected folders as text; else why
    (rule E: an allow-list, not a list of known aliases). Refused: two slashes of either kind first; a colon anywhere but as
    the second character, after a drive letter; a path component that contains ~; a path component that ends in a dot or a
    space (other than . and .. themselves). Only the text is read."""
    if not isinstance(value, str):
        return None
    if two_slashes(value):
        return TWO_SLASHES
    for i, ch in enumerate(value):
        if ch == ":" and not (i == 1 and value[0].isascii() and value[0].isalpha()):
            return COLON
    for part in re.split(r"[\\/]+", value):
        if "~" in part:
            return TILDE
        if part not in (".", "..") and part.endswith((".", " ")):
            return TRAILING
    return None


def save_roots():
    """The folders whose userdata is the user's save (R12): DOA4_ROOT, and the folder that holds this repository's worktree
    (derived from the driver's own location), whatever DOA4_ROOT says. Both are inputs (the environment; where the driver's
    file sits): roots_problem checks them before anything resolves or opens one (N)."""
    return [np_run.DOA4_ROOT, REPO_PARENT]


def _inside(key, folder):
    """True when the compared text `key` is the folder `folder` or lies inside it (both from _key)."""
    return key == folder or key.startswith(folder.rstrip(os.sep) + os.sep)


# Final review C1 (F1): the user's play folders. Every folder directly under a protected root whose name starts with "DOA4 "
# (a space after it), in any letter case, is one of the user's play copies of the game with their own save in it (such as
# <DOA4_ROOT>/DOA4 retail online proof). It is protected like the root's userdata: by text, in both forms of the root and at
# every link step, wherever userdata is compared. No folder is listed to find one: the rule is on the name alone.
PLAY_PREFIX = "doa4 "


def play_folder(path, root):
    """The play folder <root>/<name> that `path` is or lies inside, else None (F1). Text only: both made absolute and compared
    case-insensitively (_key); <name> is the first component of `path` below `root`, a play folder when it starts with
    PLAY_PREFIX in any letter case. The folder is returned as `path` spells it."""
    k, r = _key(path), _key(root)
    if k == r or not _inside(k, r):
        return None
    depth = len([x for x in re.split(r"[\\/]+", r) if x])
    keyed = [x for x in re.split(r"[\\/]+", k) if x]
    if not keyed[depth].lower().startswith(PLAY_PREFIX):
        return None
    spelled = [x for x in re.split(r"[\\/]+", os.path.abspath(path)) if x]
    return os.path.join(root, spelled[depth] if len(spelled) == len(keyed) else keyed[depth])


# The key of a refused protected root in path_refusals, and what each root of save_roots() is called in a refusal (N).
ROOTS = "roots"
ROOT_LABELS = ("DOA4_ROOT", "the folder that holds the driver's worktree")


def roots_problem(roots):
    """Why the protected roots themselves refuse the run, else None (N of fix round 4). A root is an input like a path
    option, so before anything resolves or opens a root, each is checked like a path value against every other root's
    userdata: by text, at every step of its own resolution (made absolute, then symbolic links and junctions followed one at
    a time, each step's text passing spelling_problem), against every form the other root has shown so far. A root that is
    another root's userdata, or lies inside it, is refused before any component of it is looked at. A root that contains
    the other root, or is contained by it outside its userdata, is normal.
    The order keeps the walk out of a save it does not know yet. The first folder of a save that a walk can reach is always
    a path component named userdata, so a root whose current form has no such component is followed first; one that has it
    is followed only once every other root is resolved to its end (then every form of the others is known and was compared
    with it); two roots that both have such a component cannot be told from a save without opening one: refused."""
    forms, labels = [], []
    for i, r in enumerate(roots):
        p = os.path.abspath(r)
        if _key(p) not in [_key(f[0]) for f in forms]:
            forms.append([p])
            labels.append(ROOT_LABELS[i] if i < len(ROOT_LABELS) else f"protected root {i + 1}")
    done = [False] * len(forms)

    def named_userdata(p):  # (F1: a play folder's name is such a component too)
        parts = [os.path.normcase(part) for part in re.split(r"[\\/]+", p)]
        return "userdata" in parts or any(part.lower().startswith(PLAY_PREFIX) for part in parts)
    for _ in range(41 * len(forms)):
        for i, mine in enumerate(forms):
            for step, p in enumerate(mine):
                shown = f"{labels[i]} {mine[0]}" + (f", which through a link is {p}," if step else "")
                why = spelling_problem(p)
                if why:
                    return f"{shown} {why}"
                for j, theirs in enumerate(forms):
                    for q in (theirs if j != i else ()):
                        user = os.path.join(q, "userdata")
                        if _inside(_key(p), _key(user)):
                            return (f"{shown} is the user's save folder {user} of {labels[j]} {theirs[0]}, or a folder inside it "
                                    "(a protected root is never inside another root's save; refused before any root is resolved "
                                    "or opened, so nothing in that folder was looked at)")
                        play = play_folder(p, q)
                        if play:  # (F1)
                            return (f"{shown} is the user's play folder {play} of {labels[j]} {theirs[0]}, or a folder inside "
                                    "it (a protected root is never inside another root's play folder; refused before any root "
                                    "is resolved or opened, so nothing in that folder was looked at)")
        if all(done):
            return None
        waiting = [i for i in range(len(forms)) if not done[i]]
        ready = [i for i in waiting if not named_userdata(forms[i][-1]) or all(done[j] for j in range(len(forms)) if j != i)]
        if not ready:
            return (" and ".join(f"{labels[i]} {forms[i][-1]}" for i in waiting) + " each have a folder named userdata on their "
                    "path: which of them is a save cannot be told without opening one (refused before either is opened)")
        q = _one_link(forms[ready[0]][-1])
        if q is None:
            done[ready[0]] = True
        else:
            forms[ready[0]].append(q)
    return "the protected roots have more than 40 links to follow"


def root_forms(roots):
    """Each root in two forms: as spelled (made absolute) and resolved (os.path.realpath: links, junctions and short names
    followed). The roots have passed roots_problem before this is called (path_refusals), so what realpath opens here, a
    root, its ancestors and the targets of its links, was each compared with the other root's userdata first and is not
    inside it."""
    out = []
    for r in roots:
        out.append(os.path.abspath(r))
        try:
            real = os.path.realpath(r)
        except (OSError, ValueError):
            continue
        if real.startswith(LONG_PREFIX) and re.match(r"[A-Za-z]:", real[len(LONG_PREFIX):]):
            real = real[len(LONG_PREFIX):]
        out.append(real)
    return list(dict.fromkeys(out))


def user_save_problem(path, roots, source=False):
    """None if `path` is not the user's save folder <root>/userdata of any of `roots`, nor inside one; else why (R12, rule E).
    The text of `path` must first pass spelling_problem. It is then resolved (made absolute, '..' removed, symbolic links and
    junctions followed one at a time, each step's text passing spelling_problem too) and compared case-insensitively against
    every root in both of its forms (root_forms: as spelled and resolved). The user's folder is never opened: each candidate
    is compared by text before any of its components is looked at.
    source=True, for a save source (--userdata, --userdata-1, --userdata-2 or the default; rule H of fix round 3): each step
    is also refused when either form of either root's userdata lies inside it (the step holds the save: the root, any of its
    ancestors, the drive root), by the same text comparison, so nothing under the save is opened for this either.
    F1 (final review C1): each step is also refused when it is, or lies inside, a play folder of a root (play_folder: a
    folder directly under either form of a root whose name starts with 'DOA4 ' in any case), by text at the same step; a
    source that holds one holds the root and its userdata, and that refusal names both."""
    forms = root_forms(roots)
    users = [(_key(os.path.join(r, "userdata")), os.path.join(r, "userdata"), r) for r in forms]
    why = spelling_problem(path)
    if why:
        return why
    p = os.path.abspath(path)
    for step in range(40):
        why = spelling_problem(p)
        if why:
            return f"{'made absolute' if step == 0 else 'through a link'} it is {p}, which {why}"
        k = _key(p)
        for user, shown, r in users:
            if k == user or k.startswith(user.rstrip(os.sep) + os.sep):
                return f"the user's save folder {shown} or a folder inside it (refused before anything is copied, listed or created)"
            # (F1: a folder that holds the root's userdata holds the root, so every play folder beside it too; this one
            # comparison refuses both, and names both)
            if source and user.startswith(k.rstrip(os.sep) + os.sep):
                return (f"{'it' if step == 0 else f'through a link it is {p}, which'} contains the user's save folder {shown} and "
                        f"the user's play folders {os.path.join(r, 'DOA4 *')} (a save source must not hold the save; refused "
                        "before anything is copied, listed or created)")
        for r in forms:  # (F1) the play folders, by text like userdata above
            play = play_folder(p, r)
            if play:
                return (f"{'' if step == 0 else f'through a link it is {p}, which is '}the user's play folder {play} or a folder "
                        f"inside it (a folder directly under {r} whose name starts with 'DOA4 '; refused before anything is "
                        "copied, listed or created)")
        q = _one_link(p)
        if q is None:
            return None
        p = q
    return "more than 40 links to follow"


def path_refusals(a):
    """{option: why} for every path option (PATH_OPTIONS) the guard refuses: the value's text as the caller gave it (a.given)
    must pass spelling_problem, and the value must not be, or be inside, the user's save (user_save_problem); a save source
    (SOURCE_OPTIONS) must not contain it either (H). The default save source, when a copy that runs uses it, is checked like a
    given one under the key DEFAULT_SOURCE (J). Nothing is read, created or started before this; nothing in the user's folder
    is opened by it.
    Fix round 4: the protected roots are checked first (roots_problem, N): when one is refused the result is {ROOTS: why}
    alone and nothing else is compared or looked at. A save source must not be, hold, or lie in this run's own folders under
    --runs (own_run_problem, P). Every path the driver builds itself goes through the options' check under its own key
    (derived_paths, O), and the caller's variables that the copies get must not name a save (env_problem, key ENV, O).
    Fix round 5 (T): this is stage 2 of the refusals. main calls it only after every text rule passed (text_problems), and
    ends the run when it returns anything, before a check that looks at the disk runs; nothing is built from an option it
    has refused, nor from a NAME that failed its rule (run_name raises). Its own file system calls are os.lstat and
    os.readlink (_one_link) and os.path.realpath (root_forms), each on a path whose text was compared first."""
    given = getattr(a, "given", {})
    roots = save_roots()
    why = roots_problem(roots)
    if why:  # (N) a refused root: nothing is compared with it, resolved or looked at
        return {ROOTS: why}
    out = {}
    for opt in PATH_OPTIONS:
        value = getattr(a, opt, None)
        if value is None:
            continue
        why = spelling_problem(given.get(opt, value)) or user_save_problem(value, roots, source=opt in SOURCE_OPTIONS)
        if why:
            out[opt] = why
    src = default_source(a)
    if src is not None:
        why = spelling_problem(src) or user_save_problem(src, roots, source=True)
        if why:
            out[DEFAULT_SOURCE] = why
    # P: a save source against this run's own --runs (both passed the checks above, so their links may be followed)
    runs = getattr(a, "runs", None)
    if runs is not None and "runs" not in out:
        for opt in SOURCE_OPTIONS + (DEFAULT_SOURCE,):
            value = src if opt == DEFAULT_SOURCE else getattr(a, opt, None)
            if value is None or opt in out:
                continue
            why = own_run_problem(value, runs, getattr(a, "name", None), run_folders(a))
            if why:
                out[opt] = why
    # O: the paths the driver builds itself (none from an option refused above: derived_paths), and the caller's variables
    # it hands on
    for key, _, what, path in derived_paths(a, out):
        why = spelling_problem(path) or user_save_problem(path, roots)
        if why:
            out[key] = f"{what}, {path}: {why}"
    why = env_problem(os.environ, roots)
    if why:
        out[ENV] = why
    return out


# The options that name a save source (the folder a copy's save is copied from), and the key of the default one (H, J).
SOURCE_OPTIONS = ("userdata", "userdata_1", "userdata_2", "userdata_3")
DEFAULT_SOURCE = "default_source"
SOURCE_LIMIT = 2000  # the entries (files and folders together) a save source may hold: a game save holds a handful (I)


def copy_count(a):
    """Room-cap trial: 3 for a run given --copies 3, else 2 (--copies 2 or none; a value that is neither is refused by
    text_problems before anything reads this). New options are read with getattr and a default everywhere (A2), so a
    namespace made before the trial (the checks' rp_ns) is a two-copy run."""
    return 3 if str(getattr(a, "copies", None)) == "3" else 2


def run_copies(a):
    """The numbers of the copies that run, in launch order: (1,) under --solo, (1, 2, 3) with --copies 3, else (1, 2)."""
    if getattr(a, "solo", False):
        return (1,)
    return (1, 2, 3) if copy_count(a) == 3 else (1, 2)


def default_source(a):
    """<DOA4_ROOT>/np_phase0/ud_pristine when a copy that runs takes its save from it (no --userdata, and that copy has no
    --userdata-N of its own), else None."""
    if getattr(a, "userdata", None) is not None:
        return None
    copies = run_copies(a)
    if all(getattr(a, f"userdata_{n}", None) is not None for n in copies):
        return None
    return os.path.join(np_run.DOA4_ROOT, "np_phase0", "ud_pristine")


def resolution_steps(path):
    """Every form of `path` the guard's walk goes through: made absolute, then each symbolic link or junction followed (at
    most 40). Only for a path that passed user_save_problem: each of these forms was compared with the saves there before
    any of its components was looked at."""
    steps = [os.path.abspath(path)]
    for _ in range(40):
        q = _one_link(steps[-1])
        if q is None:
            break
        steps.append(q)
    return steps


# The names this run makes (or refuses to find) under --runs: NAME + each suffix. The first three are folders (P).
RUN_FOLDERS = ("_1", "_2", "_meet")
RUN_FOLDERS_3 = ("_1", "_2", "_3", "_meet")  # room-cap trial (A3 (2)): a run given --copies 3 only (run_folders)
RUN_FILES = ("_pair.txt", "_pair.txt.tmp", "_server.txt", "_server.log")  # (the last two: Task 18, R192; with D only)
SERVER_FILES = ("server.pub", "server.pid", "server.log")  # what the driver reads in D (Task 18, R192: derived paths)


def run_folders(a):
    """The run's own folder suffixes: RUN_FOLDERS_3 with --copies 3, else RUN_FOLDERS (so a two-copy run builds, checks and
    refuses exactly the paths it did before the trial)."""
    return RUN_FOLDERS_3 if copy_count(a) == 3 else RUN_FOLDERS


def run_name(name, suffix, folders=RUN_FOLDERS):
    """NAME + suffix, one of the names this run makes under --runs: the one place the run's NAME becomes part of a path (T
    of fix round 5). No path is built from a value that failed its own rule: a NAME that is not a plain name (RUN_NAME_RE;
    one with a separator would leave --runs, an absolute one would drop --runs from the join, and no later check would know
    the path) is a ValueError here, whoever asks, and so is a suffix that is not one of the run's own. main refuses such a
    NAME before anything is built or looked at (text_problems); this is the second line behind that, not the refusal.
    `folders`: the run's own folder suffixes (run_folders(a); RUN_FOLDERS for a two-copy run, so "_3" is refused there)."""
    if not (isinstance(name, str) and RUN_NAME_RE.fullmatch(name)):
        raise ValueError(f"NAME {name!r} is not a plain name: no path is built from it")
    if suffix not in folders + RUN_FILES:
        raise ValueError(f"{suffix!r} is not a suffix of this run's own names: no path is built from it (NAME {name!r})")
    return name + suffix


def run_path(runs, name, suffix, folders=RUN_FOLDERS):
    """<runs>/<NAME><suffix> (run_name: ValueError for a NAME that failed its rule)."""
    return os.path.join(runs, run_name(name, suffix, folders))


def own_run_problem(src, runs, name, folders=RUN_FOLDERS):
    """Why the save source `src` cannot be used with this run's --runs folder, else None (P of fix round 4, M-a). By text
    like H, every step of the source's resolution against every step of --runs': refused when the source is the runs folder
    or holds it (the copy of the save would be made inside its own source, and never end), and when it is, or lies inside,
    one of this run's own folders NAME_1, NAME_2 and NAME_meet. A folder elsewhere under --runs (an earlier run's ud) stays
    a legal source. Both paths passed the save checks before this is called, and NAME its own rule (run_name: a NAME that
    failed it is a ValueError before anything is looked at, never a check left out)."""
    names = [run_name(name, suffix, folders) for suffix in folders]  # (NAME_3 too in a three-copy run: run_folders)
    run_steps = resolution_steps(runs)
    for step, p in enumerate(resolution_steps(src)):
        k = _key(p)
        it = "it" if step == 0 else f"through a link it is {p}, which"
        for r in run_steps:
            if _inside(_key(r), k):
                return (f"{it} is, or contains, the runs folder {r} (the copy of the save would be made inside its own source; "
                        "refused before anything is copied, listed or created)")
            for folder in (os.path.join(r, n) for n in names):
                if _inside(k, _key(folder)):
                    return (f"{it} is {folder}, a folder of this run, or lies inside it (a save source is never one of the folders "
                            "the run itself makes; refused before anything is copied, listed or created)")
    return None


def derived_paths(a, refused=()):
    """[(key, the option it is built from or None, what it is, path)]: every path the driver builds itself and then opens,
    lists, creates or hands to a copy (O of fix round 4, the census of inputs). By text none can be a save or lie in one when
    the roots, the options and NAME passed their own rules; each could still lead into one through a link, so path_refusals
    puts each through the options' check (user_save_problem follows its links one at a time) before anything is looked at:
      the game data folder <DOA4_ROOT>/xex/DOA4, which every copy gets as --game_data_root;
      snapshot.txt beside --exe, whose first line is the verdict's build line;
      this run's NAME_1, NAME_2 (NAME_3 with --copies 3), NAME_meet, NAME_pair.txt and NAME_pair.txt.tmp under --runs;
      with --server-run-dir D (Task 18): NAME_server.txt and NAME_server.log under --runs, and server.pub, server.pid and
      server.log in D.
    Everything else the driver touches lies inside a run folder it made itself in this run (os.makedirs fails on one that
    exists), or is a path option, the default save source or a root, which have their own checks.
    T (fix round 5): no path is built from a value that failed its own rule. `refused`: the options the guard has refused
    so far; nothing is built from one of them. And the run's names are built by run_path only: a NAME that failed its rule
    is a ValueError here. (The driver of fix round 4 left such a NAME's paths out of this list, so they were never refused,
    and the checks at the end looked at them all the same.)"""
    out = [("game_data", None, "the game data folder <DOA4_ROOT>/xex/DOA4 (every copy's --game_data_root)", np_run.GAME_DIR)]
    exe = getattr(a, "exe", None)
    if exe is not None and "exe" not in refused:
        out.append(("snapshot", "exe", "snapshot.txt beside --exe (the verdict's build line)", snapshot_path(exe)))
    runs, name = getattr(a, "runs", None), getattr(a, "name", None)
    server = getattr(a, "server_run_dir", None)
    if runs is not None and "runs" not in refused:
        folders = run_folders(a)  # (room-cap trial: NAME_3 too with --copies 3 only)
        for suffix in folders + RUN_FILES:
            if suffix.startswith("_server") and server is None:
                continue  # (Task 18: NAME_server.txt and NAME_server.log exist only in a run with --server-run-dir)
            out.append((f"runs{suffix}", "runs", f"this run's {run_name(name, suffix, folders)} under --runs",
                        run_path(runs, name, suffix, folders)))
    # Task 18 (R192): the files the driver reads in --server-run-dir D (the server tool writes them)
    if server is not None and "server_run_dir" not in refused:
        for f in SERVER_FILES:
            out.append((f"server_{f}", "server_run_dir", f"{f} in --server-run-dir", os.path.join(server, f)))
    return out


ENV = "environment"  # the key of a refused variable of the caller in path_refusals (O)


def env_problem(environ, roots):
    """Why the caller's variables cannot be handed to a copy, else None (O of fix round 4). A copy gets every variable of the
    caller but the REMOVED_ENV ones (DOA4_, REX_, SPDLOG_; the SDK reads every setting, the path settings such as
    user_data_root, cache_path and log_file among them, from REX_<NAME>, so none of those arrives), and a program started
    with them may open what they name (PATH, TEMP, a library's own variables). Each such value is read as text only: split
    at ';', outer spaces and quotes dropped, a leading \\\\?\\ dropped; a piece that is an absolute path with a drive letter
    is compared like a path option with both forms of every root's userdata, and refuses the run when it is that folder or
    lies inside it, and likewise when it is or lies inside a root's play folder (play_folder, F1). Nothing is resolved or
    opened for this (a relative value, a link, a UNC spelling and an 8.3 short name such as DOA4~1 are not seen; R174)."""
    forms = root_forms(roots)
    users = [(_key(os.path.join(r, "userdata")), os.path.join(r, "userdata")) for r in forms]
    for name in sorted(environ):
        if name.upper().startswith(REMOVED_ENV):
            continue
        for piece in environ[name].split(os.pathsep):
            piece = piece.strip().strip('"').strip()
            if piece.startswith(LONG_PREFIX):
                piece = piece[len(LONG_PREFIX):]
            if not re.match(r"[A-Za-z]:[\\/]", piece):
                continue
            for user, shown in users:
                if _inside(_key(piece), user):
                    return (f"the caller's variable {name} names the user's save folder {shown} or a folder inside it (every "
                            "variable but the DOA4_, REX_ and SPDLOG_ ones is handed to each copy; unset it for this run)")
            for r in forms:  # (F1) the play folders, by text like userdata above
                play = play_folder(piece, r)
                if play:
                    return (f"the caller's variable {name} names the user's play folder {play} or a folder inside it (every "
                            "variable but the DOA4_, REX_ and SPDLOG_ ones is handed to each copy; unset it for this run)")
    return None


class SourceChanged(Exception):
    """The copy of a save source met an entry its walk did not see (a link or a second name put in after the walk, or more
    entries than the limit): the copy stops there, before any copy of the game is started."""


def entry_problem(entry):
    """(why, is a folder) for one entry (an os.DirEntry) of a save source, no link followed (I); why is None for a plain file
    or folder. Refused: a reparse point of any kind, by the reparse-point bit of the folder listing's attributes (nothing is
    opened for those) and then of os.lstat's (a junction is not is_symlink() on Python 3.14 and a mount point is neither, so
    the bit decides, not is_symlink()); and a file whose os.lstat link count is above 1 (a hard link: its bytes may be a file
    of the user's save)."""
    listed = getattr(entry.stat(follow_symlinks=False), "st_file_attributes", 0)
    if listed & FILE_ATTRIBUTE_REPARSE_POINT or entry.is_symlink():
        return f"holds {entry.path}, a link or other reparse point (a save source holds none; none is followed)", False
    st = os.lstat(entry.path)
    if getattr(st, "st_file_attributes", 0) & FILE_ATTRIBUTE_REPARSE_POINT or stat.S_ISLNK(st.st_mode):
        return f"holds {entry.path}, a link or other reparse point (a save source holds none; none is followed)", False
    folder = stat.S_ISDIR(st.st_mode)
    if not folder and st.st_nlink > 1:
        return (f"holds {entry.path}, a file with {st.st_nlink} names (a hard link: its bytes may be a file of another folder, the "
                "user's save among them)"), False
    return None, folder


def source_problem(src):
    """Why the save source `src`, a folder that passed every path check, cannot be copied; None when it can (I). It is walked
    without following any link: refused at the first entry entry_problem refuses, or when it holds more than SOURCE_LIMIT
    entries (the walk stops at the limit)."""
    count, folders = 0, [src]
    while folders:
        with os.scandir(folders.pop()) as it:
            for entry in it:
                count += 1
                if count > SOURCE_LIMIT:
                    return (f"holds more than {SOURCE_LIMIT} entries (files and folders; a game save holds a handful, so the "
                            "option names the wrong folder)")
                why, folder = entry_problem(entry)
                if why:
                    return why
                if folder:
                    folders.append(entry.path)
    return None


def copy_source(src, dst):
    """Copies the save source `src` into the new folder `dst` entry by entry, giving what shutil.copytree gave for a plain
    tree (each folder made, each file copied by shutil.copy2, each folder's times and attributes copied after its contents),
    and following no link: each entry passes entry_problem and the entry limit when the copy reaches it, else SourceChanged
    is raised before it is copied (the walk saw no such entry: it appeared after the walk)."""
    count, folders, made = 0, [(src, dst)], []
    while folders:
        s, d = folders.pop()
        os.makedirs(d)
        made.append((s, d))
        with os.scandir(s) as it:
            entries = list(it)
        for entry in entries:
            count += 1
            if count > SOURCE_LIMIT:
                raise SourceChanged(f"the save source {src} holds more than {SOURCE_LIMIT} entries now; the copy stopped")
            why, folder = entry_problem(entry)
            if why:
                raise SourceChanged(f"the save source {src} {why}; it appeared after the walk, and the copy stopped there")
            target = os.path.join(d, entry.name)
            if folder:
                folders.append((entry.path, target))
            else:
                shutil.copy2(entry.path, target)
    for s, d in reversed(made):  # (children before their parents, as copytree's own order leaves them)
        try:
            shutil.copystat(s, d)
        except OSError as e:
            if getattr(e, "winerror", None) is None:  # (copytree passes over a Windows error copying a folder's times too)
                raise


def answer_counts(data):
    """(skip lines, result lines) of an answers file's bytes, the README's grammar (the driver only counts; the game judges
    the grammar): a line is read without its outer spaces and tabs; a blank line and a line starting with # are nothing; a
    line whose first word is skip is a skip line; every other line is a result line."""
    skip = result = 0
    for row in data.decode("utf-8", "replace").split("\n"):
        words = row.split()
        if not words or words[0].startswith("#"):
            continue
        if words[0] == "skip":
            skip += 1
        else:
            result += 1
    return skip, result


def answers_byte_problem(data):
    """None when an answers file's bytes are plain text (L): tab (9), LF (10), CR (13) directly followed by LF, and 32 to 126
    only (an empty file is plain text); else 'line N has the byte B (0xHH), ...' for the first other byte (N counts LF bytes
    from 1). The driver and the game's stand-in split lines differently on any other byte, so the file is refused instead."""
    line = 1
    for i, b in enumerate(data):
        if b == 10:
            line += 1
        elif not (b == 9 or 32 <= b <= 126 or (b == 13 and data[i + 1:i + 2] == b"\n")):
            return (f"line {line} has the byte {b} (0x{b:02X}), which a plain-text answers file does not hold (tab, LF, CR right "
                    "before LF and the printable ASCII bytes 32 to 126 only)")
    return None


# --- the refusals before anything is created or started, in three stages (T of fix round 5: refuse first, look later) ---
# main runs them in this order, and a stage that refuses ends the run (exit 2) before the next one begins:
#   1. text_problems: every rule that reads nothing but the text of an option's value. No file system call is made.
#   2. guard_problems: the guard (path_refusals) on the roots, every path option, every path the driver builds itself and
#      the caller's variables. Its only file system calls are lstat, readlink and realpath, each on a path whose text it
#      has compared with the saves first.
#   3. read_inputs and disk_problems: only now is anything asked of the disk through an option (the scenario and the
#      answers file read, the exe, the save sources, this run's names under --runs), every path of it having passed 1 and 2.
# So no path is built from a value that failed its own rule, and no call that opens, stats or lists is made on a path the
# guard has not passed.

TIMEOUT_OPTIONS = ("timeout", "take_timeout", "quit_grace", "stall_timeout")  # the four wait limits, in seconds (F2)


REPO = os.path.dirname(HERE)  # this checkout (tools/ is in it)


def inside_repo(path):
    """review T5: whether the absolute path `path` is this checkout's folder or under it, as text (case folded, '/' and
    '\\' alike, no link followed)."""
    a, r = os.path.normcase(os.path.normpath(path)), os.path.normcase(os.path.normpath(REPO))
    return a == r or a.startswith(r.rstrip("\\/") + os.sep)


def text_problems(a):
    """Stage 1: every reason to refuse the run that is in the text of the options alone; [] when there is none. Reads
    a.given (every path option as the caller gave it) and the other options; makes no file system call, and builds nothing
    from a value but the absolute form of a path option whose given text passed rule 1 (os.path.abspath: the working folder
    joined on and '..' removed, as text).
    The rules: NAME is a plain name (RUN_NAME_RE: every name the run makes under --runs is built from it, run_name); the
    copies' indexes and names; rule 1 of the guard (spelling_problem) on every path option, as given and made absolute; the
    options that need --rp or --rp on, and their values; the CPU masks (and --mask-2 under --solo); the input delays (F1):
    --delay-1 / --delay-2 auto or 2 to 8 (DELAY_VALUE_RE, the whole text), and --delay-2 under --solo; the cvars (unlock
    parity): every --cvar-k NAME=VALUE (CVAR_RE, the whole text), and --cvar-2 under --solo, --cvar-3 without --copies 3.
    Room-cap trial: --copies 2 or 3 (3 only with --rp online and --server-run-dir, never --solo); --mask-3, --delay-3 and
    --userdata-3 only with --copies 3 (the masks and delays with the -1/-2 forms' values); --block-direct-copy 3 only with
    --copies 3; --server-room-cap [1-9][0-9]? within 1..16, with --server-run-dir. The index and name rules stay on copies 1
    and 2 (copy 3 has neither option).
    Match wait (MW plan Task 6): --sim-1 / --sim-2 (sim_ok; --sim-2 not under --solo), --sim-seed (GAME_NUMBER), the three
    match options (MATCH_OPTIONS) and --freeze-2 (freeze_times; not under --solo; FOR_S below --take-timeout and
    --stall-timeout, so that a frozen copy is no untaken request and no stall) and the flag --drop-end-acks (Task 8b), all
    with --rp online only; one problem per option: the --rp rule first, then whether the copy runs, then the value."""
    p = []
    copies = (1,) if a.solo else (1, 2)  # (the copies the index and name rules cover: never copy 3)
    running = run_copies(a)  # (the copies the mask, delay and cvar rules cover)
    copies_text = getattr(a, "copies", None)
    three = copy_count(a) == 3
    if copies_text is not None and str(copies_text) not in ("2", "3"):
        p.append(f"--copies {copies_text} is not 2 or 3")
    if three:
        if a.solo:
            p.append("--copies 3 does not work with --solo")
        if a.rp != "online":
            p.append(f"--copies 3 works only with --rp online (not {'--rp ' + a.rp if a.rp else 'without --rp'})")
        if getattr(a, "server_run_dir", None) is None:
            p.append("--copies 3 works only with --server-run-dir")
    elif getattr(a, "userdata_3", None) is not None:
        p.append("--userdata-3: copy 3 does not run without --copies 3")
    if not (isinstance(a.name, str) and RUN_NAME_RE.fullmatch(a.name)):
        p.append(f"NAME {a.name!r} is not a plain name (letters, digits, _ . -)")
    index = {1: a.index_1, 2: a.index_2}
    for n in copies:
        if index[n] not in ("1", "2"):
            p.append(f"--index-{n} {index[n]!r} is not 1 or 2")
    if not a.solo and a.index_1 == a.index_2 and a.index_1 in ("1", "2"):
        p.append(f"--index-1 and --index-2 are both {a.index_1}: equal indexes give equal ports (both copies would bind "
                 f"127.0.0.1:{PORT_BASE + int(a.index_1)})")
    names = {1: a.name_1, 2: a.name_2}
    for n in copies:
        if not valid_name(names[n]):
            p.append(f"--name-{n} {names[n]!r} is not A-Z, 0-9, 1 to 15 characters")
    if not a.solo and a.name_1 == a.name_2:
        p.append(f"--name-1 and --name-2 are equal names ({a.name_1})")
    # R12, rule E: rule 1 on every path option, as the caller gave it and made absolute (text only; the guard reads the
    # same text again before it resolves anything: path_refusals, user_save_problem)
    given = getattr(a, "given", {})
    for opt in PATH_OPTIONS:
        value = given.get(opt, getattr(a, opt, None))
        if not isinstance(value, str):
            continue
        why = spelling_problem(value)
        if not why:
            made = os.path.abspath(value)
            why = spelling_problem(made)
            if why:
                why = f"made absolute it is {made}, which {why}"
        if why:
            p.append(f"--{opt.replace('_', '-')} {value}: {why}")
    # final review C2 (F2): a wait's limit that is not a finite number above 0 never ends the wait (nan: now > nan is never
    # true; inf) or ends it at once
    for opt in TIMEOUT_OPTIONS:
        value = getattr(a, opt, None)
        if value is not None and not (math.isfinite(value) and value > 0):
            p.append(f"--{opt.replace('_', '-')} {value:g} is not a finite number of seconds above 0")
    # Task 18 (R177): the local server's options
    server = getattr(a, "server_run_dir", None)
    delay, counts_wait = getattr(a, "server_delay_ms", None), getattr(a, "server_counts_wait", None)
    block_copy = getattr(a, "block_direct_copy", None)  # Phase 6 Task 24b (F10)
    server_build = getattr(a, "server_build", None)  # release plan Task 2
    room_cap = getattr(a, "server_room_cap", None)  # room-cap trial (I2)
    server_sets = getattr(a, "server_set", None)  # server limits Task 13
    if server is None:
        if delay is not None:
            p.append("--server-delay-ms works only with --server-run-dir")
        if counts_wait is not None:
            p.append("--server-counts-wait works only with --server-run-dir")
        if block_copy is not None:
            p.append("--block-direct-copy works only with --server-run-dir")
        if server_build is not None:
            p.append("--server-build works only with --server-run-dir")
        if room_cap is not None:
            p.append("--server-room-cap works only with --server-run-dir")
        if server_sets:
            p.append("--server-set works only with --server-run-dir")
    else:
        # server limits Task 13 (SL-T13c): each value as rpo_server.py --set refuses it, a key given twice refused
        seen = set()
        for value in server_sets or ():
            m = SET_RE.fullmatch(value) if isinstance(value, str) else None
            if not m or m.group(1) not in SET_KEYS:
                p.append(f"--server-set {value!r} is not KEY=N with KEY one of {', '.join(SET_KEYS)} and N a whole number "
                         "from 1 written without sign or leading zero")
            elif m.group(1) in seen:
                p.append(f"--server-set {m.group(1)} is given twice")
            else:
                seen.add(m.group(1))
        # room-cap trial (I2, R1): passed to rpo_server.py start as --room-cap, which refuses the same values
        if room_cap is not None and not (isinstance(room_cap, str) and ROOM_CAP_RE.fullmatch(room_cap)
                                         and int(room_cap) <= ROOM_CAP_MAX):
            p.append(f"--server-room-cap {room_cap!r} is not a whole number from 1 to {ROOM_CAP_MAX}")
        # release plan Task 2 (audit S1): passed as one argv value to rpo_server.py --build (append), so never an option
        # Task 2 review Important 1: without --rp the copies get no DOA4_RP, so a release-option exe would start online
        # against its built-in server (the droplet), not the local server that serves the id
        if server_build is not None and a.rp != "online":
            p.append(f"--server-build works only with --rp online (not {'--rp ' + a.rp if a.rp else 'without --rp'})")
        if server_build is not None and not SERVER_BUILD_RE.fullmatch(server_build):
            p.append(f"--server-build {server_build!r} is not a build id (letters, digits, '.', '_' and '-', not starting "
                     "with '-')")
        if three and not a.solo:  # room-cap trial (A5 (2)): the two-copy rule and its text below stay as they were
            if block_copy is not None and block_copy not in ("1", "2", "3"):
                p.append(f"--block-direct-copy {block_copy!r} is not a copy that runs (1, 2 or 3)")
        elif block_copy is not None and (block_copy not in ("1", "2") or (a.solo and block_copy == "2")):
            p.append(f"--block-direct-copy {block_copy!r} is not a copy that runs (1 or 2; 1 with --solo)")
        if a.rp in ("log", "on"):
            p.append(f"--server-run-dir works only with --rp online or without --rp (not --rp {a.rp})")
        # the server's own test for a test run's folder (server/internal/reqside/serve.go:142 CheckDebugDelay: made
        # absolute, split at / and \, an element named exactly np_runs); text only, no link followed (R192)
        value = given.get("server_run_dir", server)
        if isinstance(value, str) and not spelling_problem(value):
            made = os.path.abspath(value)
            if "np_runs" not in re.split(r"[\\/]+", made):
                p.append(f"--server-run-dir {value}: made absolute it is {made}, which has no path element named np_runs (the "
                         "local server is for test runs only; its debug delay needs one: server/internal/reqside/serve.go "
                         "CheckDebugDelay)")
            if inside_repo(made):  # review T5: the server writes its private key, server.key, into D
                p.append(f"--server-run-dir {value}: made absolute it is {made}, which is inside this checkout {REPO} (the "
                         "server writes its private key server.key there; give a folder outside the repository)")
        if delay is not None and not re.fullmatch(r"[0-9]+", delay):
            p.append(f"--server-delay-ms {delay!r} is not a whole number of 0 or more (milliseconds)")
        if counts_wait is not None and not (math.isfinite(counts_wait) and counts_wait > 0):
            p.append(f"--server-counts-wait {counts_wait:g} is not a finite number of seconds above 0")
    if getattr(a, "diag", False) and a.rp not in ("log", "on"):  # (Task 12: online ignores DOA4_RP_DIAG)
        p.append("--diag works only with --rp log or --rp on")
    if a.rp != "on":
        for opt, value in (("--ping", a.ping), ("--poke", a.poke), ("--poke-copy", a.poke_copy), ("--stats-copy", a.stats_copy),
                           ("--answers", getattr(a, "answers", None))):
            if value is not None:
                p.append(f"{opt} works only with --rp on")
    else:
        # R174: the game's own accept set, so no value passes here that the copy refuses (src/retail/rp_switch.cpp Number():
        # digits only, no leading zero, at most 9 digits; Parse: the ping then 1 to 999)
        if a.ping is not None and not (re.fullmatch(GAME_NUMBER, a.ping) and 1 <= int(a.ping) <= 999):
            p.append(f"--ping {a.ping!r} is not 1 to 999")
        if (a.poke is None) != (a.poke_copy is None):
            p.append("--poke and --poke-copy go together")
        elif a.poke is not None:
            if not re.fullmatch(GAME_NUMBER, a.poke):
                p.append(f"--poke {a.poke!r} is not a frame number")
            if a.poke_copy not in ("1", "2") or (a.solo and a.poke_copy == "2"):
                p.append(f"--poke-copy {a.poke_copy!r} is not a copy that runs (1 or 2; 1 with --solo)")
        if a.stats_copy is not None:
            m = re.fullmatch(r"([12])=empty", a.stats_copy)
            if not m:
                p.append(f"--stats-copy {a.stats_copy!r} is not 1=empty or 2=empty")
            elif a.solo and m.group(1) == "2":
                p.append("--stats-copy 2=empty: copy 2 does not run under --solo")
    for n in (1, 2, 3):
        value = getattr(a, f"mask_{n}", None)
        if value is None:
            continue
        if n not in running:
            p.append(f"--mask-{n}: copy {n} does not run " + ("without --copies 3" if n == 3 else "under --solo"))
            continue
        try:
            mask = int(value, 0)
        except ValueError:
            mask = 0
        if not 0 < mask < 1 << 64:
            p.append(f"--mask-{n} {value!r} is not a CPU mask (e.g. 0x3)")
    for n in (1, 2, 3):  # F1: the game's netplay_delay range, so no value passes here that the copy would not take
        value = getattr(a, f"delay_{n}", None)
        if value is not None and n not in running:  # controller ruling (Task 4 fix): as --mask-2 under --solo
            p.append(f"--delay-{n}: copy {n} does not run " + ("without --copies 3" if n == 3 else "under --solo"))
        elif value is not None and not re.fullmatch(DELAY_VALUE_RE, value):
            p.append(f"--delay-{n} {value!r} is not auto or 2 to 8")
    for n in (1, 2, 3):  # Unlock parity Task 2b: refused as --delay-n is
        values = getattr(a, f"cvar_{n}", None) or []
        if values and n not in running:
            p.append(f"--cvar-{n}: copy {n} does not run " + ("without --copies 3" if n == 3 else "under --solo"))
        for value in values if n in running else ():
            if not re.fullmatch(CVAR_RE, value):
                p.append(f"--cvar-{n} {value!r} is not NAME=VALUE (NAME doa4_ then lower-case letters, digits, _; VALUE "
                         "letters, digits, _ . - only, no spaces)")
    return p + match_problems(a, running)


def match_problems(a, running):
    """The text rules of the match-wait options (text_problems' docstring); `running`: the copies that run."""
    p = []
    online = a.rp == "online"
    for n in (1, 2, 3):
        value = getattr(a, f"sim_{n}", None)
        if value is None:
            continue
        if not online:
            p.append(f"--sim-{n} works only with --rp online")
        elif n not in running:
            p.append(f"--sim-{n}: copy {n} does not run " + ("without --copies 3" if n == 3 else "under --solo"))
        elif not sim_ok(value):
            p.append(f"--sim-{n} {value!r} is not delay_ms,jitter_ms,loss_pct (delay and jitter 0-10000, loss 0-100)")
    rb_on = getattr(a, "rpo_rollback", None)
    if rb_on is not None:
        if not online:
            p.append("--rpo-rollback works only with --rp online")
        elif rb_on not in ("0", "1"):
            p.append(f"--rpo-rollback {rb_on!r} is not 0 or 1")
    rb_win = getattr(a, "rpo_rollback_window", None)
    if rb_win is not None:
        if not online:
            p.append("--rpo-rollback-window works only with --rp online")
        elif not (re.fullmatch(r"[0-8]", rb_win)):
            p.append(f"--rpo-rollback-window {rb_win!r} is not 0-8")
    seed = getattr(a, "sim_seed", None)
    if seed is not None:
        if not online:
            p.append("--sim-seed works only with --rp online")
        elif not re.fullmatch(GAME_NUMBER, seed):
            p.append(f"--sim-seed {seed!r} is not a number (0-999999999)")
    if getattr(a, "drop_end_acks", False) and not online:
        p.append("--drop-end-acks works only with --rp online")
    for n in (1, 2):
        value = getattr(a, f"refuse_loads_{n}", None)
        if value is None:
            continue
        if not online:
            p.append(f"--refuse-loads-{n} works only with --rp online")
        elif n not in running:
            p.append(f"--refuse-loads-{n}: copy {n} does not run under --solo")
        elif not re.fullmatch(r"[1-9][0-9]{0,2},(0|[1-9][0-9]{0,2})", value):
            p.append(f"--refuse-loads-{n} {value!r} is not every,tries (1-999,0-999)")
    for n in (1, 2):
        value = getattr(a, f"sim_desync_{n}", None)
        if value is None:
            continue
        if not online:
            p.append(f"--sim-desync-{n} works only with --rp online")
        elif n not in running:
            p.append(f"--sim-desync-{n}: copy {n} does not run under --solo")
        elif not re.fullmatch(r"[1-9][0-9]{0,8}", value):
            p.append(f"--sim-desync-{n} {value!r} is not a tick (1-999999999)")
    for opt, _, top, text in MATCH_OPTIONS:
        value = getattr(a, opt, None)
        if value is None:
            continue
        name = "--" + opt.replace("_", "-")
        if not online:
            p.append(f"{name} works only with --rp online")
        elif not (re.fullmatch(MATCH_VALUE_RE, value) and int(value) <= top):
            p.append(f"{name} {value!r} is not {text}")
    freeze = getattr(a, "freeze_2", None)
    if freeze is not None:
        times = freeze_times(freeze)
        if not online:
            p.append("--freeze-2 works only with --rp online")
        elif 2 not in running:
            p.append("--freeze-2: copy 2 does not run under --solo")
        elif times is None:
            p.append(f"--freeze-2 {freeze!r} is not AT_S,FOR_S (seconds; AT_S at most 600, FOR_S above 0 and at most 30)")
        else:  # (E6: a request handed over during the freeze waits for the resume; frames do not move meanwhile)
            for opt, limit in (("--take-timeout", a.take_timeout), ("--stall-timeout", a.stall_timeout)):
                if not times[1] < limit:
                    p.append(f"--freeze-2: FOR_S {times[1]:g} is not below {opt} {limit:g}")
    return p


def guard_problems(a):
    """Stage 2: the guard's refusals (path_refusals) as the lines of a refusal; [] when the roots, every path option, every
    path the driver builds itself and the caller's variables passed. For options that passed text_problems, every path made
    absolute. A refused root is the one line (N: nothing is compared with it or looked at)."""
    given = getattr(a, "given", {})
    p = []
    for key, why in path_refusals(a).items():
        if key == DEFAULT_SOURCE:
            p.append(f"the default save source {default_source(a)} (no --userdata given): {why}")
        elif key in PATH_OPTIONS:
            p.append(f"--{key.replace('_', '-')} {given.get(key) or getattr(a, key)}: {why}")
        else:  # a root (N), a path the driver builds itself or a variable of the caller (O): the text names it
            p.append(why)
    return p


def read_inputs(a):
    """(steps, errors) of the scenario file, and the answers file's bytes and counts into a.answers_data and
    a.answer_counts. Part of stage 3: both files are opened only here, after every text rule and the guard passed (rule E)."""
    steps, errors = [], []
    try:
        with open(a.scenario, encoding="utf-8") as f:
            scenario_text = f.read()
        steps, errors = parse_scenario(scenario_text, a.solo, copy_count(a))
    except OSError as e:
        errors = [f"the scenario {a.scenario} cannot be read: {e}"]
    if getattr(a, "server_run_dir", None) is None:  # Task 18 (R180): a server stop step needs a server
        errors += [f"line {s.line}: a server stop step needs --server-run-dir ({s.text})" for s in steps if s.verb == "server_stop"]
    if a.answers is not None:
        try:
            with open(a.answers, "rb") as f:
                a.answers_data = f.read()
        except OSError as e:
            errors.append(f"--answers {a.answers} cannot be read: {e}")
        else:
            why = answers_byte_problem(a.answers_data)
            if why:
                errors.append(f"--answers {a.answers}: {why}")
            else:
                a.answer_counts = answer_counts(a.answers_data)
    return steps, errors


def disk_problems(a, scenario_errors):
    """Stage 3: every reason to refuse the run that is found by looking at the disk (and `scenario_errors`, read_inputs');
    [] when there is none. Called only when text_problems and guard_problems both returned nothing, so every path asked
    about here has passed its text rule and the guard: the exe, each copy's save source (given or default, J; it must be a
    folder, and is walked, I), and this run's own names under --runs (built by run_path, which builds none from a NAME that
    failed its rule): a run folder or a verdict file that exists, a NAME_pair.txt.tmp that exists (U of fix round 5: the
    verdict is written through that name, so a file, a folder or a link left there would let the run happen and then fail
    to write its verdict; os.path.lexists, so a link whose target is gone counts), a meeting folder that is not empty."""
    p = []
    copies = run_copies(a)
    folders = run_folders(a)
    if not os.path.isfile(a.exe):
        p.append(f"--exe {a.exe} is not a file")
    walked = set()
    for n in copies:
        src = copy_userdata(a, n)
        opt = (f"userdata_{n}" if getattr(a, f"userdata_{n}", None) is not None else "userdata" if a.userdata is not None
               else DEFAULT_SOURCE)
        if not os.path.isdir(src):
            p.append(f"copy {n}'s save {src} is not a folder")
            continue
        if _key(src) in walked:
            continue
        walked.add(_key(src))
        why = source_problem(src)
        if why:
            label = "the default save source" if opt == DEFAULT_SOURCE else f"--{opt.replace('_', '-')}"
            p.append(f"{label} {src}: {why}")
    p += same_identity_problems(a)
    p += scenario_errors
    for n in copies:
        run = run_path(a.runs, a.name, f"_{n}", folders)
        if os.path.exists(run):
            p.append(f"the run folder {run} exists")
    verdict = run_path(a.runs, a.name, "_pair.txt")
    if os.path.exists(verdict):
        p.append(f"the verdict file {verdict} exists")
    tmp = run_path(a.runs, a.name, "_pair.txt.tmp")
    if os.path.lexists(tmp):
        p.append(f"the verdict file's temporary name {tmp} exists (the verdict is written through it; one left by a driver "
                 "that was ended is not a verdict)")
    meet = run_path(a.runs, a.name, "_meet")
    if os.path.exists(meet) and (not os.path.isdir(meet) or os.listdir(meet)):
        p.append(f"the meeting folder {meet} is not empty")
    if getattr(a, "server_run_dir", None) is not None:  # Task 18 (R192): the server's record of this run
        for suffix in ("_server.txt", "_server.log"):
            path = run_path(a.runs, a.name, suffix)
            if os.path.lexists(path):
                p.append(f"the server file {path} exists")
    return p


IDENTITY_FILE = ("online", "identity")  # a save's online identity (src/retail/rpo_live.cpp:161 IdentityFile)


def same_identity_problems(a):
    """review T3: under --rp online a pair whose two save sources both hold online/identity with equal bytes would sign in
    as one player (the server replaces the older sign-in, REPLACED, and that copy goes "server lost"); the texts that
    refuse it, [] when none. [] under --solo, without --rp online, with --same-identity (one player on purpose); a copy
    whose source has no readable identity file (it then makes or keeps its own) is left out of the comparisons.
    Room-cap trial (A9): every pair (i, j), i < j, of the copies that run is compared, one text per equal pair; a copy
    left out does not end the check for the others. With two copies this is the one text it was before the trial."""
    if a.solo or a.rp != "online" or getattr(a, "same_identity", False):
        return []
    copies = run_copies(a)
    files, data = {}, {}
    for n in copies:
        files[n] = os.path.join(copy_userdata(a, n), *IDENTITY_FILE)
        try:
            with open(files[n], "rb") as f:
                data[n] = f.read()
        except OSError:
            continue
    own = ", ".join(f"--userdata-{n}" for n in copies)
    return [f"copies {i} and {j} would sign in as one player: {files[i]} and {files[j]} hold the same online identity (a "
            f"save copied from an earlier online run?); give each copy its own save ({own}), or --same-identity to run "
            "them as one player on purpose"
            for k, i in enumerate(copies) for j in copies[k + 1:] if i in data and j in data and data[i] == data[j]]


def copy_userdata(a, n):
    own = getattr(a, f"userdata_{n}", None)
    if own is not None:
        return own
    return a.userdata if a.userdata is not None else os.path.join(np_run.DOA4_ROOT, "np_phase0", "ud_pristine")


# --- processes --------------------------------------------------------------------------------------------------------

def _k32():
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenProcess.restype = wintypes.HANDLE
    k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    k32.CloseHandle.argtypes = [wintypes.HANDLE]
    return k32


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD), ("th32ProcessID", wintypes.DWORD),
                ("th32DefaultHeapID", ctypes.c_size_t), ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", wintypes.LONG), ("dwFlags", wintypes.DWORD),
                ("szExeFile", wintypes.WCHAR * 260)]


def list_processes():
    """[(pid, parent pid, image name)] of every running process (a Toolhelp snapshot: no helper process is started)."""
    k32 = _k32()
    k32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    k32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    k32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    k32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    snap = k32.CreateToolhelp32Snapshot(0x00000002, 0)  # TH32CS_SNAPPROCESS
    if not snap or snap == ctypes.c_void_p(-1).value:
        raise OSError(f"no process snapshot: {ctypes.get_last_error()}")
    out = []
    try:
        entry = PROCESSENTRY32W()
        entry.dwSize = ctypes.sizeof(entry)
        ok = k32.Process32FirstW(snap, ctypes.byref(entry))
        while ok:
            out.append((entry.th32ProcessID, entry.th32ParentProcessID, entry.szExeFile))
            ok = k32.Process32NextW(snap, ctypes.byref(entry))
    finally:
        k32.CloseHandle(snap)
    return out


def process_path(pid):
    k32 = _k32()
    k32.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    h = k32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return "(path not readable)"
    try:
        buf = ctypes.create_unicode_buffer(32768)
        size = wintypes.DWORD(len(buf))
        return buf.value if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)) else "(path not readable)"
    finally:
        k32.CloseHandle(h)


def foreign_processes(procs, owned, quiet):
    """[(pid, image)] of the processes in `procs` ((pid, parent, image) rows) that refuse a launch or end the run: a
    dead_or_alive_4.exe whose pid is not in `owned`, in every run; with `quiet` (--quiet-pc) also any of the user's other
    programs (OTHER_IMAGES), owned or not (the driver never starts one)."""
    others = {i.lower() for i in OTHER_IMAGES}
    out = []
    for pid, _, image in procs:
        low = image.lower()
        if low == GAME_IMAGE.lower():
            if pid not in owned:
                out.append((pid, image))
        elif quiet and low in others:
            out.append((pid, image))
    return out


def noted(seen, procs):
    """`procs` unchanged, after the image names of the user's other programs among its rows are added to the set `seen` (the
    run's record: every listing of the driver, from main's to the one after the end, goes through here)."""
    others = {i.lower() for i in OTHER_IMAGES}
    seen.update(image for _, _, image in procs if image.lower() in others)
    return procs


def beside_line(images):
    """The verdict file's line 'made beside: <images>': each of the user's other programs among `images` (any case, any order,
    repeats) once, in OTHER_IMAGES' spelling and order, joined by ', '; 'made beside: none' when there is none. The game is
    never named, and no pid (Chrome alone runs dozens)."""
    seen = {i.lower() for i in images}
    named = [i for i in OTHER_IMAGES if i.lower() in seen]
    return "made beside: " + (", ".join(named) if named else "none")


def quiet_line(quiet):
    return "quiet pc: required" if quiet else "quiet pc: not required"


def foreign_text(found):
    return "; ".join(f"{image} pid {pid} {process_path(pid)} runs and was not started by this driver" for pid, image in found)


def process_mask(popen):
    """The CPU mask Windows reports for the live process (read back, not the option), or None."""
    k32 = _k32()
    k32.GetProcessAffinityMask.argtypes = [wintypes.HANDLE, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)]
    mine, system = ctypes.c_size_t(), ctypes.c_size_t()
    try:
        ok = k32.GetProcessAffinityMask(wintypes.HANDLE(int(popen._handle)), ctypes.byref(mine), ctypes.byref(system))
    except (AttributeError, TypeError, ValueError):
        return None
    return mine.value if ok else None


def end_copy(popen):
    """Ends a copy through the process handle the driver holds (Popen.kill: TerminateProcess on that handle, so the process
    cannot be another one that reused the pid). The copy's own children are members of the driver's job and are ended as
    such (OwnJob.end_member); nothing is ended by parent pid."""
    popen.kill()


def suspend_copy(popen):
    """Suspends a copy through the process handle the driver holds; NtSuspendProcess' NTSTATUS (0 is success)."""
    return ctypes.windll.ntdll.NtSuspendProcess(ctypes.c_void_p(int(popen._handle)))


def resume_copy(popen):
    """Resumes a copy through the process handle the driver holds; NtResumeProcess' NTSTATUS (0 is success)."""
    return ctypes.windll.ntdll.NtResumeProcess(ctypes.c_void_p(int(popen._handle)))


class Freeze:
    """--freeze-2 AT_S,FOR_S (MW plan Task 6): suspends `copy` (copy 2) AT_S seconds after the driver read the first line of
    its out/rp_fight_hash.txt that starts with "h " (the game makes that file at its first line), and resumes it FOR_S
    seconds after the suspend took effect. step() is called by every Run.tick, so both moments are met within one poll
    (POLL) at best; text() names the measured times. Only through the held handle (suspend_copy, resume_copy), never by a
    name or a pid.
    States: waiting (no h line yet), armed, suspending (set BEFORE the suspend call, so that an interrupt between the two
    still resumes the copy at the end), suspended, unresumed (the resume call failed: tried again at the end), done (the
    only completed one), ended (the copy ended by itself before the suspend, at it, or while suspended), early (resumed
    by the ending), refused (the suspend call failed)."""

    def __init__(self, copy, at_s, for_s, problem):
        self.copy = copy
        self.at_s, self.for_s = at_s, for_s
        self.problem = problem  # Run.problem
        self.state = "waiting"
        self.pos = 0  # the byte position of this scan (read_lines; a file that became shorter starts again)
        self.first = None  # when the first h line was read (time.monotonic)
        self.suspended_at = self.resumed_at = None
        self.refused_code = None

    def started(self):
        """Whether the copy's fight-hash file shows its first h line, in the lines from where the last look ended."""
        for pos, text in read_lines(os.path.join(self.copy.out, "rp_fight_hash.txt"), self.pos):
            self.pos = pos
            if text.startswith("h "):
                return True
        return False

    def step(self):
        """One poll. StepFailure when the suspend call or the resume call fails."""
        if self.state == "waiting" and self.started():
            self.first, self.state = time.monotonic(), "armed"
        if self.state == "armed" and time.monotonic() >= self.first + self.at_s:
            if self.copy.popen is None or self.copy.exit is not None:
                self.state = "ended"
                return
            self.suspended_at, self.state = time.monotonic(), "suspending"
            code = suspend_copy(self.copy.popen)
            if code != 0 and (code & 0xFFFFFFFF == PROCESS_IS_TERMINATING or self.copy.popen.poll() is not None):
                self.state = "ended"  # (it ended between tick's poll and the call: nothing was suspended)
                return
            if code != 0:
                self.refused_code = code & 0xFFFFFFFF
                self.state = "refused"
                raise StepFailure(f"--freeze-2: copy {self.copy.n} could not be suspended (NtSuspendProcess {self.refused_code:#x})")
            self.suspended_at, self.state = time.monotonic(), "suspended"
        if self.state == "suspended":
            if self.copy.exit is not None:
                self.state = "ended"
            elif time.monotonic() >= self.suspended_at + self.for_s:
                why = self.resume("done")
                if why is not None:
                    raise StepFailure(why)

    def resume(self, then):
        """The resume call: the state `then`, or "unresumed" when it failed. The text of a failure, else None."""
        code = resume_copy(self.copy.popen)
        self.resumed_at = time.monotonic()
        self.state = then if code == 0 else "unresumed"
        if code == 0:
            return None
        return f"--freeze-2: copy {self.copy.n} could not be resumed (NtResumeProcess {code & 0xFFFFFFFF:#x})"

    def resume_for_end(self):
        """end_all, before any copy is ended: a copy that is (or may be) still suspended is resumed first. A resume call that
        fails here is a problem line."""
        if self.state in ("suspending", "suspended", "unresumed"):
            if self.copy.popen.poll() is not None:
                self.state = "ended"
            else:
                why = self.resume("early")
                if why is not None:
                    self.problem("failed", why)

    def text(self):
        """What the verdict file says of the freeze, after 'freeze copy 2: '; completed only in the state done."""
        if self.state == "done":
            return (f"suspended {self.suspended_at - self.first:.1f} s after the first fight-hash line, resumed "
                    f"{self.resumed_at - self.suspended_at:.1f} s later")
        if self.state == "waiting":
            return "not reached (no fight-hash line)"
        if self.state == "armed":
            return f"the run ended before {self.at_s:g} s after the first fight-hash line"
        if self.state == "ended":
            return f"copy {self.copy.n} had already ended"
        if self.state == "refused":
            return f"not suspended (NtSuspendProcess {self.refused_code:#x})"
        if self.state == "early":
            return f"ended while suspended, resumed early after {self.resumed_at - self.suspended_at:.1f} s"
        return "ended while suspended, not resumed"


class BasicLimits(ctypes.Structure):  # JOBOBJECT_BASIC_LIMIT_INFORMATION
    _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64), ("PerJobUserTimeLimit", ctypes.c_int64),
                ("LimitFlags", wintypes.DWORD), ("MinimumWorkingSetSize", ctypes.c_size_t),
                ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", wintypes.DWORD),
                ("Affinity", ctypes.c_size_t), ("PriorityClass", wintypes.DWORD), ("SchedulingClass", wintypes.DWORD)]


class ExtendedLimits(ctypes.Structure):  # JOBOBJECT_EXTENDED_LIMIT_INFORMATION
    _fields_ = [("Basic", BasicLimits), ("IoInfo", ctypes.c_uint64 * 6), ("ProcessMemoryLimit", ctypes.c_size_t),
                ("JobMemoryLimit", ctypes.c_size_t), ("PeakProcessMemoryUsed", ctypes.c_size_t),
                ("PeakJobMemoryUsed", ctypes.c_size_t)]


class PidList(ctypes.Structure):  # JOBOBJECT_BASIC_PROCESS_ID_LIST with room for 1024 pids
    _fields_ = [("Assigned", wintypes.DWORD), ("Listed", wintypes.DWORD), ("Pids", ctypes.c_size_t * 1024)]


class OwnJob:
    """The driver's own job object, KILL_ON_JOB_CLOSE, with the driver in it: every process it creates from then on is a
    member from its creation (Windows puts a child into its parent's job atomically). join=False makes the job without
    putting the calling process into it (the checks use that)."""

    def __init__(self, join=True):
        k32 = _k32()
        k32.CreateJobObjectW.restype = wintypes.HANDLE
        k32.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
        k32.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
        k32.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        k32.GetCurrentProcess.restype = wintypes.HANDLE
        k32.QueryInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD,
                                                  ctypes.POINTER(wintypes.DWORD)]
        k32.IsProcessInJob.argtypes = [wintypes.HANDLE, wintypes.HANDLE, ctypes.POINTER(wintypes.BOOL)]
        k32.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
        k32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
        self.k32 = k32
        self.handle = k32.CreateJobObjectW(None, None)
        if not self.handle:
            raise ctypes.WinError(ctypes.get_last_error())
        info = ExtendedLimits()
        info.Basic.LimitFlags = 0x00002000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if not k32.SetInformationJobObject(self.handle, 9, ctypes.byref(info), ctypes.sizeof(info)):
            raise ctypes.WinError(ctypes.get_last_error())
        if join and not k32.AssignProcessToJobObject(self.handle, k32.GetCurrentProcess()):
            raise ctypes.WinError(ctypes.get_last_error())

    def members(self):
        """The pids in the job other than the driver's own. Raises OSError when the job cannot be queried: a failed query is
        a problem in the verdict, never "nothing left"."""
        if not self.handle:
            raise OSError("the driver's job is closed")
        info = PidList()
        if not self.k32.QueryInformationJobObject(self.handle, 3, ctypes.byref(info), ctypes.sizeof(info), None):
            raise ctypes.WinError(ctypes.get_last_error())
        return [int(info.Pids[i]) for i in range(min(info.Listed, 1024)) if int(info.Pids[i]) != os.getpid()]

    def end_member(self, pid):
        """Ends the process `pid` only when the process opened by that pid is still running and IsProcessInJob confirms, on
        that opened handle, that it is a member of this job (so a pid reused by another process meanwhile is never ended).
        True when it was ended; False when it cannot be opened (gone), has ended, or is not a member."""
        k32 = self.k32
        h = k32.OpenProcess(0x0001 | 0x1000, False, pid)  # PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION
        if not h:
            return False
        try:
            code = wintypes.DWORD()
            if not k32.GetExitCodeProcess(h, ctypes.byref(code)) or code.value != 259:  # STILL_ACTIVE
                return False
            inside = wintypes.BOOL()
            if not self.handle or not k32.IsProcessInJob(h, self.handle, ctypes.byref(inside)) or not inside.value:
                return False
            return bool(k32.TerminateProcess(h, 1))
        finally:
            k32.CloseHandle(h)

    def close(self):
        """Closes the job (KILL_ON_JOB_CLOSE ends what is still in it, so the driver never calls it on the job it joined: the
        handle closes when the driver exits); members() raises from then on."""
        if self.handle:
            self.k32.CloseHandle(self.handle)
            self.handle = None


def install_break_handler():
    """Ctrl-Break (and a console close) raises KeyboardInterrupt like Ctrl-C, so every exit path runs the same ending."""
    def handler(signum, frame):
        raise KeyboardInterrupt
    if hasattr(signal, "SIGBREAK"):
        signal.signal(signal.SIGBREAK, handler)


# --- files the copies write -------------------------------------------------------------------------------------------

def session_frame(out_dir):
    """The copy's own frame: the frame number in the last whole row of out/digest.d4d, the record session's per-frame
    digest (src/net/np_session.cpp WriteRows: one row per frame, `u32 frame, u32 0, u64 hash per region`, flushed when
    frame % 60 == 0; header np_core.cpp EncodeDigestHeader: "D4NPDIG1", u32 1, u32 regions, 32 bytes a region). None until
    a whole row is on disk. It trails the session by up to 60 frames (the flush)."""
    path = os.path.join(out_dir, "digest.d4d")
    try:
        with open(path, "rb") as f:
            head = f.read(16)
            if len(head) < 16 or head[:8] != b"D4NPDIG1":
                return None
            regions = struct.unpack_from("<I", head, 12)[0]
            start, row = 16 + 32 * regions, 8 + 8 * regions
            size = f.seek(0, 2)
            rows = (size - start) // row if size >= start else 0
            if rows <= 0:
                return None
            f.seek(start + (rows - 1) * row)
            data = f.read(4)
            return struct.unpack("<I", data)[0] if len(data) == 4 else None
    except OSError:
        return None


def rec_fixes(out_dir):
    """The fixes= line of the recording's meta text (out/rec.d4r: "D4NPREC1", u32 version, u32 frame bytes, u64 seed, u32
    flags, u32 meta bytes, the meta; np_session.cpp CurrentMeta builds the text), or None."""
    try:
        with open(os.path.join(out_dir, "rec.d4r"), "rb") as f:
            head = f.read(32)
            if len(head) < 32 or head[:8] != b"D4NPREC1":
                return None
            meta = f.read(struct.unpack_from("<I", head, 28)[0]).decode("utf-8", "replace")
    except OSError:
        return None
    return next((l for l in meta.split("\n") if l.startswith("fixes=")), None)


class Lines(list):
    """read_lines' result: a list of (end byte, text); `error` is the OSError of a read that failed, else None."""
    error = None


def read_lines(path, pos):
    """[(end byte, text)] of the whole lines of `path` from byte `pos` (a line still being written is left for later). A
    position past the end of the file (the file became shorter: it was rewritten) reads again from byte 0, which a caller
    sees as a first line that ends at or before `pos`. A watched file must only be appended to (README): a rewrite that is
    not shorter than the position is not noticed. A file that cannot be read (missing, or held open by its writer without
    read sharing) gives no lines, and the result's `error` holds the OSError (review T1, R199: a wait names it)."""
    out = Lines()
    try:
        with open(path, "rb") as f:
            if pos > f.seek(0, 2):
                pos = 0
            f.seek(pos)
            data = f.read()
    except OSError as e:
        out.error = e
        return out
    at = 0
    while True:
        nl = data.find(b"\n", at)
        if nl < 0:
            return out
        out.append((pos + nl + 1, data[at:nl].decode("utf-8", "replace").rstrip("\r")))
        at = nl + 1


def read_error_text(e):
    """An OSError as the wait's timeout text names it: '[Errno N] <text>' (the path is the wait's own), else str(e)."""
    return f"[Errno {e.errno}] {e.strerror}" if e.errno is not None and e.strerror else str(e)


def text_lines(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read().splitlines()
    except OSError:
        return []


def game_log_files(run):
    """The names of the game log's files in the copy's run folder `run`, oldest first: the rolled files game.<N>.log by N
    from the highest down, then game.log. The SDK's log (sdk src/core/logging.cpp, spdlog's rotating_file_sink) rolls at
    its size limit by renaming game.log to game.1.log after each game.<N>.log is renamed to game.<N+1>.log, so the highest
    number is the oldest. Only regular files named game.log or game.<N>.log (N a decimal number from 1, no leading zero,
    as the sink writes it) are taken; [] when there is none or the folder cannot be listed."""
    try:
        names = os.listdir(run)
    except OSError:
        return []
    rolled = sorted(((int(m.group(1)), n) for n in names for m in [ROLLED_LOG_RE.fullmatch(n)]
                     if m and os.path.isfile(os.path.join(run, n))), reverse=True)
    out = [n for _, n in rolled]
    if GAME_LOG in names and os.path.isfile(os.path.join(run, GAME_LOG)):
        out.append(GAME_LOG)
    return out


def game_log_lines(run):
    """(names, lines): every line of the copy's game log, from all its files in the order they were written (oldest first,
    game_log_files), as one list."""
    names = game_log_files(run)
    lines = []
    for n in names:
        lines += text_lines(os.path.join(run, n))
    return names, lines


def game_log_line(n, names):
    """The verdict file's line for copy `n` naming its game log's files `names` (game_log_files, oldest first), the one
    place it is made: 'copy <n> game log: <count> file[s][, oldest first: <names>]' ('copy 1 game log: 0 files' when
    there is none)."""
    return (f"copy {n} game log: {len(names)} file{'' if len(names) == 1 else 's'}"
            + (f", oldest first: {', '.join(names)}" if names else ""))


def printable(value):
    """src/retail/rp_switch.cpp Printable: the value's bytes as the game's getenv gives them (the process code page) with each
    byte outside 0x20-0x7E written as a backslash, x and two upper-case hex digits."""
    data = value.encode("mbcs" if os.name == "nt" else "utf-8", "replace")
    return "".join(chr(b) if 0x20 <= b <= 0x7E else "\\x%02X" % b for b in data)


def on_mode_line(env):
    """The whole mode line a copy started with the variables `env` (env_for) writes under DOA4_RP=on: the format of
    src/retail/rp_log.cpp AtStart ("[doa4][RP] DOA4_RP=on: copy {} name {} dir {} ping {} poke {} stats {} answers {}"),
    each value as src/retail/rp_switch.cpp Parse keeps it: the index and name as set; dir and answers through Printable
    (answers none when unset); ping and poke as numbers (ping 10 when unset, poke none when unset); stats empty when
    DOA4_RP_STATS=empty, else keep (F3)."""
    ping, poke, answers = env.get("DOA4_RP_PING"), env.get("DOA4_RP_POKE"), env.get("DOA4_RP_ANSWERS")
    return (f"{MODE_PREFIX}on: copy {env.get('DOA4_RP_INDEX')} name {env.get('DOA4_RP_NAME')} "
            f"dir {printable(env.get('DOA4_RP_DIR', ''))} ping {int(ping) if ping else 10} poke {int(poke) if poke else 'none'} "
            f"stats {'empty' if env.get('DOA4_RP_STATS') == 'empty' else 'keep'} answers {printable(answers) if answers else 'none'}")


def rp_lines(game_lines):
    """The game.log lines that carry the [doa4][RP] tag, from the tag on."""
    return [l[l.find(RP_TAG):].strip() for l in game_lines if RP_TAG in l]


def hand_over(out_dir, name, text, timeout, tick):
    """Writes the request `name` into the copy's out folder whole: through the sibling temp name <name>.tmp and a rename,
    after any earlier request of that name is gone (the copy deletes a request when it takes it). A request the copy has
    not taken within `timeout` seconds is never replaced: StepFailure. `tick` is called while waiting."""
    path = os.path.join(out_dir, name)
    end = time.monotonic() + timeout
    while os.path.exists(path):
        if time.monotonic() > end:
            raise StepFailure(f"the copy has not taken the earlier {name} within {timeout:g} s (not taken; it is not replaced)")
        tick()
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(text.encode("utf-8"))
    try:
        os.rename(tmp, path)  # fails if a request of that name appeared meanwhile: never replaces one
    except OSError as e:
        os.remove(tmp)
        raise StepFailure(f"{name} could not be handed over: {e}")


def write_verdict(path, text):
    """Writes the verdict file whole or not at all (S of fix round 4): the text goes into the sibling <path>.tmp, which is
    renamed onto `path` only once it is complete and closed. A driver that is ended in the middle leaves <path>.tmp (cut
    short, or whole) and no `path`. A <path>.tmp that is there before a run refuses that run before launch (U of fix
    round 5, disk_problems), so this never meets one in a run of the driver; called on its own it writes over a plain file
    of that name."""
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    os.replace(tmp, path)


def snapshot_path(exe):
    return os.path.join(os.path.dirname(os.path.abspath(exe)), "snapshot.txt")


def build_line(exe):
    """The verdict file's build line (S of fix round 4): 'build: ' and the first line of snapshot.txt beside the exe (real
    runs: np_runs/rp/bin/snapshot.txt, 'tag rp5b'), at most 200 bytes of it, made printable; 'build: no snapshot.txt' when
    there is none. Never a failure: a file that cannot be read is said so in the line.
    V (fix round 5): the file is an input, so what it is decides before it is opened, from os.lstat alone (no link is
    followed, nothing is read): a file with more than one name (a hard link: its bytes may be any file's, one of the
    user's save among them) or a reparse point of any kind (a symbolic link, a junction, a mount point, ...) gives
    'build: not read (linked)' and is never opened."""
    path = snapshot_path(exe)
    try:
        st = os.lstat(path)
        if st.st_nlink > 1 or getattr(st, "st_file_attributes", 0) & FILE_ATTRIBUTE_REPARSE_POINT or stat.S_ISLNK(st.st_mode):
            return "build: not read (linked)"
        with open(path, "rb") as f:
            first = f.read(200).split(b"\n", 1)[0]
    except FileNotFoundError:
        return "build: no snapshot.txt"
    except OSError as e:
        return f"build: snapshot.txt not read ({e})"
    text = "".join(ch if ch.isprintable() else "?" for ch in first.decode("utf-8-sig", "replace").rstrip("\r")).strip()
    return f"build: {text}" if text else "build: snapshot.txt's first line is empty"


def say(text):
    """Prints a line of the verdict; a console that is gone loses the line, never the exit code."""
    try:
        print(text, flush=True)
    except (OSError, ValueError):
        pass


def ignore_interrupts():
    """From here on a Ctrl-C, Ctrl-Break or console close does not interrupt the driver (the ending runs whole; a driver
    that is killed instead takes its copies with it through its job)."""
    for name in ("SIGINT", "SIGBREAK"):
        if hasattr(signal, name):
            signal.signal(getattr(signal, name), signal.SIG_IGN)


def decide(problems):
    """(verdict line, exit code) from the one list of problems [(kind, text)]: ok only when it is empty; otherwise the first
    problem of the highest rank (refused, then not judged, then failed). Exit 0 for ok, 2 for refused, else 1."""
    if not problems:
        return "verdict ok", 0
    kind, text = min(problems, key=lambda p: RANKS.index(p[0]))
    return f"verdict {kind}: {text}", 2 if kind == "refused" else 1


# --- the run ----------------------------------------------------------------------------------------------------------

class Copy:
    def __init__(self, n, a, runs):
        self.n = n
        # (room-cap trial, A3 (3): copy 3 has no --index-3 or --name-3; index 3 and PLAYER3 are only its verdict line's,
        # since it runs under --rp online, where neither is passed to the game)
        self.index = int(getattr(a, f"index_{n}", str(n)))
        self.name = getattr(a, f"name_{n}", f"PLAYER{n}")
        self.run = run_path(runs, a.name, f"_{n}", run_folders(a))
        self.out = os.path.join(self.run, "out")
        self.ud = os.path.join(self.run, "ud")
        self.script = os.path.join(self.run, "start.txt")
        self.answers = os.path.join(self.run, "answers.txt")  # (written only with --answers)
        self.userdata = copy_userdata(a, n)
        value = getattr(a, f"mask_{n}", None)
        self.mask = int(value, 0) if value is not None else None
        self.popen = None
        self.stdout = None
        self.job = None
        self.exit = None
        self.quit_handed = False
        self.ended_by_driver = False
        self.mask_seen = None
        self.positions = {}  # wait file -> (byte position, lines before it): where the last successful wait on it left off
        self.rpo_opened = False  # fix round 1 (F1): that position lies after this copy's own rpo.log start line
        self.np_pos = 0  # out/np_log.txt: how far the request confirmations have read
        self.launch_before = None  # the driver's job members just before this copy's launch (set when the launch begins)
        self.unrecorded = []  # the driver's own children new in its job since that launch, when its handle was never recorded
        self.unrecorded_unknown = None  # why they could not be found (a failed job query or listing), else None


class Run:
    def __init__(self, a, steps):
        self.a = a
        self.steps = steps
        self.copies = [Copy(n, a, a.runs) for n in run_copies(a)]  # (launched in this order: 1, 2[, 3])
        self.meet = run_path(a.runs, a.name, "_meet")
        self.verdict_path = run_path(a.runs, a.name, "_pair.txt")
        self.problems = []  # (kind, text): the one list the verdict is decided from
        self.step_lines = []
        self.error_text = None
        self.job = None
        self.deadline = None
        self.label = "before the first launch"
        self.t0 = time.monotonic()
        self.listed_at = None  # when tick last listed the processes
        self.quiet = bool(getattr(a, "quiet_pc", False))  # --quiet-pc: the user's other programs refuse and end this run
        if getattr(a, "beside", None) is None:  # (main's listing has filled it already; a Run made without main starts empty)
            a.beside = set()
        self.beside = a.beside  # the user's other programs seen in any listing of this run (noted)
        # Task 18: the local server (--server-run-dir D)
        self.server_dir = getattr(a, "server_run_dir", None)
        self.server_txt = run_path(a.runs, a.name, "_server.txt") if self.server_dir is not None else None
        self.server_tried = False  # the start tool was run (or was being run)
        self.server_pid_before = None  # review T2: D/server.pid's text just before the start (None: no file)
        self.server_launched = None  # review T2: the pid the start's output says it left running, as text
        self.server_started = False  # it succeeded: the copies may use the server
        self.server_stopped = False  # the stop tool ran (once only)
        self.server_step = None  # the step that ran it, else None
        self.server_pid = None  # the pid in D/server.pid after a good start: end_all leaves it alone (A1, R191)
        self.server_pub = None  # D/server.pub's text after a good start (DOA4_RPO_KEY)
        self.server_line = None  # the verdict file's lines "server: ...", "server counts: ...", "server log: ..."
        self.server_counts_line = None
        self.server_log_line = None
        self.server_room_cap = getattr(a, "server_room_cap", None)  # room-cap trial (I2): the start's --room-cap, else None
        self.server_sets = list(getattr(a, "server_set", None) or [])  # server limits Task 13: the start's --set values
        freeze = getattr(a, "freeze_2", None)  # MW plan Task 6 (text_problems took the value, so copy 2 runs)
        self.freeze = Freeze(self.by_number(2), *freeze_times(freeze), self.problem) if freeze is not None else None

    def problem(self, kind, text):
        self.problems.append((kind, text))

    def owned(self):
        pids = {c.popen.pid for c in self.copies if c.popen is not None}
        return pids | set(self.job.members() if self.job else [])

    # one poll: the overall timeout, a foreign game (or under --quiet-pc one of the user's other programs) that started during
    # the run (M7; listed at most once every LIST_EVERY seconds, B), copies that ended, the masks read back, then
    # --freeze-2's step
    def tick(self):
        now = time.monotonic()
        if now > self.deadline:
            raise StepFailure(f"overall timeout after {self.a.timeout:g} s")
        if self.listed_at is None or now - self.listed_at >= LIST_EVERY:
            self.listed_at = now
            found = foreign_processes(noted(self.beside, list_processes()), self.owned(), self.quiet)
            if found:
                raise NotJudged("; ".join(f"{image} pid {pid} started during the run" for pid, image in found))
        for c in self.copies:
            if c.popen is None or c.exit is not None:
                continue
            code = c.popen.poll()
            if code is None:
                mask = process_mask(c.popen)
                if mask:
                    c.mask_seen = mask
                continue
            c.exit = code
            if not c.quit_handed:
                raise StepFailure(f"copy {c.n} ended (exit {code}) before a quit step reached it")
        if self.freeze is not None:
            self.freeze.step()
        sleep(POLL)

    def prepare(self):
        os.makedirs(self.a.runs, exist_ok=True)
        os.makedirs(self.meet, exist_ok=True)
        os.makedirs(self.a.cache, exist_ok=True)
        for c in self.copies:
            os.makedirs(c.run)
            copy_source(c.userdata, c.ud)  # (I: entry by entry, no link followed; SourceChanged ends the run before a launch)
            os.makedirs(c.out)
            with open(c.script, "w", encoding="utf-8", newline="\n") as f:
                f.write(START_SCRIPT)
            if getattr(self.a, "answers", None) is not None:
                with open(c.answers, "wb") as f:  # the bytes main read and counted, so the copy gets what was counted
                    f.write(self.a.answers_data)

    def env_for(self, c):
        a = self.a
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(REMOVED_ENV)}
        env.update(DOA4_NP="record", DOA4_NP_DIR=c.out, DOA4_NP_FIX=a.fix or "none", DOA4_NP_SEED=SEED, DOA4_NP_SCRIPT=c.script)
        if a.rp == "online":
            env["DOA4_RP"] = "online"
            if self.server_dir is not None:  # Task 18 (R185): the local server's settings; none of the caller's RPO_PASS
                env.update(DOA4_RPO_SERVER=SERVER_ADDR, DOA4_RPO_KEY=self.server_pub, DOA4_RPO_ALLOW_PRIVATE="1")
                if getattr(a, "block_direct_copy", None) == str(c.n):  # Phase 6 Task 24b (F10): this copy drops kind 8
                    env["DOA4_RPO_BLOCK_DIRECT"] = "1"
            else:
                for k in RPO_PASS:
                    if os.environ.get(k):
                        env[k] = os.environ[k]
            # MW plan Task 6: explicit options, so in both branches above (with the local server too), over the caller's
            if getattr(a, f"sim_{c.n}", None) is not None:
                env["DOA4_RPO_SIM"] = getattr(a, f"sim_{c.n}")
            if getattr(a, "sim_seed", None) is not None:
                env["DOA4_RPO_SIM_SEED"] = a.sim_seed
            if getattr(a, "drop_end_acks", False):  # Task 8b
                env["DOA4_RPO_SIM_DROP_END_ACKS"] = "1"
            if getattr(a, f"refuse_loads_{c.n}", None) is not None:
                env["DOA4_RPO_SIM_REFUSE_LOADS"] = getattr(a, f"refuse_loads_{c.n}")
            if getattr(a, f"sim_desync_{c.n}", None) is not None:
                env["DOA4_RPO_SIM_DESYNC"] = getattr(a, f"sim_desync_{c.n}")
            if getattr(a, "rpo_rollback", None) is not None:
                env["DOA4_RPO_ROLLBACK"] = a.rpo_rollback
            if getattr(a, "rpo_rollback_window", None) is not None:
                env["DOA4_RPO_ROLLBACK_WINDOW"] = a.rpo_rollback_window
        elif a.rp:
            env.update(DOA4_RP=a.rp, DOA4_RP_INDEX=str(c.index), DOA4_RP_NAME=c.name, DOA4_RP_DIR=self.meet)
            if a.ping is not None:
                env["DOA4_RP_PING"] = a.ping
            if a.poke is not None and a.poke_copy == str(c.n):
                env["DOA4_RP_POKE"] = a.poke
            if a.stats_copy == f"{c.n}=empty":
                env["DOA4_RP_STATS"] = "empty"
            if getattr(a, "diag", False):
                env["DOA4_RP_DIAG"] = "1"
            if getattr(a, "answers", None) is not None:
                env["DOA4_RP_ANSWERS"] = c.answers
        if getattr(a, "extras_request", False):  # Task 21 (R264): the offline costume path in a record copy; never created
            env["DOA4_EXTRAS_REQUEST"] = os.path.join(c.run, EXTRAS_REQUEST_FILE)
        if getattr(a, "ulp_probe", False):  # Unlock parity Task 2b (the caller's own value is a REMOVED_ENV one)
            env["DOA4_ULP_PROBE"] = "1"
        env[np_run.SDL_PADS[0]] = np_run.SDL_PADS[1]  # no real controller is opened, whatever the caller set
        return env

    def launch(self, c):
        self.label = f"the launch of copy {c.n}"
        found = foreign_processes(noted(self.beside, list_processes()), self.owned(), self.quiet)
        if found:
            raise Refusal(foreign_text(found))
        env = self.env_for(c)
        args = [self.a.exe, f"--game_data_root={np_run.GAME_DIR}", f"--user_data_root={c.ud}",
                f"--log_file={os.path.join(c.run, GAME_LOG)}", "--audio_mute=true", LOG_LIMIT_ARG,
                f"--cache_path={self.a.cache}"]
        args += delay_args(getattr(self.a, f"delay_{c.n}", None))  # F1: before --xma_trace=true, which stays last
        args += match_args(self.a)  # MW plan Task 6: right after the delay arguments
        args += cvar_args(getattr(self.a, f"cvar_{c.n}", None))  # Unlock parity Task 2b: after the delay and match arguments
        if getattr(self.a, "xma_trace", False):
            args.append(XMA_TRACE_ARG)
        with open(os.path.join(c.run, "command.txt"), "w", encoding="utf-8") as f:
            f.write(" ".join(args) + "\n")
            for k in sorted(env):
                if k.startswith("DOA4_") or k == np_run.SDL_PADS[0]:
                    f.write(f"{k}={env[k]}\n")
        c.stdout = open(os.path.join(c.run, "stdout.txt"), "w")
        c.launch_before = set(self.job.members()) if self.job is not None else set()
        c.popen = LAUNCH(args, env=env, cwd=os.path.dirname(os.path.abspath(self.a.exe)),
                         creationflags=CREATE_SUSPENDED if c.mask is not None else 0,
                         startupinfo=np_run.hidden_startupinfo(), stdin=subprocess.DEVNULL, stdout=c.stdout,
                         stderr=subprocess.STDOUT)
        with open(os.path.join(c.run, "pid.txt"), "w") as f:
            f.write(str(c.popen.pid))
        if c.mask is not None:
            try:
                c.job = np_run.limit_cpus(int(c.popen._handle), c.mask)
            except OSError as e:
                raise Refusal(f"copy {c.n}'s CPU mask {c.mask:#x} was refused by Windows ({e}); copy {c.n} was not run")
            ctypes.windll.ntdll.NtResumeProcess(ctypes.c_void_p(int(c.popen._handle)))
            with open(os.path.join(c.run, "command.txt"), "a", encoding="utf-8") as f:
                f.write(f"affinity {c.mask:#x}\n")
        c.mask_seen = process_mask(c.popen)

    # --- the local server (Task 18, R177-R192) ---
    def server_file(self, name):
        return os.path.join(self.server_dir, name)

    def server_pid_text(self):
        """D/server.pid's text without outer spaces, or None when there is no such file."""
        path = self.server_file("server.pid")
        return "".join(text_lines(path)).strip() if os.path.exists(path) else None

    def server_ours(self):
        """review T2 (R195 M3): whether D/server.pid names a server this run's start launched, so that this run may stop
        it: the file exists and either changed during the start (server_pid_before) or names the pid the start's output
        says it left running (server_launched). A start refused because a server started from D still runs (another
        driver's, rpo_server.py "a server started from D still runs (pid N); stop it first") leaves the file as it was:
        that server is not this run's to stop."""
        now = self.server_pid_text()
        return now is not None and (now != self.server_pid_before or now == self.server_launched)

    def server_call(self, args, timeout):
        """Runs `<python> -I SERVER_TOOL <args>` hidden (python is a console program: CREATE_NO_WINDOW), waits for it to
        end (a tool still running after `timeout` seconds is ended: exit None), and appends the command, its output and its
        exit to NAME_server.txt. (exit code or None, output lines)."""
        cmd = [sys.executable, "-I", SERVER_TOOL, *args]
        try:
            p = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               creationflags=CREATE_NO_WINDOW, timeout=timeout)
            code, data = p.returncode, p.stdout or b""
        except subprocess.TimeoutExpired as e:
            code, data = None, (e.output or b"") + f"\n(the tool had not ended after {timeout:g} s: ended)\n".encode()
        lines = data.decode("utf-8", "replace").replace("\r\n", "\n").split("\n")
        lines = [l for l in lines if l.strip()]
        with open(self.server_txt, "a", encoding="utf-8", newline="\n") as f:
            f.write("$ " + " ".join(cmd) + "\n" + "".join(l + "\n" for l in lines) + f"exit {code}\n")
        return code, lines

    def start_server(self):
        """R178: `start --run-dir D --build m1-dev5 [--debug-delay-ms N]` (--build is --server-build's ID when given,
        release plan Task 2), after every refusal and before the first launch. A
        start that exits non-zero, or after which D/server.pub is not 64 hex digits or D/server.pid holds no pid, refuses the
        run (Refusal: no copy starts) naming the cause and the tool's last line, after running the stop when D/server.pid
        names a server this start launched (server_ours: rpo_server.py leaves a server running when its ready line is
        late; a start refused because another run's server from D still runs stops nothing, review T2)."""
        a = self.a
        self.label = "the start of the local server"
        args = ["start", "--run-dir", self.server_dir, "--build", getattr(a, "server_build", None) or SERVER_BUILD]
        if getattr(a, "server_exe", None):
            args += ["--exe", a.server_exe]
        if getattr(a, "server_delay_ms", None) is not None:
            args += ["--debug-delay-ms", str(int(a.server_delay_ms))]
        if self.server_room_cap is not None:  # room-cap trial (A7): last, after --build and --debug-delay-ms
            args += ["--room-cap", self.server_room_cap]
        for value in self.server_sets:  # server limits Task 13: after --room-cap, one --set per value in the given order
            args += ["--set", value]
        self.server_pid_before = self.server_pid_text()
        self.server_tried = True
        code, lines = self.server_call(args, max(1.0, self.deadline - time.monotonic()))
        self.server_launched = next((m.group(1) for m in map(SERVER_LATE_RE.search, lines) if m), None)
        last = lines[-1].strip() if lines else "(no output)"
        why = None
        if code != 0:
            why = f"the local server did not start (rpo_server.py start exit {code}): {last}"
        else:
            pub_path = self.server_file("server.pub")
            try:
                with open(pub_path, encoding="ascii", errors="replace") as f:
                    pub = f.read().strip()
            except OSError as e:
                pub = f"not readable: {e}"
            pid_text = "".join(text_lines(self.server_file("server.pid"))).strip()
            if not SERVER_KEY_RE.fullmatch(pub):
                why = f"the local server's key {pub_path} is not 64 hex digits after the start (rpo_server.py start: {last})"
            elif not re.fullmatch(r"[0-9]{1,10}", pid_text):
                why = f"the local server's {self.server_file('server.pid')} holds no pid after the start (rpo_server.py start: {last})"
            else:
                self.server_pub, self.server_pid = pub, int(pid_text)
        if why:
            self.server_line = f"server: not started: {why}"
            if self.server_ours():
                self.stop_server()
            raise Refusal(why)
        self.server_line = "server: " + next((l.strip() for l in reversed(lines) if l.startswith("rpo_server: pid ")), last)
        self.server_started = True

    def stop_server(self, step=None):
        """R178: `stop --run-dir D`, once (a `server stop` step, `step`, or the end); a stop that exits non-zero is the
        problem 'server stop failed: <last line>'; after a good start, a stop whose output says the server was not running
        (server_gone_line: the tool exits 0 for it) is the problem 'server ended before its stop (<that line>)' (fix round
        1, F2). Then D/server.log is copied to NAME_server.log (D is shared by several runs, and the next start moves the
        log aside); a copy that fails is the problem 'not judged: server log not copied: <why>' (F3). (exit code, last
        line)."""
        self.server_stopped = True
        self.server_step = step
        code, lines = self.server_call(["stop", "--run-dir", self.server_dir], SERVER_STOP_TIMEOUT)
        last = lines[-1].strip() if lines else "(no output)"
        if code != 0:
            self.problem("failed", f"server stop failed: {last}")
        gone = server_gone_line(lines) if self.server_started else None
        if gone:  # fix round 1 (F2): the server died during the run (the tool exits 0 for it)
            self.problem("failed", f"server ended before its stop ({gone})")
        dst = run_path(self.a.runs, self.a.name, "_server.log")
        try:
            shutil.copyfile(self.server_file("server.log"), dst)
            self.server_log_line = f"server log: copied to {dst}"
        except OSError as e:
            self.server_log_line = f"server log: not copied ({e})"
            self.problem("not judged", f"server log not copied: {e}")  # fix round 1 (F3): the run's only server record
        return code, last

    def do_server_stop(self, i, step):
        code, last = self.stop_server(step=i)
        self.step_lines.append(f"step {i} line {step.line} server: stop: {last}" + ("" if code == 0 else f" (exit {code})"))

    def read_counts(self):
        """R179: after the copies ended and before the stop: waits up to --server-counts-wait seconds (polling once a
        second) until D/server.log holds one more line with 'counts ' than it did when the wait began, and quotes the newest
        from the word counts on; none in time is 'not judged'. After a `server stop` step nothing is read."""
        if self.server_step is not None:
            self.server_counts_line = f"server counts: not read (stopped by step {self.server_step})"
            return
        wait = getattr(self.a, "server_counts_wait", None)
        wait = SERVER_COUNTS_WAIT if wait is None else wait
        path = self.server_file("server.log")

        def counts():
            return [l for l in text_lines(path) if SERVER_COUNTS in l]
        base = len(counts())
        end = time.monotonic() + wait
        while True:
            now = counts()
            if len(now) > base:
                self.server_counts_line = "server counts: " + now[-1][now[-1].find(SERVER_COUNTS):]
                return
            left = end - time.monotonic()
            if left <= 0:
                break
            sleep(min(1.0, left))
        self.server_counts_line = f"server counts: none within {wait:g} s"
        self.problem("not judged", f"no server counts line within {wait:g} s")

    def ending_members(self):
        """The driver's job members end_all ends: every one but the local server's pid while it has not been stopped (A1,
        R191): the counts wait and the stop come after the copies' end, and a server the stop could not end is still a
        member that the listing after the end names."""
        return [p for p in self.job.members() if self.server_stopped or p != self.server_pid]

    def by_number(self, n):
        return next(c for c in self.copies if c.n == n)

    def running(self, step):
        cs = [self.by_number(n) for n in step.copies]
        for c in cs:
            if c.exit is not None:
                raise StepFailure(f"copy {c.n} has ended (exit {c.exit}); the step cannot reach it")
        return cs

    def note(self, i, step, c, text):
        self.step_lines.append(f"step {i} line {step.line} copy {c.n}: {text}")

    def wait_taken(self, c, name):
        path = os.path.join(c.out, name)
        end = time.monotonic() + self.a.take_timeout
        while os.path.exists(path):
            if c.exit is not None:
                raise StepFailure(f"copy {c.n} ended (exit {c.exit}) before it took {name}")
            if time.monotonic() > end:
                raise StepFailure(f"copy {c.n}: {name} was not taken within {self.a.take_timeout:g} s")
            self.tick()

    def np_line(self, c, prefix):
        """The next line of out/np_log.txt that starts with `prefix` (lines before it are passed over for good)."""
        path = os.path.join(c.out, "np_log.txt")
        end = time.monotonic() + self.a.take_timeout
        while True:
            for pos, text in read_lines(path, c.np_pos):
                c.np_pos = pos
                if text.startswith(prefix):
                    return text
            if c.exit is not None:
                raise StepFailure(f"copy {c.n} ended (exit {c.exit}) before its out/np_log.txt said '{prefix}...'")
            if time.monotonic() > end:
                raise StepFailure(f"copy {c.n}: no '{prefix}...' line in out/np_log.txt within {self.a.take_timeout:g} s")
            self.tick()

    def do_pad(self, i, step):
        cs = self.running(step)
        for c in cs:
            hand_over(c.out, REQUESTS["pad"], step.pad_text, self.a.take_timeout, self.tick)
        for c in cs:
            self.wait_taken(c, REQUESTS["pad"])
            line = self.np_line(c, "np_pad.on")
            if not re.fullmatch(r"np_pad\.on: \d+ frames from frame \d+", line):
                raise StepFailure(f"copy {c.n}'s session refused the pad lines: {line}")
            self.note(i, step, c, f"np_pad.on taken; {line}")

    def do_shot(self, i, step):
        cs = self.running(step)
        for c in cs:
            hand_over(c.out, REQUESTS["shot"], "shot\n", self.a.take_timeout, self.tick)
        for c in cs:
            self.wait_taken(c, REQUESTS["shot"])
            line = self.np_line(c, "shot ")
            if not re.fullmatch(r"shot \d+ saved", line):
                raise StepFailure(f"copy {c.n}: {line}")
            self.note(i, step, c, f"np_shot.on taken; {line}")

    def do_quit(self, i, step):
        cs = self.running(step)
        for c in cs:
            c.quit_handed = True  # from here on the copy may end at any moment: that is not an early end
            hand_over(c.out, REQUESTS["quit"], "quit\n", self.a.take_timeout, self.tick)
        taken = {}
        for c in cs:
            self.wait_taken(c, REQUESTS["quit"])
            taken[c.n] = time.monotonic()
        for c in cs:
            end = taken[c.n] + self.a.quit_grace
            while c.exit is None:
                if time.monotonic() > end:
                    raise StepFailure(f"copy {c.n} did not end within {self.a.quit_grace:g} s after it took np_ctl.on")
                self.tick()
            self.note(i, step, c, f"np_ctl.on taken; the process ended with exit {c.exit} {time.monotonic() - taken[c.n]:.1f} s later")

    def do_frames(self, i, step):
        """Waits until each copy's shown frame (session_frame) has advanced by step.frames; fails when one has not advanced
        at all for --stall-timeout seconds (M3: a session that writes no digest rows cannot hold the PC until --timeout)."""
        cs = self.running(step)
        t = time.monotonic()
        base, seen = {}, {}
        for c in cs:
            f = session_frame(c.out)
            base[c.n] = -1 if f is None else f
            seen[c.n] = (base[c.n], t)  # the last frame shown, and when it was first shown
        done = {}
        while len(done) < len(cs):
            for c in cs:
                if c.n in done:
                    continue
                now = time.monotonic()
                f = session_frame(c.out)
                if f is not None and f >= base[c.n] + step.frames:
                    done[c.n] = f
                    self.note(i, step, c, f"frame {base[c.n]} -> {f} (digest.d4d) after {now - t:.1f} s")
                    continue
                shown = -1 if f is None else f
                if shown != seen[c.n][0]:
                    seen[c.n] = (shown, now)
                elif now - seen[c.n][1] > self.a.stall_timeout:
                    raise StepFailure(f"copy {c.n}'s shown frame (out/digest.d4d) has not advanced for {self.a.stall_timeout:g} s "
                                      f"(it shows {shown}; the step waits for {base[c.n] + step.frames})")
            if len(done) < len(cs):
                self.tick()

    def do_wait(self, i, step):
        cs = self.running(step)
        t = time.monotonic()
        end = t + step.seconds
        scan = {c.n: c.positions.get(step.file, (0, 0)) for c in cs}
        # fix round 1 (F1, R194a): on rpo.log only the lines after this copy's own start line count (the save may carry
        # earlier starts' lines); `opened` is whether that line has been passed in the file as it is now
        own = step.file == RPO_WAIT_FILE
        opened = {c.n: getattr(c, "rpo_opened", False) for c in cs}
        unread = {c.n: None for c in cs}  # review T1 (R199): the OSError of each copy's last read, None after a good one
        pending = [c for c in cs]
        while pending:
            for c in list(pending):
                pos, count = scan[c.n]
                got = read_lines(os.path.join(c.run, *step.file.split("/")), pos)
                unread[c.n] = got.error
                if got and got[0][0] <= pos:
                    count = 0  # the file became shorter than the position: read_lines starts again from its start (M8)
                    opened[c.n] = False  # (F1: a cut file: its own start line is looked for again, old lines never read)
                for nxt, text in got:
                    count += 1
                    pos = nxt
                    if own and not opened[c.n]:
                        m = RPO_START_RE.search(text)
                        opened[c.n] = bool(m and c.popen is not None and int(m.group(1)) == c.popen.pid)
                        continue
                    if step.regex.search(text):
                        c.positions[step.file] = (pos, count)
                        if own:
                            c.rpo_opened = True
                        pending.remove(c)
                        self.note(i, step, c, f"matched {step.file} line {count} after {time.monotonic() - t:.1f} s: {text}")
                        break
                scan[c.n] = (pos, count)
            if not pending:
                break
            if time.monotonic() > end:
                who = " and ".join(f"copy {c.n}" for c in pending)
                # review T1 (R199): a file the copy holds without read sharing reads as no lines; say so, not only "timed out"
                why = "".join(f" (copy {c.n}'s last read: not readable: {read_error_text(unread[c.n])})"
                              for c in pending if unread[c.n] is not None)
                raise StepFailure(f"{who} timed out after {step.seconds:g} s waiting for {step.file}:{step.regex.pattern}{why}")
            self.tick()

    def play(self):
        for i, step in enumerate(self.steps, 1):
            self.label = step.label(i)
            getattr(self, "do_" + step.verb)(i, step)
        self.label = "after the last step"
        for c in self.copies:
            if c.popen is not None and c.exit is None:
                self.problem("failed", f"copy {c.n} was still running after the last step (no quit step reached it): "
                                       "ended by the driver")

    # the end of every run
    def end_all(self):
        """Resumes copy 2 first if --freeze-2 still holds it suspended (a try of its own), then ends every copy still running
        through its held handle, before the job is asked anything (A: nothing the job says can stop that), then every
        other member of the driver's job (a copy's children, a copy whose launch was interrupted before its handle was
        recorded) through OwnJob.end_member. A job query that fails is a problem line ("the driver's job could not be
        queried"), and the members it could not name end when the driver exits and its job closes. Every route that reaches
        here with a copy still running has recorded its own problem already (a step failure, "still running after the last
        step", a refusal, an interrupt, a driver error), which is why the probe's mutant that drops judge_copy's "ended by
        the driver" problem survives (M10). Each copy's ending is tried on its own (K): one that raises is a problem line
        naming the copy, and the ending goes on with the other copy and the job's members.
        R (fix round 4): that holds for every step. No exception raised by one step skips another: each copy's poll and
        kill, the job query, the look for an interrupted launch, each member's ending, the job query after it, each copy's
        wait, its exit code and the closing of its stdout.txt are each tried on their own, and one that raises (whatever
        it raises) becomes a problem line "ending the copies: ..."."""
        def failed(what, e):
            self.problem("failed", f"ending the copies: {what} ({''.join(traceback.format_exception_only(e)).strip()})")
        if self.freeze is not None:  # MW plan Task 6: a suspended copy 2 is resumed before any copy is ended
            try:
                self.freeze.resume_for_end()
            except Exception as e:
                failed("the frozen copy 2 could not be resumed", e)
        for c in self.copies:
            try:
                if c.popen is not None and c.popen.poll() is None:
                    c.ended_by_driver = True
                    end_copy(c.popen)
            except Exception as e:
                self.problem("failed", f"ending the copies: copy {c.n} could not be ended through its handle ({e}); it is "
                                       "ended as a member of the driver's job, or when the driver exits")
        try:
            members = self.ending_members() if self.job is not None else []  # (A1: the local server is left alone)
        except Exception as e:
            members = None
            self.problem("failed", f"ending the copies: the driver's job could not be queried ({e}); the processes of the "
                                   "copies it holds no handle of end when the driver exits")
        try:
            self.label_unrecorded(members)
        except Exception as e:
            failed("an interrupted launch could not be looked for", e)
        stop = time.monotonic() + END_WAIT_S
        refusing = set()  # the members whose ending raised: one problem line each, however often it is tried again
        while self.job is not None and members and time.monotonic() < stop:
            for pid in members:
                try:
                    self.job.end_member(pid)
                except Exception as e:
                    if pid not in refusing:
                        refusing.add(pid)
                        failed(f"the job member pid {pid} could not be ended", e)
            time.sleep(0.1)
            try:
                members = self.ending_members()
            except Exception as e:
                self.problem("failed", f"ending the copies: the driver's job could not be queried ({e}) while its members "
                                       "were ended")
                break
        for c in self.copies:
            if c.popen is not None:
                try:
                    c.popen.wait(timeout=max(0.1, stop - time.monotonic()))
                except subprocess.TimeoutExpired:
                    pass
                except Exception as e:
                    failed(f"copy {c.n} could not be waited for", e)
                if c.exit is None:
                    try:
                        c.exit = c.popen.poll()
                    except Exception as e:
                        failed(f"copy {c.n}'s exit code could not be read", e)
            if c.stdout is not None:
                try:
                    c.stdout.close()
                except Exception as e:
                    failed(f"copy {c.n}'s stdout.txt could not be closed", e)

    def label_unrecorded(self, members):
        """M9, D: for a copy whose launch began but whose handle was never recorded (an interrupted launch), the driver's own
        children that are new in its job since that launch began: a new member whose parent pid is the driver. A child of
        another copy that appeared meanwhile is never named; `members` None (a failed query) leaves the copy unknown."""
        pending = [c for c in self.copies if c.popen is None and c.launch_before is not None]
        if not pending:
            return
        if members is None:
            for c in pending:
                c.unrecorded_unknown = "the driver's job could not be queried"
            return
        try:
            parents = {pid: parent for pid, parent, _ in noted(self.beside, list_processes())}
        except OSError as e:
            for c in pending:
                c.unrecorded_unknown = f"the processes could not be listed ({e})"
            return
        known = {c.popen.pid for c in self.copies if c.popen is not None}
        me = os.getpid()
        for c in pending:
            c.unrecorded = sorted(p for p in set(members) - c.launch_before - known if parents.get(p) == me)
            c.ended_by_driver = bool(c.unrecorded)

    def leftovers(self):
        """(lines for the verdict file, problems) from a process listing after the end. The line names what is still running
        of the driver's own and a dead_or_alive_4.exe it did not start; the user's other programs are recorded by noted (the
        'made beside:' line), not named here."""
        procs = noted(self.beside, list_processes())
        names = {pid: image for pid, _, image in procs}
        problems = []
        try:
            ours = set(self.job.members()) if self.job else set()
            unknown = None
        except OSError as e:  # never read as "nothing left"
            ours, unknown = set(), f"the driver's job could not be queried ({e})"
            problems.append(("failed", f"{unknown}: what is still running after the end is not known"))
        ours |= {c.popen.pid for c in self.copies if c.popen is not None and c.popen.poll() is None}
        left = [f"pid {pid} {names.get(pid, '(gone)')}" for pid in sorted(ours)]
        games = [(pid, image) for pid, _, image in procs if image.lower() == GAME_IMAGE.lower()]
        if left:
            problems.append(("failed", "still running after the end: " + ", ".join(left)))
        for pid, image in games:
            if pid not in ours:
                problems.append(("failed", f"a {image} the driver did not start ran at the end: pid {pid} {process_path(pid)}"))
        text = ", ".join(left + ([f"members of the driver's job unknown: {unknown}"] if unknown else [])
                         + [f"{image} pid {pid} {process_path(pid)} (not started by this driver)" for pid, image in games if pid not in ours])
        return [f"processes at the end: {text or 'none'}"], problems

    def judge_copy(self, c):
        a = self.a
        lines = [f"copy {c.n}: index {c.index} name {c.name} run {c.run}"]
        if c.popen is None:
            if c.unrecorded:  # M9: created, interrupted before its handle was recorded, ended through the driver's job
                lines.append(f"copy {c.n} exit: started and ended by the driver (interrupted before its handle was recorded; "
                             f"the driver's own new process in its job: {', '.join(f'pid {p}' for p in c.unrecorded)})")
                self.problem("failed", f"copy {c.n} was ended by the driver")
            elif c.launch_before is not None:  # D: the launch began, but no process of it was found at the end
                why = c.unrecorded_unknown or ("no new process of the driver was in its job at the end: it was not created, "
                                               "or it ended before the ending")
                lines.append(f"copy {c.n} exit: unknown (its launch began and was interrupted; {why})")
            else:
                lines.append(f"copy {c.n} exit: not started")
            # Task 11 fix round (B1, R147 (2), R149 (1)): every verdict names each copy's game-log files, also on these
            # three paths (an interrupted launch may have written a log); the lines are not judged here
            lines.append(game_log_line(c.n, game_log_files(c.run)))
            return lines
        lines.append(f"copy {c.n} pid: {c.popen.pid}")
        code = c.exit
        lines.append(f"copy {c.n} exit: {code}" + (" (ended by the driver)" if c.ended_by_driver else ""))
        # (M10: redundant by design: every route into end_all with a live copy has recorded its own problem already, see
        # end_all; kept so that the verdict never depends on that holding)
        if c.ended_by_driver:
            self.problem("failed", f"copy {c.n} was ended by the driver")
        elif code != 0:
            self.problem("failed", f"copy {c.n} exit {code}")
        np_lines = text_lines(os.path.join(c.out, "np_log.txt"))
        # Task 11 round 2: the game log from all its files (it rolls at its size limit), oldest first, as one list of lines
        logs, game_lines = game_log_lines(c.run)
        lines.append(game_log_line(c.n, logs))
        status, why = np_run.judge("record", code if code is not None else -1, c.ended_by_driver, np_lines, c.out, game_lines)
        lines.append(f"copy {c.n} judge: {status} ({why})")
        if status != "ok":
            self.problem("failed", f"copy {c.n} judge: {why}")
        fixes = rec_fixes(c.out)
        lines.append(f"copy {c.n} fixes: " + (f"{fixes} (out/rec.d4r)" if fixes else "not found (no fixes= line in out/rec.d4r)"))
        if not fixes:
            self.problem("failed", f"copy {c.n} has no fixes= line in out/rec.d4r")
        lines.append(f"copy {c.n} mask: " + (f"{c.mask_seen:#x} (read back from pid {c.popen.pid})" if c.mask_seen else "not read"))
        if not c.mask_seen:
            self.problem("failed", f"copy {c.n}'s CPU mask was never read back")
        rp = rp_lines(game_lines)
        mutes = [l for l in rp if l.startswith(MUTE_PREFIX)]
        bad = next((l for l in mutes if l != MUTE_LINE), None)
        lines.append(f"copy {c.n} mute: " + (bad or (MUTE_LINE if mutes else "not shown (no audio_mute line in the game log)")))
        if bad or not mutes:
            self.problem("not judged", "mute not shown")
        if a.rp:
            refusal = next((l for l in rp if l.startswith(SWITCH_PROBLEMS)), None)
            lifted = LIFTED_LINE in rp
            lines.append(f"copy {c.n} switch: " + (LIFTED_LINE if lifted else refusal or "not shown (no switch line in the game log)"))
            if not lifted:
                self.problem("not judged", f"switch not applied for copy {c.n}")
            # (S) the copy's own mode line: there, and of the mode the driver asked for (no line of another mode beside it);
            # under on the whole line, built from what the driver set for this copy (final review C3, F3: on_mode_line)
            modes = [l for l in rp if l.startswith(MODE_PREFIX)]
            want = f"{MODE_PREFIX}{a.rp}: "
            whole = on_mode_line(self.env_for(c)) if a.rp == "on" else None
            other = next((l for l in modes if not l.startswith(want) or (whole is not None and l != whole)), None)
            shown = None if other else next(iter(modes), None)
            wanted = whole if whole is not None else want + "..."
            lines.append(f"copy {c.n} mode: " + (shown or f"not shown (wanted '{wanted}'" + (f", found '{other}')" if other else ")")))
            if not shown:
                self.problem("not judged", f"mode not shown for copy {c.n}")
            elif a.rp == "online" and self.server_dir is not None and SERVER_MODE_PART not in shown:
                # Task 18 (R190): with the local server the copy must have taken both variables, not the built-ins
                self.problem("not judged", f"mode line shows a built-in server or key for copy {c.n}")
        if a.rp == "on":
            want = SOCKET_LINE.format(n=c.index, port=PORT_BASE + c.index)
            other = next((l for l in rp if l.startswith(SOCKET_PREFIX)), None)
            lines.append(f"copy {c.n} socket: " + (want if want in rp else f"not shown (wanted '{want}'"
                                                   + (f", found '{other}')" if other else ")")))
            if want not in rp:
                self.problem("not judged", f"no socket line for copy {c.n}")
        if getattr(a, "diag", False):  # R32: --diag
            shown = DIAG_LINE in rp
            lines.append(f"copy {c.n} diag: " + (DIAG_LINE if shown else "not shown (no diagnostics line in the game log)"))
            if not shown:
                self.problem("not judged", f"diagnostics not shown for copy {c.n}")
        if getattr(a, "answers", None) is not None:  # R32: --answers, with the driver's own counts
            skip, result = a.answer_counts
            want = ANSWERS_LINE.format(skip=skip, result=result)
            other = next((l for l in rp if l.startswith(ANSWERS_PREFIX)), None)
            lines.append(f"copy {c.n} answers: " + (want if want in rp else f"not shown (wanted '{want}'"
                                                    + (f", found '{other}')" if other else ")")))
            if want not in rp:
                self.problem("not judged", f"answers not applied for copy {c.n}")
        return lines

    def phase_error(self, phase, e):
        """An error inside one phase of the ending: a problem line, and its traceback in the verdict file (M1)."""
        self.problem("failed", f"{phase}: driver error: {''.join(traceback.format_exception_only(e)).strip()}")
        self.error_text = (self.error_text or "") + f"({phase})\n" + traceback.format_exc()

    def server_cap_line(self):
        """Room-cap trial (A7): the verdict file's line 'server room cap: N' (with ' (server not started)' when the start
        did not succeed) when --server-room-cap was given, else None (no line)."""
        if self.server_room_cap is None:
            return None
        return f"server room cap: {self.server_room_cap}" + ("" if self.server_started else " (server not started)")

    def server_sets_line(self):
        """Server limits Task 13: the verdict file's line 'server sets: KEY=N KEY=N' (the --server-set values in the given
        order; ' (server not started)' as the room-cap line) when --server-set was given, else None (no line)."""
        if not self.server_sets:
            return None
        return f"server sets: {' '.join(self.server_sets)}" + ("" if self.server_started else " (server not started)")

    def finish(self):
        """The end of every run, called first thing in execute's final block after interrupts are ignored there: each phase
        (ending, listing, judging, writing) turns its own error into a problem line, so NAME_pair.txt is written on every path
        after a launch; only an error of the writing itself leaves the printed verdict as the record."""
        try:
            self.end_all()
        except (Exception, KeyboardInterrupt) as e:
            self.phase_error("ending the copies", e)
        # Task 18 (A1, R191): the local server outlived end_all; its counts, then its stop (on every path after a start,
        # once), both before the listing, so a server the stop could not end is named there as left running
        if self.server_started:
            try:
                self.read_counts()
            except (Exception, KeyboardInterrupt) as e:
                self.phase_error("reading the server's counts", e)
        # (review T2: after a start that failed or was cut short, only a server that start launched: server_ours)
        if self.server_tried and not self.server_stopped and (self.server_started or self.server_ours()):
            try:
                self.stop_server()
            except (Exception, KeyboardInterrupt) as e:
                self.phase_error("stopping the local server", e)
        listing = ["processes at the end: not listed (the listing failed; see the problems)"]
        try:
            listing, problems = self.leftovers()
            self.problems += problems
        except (Exception, KeyboardInterrupt) as e:
            self.phase_error("listing the processes", e)
        copy_lines = []
        for c in self.copies:
            try:
                copy_lines += self.judge_copy(c)
            except (Exception, KeyboardInterrupt) as e:
                copy_lines.append(f"copy {c.n}: not judged (driver error; see the problems)")
                self.phase_error(f"judging copy {c.n}", e)
            if self.freeze is not None and c.n == 2:
                copy_lines.append(f"freeze copy 2: {self.freeze.text()}")
        # MW plan Task 6: a run whose freeze did not happen must not read as ok; only when nothing else is wrong (decide
        # ranks "not judged" above "failed", and a crash must stay the first line)
        if self.freeze is not None and self.freeze.state != "done" and not self.problems:
            self.problem("not judged", f"--freeze-2 not completed: {self.freeze.text()}")
        try:
            build = build_line(self.a.exe)
        except Exception as e:  # (the build line is never a failure: it says what happened)
            build = f"build: snapshot.txt not read ({''.join(traceback.format_exception_only(e)).strip()})"
        verdict, code = decide(self.problems)
        body = ([verdict] + [f"problem: {kind}: {text}" for kind, text in self.problems]
                + [build, quiet_line(self.quiet), beside_line(self.beside)]
                + [l for l in (self.server_line, self.server_cap_line(), self.server_sets_line(), self.server_counts_line, self.server_log_line) if l]
                + copy_lines + self.step_lines + listing)
        if self.error_text:
            body += ["driver error:"] + self.error_text.rstrip().splitlines()
        body.append(f"driver ran {time.monotonic() - self.t0:.1f} s")
        try:
            write_verdict(self.verdict_path, "\n".join(body) + "\n")
            where = f"verdict file {self.verdict_path}"
        except (Exception, KeyboardInterrupt) as e:
            self.phase_error("writing the verdict file", e)
            verdict, code = decide(self.problems)
            where = f"verdict file {self.verdict_path} NOT written: {self.problems[-1][1]}"
        say(verdict)
        say(where)
        return code

    def execute(self):
        self.deadline = time.monotonic() + self.a.timeout
        try:
            self.job = OwnJob()
        except OSError as e:
            print(f"verdict refused: the driver cannot put itself into a job of its own ({e}); nothing was started", flush=True)
            return 2
        try:
            self.prepare()
            if self.server_dir is not None:  # Task 18 (R178, R192): after every refusal and prepare, before any launch
                self.start_server()
            for c in self.copies:
                self.launch(c)
            self.label = "after the launch"
            self.play()
        except Refusal as e:
            self.problem("refused", str(e))
        except NotJudged as e:
            self.problem("not judged", str(e))
        except StepFailure as e:
            self.problem("failed", f"{self.label}: {e}")
        except KeyboardInterrupt:
            self.problem("failed", f"{self.label}: interrupted (Ctrl-C)")
        except Exception as e:  # the copies are ended and the verdict written for every error
            self.problem("failed", f"{self.label}: driver error: {''.join(traceback.format_exception_only(e)).strip()}")
            self.error_text = traceback.format_exc()
        finally:
            ignore_interrupts()  # first: a second Ctrl-C cannot cut the ending short (M1)
            code = self.finish()
        return code


def refuse(problems):
    """Prints the verdict of a refusal found before anything was created or started; returns the exit code 2."""
    print("verdict refused: " + "; ".join(problems), flush=True)
    print("nothing was created or started", flush=True)
    return 2


def build_parser():
    ap = argparse.ArgumentParser(description="retail DOA ONLINE proof: one, two or three record sessions stepped by a scenario")
    ap.add_argument("name")
    ap.add_argument("--exe", required=True, help="the game's exe (real runs: np_runs/rp/bin/dead_or_alive_4.exe)")
    ap.add_argument("--runs", required=True, help="the folder for NAME_1, NAME_2 (NAME_3), NAME_meet and NAME_pair.txt")
    ap.add_argument("--scenario", required=True, help="the scenario file (tools/np_scripts/rp/README.txt)")
    ap.add_argument("--solo", action="store_true", help="only copy 1 runs; `both` and `all` mean copy 1")
    ap.add_argument("--copies",
                    help="room-cap trial: 2 (the default) or 3: a third copy, NAME_3, as copies 1 and 2 (--rp online and "
                         "--server-run-dir only; not with --solo); the scenario's `3` is copy 3, `all` every copy")
    ap.add_argument("--rp", choices=["log", "on", "online"],
                    help="DOA4_RP for every copy (unset without it); online (real online Task 12) passes the caller's "
                         f"{', '.join(RPO_PASS)} through (none of them with --server-run-dir) and sets no DOA4_RP_INDEX, "
                         "_NAME or _DIR")
    ap.add_argument("--fix", help="DOA4_NP_FIX for every copy (default none)")
    ap.add_argument("--ping", help="DOA4_RP_PING for both copies (1 to 999, no leading zero; --rp on)")
    ap.add_argument("--poke-copy", help="the copy (1 or 2) that gets DOA4_RP_POKE=--poke (--rp on)")
    ap.add_argument("--poke", help="the fight frame of DOA4_RP_POKE (0 to 999999999, no leading zero)")
    ap.add_argument("--stats-copy", help="N=empty: copy N gets DOA4_RP_STATS=empty (--rp on)")
    ap.add_argument("--userdata", help="the save every copy starts from (default <DOA4_ROOT>/np_phase0/ud_pristine)")
    ap.add_argument("--userdata-1", help="copy 1's own save (overrides --userdata)")
    ap.add_argument("--userdata-2", help="copy 2's own save (overrides --userdata)")
    ap.add_argument("--userdata-3", help="copy 3's own save (overrides --userdata; --copies 3)")
    ap.add_argument("--same-identity", action="store_true",
                    help="under --rp online, let the copies start from saves holding the same online/identity (they "
                         "then sign in as one player; refused without it)")
    ap.add_argument("--mask-1", help="copy 1's logical CPU mask (a job limit, read back from the process)")
    ap.add_argument("--mask-2", help="copy 2's logical CPU mask")
    ap.add_argument("--mask-3", help="copy 3's logical CPU mask (--copies 3)")
    ap.add_argument("--index-1", default="1", help="copy 1's DOA4_RP_INDEX (1 or 2; host port 7300 + index)")
    ap.add_argument("--index-2", default="2", help="copy 2's DOA4_RP_INDEX")
    ap.add_argument("--name-1", default="PLAYER1", help="copy 1's DOA4_RP_NAME (A-Z, 0-9, 1 to 15 characters)")
    ap.add_argument("--name-2", default="PLAYER2", help="copy 2's DOA4_RP_NAME")
    ap.add_argument("--cache", default=os.path.join(np_run.DOA4_ROOT, "np_runs", "rp", "cache"), help="the shared shader cache")
    ap.add_argument("--timeout", type=float, default=1800, help="the whole run's limit in seconds")
    ap.add_argument("--take-timeout", type=float, default=30, help="seconds a copy has to take a request (and to log it)")
    ap.add_argument("--quit-grace", type=float, default=60, help="seconds a copy has to end after it took its quit")
    ap.add_argument("--stall-timeout", type=float, default=60,
                    help="seconds a frames step waits while a copy's shown frame does not advance (default 60)")
    ap.add_argument("--diag", action="store_true",
                    help="DOA4_RP_DIAG=1 for every copy; each must log '[doa4][RP] diagnostics on' (--rp log or on)")
    ap.add_argument("--answers", help="a file copied into each run folder as answers.txt, DOA4_RP_ANSWERS=that copy (--rp on)")
    ap.add_argument("--quiet-pc", action="store_true",
                    help=f"the run needs a quiet PC: {', '.join(OTHER_IMAGES[:-1])} or {OTHER_IMAGES[-1]} refuses it before a "
                         "launch and ends it during the run (without it they are only named in the verdict file)")
    ap.add_argument("--xma-trace", action="store_true",
                    help=f"{XMA_TRACE_ARG} for every copy: the SDK's XMA trace lines ([xma_trace] ...) in game.log")
    ap.add_argument("--delay-1", help="copy 1's input delay: auto (--netplay_delay_auto=true) or 2 to 8 "
                                      "(--netplay_delay_auto=false --netplay_delay=N); default neither argument")
    ap.add_argument("--delay-2", help="copy 2's input delay (as --delay-1)")
    ap.add_argument("--delay-3", help="copy 3's input delay (as --delay-1; --copies 3)")
    ap.add_argument("--cvar-1", action="append", metavar="NAME=VALUE",
                    help="--NAME=VALUE for copy 1, a cvar of the game (NAME: doa4_ then lower-case letters, digits, _; VALUE: "
                         "letters, digits, _ . - only, no spaces); repeatable, passed in the order given")
    ap.add_argument("--cvar-2", action="append", metavar="NAME=VALUE", help="a cvar for copy 2 (as --cvar-1)")
    ap.add_argument("--cvar-3", action="append", metavar="NAME=VALUE", help="a cvar for copy 3 (as --cvar-1; --copies 3)")
    ap.add_argument("--ulp-probe", action="store_true",
                    help="unlock parity: DOA4_ULP_PROBE=1 for every copy that runs (its probe lines in game.log)")
    ap.add_argument("--sim-1", help="match wait: copy 1's DOA4_RPO_SIM, delay_ms,jitter_ms,loss_pct (delay and jitter 0-10000, "
                                    "loss 0-100; --rp online; a release exe ignores it)")
    ap.add_argument("--sim-2", help="copy 2's DOA4_RPO_SIM (as --sim-1)")
    ap.add_argument("--sim-3", help="copy 3's DOA4_RPO_SIM (as --sim-1; --copies 3)")
    ap.add_argument("--rpo-rollback", help="every copy's DOA4_RPO_ROLLBACK (0 or 1; --rp online)")
    ap.add_argument("--rpo-rollback-window", help="every copy's DOA4_RPO_ROLLBACK_WINDOW (0 to 8; --rp online)")
    ap.add_argument("--sim-seed", help="every copy's DOA4_RPO_SIM_SEED (0 to 999999999, no leading zero; --rp online)")
    ap.add_argument("--drop-end-acks", action="store_true",
                    help="every copy's DOA4_RPO_SIM_DROP_END_ACKS=1: each copy loses the first end acknowledgement it sends at "
                         "each match end (--rp online; a release exe ignores it)")
    for n in (1, 2):
        ap.add_argument(f"--refuse-loads-{n}", metavar="EVERY,TRIES",
                        help=f"copy {n}'s DOA4_RPO_SIM_REFUSE_LOADS: its every EVERY-th rollback has its first TRIES savestate "
                             "loads refused (TRIES 0: the savestate is lost; --rp online; a release exe ignores it)")
        ap.add_argument(f"--sim-desync-{n}", metavar="TICK",
                        help=f"copy {n}'s DOA4_RPO_SIM_DESYNC: it changes side 0's life at that fight tick, so the copies no "
                             "longer play the same fight (--rp online; a release exe ignores it)")
    ap.add_argument("--match-wait-ms", help="--rpo_match_wait_ms=N for every copy (0 to 16; --rp online)")
    ap.add_argument("--match-repeats", help="--rpo_match_repeats=N for every copy (0 to 4; --rp online)")
    ap.add_argument("--match-scope", help="--rpo_match_scope=N for every copy (0 or 1; --rp online)")
    ap.add_argument("--freeze-2",
                    help="AT_S,FOR_S: suspend copy 2's process AT_S seconds after the first line of its fight-hash file and "
                         "resume it FOR_S seconds later (seconds; AT_S at most 600, FOR_S above 0, at most 30 and below --take-timeout and "
                         "--stall-timeout; --rp online); a freeze that does not complete makes the run not judged")
    ap.add_argument("--extras-request", action="store_true",
                    help=f"real online Task 21: every copy gets DOA4_EXTRAS_REQUEST=<its run folder>\\{EXTRAS_REQUEST_FILE} "
                         "(never created), so a record copy takes the offline costume path; no request is made")
    ap.add_argument("--server-run-dir",
                    help="real online Task 18: start the local server from this folder (it needs a path element named "
                         "np_runs) through tools/rpo_server.py before the copies and stop it after them; with --rp online "
                         f"each copy gets DOA4_RPO_SERVER={SERVER_ADDR}, DOA4_RPO_KEY=<its server.pub> and "
                         "DOA4_RPO_ALLOW_PRIVATE=1 (with --rp online or no --rp)")
    ap.add_argument("--server-exe",
                    help="prebuilt d4ro-server.exe passed as --exe to rpo_server.py start (skips go build)")
    ap.add_argument("--block-direct-copy",
                    help="real online Phase 6 Task 24b: the copy (1 or 2; 3 with --copies 3) that gets "
                         "DOA4_RPO_BLOCK_DIRECT=1 (it drops every DIRECT datagram it receives; needs --server-run-dir; the "
                         "other copies get nothing)")
    ap.add_argument("--server-room-cap",
                    help="room-cap trial: the members a room of the local server holds, 1 to 16 (its start's --room-cap; "
                         "without it the server's default, 2; needs --server-run-dir)")
    ap.add_argument("--server-set", action="append", metavar="KEY=N",
                    help="server limits Task 13: a limit of the local server (repeatable; its start's --set KEY=N, after "
                         "--room-cap, in the order given; KEY one of " + ", ".join(SET_KEYS) + "; N a whole number from 1; "
                         "needs --server-run-dir)")
    ap.add_argument("--server-delay-ms",
                    help="the server's --debug-delay-ms (a whole number of 0 or more; needs --server-run-dir)")
    ap.add_argument("--server-build",
                    help=f"release plan Task 2: the build id the local server serves (its start's --build; default "
                         f"{SERVER_BUILD}, the dev and test builds' kBuildId); a pair of a release-option exe gives its "
                         "DOA4_NETPLAY_VERSION, e.g. 0.3.9 (letters, digits, '.', '_' and '-', not starting with '-'; needs "
                         "--server-run-dir and --rp online: without --rp a release-option exe would go to its built-in server)")
    ap.add_argument("--server-counts-wait", type=float,
                    help=f"seconds to wait after the copies for a new counts line in the server's log (default "
                         f"{SERVER_COUNTS_WAIT:g}; needs --server-run-dir)")
    return ap


def main(argv=None):
    # X1: argparse finds its messages through gettext, which asks the disk for <locale dir>/<one of LOCALE_VARS>/LC_MESSAGES/
    # messages.mo (and opens it). The four variables are out of the environment while the parser is built and run, and back
    # once parse_args has returned or raised (SystemExit included), before anything else; the copies get them as before.
    saved = {k: os.environ.pop(k) for k in LOCALE_VARS if k in os.environ}
    try:
        a = build_parser().parse_args(argv)
    finally:
        os.environ.update(saved)
    a.beside = set()  # the user's other programs seen by any listing of this run, main's first (noted; "made beside:")
    # Every path option as the caller gave it: rule E reads this text before anything else (spelling_problem).
    a.given = {opt: getattr(a, opt) for opt in PATH_OPTIONS}
    a.answers_data, a.answer_counts = None, None
    install_break_handler()
    # T (fix round 5): refuse first, look later. Three stages (see text_problems); one that refuses ends the run here,
    # before the next begins.
    # 1. The text rules, on every option. Nothing has been built from a value yet, and nothing is looked at.
    problems = text_problems(a)
    if problems:
        return refuse(problems)
    # Every path is the caller's: made absolute here (as text), since each copy runs in its exe's folder (R12 resolves its
    # own).
    for opt in PATH_OPTIONS:
        if getattr(a, opt) is not None:
            setattr(a, opt, os.path.abspath(getattr(a, opt)))
    # 2. The guard: the roots, every path option, every path the driver builds itself, the caller's variables.
    problems = guard_problems(a)
    if problems:
        return refuse(problems)
    # 3. Only now is the disk asked anything through an option: the scenario and the answers file are opened, the exe, the
    # save sources and this run's names under --runs are looked at; then the running processes are listed.
    steps, errors = read_inputs(a)
    problems = disk_problems(a, errors)
    if not problems:
        found = foreign_processes(noted(a.beside, list_processes()), set(), a.quiet_pc)
        if found:
            problems.append(foreign_text(found))
    if problems:
        return refuse(problems)
    return Run(a, steps).execute()


if __name__ == "__main__":
    sys.exit(main())

Scenarios for tools/rp_pair.py, the pair driver of the retail DOA ONLINE proof
================================================================================

  py -3 -I tools/rp_pair.py NAME --exe EXE --runs DIR --scenario FILE [--solo] [--rp log|on|online] [--fix LIST]
      [--ping MS] [--poke-copy 1|2 --poke FRAME] [--stats-copy N=empty] [--userdata DIR] [--userdata-1 DIR]
      [--userdata-2 DIR] [--same-identity] [--mask-1 M] [--mask-2 M] [--index-1 1|2] [--index-2 1|2] [--name-1 NAME] [--name-2 NAME]
      [--cache DIR] [--timeout S] [--take-timeout S] [--quit-grace S] [--stall-timeout S] [--diag] [--answers FILE]
      [--quiet-pc] [--xma-trace] [--server-run-dir D [--server-delay-ms N] [--server-counts-wait S]]
      [--delay-1 auto|N] [--delay-2 auto|N] [--cvar-1 NAME=VALUE]... [--cvar-2 NAME=VALUE]... [--ulp-probe]
      [--sim-1 D,J,L] [--sim-2 D,J,L] [--sim-seed N] [--match-wait-ms N] [--match-repeats N] [--match-scope N]
      [--freeze-2 AT_S,FOR_S] [--drop-end-acks]

Real runs use --exe <checkout>/np_runs/rp/bin/dead_or_alive_4.exe (bin/snapshot.txt names the build).
Defaults: --userdata <DOA4_ROOT>/np_phase0/ud_pristine, --cache <DOA4_ROOT>/np_runs/rp/cache, --index-1 1, --index-2 2,
--name-1 PLAYER1, --name-2 PLAYER2, --fix none, --timeout 1800, --take-timeout 30, --quit-grace 60, --stall-timeout 60
(each of the four a finite number of seconds above 0, else the run is refused before anything: final review C2).

Other programs (the user's rule of 2026-11-16: "letting me play the games when possible"): a dead_or_alive_4.exe the driver
did not start (the user's own game, another session's test game) refuses or ends every run. The user's other programs,
deadlock.exe, RocketLeague.exe and chrome.exe, refuse or end only a run given --quiet-pc, the mark of a run that needs a
quiet PC (one that measures timing); every other run starts and goes on beside them and is judged as if they were absent.
Every verdict file says which kind of run it was ("quiet pc: required" or "quiet pc: not required") and which of the three
any process listing of the run saw ("made beside: ..."; see "The verdict file" below).

Do not run the checks' rp_pair section (tests/tools/test_np_tools.py) while a real rp_pair.py run is going: the checks start
decoy processes named dead_or_alive_4.exe, deadlock.exe, RocketLeague.exe and chrome.exe; the first makes that run refuse
or end as "not judged", the others do so to a --quiet-pc run and are named in any run's "made beside:" line.

What each copy gets
-------------------
The caller's environment with every DOA4_, REX_ and SPDLOG_ variable removed (REX_LOG_LEVEL or SPDLOG_LEVEL would hide the
game's info lines the verdict reads; and a variable REX_<NAME> is how the SDK takes a setting from the environment, the
path settings user_data_root, cache_path and log_file among them, so no variable of the caller's can redirect a copy.
Variables are not the SDK's only source of settings: the game also reads the file dead_or_alive_4.toml in the exe's folder
when there is one, after its path roots are fixed (so that file cannot move those) but before it reads log_file,
audio_mute and log_max_file_size_mb (sdk-rp src/ui/rex_app.cpp:121-128), so a value there can move game.log or change those
two settings, and the verdict then reads not judged; np_runs/rp/bin holds one, which sets audio_mute = true (the value
the command line passes too) and none of log_file, log_max_file_size_mb or xma_trace. See "Not detected" below), then
DOA4_NP=record,
DOA4_NP_DIR=<run>/out,
DOA4_NP_FIX=<--fix or none>, DOA4_NP_SEED=7, DOA4_NP_SCRIPT=<run>/start.txt ("connect 0 1", and no input),
SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000 (no real controller is opened, whatever the caller set) and,
with --rp, DOA4_RP, DOA4_RP_INDEX, DOA4_RP_NAME, DOA4_RP_DIR=<DIR>/NAME_meet (both copies), and under --rp on the
DOA4_RP_PING / DOA4_RP_POKE / DOA4_RP_STATS of the options (--ping 1 to 999 and --poke 0 to 999999999, each as the
game's own Number() takes it, src/retail/rp_switch.cpp: digits only, no leading zero, at most 9 digits; any other text,
040 or 007 among them, is refused before anything, R174); with --diag (needs --rp log or on) DOA4_RP_DIAG=1; with
--answers FILE (needs --rp on) the file copied byte for byte into the copy's run folder as answers.txt and
DOA4_RP_ANSWERS=<run>/answers.txt (each copy its own); with --ulp-probe (unlock parity; with or without --rp)
DOA4_ULP_PROBE=1 in every copy that runs, without it none (a caller's own is removed). Every other variable of the
caller is handed on as it is (PATH,
TEMP, a library's own variables: a program may open what they name), which is why one that names the user's save refuses
the run (see "The user's save" below). Arguments: --game_data_root=<DOA4_ROOT>/xex/DOA4, --user_data_root=<run>/ud,
--log_file=<run>/game.log, --audio_mute=true, --log_max_file_size_mb=64, --cache_path=<--cache>, then (F1, the input
delay pairs) with --delay-k VALUE for copy k: --delay-k auto gives --netplay_delay_auto=true, --delay-k N gives
--netplay_delay_auto=false --netplay_delay=N (the game's two input delay cvars); without the option neither. VALUE is auto
or one digit 2 to 8 (no leading zero, no sign, lower case); any other text (1, 0, 9, 02, AUTO, an empty value) is refused
before anything ("--delay-k 'X' is not auto or 2 to 8"), and --delay-2 under --solo is refused as --mask-2 is ("--delay-2:
copy 2 does not run under --solo"). command.txt shows them. Right after them, --match-wait-ms N, --match-repeats N and
--match-scope N give every copy --rpo_match_wait_ms=N, --rpo_match_repeats=N and --rpo_match_scope=N, in this order, only
those given (see "Match wait"). Then (unlock parity) with --cvar-k NAME=VALUE for copy k, repeatable,
--NAME=VALUE in the order given (the same NAME twice: both passed), on that copy's command line only. NAME is doa4_ and
at least one of a-z, 0-9, _; VALUE is one or more of letters, digits, _ . - (one argv value, no spaces); any other text is
refused before anything ("--cvar-k 'X' is not NAME=VALUE (...)"), and so is --cvar-2 under --solo ("--cvar-2: copy 2 does
not run under --solo"). command.txt shows them. And last, with
--xma-trace only, --xma_trace=true (the SDK's XMA trace switch, off by default: "[xma_trace] ..." lines in game.log; the
look-around's U4; command.txt shows it; nothing else sets it, np_runs/rp/bin's toml never). Started directly from the
exe, minimized without activation; the run has no session quit frame, so a copy runs until a `quit` step (or the driver)
ends it.
Under --rp online (real online Task 12) a copy gets DOA4_RP=online and no DOA4_RP_INDEX, _NAME or _DIR (the game ignores
them under online); without --server-run-dir the caller's DOA4_RPO_SERVER, DOA4_RPO_KEY, DOA4_RPO_UDP_PORT,
DOA4_RPO_ALLOW_PRIVATE, DOA4_RPO_BLOCK_DIRECT, DOA4_RPO_BOARD_TEST (the board test switch, M1 B3), DOA4_RPO_SIM,
DOA4_RPO_SIM_SEED (the network simulator, match wait) and DOA4_RPO_SIM_DROP_END_ACKS (the end-ack drop, match wait) are
handed on when set (they are DOA4_ variables, removed otherwise).
Its rpo.log is <run>/ud/online/rpo.log (its own user data root). Its online identity is <run>/ud/online/identity: a save
without one makes its own at the first start, but a save copied from an earlier online run carries it, and two copies
started from such saves sign in as one player (the server replaces the older sign-in). So under --rp online a pair whose
two save sources both hold online/identity with equal bytes is refused ("copies 1 and 2 would sign in as one player:
..."), unless --same-identity asks for it (review T3). With --copies 3 every pair of the three saves is compared, one
refusal line per equal pair naming its two copies ("copies 1 and 3 would sign in as one player: ..."); a save without a
readable identity is left out of the comparisons.

Match wait (MW plan Task 6)
---------------------------
Eight options, each with --rp online only ("--sim-1 works only with --rp online", and so on), with and without
--server-run-dir:
  --sim-1 D,J,L, --sim-2 D,J,L  copy N alone gets DOA4_RPO_SIM=D,J,L: the game's test-only network simulator, delay ms,
      jitter ms and loss per cent of what that copy sends. Three fields of 1 to 5 digits (D and J at most 10000, L at
      most 100; 030 is 30), as the game's SimText takes them (src/retail/rp_switch.cpp); any other text is refused before
      anything. There is no --sim-3. --sim-2 under --solo is refused.
  --sim-seed N  every copy that runs gets DOA4_RPO_SIM_SEED=N (0 to 999999999, no leading zero); allowed alone.
      Both win over the caller's DOA4_RPO_SIM and DOA4_RPO_SIM_SEED; a copy without the option gets the caller's value
      (without --server-run-dir) or none.
  --match-wait-ms N (0 to 16), --match-repeats N (0 to 4), --match-scope N (0 or 1)  every copy that runs gets the cvar
      argument, the text as given (digits, no leading zero); the game clamps what it reads.
  --freeze-2 AT_S,FOR_S  copy 2's process is suspended AT_S seconds after the driver read the first line of copy 2's
      out/rp_fight_hash.txt that starts with "h " (the game makes that file at its first line), and resumed FOR_S seconds
      after the suspend, both through the process handle the driver holds (NtSuspendProcess, NtResumeProcess; never by a
      name or a pid), each within about a poll (0.1 s; longer during a blocking `server stop` step, which does not poll) of
      its moment; the measured times in the line below are for the reader to judge. Two whole or decimal numbers (no sign);
      AT_S is at most 600; FOR_S is above 0, at most 30 and below --take-timeout and --stall-timeout (a request handed over
      during the freeze waits for the resume). A value that starts with '-' (--freeze-2 -1,2) is refused by argparse in its
      own words (exit 2, before anything); --freeze-2=-1,2 gets the rule's text. Refused under --solo. The verdict file has
      one line, after copy 2's lines:
        freeze copy 2: suspended <a> s after the first fight-hash line, resumed <b> s later   (the measured times)
        freeze copy 2: not reached (no fight-hash line)
        freeze copy 2: the run ended before <AT_S> s after the first fight-hash line
        freeze copy 2: copy 2 had already ended
        freeze copy 2: ended while suspended, resumed early after <b> s   (the ending resumes copy 2 before it ends any copy)
        freeze copy 2: not suspended (NtSuspendProcess 0x<code>)          (the step failed with that code)
        freeze copy 2: ended while suspended, not resumed                 (the ending's resume call failed; a problem line
                                                                          says so)
      (A resume call that fails at its moment, FOR_S, fails the step with its code; the ending then tries once more.)
      Only the first is a completed freeze; after any other a run with no other problem is "not judged: --freeze-2 not
      completed: <the text>" (with another problem, that problem is the verdict and the line alone tells of the freeze).
  --drop-end-acks  (a flag; Task 8b) every copy that runs gets DOA4_RPO_SIM_DROP_END_ACKS=1, over the caller's value: the
      game loses the first end acknowledgement it sends at each match end (one sent 1000 ms or more after the one before,
      or the first) and logs "test: end ack dropped" (game.log: after "[doa4][RPO] "; rpo.log: after "rpo "). Without it a
      copy gets the caller's value (without --server-run-dir) or none. The match-end lines are "match-end resend to=<n>
      id=<16 hex>", "match-end left state 2 after <n> resends" and "match-end resend gave up after 75".
  --refuse-loads-1 EVERY,TRIES, --refuse-loads-2 EVERY,TRIES  copy N alone gets DOA4_RPO_SIM_REFUSE_LOADS=EVERY,TRIES: its
      every EVERY-th lobby rollback has its first TRIES savestate loads refused by the driver (EVERY 1 to 999, TRIES 0 to
      999); TRIES 0 loses the savestate instead, so no retry can work. game.log then has "rb load refused ... holding the
      tick and retrying", "rb load ok on a retry" or "rb load given up". There is no --refuse-loads-3.
Nothing in the verdict proves that the game applied the simulator, the drop or the cvars (a release exe ignores the
simulator variables, the drop's and the refused loads' among them): that is read by the caller from the game's own "[doa4][RPO]" match lines (the
role, give-up, match-meter and match-end lines) in game.log (rpo.log has none of them) and the drop's line in both; no line names the
simulator, only its effect shows (the stats, the meter).
room_match_wait.scn (MW-17; not run by the task that wrote it) is the pair for these options: copy 1 creates a room, copy 2
finds and joins it, the selects, one fight, the result screen, the quit; each step that depends on the other copy or the
server waits for its log event, so input delays and simulated delays move no press onto another screen; its header lists
the events and the run command.

Three copies (room-cap trial, RC-0)
-----------------------------------
--copies 3 (with --rp online and --server-run-dir only; refused with --solo, without --rp online and without
--server-run-dir; --copies takes 2, the default, or 3) runs a third copy, <DIR>/NAME_3, launched after copies 1 and 2 and
given what they get under --rp online with the local server (the same arguments and DOA4_RPO_* values; --block-direct-copy
3 picks it). --userdata-3, --mask-3, --delay-3 and --cvar-3 are its forms of the -1/-2 options (same values and checks;
each refused without --copies 3: "--mask-3: copy 3 does not run without --copies 3"). It has no --index-3 or --name-3
(online passes neither to the game): its verdict lines read "copy 3: index 3 name PLAYER3 run <DIR>/NAME_3" and then the
per-copy lines of copies 1 and 2. --index-N and --name-N still check copies 1 and 2 only. Every guard of the run covers it (its save
source, its run folder, ending, the process listings, judging). --server-room-cap N (1 to 16, digits only, no leading
zero; needs --server-run-dir) passes "--room-cap N" to rpo_server.py start, after its other arguments, which writes
"room_cap": N into D/d4ro.json (without it the file has no room_cap, and the server keeps its default of 2 members a
room); the verdict file then has the line "server room cap: N" (or "server room cap: N (server not started)") after the
"server:" line. Whether three real copies can run on one PC (their UDP ports) is not something the driver decides.
--server-set KEY=N (server limits Task 13; repeatable; needs --server-run-dir, as --server-room-cap; it does not need
--copies 3) passes "--set KEY=N" to rpo_server.py start, one per value in the order given, after its other arguments
(--room-cap included), which writes each "KEY": N into D/d4ro.json as an int, last (without it no such key, and the
server keeps its own defaults). KEY and N follow rpo_server.py SET_KEYS and SET_RE: KEY one of tcp_conns,
tcp_conns_per_addr, handshakes_per_addr, handshakes, refuse_slots, new_players_per_addr_burst,
new_players_per_addr_per_h, new_players_burst, new_players_per_h, relay_bytes_per_player_day, max_rooms_per_addr; N a
whole number from 1, at most 10 digits, no sign or leading zero; each key once. A bad value refuses the run before
anything ("--server-set 'X' is not KEY=N with ...", "--server-set KEY is given twice", "--server-set works only with
--server-run-dir"). The verdict file then has the line "server sets: KEY=N KEY=N ..." (the values in the given order; or
"server sets: ... (server not started)") after the "server room cap:" line, or after the "server:" line without
--server-room-cap.

The local server (real online Task 18, rulings R177-R192)
--------------------------------------------------------
--server-run-dir D (a path option like the others, checked by the same rules; made absolute it must have a path element
named exactly np_runs, as the server's own debug-delay check wants, server/internal/reqside/serve.go CheckDebugDelay; with
--rp online or without --rp, refused with --rp log or on) makes the driver start a local server for the run and stop it
after the copies:
  - after every refusal and after the run folders are made, before the first launch:
    "<python> -I tools/rpo_server.py start --run-dir D --build m1-dev5" (m1-dev5 is the dev and test builds' build id,
    kBuildId in src/retail/rpo_config.h; --server-build ID, needing --server-run-dir and --rp online (without --rp the
    copies get no DOA4_RP, and a release-option exe would start online against its built-in server), puts ID in its
    place: a pair of a release-option exe, DOA4_RPO_RELEASE, whose kBuildId is DOA4_NETPLAY_VERSION, gives e.g.
    --server-build 0.3.9; a pair of an exe built before this id, whose kBuildId is "m1-dev", needs --server-build m1-dev; ID is
    letters, digits, '.', '_' and '-', not starting with '-', release plan Task 2; the real server likewise serves only
    the ids in its settings' builds list: each release adds its id there BEFORE its tag is pushed, and earlier ids stay
    until the user retires one), with "--debug-delay-ms N" when --server-delay-ms N (a whole number of 0 or more) is
    given;
    hidden, waited for, its output in <DIR>/NAME_server.txt. A start that exits non-zero, or after which D/server.pub is not
    64 hex digits (or D/server.pid holds no pid), refuses the run ("verdict refused: the local server did not start
    (rpo_server.py start exit N): <its last line>" or "... the local server's key D/server.pub is not 64 hex digits ...");
    no copy starts, and "stop" runs when D/server.pid names a server this start launched: the file changed during the
    start, or the start's output names its pid ("no 'listening' line from pid N": rpo_server.py leaves a server running
    when its ready line is late). A start refused because a server started from D still runs (another driver's) stops
    nothing (review T2). rpo_server.py itself refuses when TCP or UDP 7400 is bound, and a D inside this checkout (its
    private key server.key is written into D; the driver refuses such a D before anything too, review T5). The go
    binary that builds the server is D4RO_GO when set, else go on PATH.
  - under --rp online each copy then gets DOA4_RPO_SERVER=127.0.0.1:7400, DOA4_RPO_KEY=<D/server.pub's text> and
    DOA4_RPO_ALLOW_PRIVATE=1, and none of the caller's DOA4_RPO_* values (command.txt records what it got; the explicit
    --sim-N, --sim-seed and --drop-end-acks still apply); without
    --rp the copies get no DOA4_RP* value at all (a plain run beside a running server).
  - the server is a member of the driver's job (a driver that is killed takes it with it). At the end the copies are
    ended first, leaving the server alone; then the driver waits up to --server-counts-wait seconds (default 75; the
    server writes a "counts ..." line to D/server.log once a minute) for one more line holding "counts " than D/server.log
    had when the copies had ended, and quotes the newest; then "<python> -I tools/rpo_server.py stop --run-dir D" runs,
    once (output appended to NAME_server.txt; a non-zero exit is "failed: server stop failed: <its last line>"; an exit-0
    output that says the server was not running, "no server.pid in D: nothing to stop" or "pid N is not a running
    d4ro-server: nothing ended, server.pid removed", is "failed: server ended before its stop (<that line>)", also after
    a server stop step), and D/server.log is copied to <DIR>/NAME_server.log (D is shared by several runs, and the next
    start moves the log aside; a copy that fails is "not judged: server log not copied: <why>"); only then are the
    processes left running listed, so a server the stop could not end is named there and fails the run.
  - a `server stop` step (see Scenario files) runs that stop at its place in the scenario instead (once: nothing is
    stopped at the end), and the counts are then not read.
  - the verdict file has the lines "server: <the rpo_server line the start printed>" (or "server: not started: <why>"),
    with --server-room-cap N "server room cap: N" (see Three copies), with --server-set "server sets: KEY=N ..." (see
    Three copies),
    "server counts: <the newest counts line from the word counts on>" ("server counts: none within <S> s" and "not judged:
    no server counts line within <S> s"; "server counts: not read (stopped by step <i>)" after a server stop step) and
    "server log: copied to <DIR>/NAME_server.log", after the "made beside:" line. Under --rp online the copy's mode line
    must also hold ", server DOA4_RPO_SERVER, key DOA4_RPO_KEY, " (the game prints the variables' names, never their
    values, src/retail/rp_log.cpp AtStart): else "not judged: mode line shows a built-in server or key for copy N".
  - NAME_server.txt and NAME_server.log that exist refuse the run before anything, like NAME_pair.txt.
The driver reads a copy's rpo.log, fight hash file and live_calls.log only in a wait step (a line that matches the
step's regex, see Scenario files; --freeze-2 also looks for copy 2's first fight-hash line), and quotes the server's counts line without judging its values: what they say is the
caller's to judge.
online_two_leave.scn (Task 18; run under --rp online in Task 18 Step 2 run 1, verdict ok) is the gate's pair: copy 1 creates,
copy 2 searches and joins, two whole matches (rp11b_two.scn's pad lines, unchanged), both wait for their hash file's
"match-end 2" line, rest 600 frames, then copy 2 and then copy 1 leave through the lobby menu's "Quit Session"
(room_leave.scn's lines), then both quit; its header says how to run it and which timings are predictions.
Its leave tail does not leave the room (run 1: after a match the room goes on to WINNER STAYS and the next match's
selects, where those presses change nothing), and nothing checks the leave: its "verdict ok" says nothing about leaving.
The game's log and its roll-over (Task 11 round 2): the SDK's log rolls at its size limit (the setting
log_max_file_size_mb, default 5 MB, read once at start; sdk src/core/logging.cpp, spdlog's rotating file sink): game.log
is renamed game.1.log, an older game.<N>.log becomes game.<N+1>.log, and a new game.log is started. Under --diag a
two-match run reached about 5 MB, so each copy gets --log_max_file_size_mb=64 (also written to command.txt), under which
such a run does not roll. A run that rolls anyway is still judged: everything the driver reads from a copy's game log at
the end (its own mute, switch, mode, socket, diagnostics and answers lines, and the lines it hands to np_run.judge: the
self-test line, the lazy-pool and loader WARN lines) is read from ALL of the log's files, oldest first (game.<N>.log from
the highest N down, then game.log), as one list of lines; the verdict file names them per copy ("copy N game log: ...").
A wait step is different: `wait game.log:...` reads the live file only, see "Read positions" below.

User 1's pad (ruling R25): a copy starts with user 0's pad only. The start script's "connect 0 1" line has no effect,
because a script without frame lines never applies its connect mask (src/net/np_core.cpp:266-274, InputQueue::Append: the
mask reaches the queue only through queued frames). So a scenario that needs user 1's pad begins its first pad step with
"connect 0 1;", e.g. "1 pad connect 0 1; 30 -". This is read from the code and has not been run yet.

Scenario files
--------------
One step per line; blank lines and lines starting with # are skipped. A step names the copy first: 1, 2, 3, both or all
(under --solo, `both` and `all` are copy 1 and a step for copy 2 is refused with its line number). `both` is copies 1 and
2 in every run; `all` is every copy the run has (1 under --solo, 1 and 2, or 1, 2 and 3 with --copies 3); `3` is copy 3,
and a step for it without --copies 3 is refused ("line N: a step for copy 3 without --copies 3 (<line>)"); any other word
is "'<word>' is not a copy (1, 2, 3, both or all)". Steps run one after the other; a step for `both` or `all` is done on
each of its copies, in number order, before the next step starts. Below, 1|2|both stands for every who-word.

  1|2|both pad <script line>; <script line>...
      Writes the script lines (np_core.h grammar: "<frames> <pad> ...", "random ...", "connect ...", "shot", "quit") into
      out/np_pad.on. The step ends when the copy has taken the file and its out/np_log.txt says
      "np_pad.on: <n> frames from frame <f>" (any other np_pad.on line fails the step: the session refused the lines).
      Pad lines queue behind each other: a second pad step plays after the first one's last frame, so idle frames inside
      pad lines ("60 -") are exact by construction. Use them when frames must be counted exactly.
  1|2|both wait <file>:<regex> <seconds>
      Waits until a whole line of <file> matches the regex (Python re.search on the line, without its line end).
      <file> is game.log, out/live_calls.log, out/rp_fight_hash.txt or ud/online/rpo.log (the copy's rpo.log under --rp
      online, in its user data root; from Task 18; the game opens it for append and keeps its last 1 MB, so a start
      after an earlier one in the same ud adds to it). A wait that times out while its last read of the file failed (no
      such file, or a writer that holds it open without read sharing, as the game held rpo.log before review T1) says
      so after its timeout text: " (copy N's last read: not readable: [Errno 13] Permission denied)".
      The regex is everything between the first ':' and
      the last word, spaces included. game.log lines carry a prefix ("[2026-11-13 02:14:41.279] [info] [core] [t59196] "),
      so match the part from the tag on, e.g. "\[doa4\]\[UPDATE\] title: PRESS START on screen".
      Read positions (R15): each copy keeps a position per watched file. The first wait on a file reads it from its start;
      every later wait on that file reads only the lines after the line its previous SUCCESSFUL wait matched. So an event
      that repeats can be waited for twice (each wait takes the next occurrence), and a line already passed is not seen
      again. A wait that times out moves nothing. A watched file must only be appended to: if it becomes shorter than the
      position (rewritten), the next wait reads it again from its start (line numbers too); a rewrite that is not shorter
      than the position is not noticed, and the first line read can then be a fragment.
      ud/online/rpo.log (fix round 1, F1): the save a copy starts from may carry an earlier start's rpo.log (a copy of
      an earlier run's user data), and the game appends to it. So a wait on rpo.log considers only the lines after this
      copy's own start line, "<seq> f=<frame> rpo.log: start at <ISO local>, pid <pid>, appended" whose <pid> is the
      process the driver started (the game writes its own pid; the start line itself is never matched); a start line
      of another pid opens nothing. The game cuts a file over 1 MB to its last 1 MB when it opens it: a file that became
      shorter than the position is searched again from its start for the copy's own start line, so the carried lines
      before it are never read as this start's.
      game.log across a roll-over: a wait reads the live game.log only. When the log rolls (see the arguments above), the
      new game.log is shorter than the wait's position, so the next read starts at its line 1 (and the "matched game.log
      line N" count with it); the lines the copy wrote into the old file after the wait's last read (up to 0.1 s of
      lines, or every line since the previous successful wait on game.log when no wait was running) are in game.1.log,
      which no wait reads: a wait for one of them misses it and times out. And when no wait reads game.log until the new
      file has grown past the old position, the next wait starts inside the new file (the shorter-file rule cannot see
      it) and skips its first lines. In tools/np_scripts/rp only room_match_wait.scn waits on game.log; with the 64 MB
      limit a run rolls only past that size.
      out/live_calls.log folds repeated calls: the first two calls of a run of identical lines are written at once, the
      rest only as a "(repeated: ...)" summary every 600 game frames, when the run ends and at the quit; a wait on a
      repeating call sees its first occurrence at once and a summary only later. Its f= is the game's own frame count,
      not the session frame.
  1|2|both shot
      Writes out/np_shot.on; the step ends when the copy took it and out/np_log.txt says "shot <frame> saved" (anything
      else, e.g. "shot <frame>: no guest output yet", fails the step). The shot is taken at the frame the request is read,
      not after queued pad lines; for a shot at a point inside pad input, put "shot" into the pad lines instead. (A "shot"
      inside pad lines also logs "shot <frame> saved"; do not let one fire while a shot step waits for its line.)
  1|2|both frames <n>
      Waits until the copy's own frame count has advanced by n since the step began. The frame source is the frame number
      in the last whole row of out/digest.d4d, which a record session writes once per frame (src/net/np_session.cpp
      WriteRows) and flushes when frame % 60 == 0. So the count starts from a frame that trails the session by up to 60,
      and the step ends when the file shows the target, up to 60 frames after the session passed it, plus the driver's
      poll (0.1 s, about 6 frames). A request written by the next step is read at the session's next request poll (every
      15 frames, np_session.cpp OnFrame). A step after `frames n` therefore lands between about n - 60 and n + 80 frames
      after the session's frame at the start of the `frames` step, never before the frame the file showed plus n. For
      exact spacing use idle pad lines. The step fails when a copy's shown frame has not advanced at all for
      --stall-timeout seconds (default 60; the file shows a new frame about once a second while the session runs).
  1|2|both quit
      Writes out/np_ctl.on with "quit"; the session quits at the frame it reads it ("quit at frame N: quit frame"), and the
      step ends when the copy's process has ended, within --quit-grace seconds of the take (the real game ends about 5 s,
      some 300 game frames, after its session logged the quit). A copy that does not end in time fails the step.
  server stop
      (Task 18) The who-word server with the one verb stop and nothing after it (any other line starting with server is
      refused with its line number; a scenario with this line and no --server-run-dir is refused before anything). Runs
      the local server's stop (see "The local server") at this point, once; the step line is
      "step <i> line <N> server: stop: <the stop's last line>". The copies run on.

Requests are handed over whole: the driver writes <name>.tmp beside the request and renames it; it never replaces a
request the copy has not taken yet (it waits for the file to go, up to --take-timeout seconds, then fails the step), and
every request must be taken within --take-timeout. Requests are read only every 15 frames.

Every step addressed to a copy that has already ended fails; a copy that ends before a quit step reached it fails the run at
once; a scenario that ends with a copy still running fails the run (the driver ends that copy). Every wait has its own
limit: a `wait` its seconds, a request --take-timeout, a `quit` --quit-grace, a `frames` step --stall-timeout (while the
shown frame does not move); --timeout bounds the whole run.

While the run goes, the running processes are listed at most once a second (a listing costs about 5 ms; the 0.1 s poll
reads only the files, the requests and the copies' handles in between): a dead_or_alive_4.exe the driver did not start, or
under --quiet-pc deadlock.exe / RocketLeague.exe / chrome.exe, that appears is seen within about a second and ends the
copies with "verdict not judged: <image> pid <n> started during the run" (the user may be playing; the driver never ends that
process). Without --quiet-pc those three change nothing during the run; each listing that sees one adds it to the run's
"made beside:" line.

Answers files (--answers): the driver does not judge the grammar (the game does; a refused switch gives "switch not
applied"), it only counts. A line is read without its outer spaces and tabs; a blank line and a line starting with # are
nothing; a line whose first word is `skip` (lower case) is a skip line; every other line is a result line. The copy must log
"[doa4][RP] answers: <s> skip, <r> result" with exactly these two counts.
The game's grammar (src/retail/rp_answers.h): lines end at LF, a CR right before it is dropped; outer spaces and tabs are
dropped; then "skip <name>", "xmsg <app> <message> <result>", "net <export> <result>" or "ui <export> <result>", fields
separated by spaces and tabs, printable ASCII only, numbers 0x and 1 to 8 hex digits. Built-in answer names: signin,
signin_boot, live_connection, xuid, name, privilege, xnaddr, signin_ui, stats_read, stats_rows, storage_path, storage_enum,
async_later, async_short, session_context, session_property, session_create, session_search, qos_listen, qos_lookup,
xnaddr_inaddr, stats_write, stats_flush, stats_enum, string_verify (skippable) and socket (not).
From rp5c, stats_read answers XUserReadStats (XGI 0xFB message 0xB0021) with a written result (src/retail/rp_stats.h), and
stats_rows gives each view one row per id asked (id, rank 0, rating 0, no values); "skip stats_rows" gives views with no
rows instead; "skip stats_read" leaves the SDK's own dispatch (success with nothing written), whatever stats_rows says. An
"xmsg 0xFB 0xB0021 ..." line is now refused (stats_read covers that key, skipped or not). Triage: with "skip stats_read"
under the boot order the game dies after about 1240 frames by its own read of guest address 4 (rp5b_on, exit 3221225477,
"AV read fault_addr=0x100000004"): that crash is then expected and is not reported as new. From rp5d, storage_path
answers XStorageBuildServerPath (XLiveBase 0xFC message 0x58035) with the server path the reference builds, and
storage_enum answers XStorageEnumerate (0xFC message 0x5000A) with an empty per-title storage (0 items); both are
skippable, and "xmsg 0xFC 0x58035 ..." and "xmsg 0xFC 0x5000A ..." lines are then refused (src/retail/rp_storage.h).
From rp5e (src/retail/rp_async.h), two more skippable names set the timing of every answered message the game starts
asynchronously (XMsgStartIORequest or XMsgStartIORequestEx with an overlapped: the stats read, the storage enumeration and
a result-only xmsg line alike): async_later reports the request pending at the call and completes it from the frame step
later ("skip async_later": completed inside the call, as rp5d did); async_short makes that 2 frames after the call ("skip
async_short": 30 frames). A request started again on a still-pending overlapped replaces it; a cancel of a pending one
completes it as cancelled (0x4C7); a ninth pending request is refused with 0x80004005.
From rp5f (review F1), a file "xmsg" line for an application other than 0xFB and 0xFC is accepted and counted and answers
nothing, on either route.
From rp7a (Task 7 round 3b, src/retail/rp_session.h; the meeting store src/retail/rp_meet.h is opened on DOA4_RP_DIR
under --rp on only), four more skippable names, each covering its XGI 0xFB key ("xmsg 0xFB 0xB0006 / 0xB0007 / 0xB0010 /
0xB0016 ..." lines are then refused): session_context (XUserSetContext, 0xB0006) and session_property (XUserSetProperty,
0xB0007) remember the last value of each id for the session record and answer success, as the SDK does; session_create
(XSessionCreate, 0xB0010) writes, for a create with the host bit, the nonce and the session info (id 0x80 followed by 56
random bits, the copy's own address record, the key 00..0F) and puts the session into the store as sessions/<id>.txt, and
for a create without it (a joiner's) answers success with nothing written or put; session_search (XSessionSearch,
0xB0016) writes the store's sessions, but the copy's own, as the results in the game's buffer. "skip <name>" leaves
that message to the SDK (success, nothing written or remembered). The local join (0xB0012) is not answered.
Also from rp7a (round 3b's second half, src/retail/rp_net.h; by reading, not yet asked in any run), three skippable names
for net exports ("net" lines for their exports are then refused): qos_listen (NetDll_XNetQosListen: with the SET_DATA
flag, the data is put into the store as the QoS data of the session the copy hosts; result 0), qos_lookup
(NetDll_XNetQosLookup: an XNQOS block from the SDK's system heap, every console complete with nothing pending, both rtt
values DOA4_RP_PING, the store's QoS data for each session id) and xnaddr_inaddr (NetDll_XNetXnAddrToInAddr: the
10.99.0.<k> of a copy's address record). "skip <name>" leaves the export to the SDK (listen: failure; lookup: a stub
that writes nothing; XnAddrToInAddr: 1, nothing written). With DOA4_RP_DIAG=1, live_calls.log also gets "diag room ..."
lines: the room's member table (count, each member's name and id) when it changes and at the session's end.
From rp11a (Task 11, src/retail/rp_stats.h), two more skippable names, each covering its XGI 0xFB key ("xmsg 0xFB
0xB0025 / 0xB0026 ..." lines are then refused): stats_write (XSessionWriteStats, 0xB0025) reads the write's views and
properties and merges each view into the store, and stats_flush (XSessionFlushStats, 0xB0026) only logs; both answer
success (0) for every request that can be read, whatever was read or stored. "skip stats_write" and "skip stats_flush"
together give the route of every match before rp11a (the SDK's dispatch: success, nothing read or kept). The stats read
(stats_read) then still takes its rows from the store: with both names skipped, a store that holds stats files (one
kept from an earlier run) still gives rows, so the control that reproduces the build before rp11a needs a fresh store
or DOA4_RP_STATS=empty. The store's stats files, in the copy's DOA4_RP_DIR (the run's
NAME_meet folder): stats/<xuid, 16 uppercase hex>/<view, 8 uppercase hex>.txt, "key=value" lines ended by LF, sorted by
key, written as a temporary file and a rename. The write writes one key per stored property: "p" and the property id as
8 lowercase hex digits, the value's bytes as lowercase hex in guest order (8 digits for types 0, 1 and 5, 16 for the
others; strings and binaries are not stored), e.g. "p20000018=0000000000002774" (10100). From rp11b (Task 11 cols
round) the game's title table (src/retail/rp_stats.h kTitleColumns: views 0x0B to 0x11, 0x18, 0x19, 0x1A, 0x1E, 0x1F)
decides per (view, property): a property the table marks "sum" for the view (e.g. view 0x0C's p20000009, p2000000a,
p2000000b, its columns 2, 3, 4) is stored as the stored value plus the written one (8 digits add as 32-bit, 16 as
64-bit, wrapping); any other property replaces its value. With nothing to add to (no file, no such key, a malformed
file, an old value of another width) the written value is stored and the view line says "restarted (<why>)". The
real Live layer keeps the last write of each property in the session and the backend sums at the flush; the two agree
while every write is flushed before the same property is written again, as the game does. A store written by rp11a
holds the last written deltas (e.g. p2000000b=ffffffffffffffff); nothing converts it: start rp11b runs from a fresh
store. Properties a write does not name keep theirs. A read gets a row for a view of the table when the file holds at
least one of that view's properties (rank 1, rating the signed value of the view's rating property, its column 65534,
0 without it), with one column per column id the read asked for that the view holds, in the order asked: the stored
value, or type UNSET (0xFF) with value 0 when the file lacks it; asked ids the view does not hold, and 65533 to 65535,
are left out. Two hand keys, written by no code, may be
added to any view's file between two runs to test a guess without a build: "rank=<decimal>" and "rating=<decimal, may
be negative>"; each well-formed one replaces that field of the row (a file with only hand keys still gives a row: rank
1 and rating 0 for the field it lacks); a hand key whose VALUE is malformed is ignored. One malformed LINE (a bad key
such as "Rating=" or "rating =", a line without "=", a CR before the LF, no final LF) voids the whole file for reads,
the hand keys and every p key included (the read names it under bad_files, below), and the next write replaces the file
whole (its view line says "store=stored (replaced a malformed file)"). DOA4_RP_STATS=empty (--stats-copy N=empty) makes
every read find nothing (the reply as before rp11a); writes still go to the store.
From Task 13 (src/retail/rp_enum.h; ruling R166), one more skippable name for a net export ("net
XamUserCreateStatsEnumerator ..." lines are then refused): stats_enum answers XamUserCreateStatsEnumerator, the Live
leaderboard Survival asks for under --rp on (rp13_sv1_1 crashed on the SDK's stub). The arguments are checked as the
reference checks them (handle pointer, size pointer, pivot 0 for a type other than rank, specs pointer, rows 0 or above
100, specs count 0, type above 3; then the added specs count above 64), each failure 0x57; when they pass, the size is
the reference's (specs * (0x30 * rows + 0x10) + 8 + 0x1C * rows * columns, per spec), an SDK enumerator of one item of
that size is made and its size and handle are written, result 0. The item is the stats read's results layout: each asked
view with the stats read's rows (the store's row, else one row with rank 0 and no column; "skip stats_rows": no row) for
one id, the pivot for type 0 (by id), the copy's own id for the other types, each view's total_view_rows its number of
rows. The game's XamEnumerate of the handle, its overlapped and its NtClose are the SDK's own (their lines end "sdk").
"skip stats_enum" leaves the SDK's stub (r3 untouched, nothing written: Survival crashes again). The game reads view 0's
first row with no count check, so "skip stats_rows" makes Survival crash under --rp on too (at 0x824BBFD4).
From the look-around fix round (src/retail/rp_enum.h): for a by-rank create (type 1 or 2) each row's rank is the store
row's rank when it is above 0, else 1 (U7: the WORLD RANKING boards ask for the top page again until row 0's rank is 1);
type 0 (by id) and type 3 (by rating) keep the stats read's rank. The results block of a create is kept per handle
pointer and freed at the create after next on the same handle pointer, never at the handle's NtClose (the game reads the
rows after it; R168; final review m4: the last two creates' blocks stay kept).
From the look-around fix round (U1/U5, src/retail/rp_verify.h; rulings LR1, LR2), one more skippable name: string_verify
answers XStringVerify (XLiveBase 0xFC message 0x0005000D: DOA4's schema index 0x0D = ordinal 0x0801), the check the game
makes of every comment, lobby message and session name: every string the request names is accepted (an HRESULT 0
each), the reply written into the task's results as the reference writes it, result 0. "skip string_verify" leaves the
SDK's own dispatch (unimplemented: 0x80004005), and the game refuses every text it checks; an "xmsg 0xFC 0x5000D ..."
line is refused (string_verify covers that key).
"skip signin" means user
0 is never answered "signed in to Live" (2); "skip signin_boot" means 2 only from the moment the stand-in has delivered the
sign-in screen's 0xA/1; "skip signin_boot" together with "skip signin_ui" also means never 2. A result-only "ui" line for
XamShowMessageBoxUI, XamShowMessageBoxUIEx, XamShowKeyboardUI or XamShowDeviceSelectorUI skips the SDK's whole body for that
call, including any completion the game may wait for (an overlapped result, a notification): the game can then wait
for ever, so use one only where the log shows the game needs nothing but the result. A bad line, an unknown or unskippable name, an export that
does not consult that hook, a repeated key or a key a built-in answer covers refuses the whole switch, naming the line.
For every file the game accepts its counts equal the driver's. Keep answers files plain ASCII with LF or CRLF ends.

The game's own lines (Task 5, builds rp5a and later, on)
--------------------------------------------------------
game.log, under --rp on: "[doa4][RP] stand-in: <built-in answers given>", "[doa4][RP] sign-in order: <boot|late|never>"
(from rp5b), with --answers "[doa4][RP] answers: <s> skip, <r> result", and after the bind of the game's port succeeds
"[doa4][RP] socket: copy <n> guest 10.99.0.<n>:1000 host 127.0.0.1:<7300 + n>"; under --diag "[doa4][RP] diagnostics on".
The mode line ("DOA4_RP=log: ..." or "DOA4_RP=on: ...") is printed only once live_calls.log is open.
out/live_calls.log: the fold's pending counts are written every 600 game frames in every copy (not only at a quit), and
from the look-around fix round (LR8) also at the game's shutdown. Under the driver (DOA4_NP_DIR set) the file is
out/live_calls.log, made new each run, as before; a copy started without the driver under DOA4_RP=on (a play folder:
DOA4_RP_DIR and no DOA4_NP_DIR) writes <DOA4_RP_DIR>/live_calls_<index>.log instead, opened for append, each start's
first line "stand-in log: start at <local time>, pid <pid>, appended" (LR8). Such a copy shows no Discord status, as no
copy of the driver does (DOA4_RP set, like DOA4_NP; game.log "[doa4][DISCORD] a test run (DOA4_NP / DOA4_NP_TEST_DIR /
DOA4_RP set): status off").
Socket calls answered by the mapping end "standin" and carry the other side: bind "addr=0.0.0.0 port=1000 host=127.0.0.1:
7301", sendto "to=10.99.0.2:1000 host=127.0.0.1:7302", recvfrom "from=127.0.0.1:7302 guest=10.99.0.2:1000". From rp5b a
sendto to any other destination is not handed to the OS: its line carries the destination the game gave and ends
"dropped" ("to=10.99.0.3:1000 -> 0x<length> dropped"; the game is told the bytes went). A recvfrom from a sender the
mapping does not know shows "from=<sender>" alone and the game is given that sender as it is. Under --rp on a recvfrom's
"from=" port is the sender's real port (rp5a showed it byte-reversed; without --rp on it still is). The stand-in's own lines:
"stand-in XamShowSigninUI: notify 0x<id> 0x<value>" for each notification it broadcasts (0x9 0x1 at the call, 0xa 0x1 and
0x9 0x0 twelve frames later, marked "(+12 frames)"), and from rp5b "stand-in live_connection: notify 0x2000001 0x1510f0"
(once: marked "(a Live listener exists)" in the boot order, "(+12 frames)" between the 0xa and the 0x9 in the late order).
From rp5c: "stand-in stats_read: title=0x<8 hex> ids=<n> [<16 hex>,...] views=<n> [0x<view>:<column ids|->] ...
size=0x<hex> at=@<8 hex> shape=<rows|none> -> 0x<code>[ (<why>)]" for each stats read answered (the decoded request; the
same text for the same request, so a request repeated every frame folds); from rp5d "stand-in storage_path: user=0x<n>
facility=<n> file=<name> path=<path> length=<n|-> -> 0x<code>[ (<why>)]" and "stand-in storage_enum: path=<path>
start=<n> max=<n> results=0x<size> at=@<8 hex> -> 0x<code>[ (<why>)]"; from the look-around fix round "stand-in
string_verify: strings=<n|-> req=<size>:<hex|-> results=@<8 hex> size=<n> -> 0x<code>[ (<why>)]" (req= from fix round 1:
the marshalled request's size and its first 16 bytes in hex, "-" when the request could not be read; the game marshals
it little-endian, so one string shows as bytes 10-11 "0100"; 0x0 written; 0x80070057 for an unmapped
task, request or results range, 0x8007007a for a request shorter than its header or results too small for the reply,
0x80004005 (internal error); nothing written for any of these); a bind the mapping answered gains
"connreset=off" (or "connreset=failed err=<n>"; Windows then no longer fails the next receive with err=10054 after a
datagram to a loopback port nobody listens on), and an answered sendto through a socket the game never bound gains
"bound=127.0.0.1:0 connreset=off" (the stand-in binds it to loopback before the OS sees the send; a failure there gives
"err=<n> -> 0xffffffff" and nothing is sent).
From Task 13: "stand-in stats_enum: title=0x<8 hex> type=<n> pivot=<16 hex> rows=<n> specs=<n> @<8 hex>[ views=[0x<view>:
<column ids|->, ...]][ size=0x<hex>][ results=@<8 hex> row=<16 hex> shape=<rows|none> handle=0x<8 hex>] -> 0x<code>[
(<why>)]" then, for a success, the stats read's from_store=, bad_files= and cut= fields, e.g. "stand-in stats_enum:
title=0x00000000 type=0 pivot=0009000000000001 rows=10 specs=1 @82C4E1E8 views=[0x00000003:1,2,3] size=0x540
results=@40001000 row=0009000000000001 shape=rows handle=0xF8000048 -> 0x0 from_store=none" (views when the specs
were read, size when it was computed); the SDK's own line for the call carries nine values (r3 to r10, then the pivot's
high half) and ends "standin". From the look-around fix round (R168), a create that frees the block of the create
before last (final review m4) on the same handle pointer follows its line with "stand-in stats_enum: freed @<8 hex> of
handle @<8 hex>".
From rp11a the stats_read line ends " from_store=[0x<view 8 hex>:<id 16 hex> rank=<n> rating=<n>, ...]" (every row the
store gave) or " from_store=none" (with " (no store)" or " (DOA4_RP_STATS=empty)" when that is why), followed, only
when there is one, by " bad_files=[0x<view 8 hex>:<id 16 hex> <malformed|unreadable>, ...]": every asked view whose
file exists and gave no record because it does not parse or cannot be read, whether or not other views gave rows. From
the look-around fix round (B4), a read on the frame step (async_later) whose store read missed a file it could not read
is asked again at a later frame, up to 3 times, with one line in place of the stats_read line: "stand-in stats_read:
the store's read missed <n> unreadable file(s): asked again at a later frame (try <k> of 3)"; after the last try (and
on the inline route) the answer is given as before (that view "no row", named in bad_files), and the stats_read line
then ends " tries=<n>" when it came after tries. From
rp11b each row reads "0x<view>:<id> rank=<n> rating=<n> columns=[<id>:<type>=<value>, ...][ left_out=[<id>, ...]]"
(a column's type is the X_USER_DATA type number, its value in decimal for types 0 to 2; "<id>:unset" for one the file
lacks, "<id>:bad" for one whose key the file holds with a value that is not 8 or 16 hex digits, both UNSET in the
reply; left_out, only when not empty, the asked ids not given), e.g. "0x0000000C:0009000000000001 rank=1 rating=0
columns=[2:2=1, 3:2=1, 4:2=0]", and the line ends " cut=[rows <n>, column arrays <m>]" only when the result had no room
for some rows or some rows' columns. From rp11c the stand-in answers view 0x0D's column 1, when the read asks for it,
as type 2, value 1 on every row the store gives for 0x0D, whatever the file holds (ruling R159: no player meets the
game's offer to reset its stats; nothing is written, a file without a 0x0D row still gives none); the column reads
"1:2=1(stand-in)" when that value replaced what the file holds, plain "1:2=1" when the file already holds 1 as 16 hex
digits. Then
"stand-in stats_write: raw=<the request's 24 bytes, 48 hex> obj=@<8 hex> xuid=<16 hex> views=<asked> taken=<n>
at=@<8 hex> started=<frame of the call> -> 0x0[ (<why>)]" (taken=0 when the views could not be read), then per view
"stand-in stats_write view: xuid=<16 hex> view=0x<8 hex> properties=<asked> taken=<n> at=@<8 hex> [p<id 8 hex>:<type>=
<value hex>[ (<decimal>)][ total=<hex>[ (<decimal>)][ restarted (<why>)]]|not-stored, ...] store=<stored|stored
(replaced a malformed file)|refused (<reason>)|off (no store)|not attempted (<why>)>" (from rp11b, total= follows a
summed property when the store stored the view: the value it now holds, e.g. "p2000000a:2=0000000000000001 (1)
total=0000000000000002 (2)"; a property id written twice in one view is stored from its last copy, which alone shows
total=), and "stand-in stats_flush: raw=<48 hex> obj=@<8 hex> started=<frame> -> 0x0": the
flush's raw bytes and its object only (the game writes only the object, at +0, into its 24-byte flush request; the other
bytes are stack left-overs, so no xuid, view count or address is decoded from them). A request that cannot be read gives "raw=-
started=<frame> -> 0x80070057 (request @<8 hex> not readable)". The line's own f= is the frame the answer ran in, so
started= and f= show how long the arrays had to stay in place.
From rp5e, an answered asynchronous message shows both moments: at the call "<app>:<message> @<buffer> 0x<length> -> 0x3e5
standin" and the XMsgStartIORequest line "-> 0x3e5 standin" (pending); at the completion, from the frame step, the answer's
own line (stand-in stats_read, stats_write, stats_flush or storage_enum) and then "stand-in async done: <app>:<message> @<overlapped>
+<n> frames -> 0x<code>[ (<why>)]" (under --diag with " stats_state=0x<v> mgr+16=0x<v> storage=0x<v>", the stats
reader's state, the manager's word and the storage step's word at that moment). Also "stand-in async cancelled: ... ->
0x4c7", for a cancel of a request whose answer is running on the frame step "stand-in async cancelled: @<overlapped>
while its answer runs: the frame step completes it as cancelled" followed by what the SDK's cancel does next (the
look-around fix round, B3: read from the overlapped's event; the stand-in is not told whether the game asked to wait):
" (cancelled on the completing thread: not waited for)", "; the SDK's cancel waits on its event 0x<h> for that
completion when the game asked to wait", "; no event: the SDK's cancel returns at once" (or "; no event (0x<h> not
found): the SDK's cancel returns at once") or "; its event not read (overlapped not readable)",
"stand-in async refused: ... <n> pending -> 0x80004005" and "stand-in async: ... started again while pending; the
earlier <app>:<message> is dropped". game.log: "[doa4][RP] async: answered requests completed <n> frames after the call"
or "... completed inside the call" (skip async_later).
From rp7a: "stand-in session_context: user=0x<n> id=0x<id> value=0x<v> -> 0x0", "stand-in session_property: user=0x<n>
id=0x<id> size=<n> value=<hex|-> -> 0x0" (a value not kept says why), "stand-in session_create: flags=0x<f> public=<n>
private=<n> user=0x<n> host id=<16 hex> nonce=<16 hex> copy=<k> contexts=<n> properties=<n> put=<ok|failed: <reason>
(tried again later)> removed=<n> previous=<none|<16 hex> (removed|not there|not removed: <reason>)> -> 0x0" (or "...
join: nothing written, nothing put -> 0x0"; the game's answer never depends on the put; from the look-around fix round,
B1: before the put every session of this copy in the store is removed, removed= their count, and after it the session
this copy hosted before is removed by its id, previous=), "stand-in session_create: put again id=<16 hex> try <n> -> <written|failed: <reason>>" for a failed put tried
again by the frame step (the first step after it, then every 30 frames, until written), "stand-in session_search: results=<n> [<ids>] found=<n>
own=<n> unreadable=<n> over=<n> no_room=<n> max=<n> size=0x<size> at=@<8 hex> -> 0x<code>", and "stand-in meet: <line>"
for a store file found malformed or unreadable; game.log "[doa4][RP] meet: store opened on DOA4_RP_DIR". From the
look-around fix round (B1), at start, before guest code, once per copy with a store: "stand-in meet: removed <n>
session(s) of copy <k> at start" (the sessions an earlier start of this copy put into the same DOA4_RP_DIR). Under --diag,
once per run: "diag thread frame_step on 0x<n>", "diag thread FB:000B0010 started on 0x<n> frame_step=0x<m>" (and
FB:000B0016), "diag thread session_create answered on 0x<n> frame_step=0x<m>" (and session_search).
Under --diag (src/retail/rp_live.h has the full list), each with the log's "<seq> f=<frame> " prefix, through the fold:
  XNotifyGetNext lines that take a notification carry "id=0x<id> param=0x<value>"; XamShow* and XamUserCheckPrivilege
  lines carry "lr=<8 hex>" (the caller's return address);
  diag watch <name> = 0x<v> (first sample) | = 0x<v> (was 0x<old>) | = unreadable (<why>) | off: <address> is not
  readable guest memory; watches ui_word (0x830C1CAC), busy_word (0x830CA810), screen_next (0x830CA80C, from rp5b: a
  screen-object pointer), stats_state (0x833FDB40, the stats reader's state) and stats_views (bit i: the i-th "view taken
  in" word sub_8243F738 checks is set), both from rp5c, mgr (word at 0x82E6EC10), mgr+16, mgr+4380 at each frame's start,
  and 69A8.ui_word, 69A8.mgr+16, 69A8.r3+40 (with " r3=@<object>") at each entry of sub_824A69A8; from rp5e route7
  (bits: 1 mgr+16 is 10, 2 the flush flag at 0x833FDB40+3948 set, 4 mgr+100 non-zero, 8 mgr+92 zero; 0xf = the second
  route to state 7 is open) at each frame's start, and FBD0.thread (with " frame_step=0x<n>") at each entry of
  sub_8243FBD0: the thread running the stats reader beside the thread of the frame step that completes requests;
  diag enter <sub_824A69A8|sub_824A6218|sub_824A61A8|sub_8299E8B0|sub_8243F070 (rp5c)> r3=@<8 hex> r4=@<8 hex>
  lr=<8 hex>. From rp5f the registered gap functions (src/retail/rp_gap_list.h, 18 addresses) write the same
  "diag enter sub_<addr> ..." line for their first 3 entries only, and "diag gap entries: sub_<addr>=<n> ..." (members
  entered at least once) whenever the counts changed, every 600 frames and when the session ends. game.log under `on`
  (with or without --diag): "[doa4][RP] function 0x<addr> registered: yes" per address, then
  "[doa4][RP] functions registered: <n> of 18".
A watch sees a value only at its samples: a change and change back between two samples is invisible.
Triage rule for --diag runs: a diagnostic read checks the page's access and then reads it, so a page another thread frees
in between can fault. A crash whose faulting address lies inside a diagnostic read is rerun without --diag before it is
reported as the game's.

The fight hash (from rp8a, src/retail/rp_hash.h; compared by tools/rp_compare.py)
--------------------------------------------------------------------------------
out/rp_fight_hash.txt (<DOA4_NP_DIR>/rp_fight_hash.txt), under --rp on (from the look-around fix round, A1: only when
live_calls.log was opened; a copy whose call log was refused runs as the base build), or in the equality control below, created at its
first line, never before (a file already there is replaced); ASCII, LF ends, each line flushed when written. Hex is
lowercase.
  regions side0 side1 gen                                        the first line, once
  h <match> <frame> <total> <side0> <side1> <gen> nm0=<n> g1=<0|1> g2=<8 hex>
                                                                 one per hashed fight frame; a match's first h line also
                                                                 has mode=<n> seed=<8 hex> (src=session in the control)
  raw <match> <frame> <240 hex: side0's bytes> <240 hex: side1's bytes>   under --diag only, after each h line
  end <match> <round> winner=<n> life=<a>,<b> timer=<n> rounds=<n>
  match-end <match> winner=<0|1|2> frames=<n> won=<a>,<b> towin=<n> cand=<n> dropped=<n>
Regions, each hashed on its own (XXH3_64bits of the plain bytes, 16 hex digits): side0 = 0x78 bytes at 0x83033B40, side1
= 0x78 bytes at 0x83033BDC, gen = the gameplay generator's 2504 bytes at 0x833F7600; <total> is the same hash over the
three hashes as 8 big-endian bytes each, in that order. An h line is written where the fight scene re-seeds the generator
(the hook of sub_82334C60 at return address 0x82403F4C, before the original function; the game does this from netmatch
frame 10 on, on frames that advance), <frame> = netmatch +64 (netmatch = 0x830C1CB0). Keys: nm0 = netmatch +0, g1 = bit 0
of the word at 0x830C1B70, g2 = the word at 0x831A5F9C, mode = the byte at 0x83035CC0, seed = the seed the game passes
(r4). A frame not after the match's last hashed frame is not written (see the log line below).
end: on the first frame hook that sees the fight state byte 0x830ACF85 at 3 after 2, and only if an h line was written
since the last end or match-end line; <round> counts the match's end lines from 1; winner = byte 0x830ACFB9 (it stays 0 on
a drawn round, R128 (3): read the rounds from the marks, not from this byte), life = the
u16 at each record's +0x24, timer = u16 0x830AD024 (the round's frame counter), rounds = byte 0x830ACFBA.
match-end: on the first frame hook that sees netmatch +0 at 0 after non-zero, and only if an h line was written since the
last match-end line (the select screens run the netmatch too); then <match> goes up by one. winner = 0 when side0 alone has
the rounds to win, 1 when side1 alone has them, 2 otherwise; frames = netmatch +64; won = each record's byte at +3; towin =
byte 0x82FCC8E3; cand = byte 0x830ACFB8 (a candidate for the game's own winner byte, not compared); dropped = the
re-seeds not written by the ascending rule since the last match-end line or the file's start (all of them, also past the
20 log lines below).
The equality control, DOA4_RP_HASH_SESSION=1 (whatever DOA4_RP is; rp_pair.py removes every DOA4_ variable of its caller,
so this is a run of our own netplay, tools/np_pair.py with --env-host and --env-joiner DOA4_RP_HASH_SESSION=1): h lines
come from our own session's frame hook instead,
right after its own digest row (the state entering session frame f), once per session frame while the fight state byte is
2, with <frame> = the session frame; the re-seed hook writes none and nothing is poked; end and match-end as above.
game.log lines of the fight hash:
  "[doa4][RP] fight hash: retail <on|off> session <on|off>"      once at start, in every mode (the look-around fix round,
                                                                 A1): retail on = the hash of a retail run (--rp on, the
                                                                 call log opened), session on = DOA4_RP_HASH_SESSION=1
  "[doa4][RP] delay <n>"                                         a retail match's first h line: netmatch +14612
  "[doa4][RP] poke: match 1 frame <f> side0 life <old> -> <new>" --poke F: on match 1's h line with frame F, after its
                                                                 hashes, bit 0 of side0's life (u16 at 0x83033B64) flipped
  "[doa4][RP] poke: next hashed frame <f2> reads <value>"        the next h line: what that life word holds there
  "[doa4][RP] poke: frame <f> was not hashed"                    at match 1's match-end line, when no h line had frame F
  "[doa4][RP] rp_fight_hash.txt not opened: <why>"               once, when the file cannot be created; no lines follow
  "[doa4][RP] hash: match <m> frame <f> not after frame <l>: not written"   at most 20 times
  "[doa4][RP] rp_between.txt not opened: <why>"                  once, under --diag, when the file below cannot be created

The between record (from rp11a; rulings R138 (3), R142 (4), R143): out/rp_between.txt (<DOA4_NP_DIR>/rp_between.txt),
beside the hash file, written only when BOTH hold: the hash file's retail condition (--rp on, DOA4_RP_HASH_SESSION unset)
and --diag (DOA4_RP_DIAG=1). Without --diag there is no such file, no such line and no extra read of guest memory, and
rp_fight_hash.txt is the same in every mode with or without it. Created at its first line (a file already there is
replaced); ASCII, LF ends, hex lowercase; whole lines are held and written in one write of the file: every 60 lines, at
once after every seed line and every last=1 line, and at the session's quit (np_session.cpp's Quit, beside
live_calls.log's flush); from the look-around fix round (B6) the writer is never destroyed in the game, so nothing is
written at exit. A copy that exits, is killed (the driver's ending, the shutdown watchdog's TerminateProcess,
doa4_app_hooks.cpp) or crashes loses the lines held since the last of these: at most 59, the newest. Three kinds of line:
  rp_between version=1 regions=side0,side1 side0=83033b40 side1=83033bdc bytes=120
                                                                 the first line, once: the format's version and the two
                                                                 regions (address and length) the fr lines print
  seed <match> f=<n> ra=<8 hex> nm0=<n> nmf=<n> seed=<8 hex> tid=0x<hex>
                                                                 every call of the seed function sub_82334C60 on the gameplay
                                                                 generator 0x833F7600 whose return address is NOT the fight's
                                                                 site 0x82403F4C (known: the setup site 0x82521608, the
                                                                 start-up site 0x82A38764; any other site gets a line too),
                                                                 written in the hook before the original function runs
  fr <match> f=<n> nm0=<n> nmf=<n> fs=<n> steps=<n> h=<n|-> last=<0|1> side0=<240 hex> side1=<240 hex>
                                                                 from the frame step (rp::OnFrame, which runs before the
                                                                 game's frame function, so a line shows what the frame before
                                                                 it left)
An fr line at f=N is written before frame N's game function, so its steps= and its side records show what frame N-1 did
and left; a seed line at f=N happened during frame N (a seeding counted in steps= of the line at f=N would itself carry
f=N-1).
Keys: <match> = the match number as the hash file counts it (it goes up when a match-end line is written); f = the session
frame, the count live_calls.log prints as f=; ra = the return address; nm0 = the netmatch word (0x830C1CB0 +0); nmf = the
netmatch frame (+64); seed = the seed the game passes (r4); tid = the calling thread's number, printed as the "diag thread"
lines print theirs; fs = the fight state byte 0x830ACF85; steps = the number of fight-site seedings (return address
0x82403F4C, whether or not they wrote an h line) since the previous frame step; h = the netmatch frame of this match's last
h line, or - when this match has none; last = 1 on the line described in (c) below, else 0; side0 / side1 = the 0x78 bytes
of each side record (0x83033B40, 0x83033BDC), as the raw lines print them.
Which frames get an fr line: one line on every frame on which the netmatch word is non-zero, except a frame of a round
being fought that the hash covers: fight state byte 2, this match already has an h line, and the fight was stepped
exactly once since the previous frame step (steps=1). That gives: (a) every frame from the netmatch word going non-zero
(the select screens run on the same exchange) to the match's first h line, including the fight's frames 0 to 9, which are
never hashed; (b) every frame between rounds and after the last round (the fight state byte not 2); (b2) every frame at
fight state 2 on which the fight was stepped 0 times or more than once (one not stepped has no h line; one stepped twice
shows its second step only as dropped=); (c) one last line, last=1, on the first frame that sees the netmatch word at 0
after non-zero (the frame the hash file's match-end line is decided on); it comes also after a select pass that wrote no h
line (no match-end line then, and the match number does not change).
Size: about 560 bytes an fr line; a room's second match sits about 3,000 to 4,000 frames in (a) and (b), about 2 MB a
match and copy.

The verdict
-----------
<DIR>/NAME_pair.txt starts with the verdict line:
  verdict ok
  verdict refused: <why>        (exit 2)
  verdict not judged: <why>     (exit 1): mute not shown / switch not applied for copy N / mode not shown for copy N /
                                          no socket line for copy N / diagnostics not shown for copy N /
                                          answers not applied for copy N / <image> pid <n> started during the run /
                                          mode line shows a built-in server or key for copy N / no server counts line
                                          within <S> s / server log not copied: <why> (the last three:
                                          --server-run-dir, "The local server") / --freeze-2 not completed: <why>
  verdict failed: <why>         (exit 1): a step, a judge, an exit code, a copy the driver had to end, a leftover process
then every problem ("problem: <kind>: <text>"; the verdict is decided from this one list: the first refusal, else the first
not-judged problem, else the first failure), then the build line ("build: " and the first line of snapshot.txt in the
folder of --exe, for real runs "build: tag rp5b"; "build: no snapshot.txt" when there is none, which is not a failure;
"build: not read (linked)" when snapshot.txt has a second name (a hard link) or is a reparse point of any kind: the
driver decides that from os.lstat alone and never opens such a file, whose bytes may be another file's),
then "quiet pc: required" (the run was given --quiet-pc) or "quiet pc: not required", then "made beside: <images>": the
user's other programs that any of the driver's process listings of this run saw, from the first one (before anything is
created) to the one after the end, each once, in the order and spelling deadlock.exe, RocketLeague.exe, chrome.exe, joined
by ", ", or "made beside: none" (no pid, and never dead_or_alive_4.exe; a run made beside one of them is labelled so by
this line in a verdict that is ok: a listing that failed adds nothing to the line, and a verdict with a failed listing is
never ok and names it). What the two lines do not mean (R126): "quiet pc: required" with "made beside: none" is not
evidence of a quiet PC. --quiet-pc is a refusal on four names, no more: another session's build or suite, a program
outside the list and anything that starts after the last listing go unseen, so a run that measures timing carries its
own evidence of the PC's load (the other sessions paused, a process and CPU sample in its folder). Then per copy: pid, exit code, the game log's files read ("copy N game log: <k> file(s), oldest first:
<names joined by ', '>", e.g. "copy 1 game log: 2 files, oldest first: game.1.log, game.log"; "copy N game log: 0 files"
when there is none; a copy that was not started, or whose launch was interrupted before its handle was recorded, has
only its exit line and this game-log line, its log's lines not judged), np_run.judge's result, the fixes= line of
out/rec.d4r's meta text, the CPU mask read back from the process, the [doa4][RP] audio_mute line, with --rp the switch line
(the DOA ONLINE block is lifted, or the copy's refusal line) and the mode line ("copy N mode: " and the game's own line,
"[doa4][RP] DOA4_RP=log: Live calls logged, nothing answered" or "[doa4][RP] DOA4_RP=on: copy <i> name <NAME> dir <dir>
ping <ms> poke <frame|none> stats <keep|empty> answers <file|none>"; a copy whose game.log has no such line, or the line
of another mode than --rp asked for, or under --rp on a line that differs anywhere from the whole line built from what the
driver set for that copy (its index and name, NAME_meet, --ping or 10, --poke or none, stats empty under --stats-copy for
that copy else keep, its answers.txt or none; dir and answers as the game prints them, a byte outside 32-126 as \xHH),
reads "not shown (wanted '...', found '...')" and the run is not judged), under --rp on
the socket line
"[doa4][RP] socket: copy <index> guest 10.99.0.<index>:1000 host 127.0.0.1:<7300 + index>", with --diag the line
"[doa4][RP] diagnostics on", with --answers the line "[doa4][RP] answers: <s> skip, <r> result" (or "not shown (wanted
'<the expected line>'...)" quoting what the driver counted and any answers line the copy did log), with --freeze-2 the
freeze line after copy 2's lines (see "Match wait"); then one line per step
and copy (what was matched or read, and when), and a process listing after the end ("processes at the end: ...": what is
still running of the driver's own and any dead_or_alive_4.exe it did not start; the user's other programs are not named
there, the "made beside:" line is their record). Exit 0 only for ok. The file is written
on every path after a launch on which the driver itself keeps running: an error while the copies are ended, listed or
judged becomes a "problem: failed: <phase>: ..." line (a job query that fails while the copies are ended is "problem:
failed: ending the copies: the driver's job could not be queried ..."); only an error writing the file itself leaves the
printed verdict (and exit 1) as the record. The file is written whole or not at all: its text goes into NAME_pair.txt.tmp
beside it, which is renamed to NAME_pair.txt only once it is complete and closed. The exception: when the driver itself is
ended (its console window closed, Task Manager, a caller's timeout that kills it), the file may or may not be written (a
closed console still runs part of the ending before Windows ends the driver), and nothing may be printed; a NAME_pair.txt
that is there is whole, and a NAME_pair.txt.tmp left behind is a verdict that was being written when the driver was ended
(it may stop short; it is not the verdict). Its job then ends the copies. So a missing NAME_pair.txt after a launch is a
failed run, never an unknown one. A NAME_pair.txt.tmp that is there refuses the next run of that NAME before anything is
created or started (see below), so a run never happens and then fails to write its verdict over one.

Refusals before anything (nothing is created or started): a NAME that is not a plain name, equal indexes (equal ports), an
index outside 1-2, an invalid or
repeated name, a missing exe or save, a scenario error (with its line number), options that need --rp on (--ping, --poke,
--poke-copy, --stats-copy, --answers) or --rp (--diag), a --ping or --poke the game would refuse (R174), an
answers file that cannot be read, a bad CPU mask, a --delay-1 / --delay-2 that is not auto or 2 to 8 (or --delay-2
under --solo), a --cvar-k that is not NAME=VALUE in its letters (or of a copy that does not run), a match-wait option
(see "Match wait") without --rp online or with a bad value, or --sim-2 or --freeze-2 under --solo,
an existing run folder or verdict file, an existing NAME_pair.txt.tmp (a file, a folder, a link, read-only or not), a
non-empty NAME_meet, and a running dead_or_alive_4.exe this driver did not start
or, under --quiet-pc only, a running deadlock.exe / RocketLeague.exe / chrome.exe (named with pid and path). Such a refusal
prints the verdict line and writes NO NAME_pair.txt, so the same command can run again once the cause is gone: then the exit
code 2 and the printed "verdict refused: ..." line are the verdict. The processes are listed again before every launch, by
the same rule; a refusal after copy 1 started ends copy 1 and writes the verdict file (with its "quiet pc:" and "made
beside:" lines). One refusal leaves files although nothing was started (R126): the listing right before copy 1's own
launch comes after NAME_1 (NAME_2) and NAME_meet were made, so a refusal there writes the verdict file too and leaves
those folders. A "verdict refused: ..." WITH a NAME_pair.txt and run folders is that case: run again under a new NAME
(the old one is refused while its folders are there).

Refuse first, look later: these refusals come in three stages, and a stage that refuses ends the run (exit 2) before the
next one begins, so a refusal names the problems of one stage only.
  1. The text of the options, with no file system call of any kind (of the driver, and of the process: the option parser
     runs with LANGUAGE, LC_ALL, LC_MESSAGES and LANG taken out of the environment and put back afterwards, so argparse's
     message catalogue lookup, gettext, asks the disk nothing whatever they hold): NAME, the copies' indexes and names, the options
     that need --rp or --rp on and their values, the CPU masks, and rule 1 below on every path option (as given and made
     absolute). NAME is a plain name: letters, digits, _ . and -, the first a letter or a digit. It has no separator, no
     colon and no space, so NAME_1, NAME_2, NAME_meet, NAME_pair.txt and NAME_pair.txt.tmp are names directly under
     --runs; no path is built from a NAME that fails this.
  2. The guard of the user's save (below): the roots, every path option, every path the driver builds itself, the
     caller's variables. The only file system calls it makes are lstat, readlink and realpath, each on a path whose text
     it has compared with the saves first.
  3. What the disk shows through the options, each path of it having passed 1 and 2: the scenario and the answers file
     are read, the exe must be a file and each save source a folder (walked, rule 4), and the run's own names under
     --runs must be free. Then the running processes are listed.

The user's save (R12, rule E) is refused the same way. The property: no path the driver is given may name the user's save
folder or anything inside it, under any spelling, and the driver finds that out without opening, listing or stat-ing
anything in that folder. The save folder is userdata under DOA4_ROOT and userdata under the folder that holds this
repository's worktree (whatever DOA4_ROOT says). The user's play folders are protected the same way (final review C1):
every folder directly under either root whose name starts with "DOA4 " (a space after it) in any letter case, such as
<DOA4_ROOT>/DOA4 retail online proof. Wherever the rules below compare a path with a root's userdata, by text, in both forms
of the root and at every link step, they also compare it with these folders (no folder is listed to find them: the rule is
on the name), so a save source, --runs, --cache, --exe, an environment piece or a root that is or lies inside one refuses
the run naming the input and the folder, and a save source that holds one (it then holds the root and its userdata) is
refused naming both. Every path option is checked (--exe, --scenario, --answers, --userdata,
--userdata-1, --userdata-2, --runs, --cache) before anything is read, created or started: the scenario and the answers file
are opened only after every check passed.
The two roots are inputs too (DOA4_ROOT comes from the environment, the other from where the driver's file sits), so they
are checked first, before anything resolves or opens one: each root like a path value against the other root's userdata,
by text, at every step of its own resolution (made absolute, each link followed one at a time, every step's text passing
rule 1) and against every form the other root has shown so far. A root that is the other root's userdata or lies inside it
refuses the run (exit 2, "DOA4_ROOT <path> is the user's save folder ... of the folder that holds the driver's worktree
...", or the reverse), with nothing in that folder looked at and nothing created. A root that contains the other root is
normal. A root whose path has a folder named userdata is followed only after the other root is resolved to its end; two
roots that both have one are refused (which of them is a save cannot be told without opening one).
The guard is an allow-list of the one spelling it can compare as text:
  1. A value is refused when its text, as given: starts with two slashes of either kind (a UNC or device spelling such as
     //?/C:/..., //./C:/... or //localhost/C$/...); has a colon anywhere but as the second character after a drive letter
     (a stream such as userdata::$INDEX_ALLOCATION opens the folder itself); has a path component that contains ~ (an 8.3
     short name); or has a path component that ends in a dot or a space other than . and .. (Windows drops them, so
     userdata. is userdata). The driver has no use for any of these spellings.
  2. A value that passes is resolved (made absolute, '..' removed, symbolic links and junctions followed one at a time,
     every step's text passing rule 1 again) and compared case-insensitively with both protected roots, each in two forms:
     as spelled and as resolved (os.path.realpath, called only after the roots passed the check above: what it opens, a
     root, its ancestors and the targets of its links, was each compared with the other root's userdata first, so it opens
     nothing in either save). A value is refused when either form of it is, or is inside, either form of either root's
     userdata; each step is compared before any of its components is looked at.
  3. A save source (--userdata, --userdata-1, --userdata-2, and the default <DOA4_ROOT>/np_phase0/ud_pristine when a copy
     uses it, checked like a given one) is also refused when, at any step of rule 2, either form of either root's userdata
     lies inside it: the root itself, any folder above it, the drive root (C:/). Compared as text the same way, so nothing
     under the save is opened for it. (--runs and --cache may hold the save: under --runs the driver adds only NAME_1,
     NAME_2, NAME_meet, NAME_pair.txt and NAME_pair.txt.tmp, which can never be userdata, and under --cache nothing;
     neither is walked.) A save source is refused the same way, by text at every step of its resolution and of --runs',
     when it is the runs folder or contains it (the copy would be made inside its own source and never end) and when it
     is, or lies inside, one of this run's own folders NAME_1, NAME_2 and NAME_meet. A folder elsewhere under --runs, an
     earlier run's ud folder for one, is a legal source.
  4. A save source that passed every path check is walked before anything is created, following no link, and refused when
     an entry is a reparse point of any kind (a symbolic link, a junction, a mount point, ...: decided by the reparse-point
     bit of the entry's attributes, not by is_symlink()), when a file has more than one name (a hard link, by os.lstat's
     link count), or when it holds more than 2000 entries (files and folders together; the walk stops there). The copy is
     the driver's own, entry by entry, following no link and checking each entry again when it reaches it; it gives what
     shutil.copytree gave for a plain tree (paths, bytes, times, attributes). An entry that fails there (put in after the
     walk) stops the copy before any copy of the game is started: "verdict failed: before the first launch: driver error:
     SourceChanged: ...".
  5. Every path the driver builds itself and then opens, lists, creates or hands to a copy goes through rules 1 and 2 like
     a path option, before it is looked at: the game data folder <DOA4_ROOT>/xex/DOA4 (--game_data_root), snapshot.txt
     beside --exe, and this run's NAME_1, NAME_2, NAME_meet, NAME_pair.txt and NAME_pair.txt.tmp under --runs. By text
     none can be in a save once the roots, the options and NAME have passed their own rules. NAME's rule is part of that:
     a NAME with a path in it (an absolute path, which drops --runs from the join; one with .., a slash or a drive letter)
     would name paths outside --runs, so such a NAME is refused in stage 1, before any path is built from it and before
     anything is looked at, and nothing is built from an option the guard has refused either. A path that leads into a
     save through a link (a NAME_meet left as a junction, say) refuses the run without being opened, listed or stat-ed
     through the link. Everything else the driver touches lies in a run folder it made itself in this run.
  6. The caller's variables that the copies get (all but DOA4_, REX_ and SPDLOG_ ones) are read as text: a value, or a
     piece of a ;-separated list, that is an absolute path with a drive letter (outer quotes and a leading \\?\ dropped)
     and is, or lies inside, either form of either root's userdata refuses the run, naming the variable. Nothing is
     resolved or opened for this.
An answers file (--answers) is refused the same way, before anything is created, when it holds any byte other than tab, LF,
CR right before LF and the printable ASCII bytes 32 to 126 (a byte-order mark, a lone CR, a form feed, DEL, a NUL, any
non-ASCII byte), naming the line and the byte's value; an empty file is accepted (0 skip, 0 result).
Not detected: a drive letter mapped onto the folder (subst, a mapped network drive); a hard link given directly as --exe,
--scenario or --answers (only a save source's files are checked for a second name); a link put into a save source during
the copy, between an entry's check and its copy; a userdata folder that is itself a link (its target's spelling is not
protected); a copy of the driver run outside the doa4 folder with DOA4_ROOT unset, which protects neither real root
(both default to the driver's own location); a caller's variable that reaches the save through a link, a relative value or
a UNC spelling, or a piece of a variable spelled with an 8.3 short name (a component with ~, such as
C:/Users/<you>/DOA4~1/userdata: rule 1's ~ refusal reads the path options only, and rule 6 compares text only; R174); a link put in place of one of the driver's own paths after its check (rule 5)
and before its use; and a snapshot.txt given a second name, or replaced by a link, between the driver's lstat of it and
its open (one that is linked when it is looked at is not opened: "build: not read (linked)"). Where the driver is started
from is the caller's choice: a driver whose worktree folder (two levels above its own file) is, or lies inside,
DOA4_ROOT's userdata is refused by the roots' check, but Python has read the driver's file by then, and a driver file put
anywhere else inside a save is not noticed.
Two things read files before, or apart from, every check of the driver's:
  - The py launcher and the interpreter read their own settings (py.ini, in %LOCALAPPDATA% for one, and the PY_PYTHON*
    variables) and the driver's own file before any check runs. -I keeps the PYTHON* variables and the user's site
    folder out of the interpreter; it does not reach the launcher.
  - The game reads <exe folder>/dead_or_alive_4.toml when that file exists (np_runs/rp/bin holds one, with
    audio_mute = true and no log_file or log_max_file_size_mb). The driver
    neither looks for it nor checks it; the game applies it after its path roots are fixed, so it cannot move those, but
    before it reads log_file, audio_mute and log_max_file_size_mb (sdk-rp src/ui/rex_app.cpp:121-128), so it can move
    game.log or change the other two (the verdict then reads not judged: no game log, or no audio_mute=true line).

Process safety: the driver joins a job object of its own (kill on close) before it starts anything, so every process it
creates is a member from its creation and a driver that is killed takes its copies with it. At the end it first ends every
copy through the process handle it holds, before it asks its job anything (each copy on its own: one whose ending fails
is a "problem: failed: ending the copies: copy N ..." line, and the ending goes on; the same holds for every step of the
ending: no error of one step, whatever it is, skips another: each copy's poll and kill, the job query, the look for an
interrupted launch, each member's ending, each copy's wait, exit code and stdout.txt); then a copy whose launch was
interrupted before its handle was recorded, and every other process (a copy's children), only as a member of its job (each member pid is
opened and IsProcessInJob confirms the opened process is in the driver's job before it is ended). A job that cannot be
queried is a problem in the verdict, never "nothing left"; what it could not name ends when the driver exits. The verdict
names an interrupted launch by the driver's own new process in its job (parent: the driver), never by another copy's
child. Nothing is ended by image name or by parent pid, and no helper process is started for it, with one exception from
Task 18: the local server of --server-run-dir, which the ending leaves alone (its pid, read from D/server.pid after the
start) and which tools/rpo_server.py's stop ends by that pid (see "The local server").

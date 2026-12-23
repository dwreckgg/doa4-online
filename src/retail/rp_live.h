// The retail online proof's stand-in for Xbox Live (Task 5) and its diagnostics. The game build only (needs the SDK).
//
// Install(switch) runs once from AtStart (rp_log.cpp), after live_calls.log is open and before any guest code. Which
// members of the SDK's hook table (rex/system/xam/live_hooks.h) it sets is rp_rules.h MembersFor:
//   - with DOA4_RP=on: the built-in answers of rp_answers.h (each hook checks its own skip) plus the file's result-only
//     answers, and it prints "[doa4][RP] stand-in: <names of the built-in answers given>",
//     "[doa4][RP] sign-in order: <boot|late|never>" and, with a file, "[doa4][RP] answers: <s> skip, <r> result";
//   - with DOA4_RP_DIAG=1 (under log or on) it switches the watches and the details on and prints
//     "[doa4][RP] diagnostics on"; under `log` the `after` member (for the details) is the only member it sets besides
//     the log.
// With DOA4_RP unset, AtStart returns before Install and no member is set; what still runs of this file then is the
// three hooks on the game's functions at the end of rp_live.cpp: each makes one atomic load (the diagnostics flag, off)
// and calls the game's function with its registers unchanged.
// After a bind of the game's port succeeds the game log gets
//   "[doa4][RP] socket: copy <n> guest 10.99.0.<n>:1000 host 127.0.0.1:<7300 + n>" (none when the bind fails).
// The socket mapping under `on` (rp_rules.h): a sendto is handed to the OS only as 127.0.0.1:(7300 + k) for a guest
// destination 10.99.0.<k>:1000 with k 1 or 2; every other sendto is dropped (its call line ends "dropped", the game is
// told the bytes went); recvfrom shows a sender 127.0.0.1:(7300 + k) as 10.99.0.<k>:1000 and any other as it is.
// Lines the stand-in itself writes into live_calls.log (through the fold, "<seq> f=<frame> " first):
//   stand-in XamShowSigninUI: notify 0x<id> 0x<value>[ (+12 frames)]   the sign-in screen's notifications
//   stand-in live_connection: notify 0x2000001 0x1510f0 (a Live listener exists | +12 frames)
//                                                                     the Live connection notification (boot / late)
//   stand-in stats_read: title=0x<8 hex> ids=<n> [<ids>] views=<n> [0x<view>:<columns|->]... size=0x<hex> at=@<8 hex>
//     shape=<rows|none> -> 0x<code>[ (<why>)] from_store=<[0x<view 8 hex>:<id 16 hex> rank=<n> rating=<n>
//     columns=[<id>:<type>=<value>[(stand-in)]|<id>:unset|<id>:bad, ...][ left_out=[<id>, ...]], ...]|none[ (no store|
//     DOA4_RP_STATS=empty)]>
//     [ bad_files=[0x<view 8 hex>:<id 16 hex> <malformed|unreadable>, ...]][ cut=[rows <n>, column arrays <m>]]
//                                                                     XUserReadStats answered (round 3, rp_stats.h);
//                                                                     the same text for the same request and store, so
//                                                                     it folds; from_store (Task 11) lists every row
//                                                                     the store gave (view, id, rank, rating; cols
//                                                                     round: the columns given, type number and value
//                                                                     (decimal for types 0-2), unset (no key) or bad
//                                                                     (a key whose value is not 8 or 16 hex), the asked
//                                                                     ids left out); bad_files (fix round) every asked
//                                                                     view whose file does not parse or cannot be read;
//                                                                     cut (cols round) what the result had no room for
//   stand-in stats_write: raw=<48 hex> obj=@<8 hex> xuid=<16 hex> views=<asked> taken=<n> at=@<8 hex>
//     started=<frame> -> 0x0[ (<why>)]                                Task 11: XSessionWriteStats answered (rp_stats.h
//                                                                     WriteLine): the request's 24 raw bytes, decoded;
//                                                                     started= the frame of the call (the line's own
//                                                                     f= is the frame the answer ran in); always 0x0
//                                                                     for a request that can be read; taken=0 when
//                                                                     the views could not be read
//   stand-in stats_write view: xuid=<16 hex> view=0x<8 hex> properties=<asked> taken=<n> at=@<8 hex>
//     [p<id 8 hex>:<type 0-15>=<value hex>[ (<decimal>)][ total=<hex>[ (<decimal>)][ restarted (<no file|no key|
//     replaced a malformed file|old value not <8|16> hex digits>)]]|not-stored, ...] store=<stored|stored (replaced a
//     malformed file)|refused (<reason>)|off (no store)|not attempted (<why>)>
//                                                                     one per view taken, right after the request's
//                                                                     line: every property as its store key, type
//                                                                     digit and value as written (types 1 and 2 also in
//                                                                     decimal); strings and binaries "not-stored"; cols
//                                                                     round: a property the title table sums for the
//                                                                     view, when stored, also its stored total, and
//                                                                     "restarted (...)" when there was nothing to add to
//                                                                     (only on the last copy of an id written twice)
//   stand-in stats_write: raw=- started=<frame> -> 0x80070057 (request @<8 hex> not readable)
//   stand-in stats_flush: raw=<48 hex> obj=@<8 hex> started=<frame> -> 0x0
//                                                                     Task 11: XSessionFlushStats answered; the store
//                                                                     is not touched; only the object is decoded (the
//                                                                     game writes nothing else into the request; the
//                                                                     rest is stack left-overs) (or "raw=- ... -> 0x80070057
//                                                                     (request @<8 hex> not readable)")
//   stand-in storage_path: user=0x<n> facility=<n> file=<name> path=<path> length=<n|-> -> 0x<code>[ (<why>)]
//   stand-in storage_enum: path=<path> start=<n> max=<n> results=0x<size> at=@<8 hex> -> 0x<code>[ (<why>)]
//                                                                     the title-storage answers (rp5d, rp_storage.h)
//   stand-in string_verify: strings=<n|-> req=<size>:<hex|-> results=@<8 hex> size=<n> -> 0x<code>[ (<why>)]
//                                                                     the look-around fix round: XStringVerify, 0xFC
//                                                                     0x0005000D (DOA4's schema index 0x0D = ordinal
//                                                                     0x0801; see LR1), rp_verify.h; two per comment
//                                                                     check (locales en-us and jp-JP)
//   stand-in stats_enum: freed @<8 hex> of handle @<8 hex>
//                                                                     the look-around fix round (R168): the results
//                                                                     block of that handle pointer's create before
//                                                                     last, freed at its next create (final review
//                                                                     m4: two kept per handle; rp_enum.h BlockKeeper)
//   stand-in session_context: user=0x<n> id=0x<id> value=0x<v>[ (not kept: <why>)] -> 0x<code>[ (<why>)]
//   stand-in session_property: user=0x<n> id=0x<id> size=<n> value=<hex|->[ (not kept: <why>)] -> 0x<code>[ (<why>)]
//   stand-in session_create: flags=0x<f> public=<n> private=<n> user=0x<n> host id=<16 hex> nonce=<16 hex> copy=<k>
//     contexts=<n> properties=<n> put=<ok|failed: <reason> (tried again later)> -> 0x<code>
//                                                                     (a create with the host bit; the answer never
//                                                                     depends on the put, ruling R94)
//   stand-in session_create: put again id=<16 hex> try <n> -> <written|failed: <reason>>
//                                                                     R94: a failed put, again at a later frame step
//                                                                     (the first step after it, then every 30 frames)
//   stand-in session_create: flags=0x<f> public=<n> private=<n> user=0x<n> join: nothing written, nothing put -> 0x0
//   stand-in session_create: online local obj=@<8 hex> flags=0x<f> -> 0x0
//                                                                     M1 session identity round (R298, rpo_sessions.h;
//                                                                     DOA4_RP=online): the stats-only create (neither
//                                                                     the host nor the matchmaking bit), answered with
//                                                                     no server request
//   stand-in session: left <16 hex> before a host create              R298: a joined room's ROOM_LEAVE, posted right
//                                                                     before a host create is begun (OnlineBegin)
//   stand-in session: leave obj=@<8 hex> who=<remote|self|unknown> self=<16 hex> xuids=[<16 hex>,...]
//                                                                     remote-leave fix: logged once for every 0x000B0013
//                                                                     in the online branch before any other line; a
//                                                                     remote leave stops before SessionsReport / Report
//   stand-in session: <delete|leave|start|end> obj=@<8 hex> not reported (<local|left before a create|unknown session>)
//                                                                     R298: a session report that goes to no server
//                                                                     room (XmsgHook); one that does goes to its own
//                                                                     session's sid with no line
//   stand-in session_search: results=<n> [<ids>] found=<n> own=<n> unreadable=<n>[ (<id>: <why>)] over=<n>
//     no_room=<n> max=<n> size=0x<size> at=@<8 hex> -> 0x<code>[ (<why>)]
//   stand-in meet: <line>                                             the meeting store's sink (a file it found
//                                                                     malformed or could not open; rp_meet.h)
//                                                                     Task 7 round 3b (rp_session.h); the game log gets
//                                                                     "[doa4][RP] meet: store opened on DOA4_RP_DIR"
//   stand-in async done: <app>:<message> @<overlapped> +<n> frames -> 0x<code>[ (<why>)][ stats_state=0x<v>
//     mgr+16=0x<v> storage=0x<v>]                                     round 4 (rp_async.h): an answered asynchronous
//                                                                     message completed by the frame step <n> frames
//                                                                     after its call (the answer's own line, e.g.
//                                                                     stand-in stats_read, comes right before it);
//                                                                     the three words with DOA4_RP_DIAG=1 only, "?"
//                                                                     for one that fails the check
//   stand-in async cancelled: <app>:<message> @<overlapped> +<n> frames -> 0x4c7[ (<why>)]
//   stand-in async refused: <app>:<message> @<overlapped> <n> pending -> 0x80004005
//   stand-in async: <app>:<message> @<overlapped> started again while pending; the earlier <app>:<message> is dropped
//   stand-in async: <app>:<message> @<overlapped> (not answered) started while <app>:<message> was pending; the earlier
//     is dropped                                                      round 3b (review M-b): a declined start supersedes
//   stand-in async: <app>:<message> @<overlapped> (not answered) started while an answer runs; the earlier request is
//     not completed
//   stand-in async cancelled: @<overlapped> while its answer runs: the frame step completes it as cancelled; the SDK's
//     cancel waits for that completion                               round 3b (review M-a)
// Task 7 round 3b, second half (rp_net.h; by reading, not yet asked in any run):
//   stand-in qos_listen: flags=0x<f> (<names>) id=<16 hex|?> size=<n> bits=<n> -> 0x0 (<what was kept>)
//   stand-in qos_listen: put again id=<16 hex> try <n> -> <written|failed: <reason>>
//   stand-in qos_lookup: consoles=<n> ids=[..] data=[<n|none>,..] probes=<n> ping=<ms> event=<none|set|not found>
//     block=@<8 hex> size=0x<n> -> 0x0                                 (or "-> not answered (<why>)", "-> 0x<code> (<why>)")
//   stand-in xnaddr_inaddr: xnaddr=copy <k> -> in_addr 10.99.0.<k> -> 0x0   (or "xnaddr=@<8 hex> -> not answered (<why>)")
// At the call of such a message the SDK writes "<app>:<message> @<buffer> 0x<length> -> 0x3e5 standin" (pending) and the
// XMsgStartIORequest(Ex) line ends "-> 0x3e5 standin". The game log gets once at start
//   "[doa4][RP] async: answered requests completed <n> frames after the call" (async_later given) or
//   "[doa4][RP] async: answered requests completed inside the call" (skipped).
// The socket export lines gain (SDK, round 3): bind "connreset=off" (or "connreset=failed err=<n>") when the address
// hook answered it; sendto "bound=127.0.0.1:0 connreset=off" when an answered send went through a socket the game had
// not bound (the SDK bound it first; review M1).
//
// Diagnostics (DOA4_RP_DIAG=1 only; without it none of these reads is made). Details on the call's own line:
//   XNotifyGetNext returning a notification: "id=0x<id> param=0x<value>" (read from the guest's two out pointers after
//   the call; "id=? param=?" when they are not readable guest memory);
//   every XamShow* call and every XamUserCheckPrivilege call: "lr=<8 hex>" (the caller's return address).
// Lines of their own in live_calls.log:
//   diag watch <name> = 0x<v> (first sample)          the first sample of a watch
//   diag watch <name> = 0x<v> (was 0x<old>)           a change since the watch's last sample
//   diag watch <name> = unreadable (<why>)            a pointer the watch follows fails the check (logged on change)
//   diag watch <name> off: <address> is not readable guest memory   a fixed address failed the check; the watch stops
//   diag enter <function> r3=@<8 hex> r4=@<8 hex> lr=<8 hex>        an entry of a hooked game function
//   diag thread frame_step on 0x<n>                                  Task 7 round 3b, once per run: the frame step's
//                                                                    thread
//   diag thread FB:000B0010 started on 0x<n> frame_step=0x<m>       once per run: the thread that started the first
//   diag thread FB:000B0016 started on 0x<n> frame_step=0x<m>       deferred create / search (LaterHook)
//   diag thread session_create answered on 0x<n> frame_step=0x<m>  once per run: the thread the answer ran on (the
//   diag thread session_search answered on 0x<n> frame_step=0x<m>  frame step when deferred; the caller when inline)
//   diag room count=<n> [<i>: name=<text> id=<16 hex>; ...]         round 3b part D: the room's member table at
//   diag room end count=<n> [...]                                     0x833F81D0 (rp_net.h), when its text changes and
//   diag room off: 833F9A90 is not readable guest memory              when mgr+16 leaves 10; a count above 16 reads
//                                                                     "count=<n> (above 16: not walked)"
// Watches sampled at the start of every game frame (the frame hook, before the game's frame function):
//   ui_word      the word at 0x830C1CAC (the system-UI word the notification handler sub_82445300 stores)
//   busy_word    the word at 0x830CA810 (the third gate of sub_824A6A00)
//   screen_next  the word at 0x830CA80C (sub_824A6218 stores there its r3+20 word: a pointer to the screen object it
//                switches to; the measured 0x82E751F4 and 0x82E6FB54 are screen-object pointers, not ids)
//   stats_state  the word at 0x833FDB40, the state of the stats reader sub_8243FBD0 (round 3)
//   stats_views  a bit mask: bit i set when the i-th "view taken in" word that sub_8243F738 checks is non-zero (the
//                words at 0x833FDB40 + 8, 56, 72, 96, 88, 92, 240, 276, 312, 348, 384, in that order; round 3)
//   mgr          the online manager pointer, the word at 0x82E6EC10
//   mgr+16       the manager's word at +16 (followed only when mgr passes the check)
//   mgr+4380     the manager's word at +4336+44 (the logged-on user index of the notification-10 loop)
//   route7       round 4: loc_8244099C's second route to state 7 as bits (1 mgr+16 is 10, 2 the flush flag at
//                0x833FDB40 + 3948 non-zero, 4 mgr+100 non-zero, 8 mgr+92 zero; 0xf: the route is open)
// Watch sampled at each entry of sub_8243FBD0 (the stats reader, round 4):
//   FBD0.thread  the number of the thread running it, with " frame_step=0x<n>": the frame step's thread (the thread that
//                completes the requests answered later); equal numbers show the completion cannot land inside its call
// Watches sampled where their consumer reads them, at each entry of sub_824A69A8 (the sign-in screen's update):
//   69A8.ui_word, 69A8.mgr+16, and 69A8.r3+40 (the screen object's byte at +40; its line names the object, r3=@...)
// Entry lines: sub_824A69A8 (folded like any repeated line), sub_824A6218, sub_824A61A8, and from round 3 sub_8243F070
// (what the stats reader starts once every view it asked for has been taken in).
// What a watch cannot see: a value that changes and changes back between two of its samples (a frame apart for the
// frame watches; one screen update apart for the 69A8 watches); a value written between the sample and its reader.
// A read checks the page's access and then reads; a page freed by another thread between the two would fault. So a
// crash whose faulting address is inside a diagnostic read is rerun without --diag before it is reported as the game's.
#pragma once

#include <cstdint>

#include "rp_board_fail.h"  // board_fail::FailKind (M1 U16b-1)
#include "rp_switch.h"

namespace doa4::rp::live {

void Install(const Switch& s);

// The frame step (rp::OnFrame): delivers the due notifications, samples the frame watches.
void OnFrame(uint8_t* base);

// rp_gap.cpp: registers the game's functions the recompile never registered (rp_gap_list.h: the 18 of round 5's census,
// 0x8299E8B0 among them) with the dispatcher; prints "[doa4][RP] function 0x<addr> registered: yes|no (...)" per member
// and "[doa4][RP] functions registered: <n> of 18". Called by Install under DOA4_RP=on only.
void RegisterGap();

// rp_gap.cpp, under --diag: "diag gap entries: sub_<addr>=<n> ..." when the members' entry counts changed since the last
// such line. Called by rp::FlushLog (every 600 frames and at the session's end).
void GapCounts();

// The diagnostics' switch and an entry line "diag enter <function> r3=@.. r4=@.. lr=.." (rp_live.cpp).
bool DiagOn();
void Entry(const char* function, uint32_t r3, uint32_t r4, uint32_t lr);
// True when the stand-in's address hook currently remaps NetDll_bind off privileged port 1000 (DOA4_RP=on or
// DOA4_RP=online with an answering start), so POSIX does not need root to bind the game's socket (np_det_online.cpp).
bool BindRemapped();

// ---- M1 B3 (R314): the ranking boards' holds (rp_live.cpp owns the hold list, rpo_board_hold.h decides) ----
// Under online, a board create (StatsEnum) that BoardFor gives no page for is MARKED on a hold list (rpo_board_hold.h
// HoldList, under State::overlapped_mu); its XamEnumerate is CLAIMED by the SDK's enumerate_later member (the overlapped
// marked 997, nothing queued); the frame step (OnFrame, right after rpo::live::OnFrame) completes it when the page lands
// (built into the create's block and copied into the game's buffer: result 0, length 1), fails it
// (X_ERROR_FUNCTION_FAILED 0x65B, extended 0x8007065B, length 0) or serves the create's own-row block (a served hold
// consumes the SDK enumerator's item, R330); XCancelOverlapped (CancelHook) completes it as cancelled
// and leaves the download running. Every such step writes one "boards: hold @<overlapped> ..." line to live_calls.log.
// THE GATE: g_online, the stand-in's async answers on (Members::later at Install), and an ONLINE start
// (rpo::live::Started() == Start::kOnline: fixed for the process once the start returns; an offline start's boards take
// the SDK's path as today, M1 B3 fix 1, R331). Every hold, an unclaimed mark included, keeps a reference to its
// enumerator from its Mark until it leaves the list (a claim keeps the mark's; fix 1, R332; M1 B3 Task 3b, R335/R336).
bool BoardHoldsOn();
// The mark's kind ONCE for a board request on `overlapped` that the frame step completed as failed (the failure text's
// mark, read by rp_board_ui_hooks.cpp's S and W hooks): kDownload for a download failure, kNoWorld for a vote-totals
// board (M1 U16b-1, R358), kNone when there is no mark; removed when taken and at the next successful claim on that
// overlapped.
board_fail::FailKind BoardFailedTake(uint32_t overlapped);
// A reset of the claimed hold on `overlapped` (a later task's game hook): removed with NO completion and nothing
// written into guest memory; one line "boards: hold @<overlapped> dropped (reset) after <ms> ms" when one was found.
// M1 B3 Task 5 (R341): true when a hold was found (the reset hook's "board ui: reset drop" line is written only then).
bool BoardDropHold(uint32_t overlapped);
// M1 B3 Task 5 (R323, R341): the calling thread's number as the stand-in's thread lines print it (rp_live.cpp
// ThreadNumber: the OS thread id on Windows); the board hooks' "board ui: <hook> thread 0x<n>" lines.
uint32_t CurrentThreadNumber();

// Completions and rollback (rp_async.h Delivered), called by rpo_rollback_runtime.cpp on the frame step's thread: at every
// live frame head of a fight under rollback, before OnFrame; after a savestate load (the requests that read pending again
// are completed again, one log line each); and when no rollback runs.
void RollbackHead(uint32_t tick);
void RollbackLoaded(uint32_t cut_tick);
void RollbackOff();

}  // namespace doa4::rp::live

// The retail online proof's asynchronous answers completed later (Task 5 round 4, build rp5e, ruling R53). No SDK: the
// host test (tests/host/rp_async_host_test.cpp) builds rp_async.cpp alone; rp_live.cpp keeps a Queue under its mutex.
//
// The property: a request the game starts with XMsgStartIORequest(Ex) and the stand-in answers is reported pending by
// the start call (the SDK marks the overlapped X_ERROR_IO_PENDING and returns it) and is completed by the stand-in's
// frame step (rp::OnFrame, the main thread, before the game's frame function) at a later frame, never inside the call
// and never before the frame after it; the answer (its checked reads and writes of guest memory) runs at completion.
// Between the call and the completion the game sees what a console shows: a request still pending.
//
// Timing (two skippable built-in names, rp_answers.h): async_later given: completion is deferred; skipped: the SDK
// completes inside the call, as build rp5d did (the hook members stay empty). async_short given: kShortDelay frames;
// skipped: kLongDelay frames (about what a network takes). A request made at frame c with delay d is due at the first
// frame step whose frame f has f - c >= max(d, 1) (unsigned, so a frame counter that wraps keeps the rule).
//
// Edges (each a decision, rp_live.cpp follows them):
//   - a second request on an overlapped that is still pending replaces the pending one: the older is dropped, never
//     completed (the reference supersedes it the same way, fork: src/xenia/kernel/kernel_state.cc:1262-1267);
//   - a cancel (XMsgCancelIORequest) of a pending request removes it and completes it now with X_ERROR_CANCELLED and
//     HRESULT_FROM_WIN32 of it, length 0 (fork: kernel_state.cc:1337-1353, xam_msg.cc:87-105); a cancel of anything
//     else takes the SDK's own path;
//   - round 3a (review F3): a request the frame step has taken is running until the frame step finishes it (Finish).
//     A cancel of a running request marks it, and its finish completes it as cancelled, once (the reference marks a
//     running request cancelled the same way, kernel_state.cc:1355-1356, but its cancel can also wait for it; this one
//     does not wait). A second request on the overlapped of a running one supersedes it: the running one is never
//     completed (the reference compares the request id at completion the same way, kernel_state.cc:1313-1325). Only
//     the frame step's thread calls TakeDue and Finish, and it finishes every request it took before it takes again;
//   - real online Task 14 (R83 (a)): a HELD request (held = a client ticket, rpo_live.h) is completed by the frame step
//     once, through Finish, with what its answer decides at completion (rpo_live.h FinishGameCreate / FinishSearch): the
//     server's success, or kRefused (X_E_FAIL, the value the proof gives a refused request) for any other reply, a failed
//     ticket or no reply by held_until_ms; a held request never asks again (rpo_live.h MayAskAgain is false for it), so
//     it never reaches Retry;
//   - round 3a (review F4): a message buffer shorter than the request its answer reads is not copied (CopySize's need);
//   - more than kMaxPending requests pending: the newest is refused, completed at once with X_E_FAIL (the code the
//     reference gives a message it cannot serve, fork: src/xenia/kernel/xam/apps/xlivebase_app.cc:363-370), and logged;
//   - the request's message buffer is copied at the call (at most kMaxCopy bytes), as the reference copies it
//     (fork: src/xenia/kernel/xam/app_manager.cc:63-78); everything it points to is read at completion through the
//     checks of rounds 3 and 4, and a failed check completes the request with the answer's own error and writes nothing;
//   - a request still pending when the game quits is never completed (the frame step stops; nothing is freed).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace doa4::rp::async {

inline constexpr uint32_t kShortDelay = 2;   // async_short: one whole game frame sees the request pending
inline constexpr uint32_t kLongDelay = 30;   // skip async_short: half a second at 60 frames a second
inline constexpr size_t kMaxPending = 8;     // requests pending at once
inline constexpr uint32_t kMaxCopy = 0x400;  // bytes of a message buffer copied at the call

inline constexpr uint32_t kPending = 997;                   // X_ERROR_IO_PENDING
inline constexpr uint32_t kCancelled = 0x4C7;               // X_ERROR_CANCELLED
inline constexpr uint32_t kCancelledExtended = 0x800704C7;  // HRESULT_FROM_WIN32(X_ERROR_CANCELLED)
inline constexpr uint32_t kRefused = 0x80004005;            // X_E_FAIL

struct Timing {
  bool later = false;  // completion deferred (async_later given)
  uint32_t delay = 0;  // frames (with later)
  bool operator==(const Timing&) const = default;
};
Timing TimingFor(bool skip_later, bool skip_short);

// True when a request made at `call_frame` with `delay` is due at the frame step of `frame`.
bool Due(uint32_t call_frame, uint32_t delay, uint32_t frame);

// The bytes of the message buffer copied at the call: `length` when the buffer is non-zero, 1 <= length <= kMaxCopy
// and (round 3a, review F4) length >= `need`, the bytes of the request the answer reads (0 for an answer that reads
// none); otherwise nothing is copied (no value) and the answer is given buffer 0, which its checks refuse. So no answer
// reads past the copy: a length shorter than the answer's request is refused, never padded.
std::optional<uint32_t> CopySize(uint32_t buffer, uint32_t length, uint32_t need);

struct Request {
  uint32_t overlapped = 0, app = 0, message = 0;
  uint32_t buffer = 0;  // the guest's own buffer (for the log)
  uint32_t copy = 0;    // the guest address of the copy (0: none)
  uint32_t length = 0;
  uint32_t call_frame = 0, delay = 0;
  uint32_t retries = 0;  // round 3b (m4): times its answer asked again (Retry)
  // Real-online M1 Task 11 (appended last, so every existing initialiser keeps its meaning): a held request waits for
  // the server's reply under the client ticket `held` (0: not held) and is due once that ticket is ready or the clock
  // (NowMs) reaches `held_until_ms`, never by its call frame and delay (see TakeDue).
  uint32_t held = 0;
  uint32_t held_until_ms = 0;
  bool operator==(const Request&) const = default;
};

// Real-online M1 Task 11: the game thread's monotonic clock, std::chrono::steady_clock milliseconds since process start
// (an anchor taken at static initialisation), as uint32_t. It wraps after about 49 days, so every comparison on it is by
// unsigned difference: a limit `until` is reached when int32_t(now_ms - until) >= 0. No limit in the M1 plan counts
// frames.
uint32_t NowMs();

// Task 7 round 3b (review m4 of the first half, ledger ruling R96; R84's caller rule): an answer whose store read met a
// miss (a file another process held past the store's budget) asks again at a later frame step before it tells the game
// "not found": the frame step puts the running request back as pending, due kRetryDelay frame later, at most
// kMaxRetries times (then the answer is given with what was read).
inline constexpr uint32_t kMaxRetries = 3;
inline constexpr uint32_t kRetryDelay = 1;
enum class Retried {
  kRequeued,    // pending again (its retries one more, its call frame the frame given, its delay kRetryDelay); the
                // copy stays with it
  kCancelled,   // a cancel came while it ran: removed; complete the overlapped as cancelled
  kSuperseded,  // a newer request on the overlapped took its place (or a declined start): complete nothing; Task 11/14:
                // also a HELD request, which then stays running and is completed by its Finish, once (the frame step
                // never asks again for a held request: rpo_live.h MayAskAgain)
};

// Round 3a (review F3): a request is pending from Add until the frame step takes it (TakeDue), then running until the
// frame step calls Finish for it, after its answer has run. At most one request per overlapped is in the queue.
enum class Added {
  kTaken,       // added
  kReplaced,    // a request on the same overlapped was pending: dropped and handed back in `*dropped` (never completed;
                // its copy is the caller's to free)
  kSuperseded,  // a request on the same overlapped was running: it stays with the frame step, whose Finish for it then
                // says kSuperseded (never completed; the frame step frees its copy); `*dropped` is not set
  kRefused,     // kMaxPending requests were in the queue (pending or running) and none on this overlapped: not added
};
enum class Finished {
  kComplete,    // complete the overlapped with the answer's result
  kCancelled,   // a cancel came while it ran: complete the overlapped as cancelled
  kSuperseded,  // a newer request on the overlapped took its place while it ran (or it was finished already):
                // complete nothing
};
enum class Cancelled {
  kNone,     // nothing on that overlapped: not the queue's
  kRemoved,  // it was pending: removed and handed back in `*removed`; the caller completes it as cancelled now
  kRunning,  // it is running: marked, and its Finish says kCancelled (the frame step completes it, once)
};

// Task 7 round 3b (review M-b of round 3a, ledger ruling R94): a message the stand-in does not answer, started on an
// overlapped that still has an answered request in the queue, supersedes that request as an answered start does (the
// SDK then completes the overlapped with the newer message's result at once; the older answer must never write it
// again; the reference supersedes any request on the overlapped, fork: src/xenia/kernel/kernel_state.cc:1262-1267).
enum class Superseded {
  kNone,     // nothing on that overlapped
  kDropped,  // it was pending: removed and handed back in `*dropped` (never completed; its copy is the caller's to free)
  kRunning,  // it was running: removed, so its Finish says kSuperseded (never completed; the frame step frees its copy)
};

// Task 7 round 3b (review M-a of round 3a, R94): whether the stand-in's cancel hook settles a cancel itself (true: the
// export returns at once) or hands it to the SDK's own cancel (false), which, when the game asks to wait and the
// overlapped has an event, waits on that event; the SDK's path completes nothing (sdk-rp xam_msg.cpp,
// XMsgCancelIORequest_entry). kNone: false (not the queue's). kRemoved: true (completed as cancelled by the hook, before
// it returns). kRunning: false, so a cancel that asks to wait returns only once the frame step's completion has written
// the overlapped and set its event (it completes the request as cancelled, Finish's kCancelled); true only on the
// thread that completes it (`on_completing_thread`), which would otherwise wait on itself.
bool CancelSettledHere(Cancelled c, bool on_completing_thread);

class Queue {
 public:
  // Adds `r` (see Added). A request on an overlapped that already has one in the queue is never refused.
  Added Add(const Request& r, std::optional<Request>* dropped);
  // A start on `overlapped` that the stand-in does not take (see Superseded).
  Superseded Supersede(uint32_t overlapped, std::optional<Request>* dropped);
  // Every pending request due at `frame`, in the order they were added, now running; a running one is not taken again.
  // An unheld request (held 0) is due by its call frame and delay (Due) and ignores `now_ms` and `ready`. Task 11: a
  // held request is due when `ready(held)` is true or `now_ms` has reached its held_until_ms (by unsigned difference,
  // see NowMs), never by its frame; with no `ready` given, only at held_until_ms. When `held_until` is provided, a
  // non-zero return refreshes `held_until_ms` before checking the limit (and before pushing to the returned vector so
  // Finish still matches). The frame step passes NowMs(); there is no form without the clock (ruling R65).
  std::vector<Request> TakeDue(uint32_t frame, uint32_t now_ms, const std::function<bool(uint32_t ticket)>& ready = {},
                               const std::function<uint32_t(uint32_t ticket)>& held_until = {});
  // The frame step is done with `r` (taken by TakeDue): what to do with its overlapped. It leaves the queue.
  Finished Finish(const Request& r);
  // In place of Finish, for a running `r` whose answer asks again at `frame` (see Retried). Task 11: a held request is
  // refused: Retry says kSuperseded and leaves the queue as it was (still running, any cancel mark kept), so it is
  // never requeued and its Finish completes it, once.
  Retried Retry(const Request& r, uint32_t frame);
  // XMsgCancelIORequest on `overlapped` (see Cancelled).
  Cancelled Cancel(uint32_t overlapped, std::optional<Request>* removed);
  size_t Size() const { return q_.size(); }  // pending and running
  size_t Running() const;
  bool Has(uint32_t overlapped) const;  // a request on it, pending or running

 private:
  struct Entry {
    Request r;
    bool running = false, cancelled = false;
  };
  std::vector<Entry> q_;
};

// What the overlapped is completed with: result, extended error, length.
struct Completion {
  uint32_t result = 0, extended = 0, length = 0;
  bool operator==(const Completion&) const = default;
};
// An answer's result, completed with the values the SDK's immediate completion uses for it (KernelState::
// CompleteOverlappedImmediate: extended error = result; length 0 on success, 0xFFFFFFFF otherwise), so the deferred and
// the inline routes differ in timing only.
Completion CompletionFor(uint32_t result);
// A cancelled request (fork: kernel_state.cc:1350-1351).
Completion CancelledCompletion();

// Completions and rollback (DOA ONLINE lobbies). The frame step completes a request after the savestate of that tick was
// made, so a rollback to that tick or one before it, back to the request's start, puts the overlapped back to pending,
// and the queue has forgotten the request: the game then waits for it for good (a player who joins during a fight makes
// the host start a stats write and its flush). So the completions of the last ticks are kept, each under the tick of the
// frame head before it, and those a load undid are given once more, without running the answer again.
// NOT thread-safe: the caller locks.
class Delivered {
 public:
  struct Entry {
    uint32_t tick = 0, app = 0, message = 0, overlapped = 0;
    Completion c;
    bool operator==(const Entry&) const = default;
  };
  // A live frame head of a fight under rollback: what is completed from now on belongs to `tick`.
  void Head(uint32_t tick);
  // No rollback any more: nothing is kept.
  void Off();
  // The overlapped was completed (as cancelled too).
  void Note(uint32_t app, uint32_t message, uint32_t overlapped, const Completion& c);
  // The savestate of `cut_tick` was loaded: the first completion of each overlapped given under it or later, the oldest
  // first; they are forgotten. The caller completes those that read pending again and notes them again.
  std::vector<Entry> Undone(uint32_t cut_tick);

  static constexpr uint32_t kKeepTicks = 128;  // far more than a load can reach back
  static constexpr size_t kMaxKept = 64;

 private:
  bool on_ = false;
  uint32_t tick_ = 0;
  std::vector<Entry> done_;
};

}  // namespace doa4::rp::async

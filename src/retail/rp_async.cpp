// The retail online proof's asynchronous answers completed later (rp_async.h). Standard library only: the host test
// builds this file alone.
#include "rp_async.h"

#include <algorithm>
#include <chrono>

namespace doa4::rp::async {

namespace {
std::chrono::steady_clock::time_point Anchor() {
  static const std::chrono::steady_clock::time_point anchor = std::chrono::steady_clock::now();
  return anchor;
}
[[maybe_unused]] const std::chrono::steady_clock::time_point g_anchor_at_start = Anchor();  // static initialisation
}  // namespace

uint32_t NowMs() {
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - Anchor());
  return uint32_t(uint64_t(ms.count()));
}

Timing TimingFor(bool skip_later, bool skip_short) {
  if (skip_later) return Timing{false, 0};
  return Timing{true, skip_short ? kLongDelay : kShortDelay};
}

bool Due(uint32_t call_frame, uint32_t delay, uint32_t frame) {
  return uint32_t(frame - call_frame) >= std::max<uint32_t>(delay, 1);
}

std::optional<uint32_t> CopySize(uint32_t buffer, uint32_t length, uint32_t need) {
  if (buffer == 0 || length == 0 || length > kMaxCopy || length < need) return std::nullopt;
  return length;
}

Added Queue::Add(const Request& r, std::optional<Request>* dropped) {
  const auto same = std::find_if(q_.begin(), q_.end(), [&](const Entry& p) { return p.r.overlapped == r.overlapped; });
  if (same != q_.end()) {
    const bool running = same->running;
    if (!running && dropped) *dropped = same->r;
    q_.erase(same);
    q_.push_back(Entry{r});
    return running ? Added::kSuperseded : Added::kReplaced;
  }
  if (q_.size() >= kMaxPending) return Added::kRefused;
  q_.push_back(Entry{r});
  return Added::kTaken;
}

Superseded Queue::Supersede(uint32_t overlapped, std::optional<Request>* dropped) {
  const auto it = std::find_if(q_.begin(), q_.end(), [&](const Entry& p) { return p.r.overlapped == overlapped; });
  if (it == q_.end()) return Superseded::kNone;
  const bool running = it->running;
  if (!running && dropped) *dropped = it->r;
  q_.erase(it);  // a running one is then not found by its Finish: kSuperseded
  return running ? Superseded::kRunning : Superseded::kDropped;
}

bool CancelSettledHere(Cancelled c, bool on_completing_thread) {
  if (c == Cancelled::kRemoved) return true;
  if (c == Cancelled::kRunning) return on_completing_thread;
  return false;
}

std::vector<Request> Queue::TakeDue(uint32_t frame, uint32_t now_ms, const std::function<bool(uint32_t)>& ready,
                                    const std::function<uint32_t(uint32_t)>& held_until) {
  std::vector<Request> due;
  for (Entry& e : q_) {
    if (e.running) continue;
    if (e.r.held != 0) {  // Task 11: the ticket or the clock, never the frame
      if (held_until) {
        const uint32_t u = held_until(e.r.held);
        if (u != 0) e.r.held_until_ms = u;
      }
      const bool at_limit = int32_t(now_ms - e.r.held_until_ms) >= 0;
      if (!at_limit && !(ready && ready(e.r.held))) continue;
    } else if (!Due(e.r.call_frame, e.r.delay, frame)) {
      continue;
    }
    e.running = true;
    due.push_back(e.r);
  }
  return due;
}

Finished Queue::Finish(const Request& r) {
  // At most one request per overlapped is in the queue, and a running one is the frame step's: the running entry on
  // r's overlapped equal to r is r itself; anything else there (a newer pending request) superseded it.
  const auto it = std::find_if(q_.begin(), q_.end(), [&](const Entry& p) { return p.running && p.r == r; });
  if (it == q_.end()) return Finished::kSuperseded;
  const bool cancelled = it->cancelled;
  q_.erase(it);
  return cancelled ? Finished::kCancelled : Finished::kComplete;
}

Retried Queue::Retry(const Request& r, uint32_t frame) {
  // as Finish finds it: the running entry equal to r is r itself; anything else there superseded it
  const auto it = std::find_if(q_.begin(), q_.end(), [&](const Entry& p) { return p.running && p.r == r; });
  if (it == q_.end()) return Retried::kSuperseded;
  if (it->r.held != 0) return Retried::kSuperseded;  // Task 11: refused, the queue untouched; its Finish completes it
  if (it->cancelled) {
    q_.erase(it);
    return Retried::kCancelled;
  }
  it->r.retries += 1;
  it->r.call_frame = frame;
  it->r.delay = kRetryDelay;
  it->running = false;
  return Retried::kRequeued;
}

Cancelled Queue::Cancel(uint32_t overlapped, std::optional<Request>* removed) {
  const auto it = std::find_if(q_.begin(), q_.end(), [&](const Entry& p) { return p.r.overlapped == overlapped; });
  if (it == q_.end()) return Cancelled::kNone;
  if (it->running) {
    it->cancelled = true;
    return Cancelled::kRunning;
  }
  if (removed) *removed = it->r;
  q_.erase(it);
  return Cancelled::kRemoved;
}

size_t Queue::Running() const {
  return size_t(std::count_if(q_.begin(), q_.end(), [](const Entry& e) { return e.running; }));
}

bool Queue::Has(uint32_t overlapped) const {
  return std::any_of(q_.begin(), q_.end(), [&](const Entry& e) { return e.r.overlapped == overlapped; });
}

void Delivered::Head(uint32_t tick) {
  on_ = true;
  tick_ = tick;
  std::erase_if(done_, [&](const Entry& e) { return e.tick + kKeepTicks < tick; });
}

void Delivered::Off() {
  on_ = false;
  done_.clear();
}

void Delivered::Note(uint32_t app, uint32_t message, uint32_t overlapped, const Completion& c) {
  if (!on_) return;
  if (done_.size() >= kMaxKept) done_.erase(done_.begin());
  done_.push_back({tick_, app, message, overlapped, c});
}

std::vector<Delivered::Entry> Delivered::Undone(uint32_t cut_tick) {
  std::vector<Entry> undone;
  if (!on_) return undone;
  for (const Entry& e : done_) {
    if (e.tick < cut_tick) continue;
    // the request that was pending at the cut is the first one completed after it
    if (std::none_of(undone.begin(), undone.end(), [&](const Entry& u) { return u.overlapped == e.overlapped; })) {
      undone.push_back(e);
    }
  }
  std::erase_if(done_, [&](const Entry& e) { return e.tick >= cut_tick; });
  tick_ = cut_tick;
  return undone;
}

Completion CompletionFor(uint32_t result) { return Completion{result, result, result == 0 ? 0u : 0xFFFFFFFFu}; }

Completion CancelledCompletion() { return Completion{kCancelled, kCancelledExtended, 0}; }

}  // namespace doa4::rp::async

// The F1 input delay rules (rpo_delay.h). Standard library only.
#include "rpo_delay.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

namespace doa4::rpo::delay {

namespace {

constexpr uint32_t kNoLastDelay = ~uint32_t(0);
std::atomic<uint32_t> g_last_delay{kNoLastDelay};  // kNoLastDelay = none; written on a guest thread, read on the UI thread

// An F1 marker prints "mark N", a legal fighter marker "fighter N (wish W)", any other value in decimal (wish=, own=,
// words=, sent=).
std::string Value(uint32_t value) {
  if (std::optional<int> n = Unmark(value)) return "mark " + std::to_string(*n);
  if (std::optional<FighterMarked> f = UnmarkFighter(value))
    return "fighter " + std::to_string(f->frames) + " (wish " + std::to_string(f->wish) + ")";
  return std::to_string(value);
}

// Either tag in the high half, legal or not (LeadPlan::marked).
bool Tagged(uint32_t value) { return (value & kMarkTagMask) == kMarkTag || IsFighterTagged(value); }

std::string Setting(std::optional<int> manual) {
  return manual ? "manual " + std::to_string(*manual) : std::string("auto");
}

const char* SourceText(Source source) {
  switch (source) {
    case Source::kHostSelf:
      return "host";
    case Source::kOwnMarker:
      return "own";
    case Source::kWord:
      return "word";
    case Source::kAuto:
      return "auto";
    case Source::kFighters:
      return "fighters";
    case Source::kGame:
      return "game";
    case Source::kNone:
      break;
  }
  return "none";
}

}  // namespace

uint32_t Mark(int frames) { return kMarkTag | static_cast<uint32_t>(frames); }

std::optional<int> Unmark(uint32_t value) {
  if ((value & kMarkTagMask) != kMarkTag) return std::nullopt;
  const uint32_t low = value & ~kMarkTagMask;
  if (low < static_cast<uint32_t>(kMarkLowest) || low > static_cast<uint32_t>(kMaxFrames)) return std::nullopt;
  return std::clamp<int>(static_cast<int>(low), kMinFrames, kMaxFrames);  // an older F1 build's 1 plays as 2 (R5c-5)
}

std::optional<int> ManualFrames(bool automatic, int32_t frames) {
  if (automatic) return std::nullopt;
  return std::clamp<int>(frames, kMinFrames, kMaxFrames);
}

std::optional<uint32_t> ReadyWish(bool online, bool room_host, std::optional<int> manual, uint32_t wish) {
  if (!online || !manual) return std::nullopt;
  if (room_host) return Mark(*manual);
  if (wish == 0) return std::nullopt;  // "not ready": the game's value stays (DV2)
  return FighterMark(*manual, wish);
}

uint32_t WordCount(uint32_t participants) {
  if (participants <= 1) return 0;
  return std::min(participants - 1, kMaxWords);
}

std::optional<uint32_t> LargestPing(uint32_t participants, std::span<const uint64_t> ids,
                                    const std::function<std::optional<uint32_t>(uint64_t)>& number_of,
                                    const std::function<std::optional<uint32_t>(uint32_t)>& ping_of) {
  const std::size_t n = std::min<std::size_t>(participants, ids.size());
  if (n < 2) return std::nullopt;
  std::vector<uint32_t> numbers;
  for (std::size_t i = 1; i < n; ++i) {
    if (ids[i] == 0) return std::nullopt;
    const std::optional<uint32_t> number = number_of(ids[i]);
    if (!number) return std::nullopt;
    numbers.push_back(*number);
  }
  uint32_t largest = 0;
  for (const uint32_t number : numbers) {
    const std::optional<uint32_t> ms = ping_of(number);
    if (!ms) return std::nullopt;
    largest = std::max(largest, *ms);
  }
  return largest;
}

LeadPlan PlanLead(const LeadIn& in) {
  LeadPlan plan;
  if (!in.online) return plan;
  // marked: either tag, legal or not; the first F1-marked word; whether a fighter tag is anywhere (step 5)
  bool fighter_tagged = IsFighterTagged(in.own);
  if (Tagged(in.own)) ++plan.marked;
  std::optional<int> first_word;
  int first_index = 0;
  for (std::size_t i = 0; i < in.words.size(); ++i) {
    if (Tagged(in.words[i])) ++plan.marked;
    if (IsFighterTagged(in.words[i])) fighter_tagged = true;
    const std::optional<int> n = Unmark(in.words[i]);
    if (n && !first_word) {
      first_word = n;
      first_index = static_cast<int>(i) + 1;
    }
  }
  // 2. F1, unchanged
  if (in.room_host_me && in.manual) {
    plan.frames = in.manual;
    plan.source = Source::kHostSelf;
    return plan;
  }
  if (const std::optional<int> own_mark = Unmark(in.own)) {
    plan.frames = own_mark;
    plan.source = Source::kOwnMarker;
    return plan;
  }
  if (first_word) {
    plan.frames = first_word;
    plan.source = Source::kWord;
    plan.word = first_index;
    return plan;
  }
  if (in.auto_pick) {
    // 3. every participant on Manual below A: the highest. The lead's own number is its setting (a room host reaching
    // here is on Auto); a word's is its legal fighter marker's frames; anything else is Auto.
    std::optional<int> highest;
    bool all_below = in.manual && *in.manual < *in.auto_pick;
    if (all_below) highest = in.manual;
    for (std::size_t i = 0; all_below && i < in.words.size(); ++i) {
      const std::optional<FighterMarked> f = UnmarkFighter(in.words[i]);
      if (!f || f->frames >= *in.auto_pick) {
        all_below = false;
        break;
      }
      highest = std::max(*highest, f->frames);
    }
    if (all_below) {
      plan.frames = highest;
      plan.source = Source::kFighters;
      return plan;
    }
    // 4. A
    plan.frames = in.auto_pick;
    plan.source = Source::kAuto;
    return plan;
  }
  // 5. A unknown: a fighter marker must not reach the game's unsigned max; the hook decodes it
  if (fighter_tagged) plan.source = Source::kGame;
  return plan;
}

uint32_t RestoreAfter(uint32_t saved, uint32_t written, uint32_t now) { return now == written ? saved : now; }

std::string LastMatchText(uint32_t frames) {
  return "Last match: delay " + std::to_string(frames) + (frames == 1 ? " frame" : " frames");
}

std::string ReadyLine(bool room_host, std::optional<int> manual, uint32_t saved, std::optional<uint32_t> sent) {
  return std::string("[doa4][F1] ready: host=") + (room_host ? "yes" : "no") + " setting=" + Setting(manual) +
         " wish=" + Value(saved) + " sent=" + (sent ? Value(*sent) : std::string("left"));
}

std::string LeadLine(const LeadIn& in, const LeadPlan& plan) {
  std::string list;
  for (std::size_t i = 0; i < in.words.size(); ++i) {
    if (i != 0) list += ',';
    list += Value(in.words[i]);
  }
  if (list.empty()) list = "-";
  std::string source = SourceText(plan.source);
  if (plan.source == Source::kWord) source += " " + std::to_string(plan.word);
  const std::string tail = plan.frames                     ? std::to_string(*plan.frames)
                           : plan.source == Source::kGame ? std::string("game")
                                                          : std::string("left");
  return std::string("[doa4][F1] lead: host=") + (in.room_host_me ? "yes" : "no") + " setting=" + Setting(in.manual) +
         " own=" + Value(in.own) + " words=" + list + " marked=" + std::to_string(plan.marked) +
         " auto=" + (in.auto_pick ? std::to_string(*in.auto_pick) : std::string("none")) + " source=" + source +
         " -> " + tail;
}

std::string ModeBitLine() { return "[doa4][F1] lead: mode bit set, left"; }

std::string StartLine(bool lead, uint32_t delay) {
  return std::string("[doa4][F1] start: role=") + (lead ? "lead" : "joiner") + " delay=" + std::to_string(delay);
}

std::string AlertLine(uint32_t delay) {
  return "[doa4][F1] ALERT: match delay " + std::to_string(delay) + " is outside 0-10";
}

bool DelayInRange(uint32_t delay) { return delay <= 10; }

int PickAutoDelay(bool fight_scene, bool all_rollback, int room_auto_delay, int rb_auto_delay) {
  return (fight_scene && all_rollback) ? rb_auto_delay : room_auto_delay;
}

void NoteMatchDelay(uint32_t frames) { g_last_delay.store(frames, std::memory_order_relaxed); }

std::optional<uint32_t> LastMatchDelay() {
  const uint32_t v = g_last_delay.load(std::memory_order_relaxed);
  if (v == kNoLastDelay) return std::nullopt;
  return v;
}

}  // namespace doa4::rpo::delay

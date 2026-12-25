#include "rpo_rollback.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace doa4::rpo::rb_core {

bool InputsEqualForRollback(const InputBytes& a, const InputBytes& b) {
  return std::memcmp(a.data(), b.data(), 4) == 0;
}

std::array<uint8_t, kRbCapBytes> PackRbCap(uint8_t window) {
  const uint8_t w = window > kMaxWindow ? kMaxWindow : window;
  return {kRbCapMagic0, kRbCapMagic1, kRbCapTag, kRbCapVersion, w, 0u, 0u, 0u};
}

bool IsRbCapPacket(std::span<const uint8_t> d) {
  return d.size() >= 3 && d[0] == kRbCapMagic0 && d[1] == kRbCapMagic1 && d[2] == kRbCapTag;
}

std::optional<uint8_t> ParseRbCap(std::span<const uint8_t> d) {
  if (d.size() < kRbCapBytes || d.size() >= 21) return std::nullopt;
  if (!IsRbCapPacket(d)) return std::nullopt;
  if (d[3] != kRbCapVersion) return std::nullopt;
  if (d[4] > kMaxWindow) return std::nullopt;
  return d[4];
}

int ComputeFramePaceUs(uint32_t local_tick, uint32_t min_remote_max_frame, uint32_t delay,
                       std::optional<uint32_t> max_rtt_ms, float* ema_ahead) {
  if (min_remote_max_frame == 0 || ema_ahead == nullptr) return 0;
  if (!max_rtt_ms.has_value()) return 16667;
  const double est_remote_tick = static_cast<double>(min_remote_max_frame) - static_cast<double>(delay);
  const double one_way_frames = static_cast<double>(*max_rtt_ms) / 33.3333333333;
  const float raw_ahead = static_cast<float>(static_cast<double>(local_tick) - est_remote_tick - one_way_frames);
  const float smoothed = 0.85f * (*ema_ahead) + 0.15f * raw_ahead;
  *ema_ahead = smoothed;
  // The deadband (-0.75f, +0.60f) holds 16,667 us (60 Hz), so that peers that are about level neither speed up nor
  // brake. Catch-up starts at -0.75f, gentle braking at +0.60f. Both peers can still do the same thing at once: see the
  // header.
  if (smoothed <= -0.75f) return 16000;
  if (smoothed < 0.60f) return 16667;
  const int extra = std::clamp(static_cast<int>(std::lround((static_cast<double>(smoothed) - 0.60) * 550.0)), 0, 1500);
  return 16667 + extra;
}

int64_t AdvancePaceDeadlineUs(int64_t now_us, int target_us, int64_t* next_deadline_us) {
  if (next_deadline_us == nullptr) return 0;
  if (target_us <= 0) {
    *next_deadline_us = 0;
    return 0;
  }
  if (*next_deadline_us <= 0) {
    *next_deadline_us = now_us;
    return 0;
  }
  int64_t deadline = *next_deadline_us + static_cast<int64_t>(target_us);
  const int64_t max_catchup = (target_us > 16667) ? 0 : 16667;
  const int64_t floor_deadline = now_us - max_catchup;
  if (deadline < floor_deadline) deadline = floor_deadline;
  if (deadline > now_us + 25000) deadline = now_us + 25000;
  *next_deadline_us = deadline;
  return deadline > now_us ? (deadline - now_us) : 0;
}

SendSpan LocalSendSpan(uint32_t next_tick, uint32_t match_delay, uint32_t lead, uint32_t sent_max_tick) {
  return {std::max(next_tick + match_delay, sent_max_tick + 1u), next_tick + std::max(match_delay, lead)};
}

void SentInputs::Note(uint64_t match_id, uint32_t tick, const InputBytes& bytes) {
  if (match_id != match_id_) {
    match_id_ = match_id;
    max_tick_ = 0;
    slots_ = {};
  }
  max_tick_ = std::max(max_tick_, tick);
  slots_[tick % kTicks] = {true, tick, bytes};
}

const InputBytes* SentInputs::Find(uint64_t match_id, uint32_t tick) const {
  const Slot& s = slots_[tick % kTicks];
  return match_id == match_id_ && s.sent && s.tick == tick ? &s.bytes : nullptr;
}

InputBytes SentInputs::Keep(uint64_t match_id, uint32_t tick, const InputBytes& stored) const {
  const InputBytes* sent = Find(match_id, tick);
  return sent ? *sent : stored;
}

const InputBytes* SentInputs::AnswerAfterEnd(uint64_t match_id, uint32_t tick, uint32_t end_tick) const {
  return tick <= end_tick ? Find(match_id, tick) : nullptr;
}

void SentInputs::GiveTo(RollbackEngine& eng, uint64_t match_id, uint32_t next_tick) const {
  if (match_id != match_id_ || eng.LocalSentMaxTick() >= max_tick_) return;
  for (uint32_t t = next_tick; t <= max_tick_; ++t) {
    if (const InputBytes* sent = Find(match_id, t)) eng.RecordLocalInput(t, *sent);
  }
}

int64_t ProactiveResendCooldownUs(uint32_t max_rtt_ms) {
  return std::max<int64_t>(60000, static_cast<int64_t>(max_rtt_ms) * 1250);
}

uint32_t ProactiveResendMinAgeTicks(uint32_t max_rtt_ms, uint32_t delay, bool is_gap) {
  if (is_gap) return 2u;
  const uint32_t one_way_ticks = (max_rtt_ms + 33u) / 33u;
  const uint32_t above_delay = one_way_ticks > delay ? (one_way_ticks - delay) : 0u;
  return std::max<uint32_t>(one_way_ticks + 4u, above_delay + 5u);
}

std::string MeterLine(uint64_t match_id, uint32_t delay, uint8_t window, const MeterDelta& d, float ahead_ema,
                      int pace_us) {
  char buf[256];
  std::snprintf(buf, sizeof buf,
                "rb-meter match=%016llx delay=%u win=%u rb=%llu max_d=%u resim=%llu hit=%llu miss=%llu wstall=%llu "
                "ahead=%.2f pace_us=%d",
                static_cast<unsigned long long>(match_id), delay, static_cast<unsigned>(window),
                static_cast<unsigned long long>(d.rollbacks), d.max_depth,
                static_cast<unsigned long long>(d.resim_frames), static_cast<unsigned long long>(d.pred_hits),
                static_cast<unsigned long long>(d.pred_misses), static_cast<unsigned long long>(d.window_stalls),
                static_cast<double>(ahead_ema), pace_us);
  return std::string(buf);
}

std::string SummaryLine(const MatchSummary& s) {
  const double load_avg = s.rollbacks ? (s.load_us_sum / static_cast<double>(s.rollbacks)) : 0.0;
  const double resim_avg_ms = s.rollbacks ? (s.resim_us_sum / static_cast<double>(s.rollbacks) / 1000.0) : 0.0;
  const double resim_max_ms = s.resim_us_max / 1000.0;
  char buf[320];
  std::snprintf(buf, sizeof buf,
                "rb-summary match=%016llx ticks=%u rollbacks=%llu max_depth=%u resim_frames=%llu pred_hits=%llu "
                "pred_misses=%llu window_stalls=%llu load_refused=%llu load_avg_us=%.1f load_max_us=%.1f "
                "resim_avg_ms=%.2f resim_max_ms=%.2f proactive_resends=%llu",
                static_cast<unsigned long long>(s.match_id), s.ticks, static_cast<unsigned long long>(s.rollbacks),
                s.max_depth, static_cast<unsigned long long>(s.resim_frames),
                static_cast<unsigned long long>(s.pred_hits), static_cast<unsigned long long>(s.pred_misses),
                static_cast<unsigned long long>(s.window_stalls), static_cast<unsigned long long>(s.load_refused),
                load_avg, s.load_us_max, resim_avg_ms, resim_max_ms,
                static_cast<unsigned long long>(s.proactive_resends));
  return std::string(buf);
}

void RollbackEngine::Reset() {
  active_ = false;
  match_id_ = 0;
  ResetMatchState();
}

void RollbackEngine::ResetMatchState() {
  member_count_ = 0;
  local_index_ = 0;
  delay_ = 1;
  window_ = 0;
  for (auto& p : participants_) p = Participant{};
  confirmed_tick_ = 0;
  local_sent_max_tick_ = 0;
  has_mispred_ = false;
  earliest_mispred_tick_ = 0;
  resim_active_ = false;
  resim_next_tick_ = 0;
  resim_target_tick_ = 0;
  resim_first_frame_ = false;
  has_last_saved_cut_ = false;
  last_saved_cut_key_ = -1;
  round_fallback_ = false;
  load_held_ = false;
  load_refused_us_ = 0;
  summary_ = MatchSummary{};
  meter_ = MeterDelta{};
}

std::optional<MatchSummary> RollbackEngine::SyncMatch(uint64_t match_id, uint32_t state, uint32_t member_count,
                                                      const uint64_t xuids[kMaxParticipants], uint32_t local_index,
                                                      uint32_t delay, uint8_t window) {
  std::optional<MatchSummary> finished;
  const bool valid_match = (state == 3u && match_id != 0u && member_count >= 2u && member_count <= kMaxParticipants &&
                            local_index < member_count);
  if (!valid_match) {
    if (active_) {
      if (summary_.ticks > 0 || summary_.rollbacks > 0) finished = summary_;
      active_ = false;
      match_id_ = 0;
      ResetMatchState();
    }
    return finished;
  }

  const uint8_t clamped_win = window > kMaxWindow ? kMaxWindow : window;
  if (!active_ || match_id != match_id_) {
    if (active_ && (summary_.ticks > 0 || summary_.rollbacks > 0)) finished = summary_;
    ResetMatchState();
    ++epoch_;
    if (epoch_ == 0) epoch_ = 1;
    active_ = true;
    match_id_ = match_id;
    member_count_ = member_count;
    local_index_ = local_index;
    for (uint32_t i = 0; i < member_count_; ++i) participants_[i].xuid = xuids[i];
    summary_.match_id = match_id;
    // Mirror DOA4 match_InitPeerMask (0x8242BA90): for delay >= 2, ticks 1..delay-1 are pre-confirmed neutral
    // (0x830C5584[1..delay-1] = 0x0F, ring bytes = 0); peers' first transmitted packet is frame = 0 + delay.
    // For delay == 0 or 1, no ticks are pre-confirmed.
    if (delay >= 2u) {
      const uint32_t pre_max = std::min<uint32_t>(delay - 1u, kHistoryTicks - 1u);
      for (uint32_t t = 1; t <= pre_max; ++t) {
        for (uint32_t i = 0; i < member_count_; ++i) {
          Slot& s = participants_[i].ring[t & kHistoryMask];
          s.has_real = true;
          s.real_tick = t;
          s.real_bytes = InputBytes{};
        }
      }
      confirmed_tick_ = pre_max;
    }
  }
  delay_ = delay;
  window_ = clamped_win;
  return finished;
}

int RollbackEngine::FindParticipant(uint64_t xuid) const {
  if (xuid == 0) return -1;
  for (uint32_t i = 0; i < member_count_; ++i) {
    if (participants_[i].xuid == xuid) return static_cast<int>(i);
  }
  return -1;
}

bool RollbackEngine::HasRealInput(uint32_t participant_index, uint32_t tick) const {
  if (!active_ || participant_index >= member_count_) return false;
  const Slot& s = participants_[participant_index].ring[tick & kHistoryMask];
  return s.has_real && s.real_tick == tick;
}

bool RollbackEngine::HasAllRemoteReal(uint32_t tick) const {
  if (!active_ || member_count_ < 2) return false;
  for (uint32_t i = 0; i < member_count_; ++i) {
    if (i == local_index_) continue;
    const Slot& s = participants_[i].ring[tick & kHistoryMask];
    if (!s.has_real || s.real_tick != tick) return false;
  }
  return true;
}

bool RollbackEngine::GetRealInput(uint32_t participant_index, uint32_t tick, InputBytes* out) const {
  if (!active_ || participant_index >= member_count_ || out == nullptr) return false;
  const Slot& s = participants_[participant_index].ring[tick & kHistoryMask];
  if (!s.has_real || s.real_tick != tick) return false;
  *out = s.real_bytes;
  return true;
}

void RollbackEngine::RecordLocalInput(uint32_t tick, const InputBytes& bytes) {
  if (!active_ || local_index_ >= member_count_) return;
  Participant& me = participants_[local_index_];
  Slot& s = me.ring[tick & kHistoryMask];
  s.has_real = true;
  s.real_tick = tick;
  s.real_bytes = bytes;
  if (tick > local_sent_max_tick_) local_sent_max_tick_ = tick;
  AdvanceConfirmedTick();
}

bool RollbackEngine::GetLocalInput(uint32_t tick, InputBytes* out) const {
  if (!active_ || local_index_ >= member_count_ || out == nullptr) return false;
  const Slot& s = participants_[local_index_].ring[tick & kHistoryMask];
  if (!s.has_real || s.real_tick != tick) return false;
  *out = s.real_bytes;
  return true;
}

void RollbackEngine::OnRemoteInput(uint64_t match_id, uint64_t sender_xuid, uint32_t tick, const InputBytes& bytes) {
  if (!active_ || match_id != match_id_) return;
  const int idx = FindParticipant(sender_xuid);
  if (idx < 0 || static_cast<uint32_t>(idx) == local_index_) return;

  Participant& p = participants_[static_cast<size_t>(idx)];
  if (tick > p.max_remote_frame) p.max_remote_frame = tick;

  Slot& s = p.ring[tick & kHistoryMask];
  if (s.has_real && s.real_tick >= tick) return;  // already received, or a packet so late that its slot holds a newer tick
  s.has_real = true;
  s.real_tick = tick;
  s.real_bytes = bytes;

  if (!p.has_last_confirmed || tick >= p.last_confirmed_tick) {
    p.has_last_confirmed = true;
    p.last_confirmed_tick = tick;
    p.last_confirmed_bytes = bytes;
  }

  if (s.has_used && s.used_tick == tick && s.used_predicted) {
    s.used_predicted = false;
    if (InputsEqualForRollback(s.used_bytes, bytes)) {
      ++summary_.pred_hits;
      ++meter_.pred_hits;
    } else {
      ++summary_.pred_misses;
      ++meter_.pred_misses;
      if (!round_fallback_ && (!has_mispred_ || tick < earliest_mispred_tick_)) {
        has_mispred_ = true;
        earliest_mispred_tick_ = tick;
      }
    }
  }
  AdvanceConfirmedTick();
}

void RollbackEngine::AdvanceConfirmedTick() {
  if (!active_ || member_count_ < 2) return;
  for (;;) {
    const uint32_t next = confirmed_tick_ + 1;
    bool all_have = true;
    for (uint32_t i = 0; i < member_count_; ++i) {
      const Slot& s = participants_[i].ring[next & kHistoryMask];
      if (!s.has_real || s.real_tick != next) {
        all_have = false;
        break;
      }
    }
    if (!all_have) break;
    confirmed_tick_ = next;
  }
}

std::optional<RollbackPlan> RollbackEngine::CheckRollback(uint32_t current_tick) const {
  if (!active_ || !has_mispred_) return std::nullopt;
  if (earliest_mispred_tick_ == 0 || earliest_mispred_tick_ > current_tick) return std::nullopt;
  RollbackPlan plan;
  plan.load_cut_tick = earliest_mispred_tick_ - 1;
  plan.first_resim_tick = earliest_mispred_tick_;
  plan.target_tick = current_tick;
  plan.depth = current_tick - earliest_mispred_tick_ + 1;
  return plan;
}

void RollbackEngine::BeginResim(const RollbackPlan& plan) {
  load_held_ = false;
  has_mispred_ = false;
  earliest_mispred_tick_ = 0;
  resim_active_ = true;
  resim_next_tick_ = plan.first_resim_tick;
  resim_target_tick_ = plan.target_tick;
  resim_first_frame_ = true;

  // Invalidate recorded `used` markers for ticks >= first_resim_tick so re-sim repopulates them cleanly.
  for (uint32_t i = 0; i < member_count_; ++i) {
    for (uint32_t t = plan.first_resim_tick; t <= plan.target_tick; ++t) {
      Slot& s = participants_[i].ring[t & kHistoryMask];
      if (s.has_used && s.used_tick == t) {
        s.has_used = false;
        s.used_predicted = false;
      }
    }
  }

  // The load restored the savestate at load_cut_tick (which is already in the savestate ring).
  NoteCutSaved(MakeCutKey(epoch_, plan.load_cut_tick));

  ++summary_.rollbacks;
  if (plan.depth > summary_.max_depth) summary_.max_depth = plan.depth;
  ++meter_.rollbacks;
  if (plan.depth > meter_.max_depth) meter_.max_depth = plan.depth;
}

void RollbackEngine::CompleteResimTick() {
  if (!resim_active_) return;
  ++summary_.resim_frames;
  ++meter_.resim_frames;
  if (resim_next_tick_ >= resim_target_tick_) {
    resim_active_ = false;
    resim_first_frame_ = false;
  } else {
    ++resim_next_tick_;
  }
}

void RollbackEngine::AbortResim() {
  resim_active_ = false;
  resim_first_frame_ = false;
}

bool RollbackEngine::HasPredictedBefore(uint32_t tick) const {
  if (!active_ || member_count_ < 2 || tick <= confirmed_tick_ + 1u) return false;
  const uint32_t end_t = tick - 1u;
  const uint32_t start_t =
      (end_t - confirmed_tick_ > kHistoryTicks) ? (end_t - kHistoryTicks + 1u) : (confirmed_tick_ + 1u);
  for (uint32_t t = start_t; t <= end_t; ++t) {
    for (uint32_t i = 0; i < member_count_; ++i) {
      if (i == local_index_) continue;
      const Slot& s = participants_[i].ring[t & kHistoryMask];
      if (s.has_used && s.used_tick == t && s.used_predicted && (!s.has_real || s.real_tick != t)) {
        return true;
      }
    }
  }
  return false;
}

StepDecision RollbackEngine::PrepareTickInputs(uint32_t tick, bool allow_predict,
                                               std::array<InputBytes, kMaxParticipants>& out_inputs,
                                               bool* out_used_prediction) {
  if (out_used_prediction) *out_used_prediction = false;
  if (!active_ || member_count_ < 2) return StepDecision::kWaitLockstep;
  if (load_held_) return StepDecision::kWaitWindow;

  bool all_real = true;
  for (uint32_t i = 0; i < member_count_; ++i) {
    if (i == local_index_) continue;
    const Slot& s = participants_[i].ring[tick & kHistoryMask];
    if (!s.has_real || s.real_tick != tick) {
      all_real = false;
      break;
    }
  }

  // If a misprediction was just detected (e.g. during DrainCarrierInputsLocked in OnMatchStepPre),
  // AdvanceConfirmedTick() may have moved confirmed_tick_ past earliest_mispred_tick_. Stall ONLY when
  // advancing `tick` would push rollback depth past `window_` (tick - earliest_mispred_tick_ + 1 > window_),
  // avoiding unnecessary frame stalls for shallow (depth <= window_) mispredictions while guaranteeing depth <= window_.
  if (!resim_active_ && !round_fallback_ && has_mispred_ && window_ > 0 && tick >= earliest_mispred_tick_ &&
      (tick - earliest_mispred_tick_) >= window_) {
    ++summary_.window_stalls;
    ++meter_.window_stalls;
    return StepDecision::kWaitWindow;
  }

  // Never advance beyond confirmed_tick_ + window_ while an earlier predicted tick is still unconfirmed,
  // even when `tick` itself already arrived out-of-order (`all_real == true`). Otherwise rollback depth
  // exceeds `window_` and evicts `confirmed_tick_` from the 20-frame savestate ring.
  if (!resim_active_ && !round_fallback_ && window_ > 0 && tick > confirmed_tick_ &&
      (tick - confirmed_tick_) > window_) {
    if (HasPredictedBefore(tick)) {
      ++summary_.window_stalls;
      ++meter_.window_stalls;
      return StepDecision::kWaitWindow;
    }
    if (!all_real && allow_predict) {
      ++summary_.window_stalls;
      ++meter_.window_stalls;
      return StepDecision::kWaitLockstep;
    }
  }

  if (!all_real) {
    if (!allow_predict || window_ == 0) return StepDecision::kWaitLockstep;
  }

  bool used_pred = false;
  for (uint32_t i = 0; i < member_count_; ++i) {
    Participant& p = participants_[i];
    Slot& s = p.ring[tick & kHistoryMask];
    if (s.has_real && s.real_tick == tick) {
      out_inputs[i] = s.real_bytes;
      s.has_used = true;
      s.used_tick = tick;
      s.used_bytes = s.real_bytes;
      s.used_predicted = false;
    } else if (i == local_index_) {
      // Early startup ticks (tick <= delay) before first local send carry neutral bytes.
      out_inputs[i] = InputBytes{};
      s.has_used = true;
      s.used_tick = tick;
      s.used_bytes = out_inputs[i];
      s.used_predicted = false;
    } else {
      // Predict from the latest confirmed real input for this remote participant (or neutral if none yet).
      const InputBytes pred = p.has_last_confirmed ? p.last_confirmed_bytes : InputBytes{};
      out_inputs[i] = pred;
      s.has_used = true;
      s.used_tick = tick;
      s.used_bytes = pred;
      s.used_predicted = true;
      used_pred = true;
    }
  }

  if (out_used_prediction) *out_used_prediction = used_pred;
  return used_pred ? StepDecision::kAdvancePredicted : StepDecision::kAdvanceReal;
}

uint32_t RollbackEngine::MinRemoteMaxFrame() const {
  if (!active_ || member_count_ < 2) return 0;
  uint32_t min_f = UINT32_MAX;
  for (uint32_t i = 0; i < member_count_; ++i) {
    if (i == local_index_) continue;
    if (participants_[i].max_remote_frame < min_f) min_f = participants_[i].max_remote_frame;
  }
  return min_f == UINT32_MAX ? 0u : min_f;
}

void RollbackEngine::ClearPredictedMarkers() {
  for (uint32_t i = 0; i < member_count_; ++i) {
    for (Slot& s : participants_[i].ring) {
      s.used_predicted = false;
    }
  }
}

LoadRefusal RollbackEngine::NoteLoadRefused(int64_t now_us, bool can_retry) {
  if (!load_held_) {
    load_refused_us_ = now_us;
    ++summary_.load_refused;
  }
  load_held_ = can_retry && now_us - load_refused_us_ < kLoadRetryLimitUs;
  if (load_held_) return LoadRefusal::kRetry;
  round_fallback_ = true;
  has_mispred_ = false;
  earliest_mispred_tick_ = 0;
  AbortResim();
  ClearPredictedMarkers();
  return LoadRefusal::kGaveUp;
}

void RollbackEngine::ClearRoundFallback() {
  // Called whenever the fight state turns to "round", which a rolled-back knockout does too. Without a fallback there is
  // nothing stale to drop: the markers and the pending misprediction belong to live predictions, and losing them loses
  // the rollback that corrects them.
  if (!round_fallback_) return;
  round_fallback_ = false;
  has_mispred_ = false;
  earliest_mispred_tick_ = 0;
  ClearPredictedMarkers();
}

bool RollbackEngine::NeedsProactiveResend(uint32_t current_tick, uint32_t min_age_ticks, int64_t now_us,
                                          int64_t cooldown_us, uint32_t* out_participant_idx, uint32_t* out_tick,
                                          uint32_t stall_min_age_ticks) {
  if (!active_ || member_count_ < 2 || current_tick <= confirmed_tick_) return false;
  const uint32_t first_unconfirmed = confirmed_tick_ + 1u;
  if (current_tick < first_unconfirmed + min_age_ticks) return false;
  const uint32_t effective_stall_age = stall_min_age_ticks > min_age_ticks ? stall_min_age_ticks : min_age_ticks;
  for (uint32_t i = 0; i < member_count_; ++i) {
    if (i == local_index_) continue;
    Participant& p = participants_[i];
    // Find earliest missing tick in [first_unconfirmed .. current_tick - min_age_ticks] for this participant.
    const uint32_t max_req = current_tick - min_age_ticks;
    for (uint32_t t = first_unconfirmed; t <= max_req; ++t) {
      const Slot& s = p.ring[t & kHistoryMask];
      if (s.has_real && s.real_tick == t) continue;
      // Distinguish confirmed out-of-order packet loss (a newer frame > t already arrived) from a trailing-head
      // peer stall (no frame > t yet), requiring the longer stall age for the latter to avoid futile resend storms.
      const bool is_gap = p.max_remote_frame > t;
      const uint32_t req_age = is_gap ? min_age_ticks : effective_stall_age;
      if (current_tick < t + req_age) break;
      if (p.last_resend_tick == t && p.last_resend_us > 0 && (now_us - p.last_resend_us) < cooldown_us) {
        break;  // already requested this participant's earliest missing tick recently
      }
      p.last_resend_tick = t;
      p.last_resend_us = now_us;
      ++summary_.proactive_resends;
      if (out_participant_idx) *out_participant_idx = i;
      if (out_tick) *out_tick = t;
      return true;
    }
  }
  return false;
}

void RollbackEngine::NoteLoadTimingUs(double us) {
  summary_.load_us_sum += us;
  if (us > summary_.load_us_max) summary_.load_us_max = us;
}

void RollbackEngine::NoteResimTimingUs(double us) {
  summary_.resim_us_sum += us;
  if (us > summary_.resim_us_max) summary_.resim_us_max = us;
}

void RollbackEngine::NoteTickAdvanced(uint32_t tick) {
  if (tick > summary_.ticks) summary_.ticks = tick;
}

MeterDelta RollbackEngine::TakeMeterDelta() {
  const MeterDelta out = meter_;
  meter_ = MeterDelta{};
  return out;
}

}  // namespace doa4::rpo::rb_core

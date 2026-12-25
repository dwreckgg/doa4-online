// Pure Max Ping policy, session record codec, pre-join probe planner, and ping-refusal copy.
#include "rpo_max_ping.h"

#include <algorithm>
#include <string_view>

namespace doa4::rpo {
namespace {

int IndexOfMaxPing(uint16_t ms) {
  for (size_t i = 0; i < kAllowedMaxPings.size(); ++i) {
    if (kAllowedMaxPings[i] == ms) return static_cast<int>(i);
  }
  return -1;
}

uint16_t MedianRtt(std::vector<uint16_t> samples) {
  std::sort(samples.begin(), samples.end());
  return samples[(samples.size() - 1) / 2];
}

std::optional<uint16_t> ParseCanonicalUint16(std::string_view s) {
  if (s.empty() || s.size() > 5) return std::nullopt;
  if (s.size() > 1 && s[0] == '0') return std::nullopt;
  uint32_t v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return std::nullopt;
    v = v * 10u + static_cast<uint32_t>(c - '0');
  }
  if (v > 0xFFFFu) return std::nullopt;
  return static_cast<uint16_t>(v);
}

}  // namespace

bool IsAllowedMaxPing(uint16_t ms) { return IndexOfMaxPing(ms) >= 0; }

uint16_t SanitizeMaxPing(int32_t raw) {
  if (raw < 0 || raw > 0xFFFF) return 0;
  const uint16_t candidate = static_cast<uint16_t>(raw);
  return IsAllowedMaxPing(candidate) ? candidate : 0;
}

uint16_t StepMaxPing(uint16_t cur, int delta) {
  int idx = IndexOfMaxPing(cur);
  if (idx < 0) idx = 0;
  const int n = static_cast<int>(kAllowedMaxPings.size());
  const int step = delta % n;
  const int next = (idx + step + n) % n;
  return kAllowedMaxPings[static_cast<size_t>(next)];
}

std::string FormatMaxPingLabel(uint16_t ms) {
  const uint16_t sanitized = SanitizeMaxPing(ms);
  if (sanitized == 0) return "Off";
  return std::to_string(sanitized) + " ms";
}

std::string FormatAlpha152Label(bool enabled) { return enabled ? "Yes" : "No"; }

uint16_t ReadRecordMaxPing(const rp::meet::Record& rec) {
  const auto it = rec.find(kRecordKeyMaxPing);
  if (it == rec.end()) return 0;
  const std::optional<uint16_t> parsed = ParseCanonicalUint16(it->second);
  if (!parsed || !IsAllowedMaxPing(*parsed)) return 0;
  return *parsed;
}

void WriteRecordMaxPing(rp::meet::Record* rec, uint16_t ms) {
  if (!rec) return;
  const uint16_t sanitized = SanitizeMaxPing(ms);
  if (sanitized == 0) {
    rec->erase(kRecordKeyMaxPing);
    return;
  }
  (*rec)[kRecordKeyMaxPing] = std::to_string(sanitized);
}

bool ReadRecordAlpha152(const rp::meet::Record& rec) {
  const auto it = rec.find(kRecordKeyAlpha152);
  return it != rec.end() && it->second == "1";
}

void WriteRecordAlpha152(rp::meet::Record* rec, bool enabled) {
  if (!rec) return;
  if (!enabled) {
    rec->erase(kRecordKeyAlpha152);
    return;
  }
  (*rec)[kRecordKeyAlpha152] = "1";
}

void PreJoinProbePlanner::Start(uint32_t now_ms) {
  active_ = true;
  start_ms_ = now_ms;
  sent_count_ = 0;
  send_times_.fill(0);
  direct_replied_.fill(false);
  relay_replied_.fill(false);
  direct_rtts_.clear();
  relay_rtts_.clear();
  result_ = PreJoinProbeResult{};
}

void PreJoinProbePlanner::Reset() {
  active_ = false;
  start_ms_ = 0;
  sent_count_ = 0;
  send_times_.fill(0);
  direct_replied_.fill(false);
  relay_replied_.fill(false);
  direct_rtts_.clear();
  relay_rtts_.clear();
  result_ = PreJoinProbeResult{};
}

std::optional<uint32_t> PreJoinProbePlanner::TakeDueProbe(uint32_t now_ms) {
  if (!active_ || result_.done) return std::nullopt;
  if (Evaluate(now_ms).done) return std::nullopt;
  if (sent_count_ >= kMaxProbes) return std::nullopt;
  const uint32_t elapsed = now_ms - start_ms_;
  const uint32_t due_at = static_cast<uint32_t>(sent_count_) * kProbeSpacingMs;
  if (elapsed < due_at) return std::nullopt;
  const uint32_t probe_id = static_cast<uint32_t>(sent_count_);
  send_times_[sent_count_] = now_ms;
  ++sent_count_;
  return probe_id;
}

PreJoinProbeResult PreJoinProbePlanner::OnDirectReply(uint32_t probe_id, uint32_t now_ms) {
  return RecordReply(probe_id, now_ms, direct_replied_, direct_rtts_);
}

PreJoinProbeResult PreJoinProbePlanner::OnRelayReply(uint32_t probe_id, uint32_t now_ms) {
  return RecordReply(probe_id, now_ms, relay_replied_, relay_rtts_);
}

PreJoinProbeResult PreJoinProbePlanner::Tick(uint32_t now_ms) { return Evaluate(now_ms); }

PreJoinProbeResult PreJoinProbePlanner::RecordReply(uint32_t probe_id, uint32_t now_ms,
                                                    std::array<bool, kMaxProbes>& seen,
                                                    std::vector<uint16_t>& rtts) {
  if (!active_ || result_.done) return result_;
  if (uint32_t(now_ms - start_ms_) >= kTimeoutMs) return Evaluate(now_ms);
  if (probe_id >= sent_count_ || seen[probe_id]) return Evaluate(now_ms);
  seen[probe_id] = true;
  const uint32_t raw_rtt = now_ms - send_times_[probe_id];
  const uint16_t rtt_ms = static_cast<uint16_t>(std::min<uint32_t>(raw_rtt, kInvalidRttMs - 1u));
  rtts.push_back(rtt_ms);
  return Evaluate(now_ms);
}

PreJoinProbeResult PreJoinProbePlanner::Evaluate(uint32_t now_ms) {
  if (!active_) return PreJoinProbeResult{};
  if (result_.done) return result_;
  const uint32_t elapsed = now_ms - start_ms_;
  const bool direct_early = direct_rtts_.size() >= kEarlyFinishCount;
  // A lone direct answer waits for a second one: the direct path works, and the way over the server is slower.
  const bool relay_early =
      relay_rtts_.size() >= kEarlyFinishCount && elapsed >= kMinRelayWindowMs && direct_rtts_.size() != 1u;
  const bool timed_out = elapsed >= kTimeoutMs;
  if (!direct_early && !relay_early && !timed_out) return result_;

  result_.done = true;
  if (direct_rtts_.size() >= kMinQuorumCount) {
    result_.path = kPathDirect;
    result_.rtt_ms = MedianRtt(direct_rtts_);
  } else if (relay_rtts_.size() >= kMinQuorumCount) {
    result_.path = kPathRelay;
    result_.rtt_ms = MedianRtt(relay_rtts_);
  } else {
    result_.path = kPathNone;
    result_.rtt_ms = kInvalidRttMs;
  }
  return result_;
}

std::string FormatPingRefusalMessage(uint16_t measured_rtt_ms, uint16_t max_ping_ms) {
  if (measured_rtt_ms == PreJoinProbePlanner::kInvalidRttMs)
    return "Could not measure your ping to the host. This lobby has a ping limit, so please try again.";
  std::string msg = "Your connection speed doesn't meet the lobby criteria set by the host.";
  if (max_ping_ms > 0) {
    msg += "\n(Your ping: " + std::to_string(measured_rtt_ms) + " ms / Max: " + std::to_string(max_ping_ms) + " ms)";
  }
  return msg;
}

void CreateLobbyMaxPingMenuState::Open(int32_t initial_raw_ms) {
  const uint16_t sanitized = SanitizeMaxPing(initial_raw_ms);
  open_ = true;
  row_16_focused_ = false;
  row_17_focused_ = false;
  value_ms_ = sanitized;
  confirmed_ms_ = sanitized;
  alpha152_enabled_ = false;
  confirmed_alpha152_ = false;
}

void CreateLobbyMaxPingMenuState::Reset() {
  open_ = false;
  row_16_focused_ = false;
  row_17_focused_ = false;
  value_ms_ = confirmed_ms_;
  alpha152_enabled_ = confirmed_alpha152_;
}

CreateLobbyMaxPingStepResult CreateLobbyMaxPingMenuState::HandleInput(uint8_t native_focused_row, bool up, bool down,
                                                                      bool left, bool right, bool confirm_a,
                                                                      bool cancel_b) {
  CreateLobbyMaxPingStepResult res;
  if (!open_) return res;
  res.value_ms = value_ms_;
  res.alpha152_enabled = alpha152_enabled_;

  if (!row_16_focused_ && !row_17_focused_) {
    if (native_focused_row == kCreateFlagRowIndex && down) {
      row_16_focused_ = true;
      res.handled = true;
      res.entered_row_16 = true;
      res.sfx_id = kCreateFocusMoveSfxId;
    } else if (native_focused_row == kCreateConfirmRowIndex && up) {
      row_17_focused_ = true;
      res.handled = true;
      res.entered_row_17 = true;
      res.sfx_id = kCreateFocusMoveSfxId;
    }
    return res;
  }

  // Row 16 ("Max Ping") or Row 17 ("Alpha-152") currently holds focus; consume input so native rows stay parked.
  res.handled = true;
  if (row_16_focused_) {
    if (up) {
      row_16_focused_ = false;
      res.exited_to_flag = true;
      res.sfx_id = kCreateFocusMoveSfxId;
    } else if (down) {
      row_16_focused_ = false;
      row_17_focused_ = true;
      res.entered_row_17 = true;
      res.sfx_id = kCreateFocusMoveSfxId;
    } else if (left) {
      value_ms_ = StepMaxPing(value_ms_, -1);
      res.value_changed = true;
      res.sfx_id = kCreateMaxPingSfxId;
      res.value_ms = value_ms_;
    } else if (right || confirm_a) {
      value_ms_ = StepMaxPing(value_ms_, 1);
      res.value_changed = true;
      res.sfx_id = kCreateMaxPingSfxId;
      res.value_ms = value_ms_;
    } else if (cancel_b) {
      Cancel();
      res.cancelled = true;
      res.value_ms = value_ms_;
      res.alpha152_enabled = alpha152_enabled_;
    }
    return res;
  }

  // Row 17 ("Alpha-152").
  if (up) {
    row_17_focused_ = false;
    row_16_focused_ = true;
    res.entered_row_16 = true;
    res.sfx_id = kCreateFocusMoveSfxId;
  } else if (down) {
    row_17_focused_ = false;
    res.exited_to_create = true;
    res.sfx_id = kCreateFocusMoveSfxId;
  } else if (left || right || confirm_a) {
    alpha152_enabled_ = !alpha152_enabled_;
    res.alpha152_changed = true;
    res.sfx_id = kCreateMaxPingSfxId;
    res.alpha152_enabled = alpha152_enabled_;
  } else if (cancel_b) {
    Cancel();
    res.cancelled = true;
    res.value_ms = value_ms_;
    res.alpha152_enabled = alpha152_enabled_;
  }
  return res;
}

uint16_t CreateLobbyMaxPingMenuState::Confirm() {
  confirmed_ms_ = SanitizeMaxPing(value_ms_);
  value_ms_ = confirmed_ms_;
  confirmed_alpha152_ = alpha152_enabled_;
  open_ = false;
  row_16_focused_ = false;
  row_17_focused_ = false;
  return confirmed_ms_;
}

void CreateLobbyMaxPingMenuState::Cancel() {
  open_ = false;
  row_16_focused_ = false;
  row_17_focused_ = false;
  value_ms_ = confirmed_ms_;
  alpha152_enabled_ = confirmed_alpha152_;
}

std::vector<uint8_t> EncodeUtf16BeNullTerminated(std::string_view text, size_t max_chars) {
  std::vector<uint8_t> out;
  out.reserve((std::min(text.size(), max_chars) + 1u) * 2u);
  auto push_be16 = [&out](uint16_t unit) {
    out.push_back(static_cast<uint8_t>((unit >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(unit & 0xFFu));
  };

  size_t units = 0;
  size_t i = 0;
  while (i < text.size() && units < max_chars) {
    const uint8_t b0 = static_cast<uint8_t>(text[i]);
    uint32_t cp = 0xFFFDu;
    if (b0 < 0x80u) {
      cp = b0;
      ++i;
    } else if ((b0 & 0xE0u) == 0xC0u && i + 1u < text.size()) {
      const uint8_t b1 = static_cast<uint8_t>(text[i + 1u]);
      if ((b1 & 0xC0u) == 0x80u) {
        cp = ((static_cast<uint32_t>(b0 & 0x1Fu)) << 6) | static_cast<uint32_t>(b1 & 0x3Fu);
        if (cp < 0x80u) cp = 0xFFFDu;
        i += 2u;
      } else {
        ++i;
      }
    } else if ((b0 & 0xF0u) == 0xE0u && i + 2u < text.size()) {
      const uint8_t b1 = static_cast<uint8_t>(text[i + 1u]);
      const uint8_t b2 = static_cast<uint8_t>(text[i + 2u]);
      if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
        cp = ((static_cast<uint32_t>(b0 & 0x0Fu)) << 12) | (static_cast<uint32_t>(b1 & 0x3Fu) << 6) |
             static_cast<uint32_t>(b2 & 0x3Fu);
        if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) cp = 0xFFFDu;
        i += 3u;
      } else {
        ++i;
      }
    } else if ((b0 & 0xF8u) == 0xF0u && i + 3u < text.size()) {
      const uint8_t b1 = static_cast<uint8_t>(text[i + 1u]);
      const uint8_t b2 = static_cast<uint8_t>(text[i + 2u]);
      const uint8_t b3 = static_cast<uint8_t>(text[i + 3u]);
      if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
        cp = ((static_cast<uint32_t>(b0 & 0x07u)) << 18) | (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
             (static_cast<uint32_t>(b2 & 0x3Fu) << 6) | static_cast<uint32_t>(b3 & 0x3Fu);
        if (cp < 0x10000u || cp > 0x10FFFFu) cp = 0xFFFDu;
        i += 4u;
      } else {
        ++i;
      }
    } else {
      ++i;
    }

    if (cp <= 0xFFFFu) {
      push_be16(static_cast<uint16_t>(cp));
      ++units;
    } else {
      if (units + 2u > max_chars) break;
      const uint32_t adj = cp - 0x10000u;
      push_be16(static_cast<uint16_t>(0xD800u + (adj >> 10)));
      push_be16(static_cast<uint16_t>(0xDC00u + (adj & 0x3FFu)));
      units += 2u;
    }
  }

  push_be16(0u);
  return out;
}

std::vector<uint8_t> FormatPingRefusalUtf16Be(uint16_t measured_rtt_ms, uint16_t max_ping_ms, size_t max_chars) {
  return EncodeUtf16BeNullTerminated(FormatPingRefusalMessage(measured_rtt_ms, max_ping_ms), max_chars);
}

std::vector<uint8_t> FormatJoinRefusalUtf16Be(const JoinRefusal& refusal, size_t max_chars) {
  if (refusal.no_public_slot)
    return EncodeUtf16BeNullTerminated("No public slots are available in this lobby.", max_chars);
  if (refusal.lobby_full) return EncodeUtf16BeNullTerminated("This lobby is full.", max_chars);
  return FormatPingRefusalUtf16Be(refusal.measured_rtt_ms, refusal.max_ping_ms, max_chars);
}

bool ShouldSwapJoinRefusalDialog(bool online, uint32_t lr, uint32_t r3, uint32_t r4, uint32_t current_page) {
  if (!online) return false;
  if (lr != kLrApplyMessageToWidgets) return false;
  if (r3 != 1u || r4 != 20u) return false;
  return current_page == kJoinNoticePageAddr || current_page == kJoinSearchLostNoticePageAddr;
}

std::vector<uint8_t> QuickMatchResults(std::span<const uint8_t> results, const std::function<bool(uint64_t)>& invited,
                                       const std::function<bool(uint64_t)>& is_alpha152) {
  // XSESSION_INFO first (the sid leads it), then the open public slots at +0x44 and the open private ones at +0x48.
  const auto number = [](std::span<const uint8_t> be) {
    uint64_t v = 0;
    for (const uint8_t b : be) v = v << 8 | b;
    return v;
  };
  std::vector<uint8_t> open[2], full[2];  // [1]: Alpha-152 lobbies
  for (size_t at = 0; at + kSearchResultBytes <= results.size(); at += kSearchResultBytes) {
    const std::span<const uint8_t> e = results.subspan(at, kSearchResultBytes);
    const uint64_t sid = number(e.first(8));
    const bool enter =
        number(e.subspan(0x44, 4)) != 0 || (number(e.subspan(0x48, 4)) != 0 && invited && invited(sid));
    std::vector<uint8_t>& group = (enter ? open : full)[is_alpha152 && is_alpha152(sid) ? 1 : 0];
    group.insert(group.end(), e.begin(), e.end());
  }
  for (const auto& group : {open[0], open[1], full[0]})
    if (!group.empty()) return group;
  return full[1];
}

}  // namespace doa4::rpo

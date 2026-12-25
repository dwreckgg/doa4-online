// Pure Max Ping policy, session record codec, pre-join probe planner, and ping-refusal copy.
// Standard library + rp_meet.h only so host tests stay SDK-free and platform-independent.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "rp_meet.h"

namespace doa4::rpo {

inline constexpr std::array<uint16_t, 5> kAllowedMaxPings = {0, 50, 100, 150, 200};
inline constexpr const char* kRecordKeyMaxPing = "rpo_max_ping";
inline constexpr const char* kRecordKeyAlpha152 = "rpo_alpha152";

bool IsAllowedMaxPing(uint16_t ms);
uint16_t SanitizeMaxPing(int32_t raw);
uint16_t StepMaxPing(uint16_t cur, int delta);
std::string FormatMaxPingLabel(uint16_t ms);
std::string FormatAlpha152Label(bool enabled);

uint16_t ReadRecordMaxPing(const rp::meet::Record& rec);
void WriteRecordMaxPing(rp::meet::Record* rec, uint16_t ms);
bool ReadRecordAlpha152(const rp::meet::Record& rec);
void WriteRecordAlpha152(rp::meet::Record* rec, bool enabled);

struct PreJoinProbeResult {
  bool done = false;
  uint16_t rtt_ms = 0xFFFF;
  uint8_t path = 0;  // 0=none, 1=relay, 2=direct

  bool operator==(const PreJoinProbeResult&) const = default;
};

// Pure pre-join probe state machine: schedules up to 5 probes at 120 ms spacing
// (t = 0, 120, 240, 360, 480 ms), finishes early on >= 3 direct replies OR
// (>= 3 relay replies AND elapsed >= 360 ms AND not just one direct reply), hard timeout 1000 ms; selects direct
// lower-middle median if >= 2 direct replies (path = 2), else relay lower-middle median
// if >= 2 relay replies (path = 1), else {true, 0xFFFF, 0}.
//
// Timestamps use unsigned 32-bit difference (now_ms - start_ms_), matching Carrier::Impl::Now()
// and PathState; callers pass non-decreasing millisecond timestamps.
class PreJoinProbePlanner {
 public:
  static constexpr size_t kMaxProbes = 5;
  static constexpr uint32_t kProbeSpacingMs = 120;
  static constexpr uint32_t kMinRelayWindowMs = 360;
  static constexpr uint32_t kTimeoutMs = 1000;
  static constexpr size_t kEarlyFinishCount = 3;
  static constexpr size_t kMinQuorumCount = 2;
  static constexpr uint16_t kInvalidRttMs = 0xFFFF;
  static constexpr uint8_t kPathNone = 0;
  static constexpr uint8_t kPathRelay = 1;
  static constexpr uint8_t kPathDirect = 2;

  void Start(uint32_t now_ms);
  void Reset();

  bool active() const { return active_; }
  PreJoinProbeResult result() const { return result_; }
  size_t sent_count() const { return sent_count_; }
  size_t direct_count() const { return direct_rtts_.size(); }
  size_t relay_count() const { return relay_rtts_.size(); }

  std::optional<uint32_t> TakeDueProbe(uint32_t now_ms);
  PreJoinProbeResult OnDirectReply(uint32_t probe_id, uint32_t now_ms);
  PreJoinProbeResult OnRelayReply(uint32_t probe_id, uint32_t now_ms);
  PreJoinProbeResult Tick(uint32_t now_ms);

 private:
  PreJoinProbeResult Evaluate(uint32_t now_ms);
  PreJoinProbeResult RecordReply(uint32_t probe_id, uint32_t now_ms, std::array<bool, kMaxProbes>& seen,
                                 std::vector<uint16_t>& rtts);

  bool active_ = false;
  uint32_t start_ms_ = 0;
  size_t sent_count_ = 0;
  std::array<uint32_t, kMaxProbes> send_times_{};
  std::array<bool, kMaxProbes> direct_replied_{};
  std::array<bool, kMaxProbes> relay_replied_{};
  std::vector<uint16_t> direct_rtts_;
  std::vector<uint16_t> relay_rtts_;
  PreJoinProbeResult result_{};
};

std::string FormatPingRefusalMessage(uint16_t measured_rtt_ms, uint16_t max_ping_ms);

// Create Lobby ("UiRoomSettingsPage", 0x82E6FDE4) row-16 ("Max Ping") constants & verified dialog addresses.
inline constexpr uint32_t kCreateLobbyPageAddr = 0x82E6FDE4u;
inline constexpr uint32_t kJoinNoticePageAddr = 0x82E7462Cu;            // ui_NoticeDisconnectedShowMessageOnce
inline constexpr uint32_t kJoinSearchLostNoticePageAddr = 0x82E745F4u;  // ui_NoticeSearchLostRetryStep
inline constexpr uint32_t kLrApplyMessageToWidgets = 0x824A4484u;       // sub_824A43D8 -> bl sub_823B2578
inline constexpr uint16_t kCreateConfirmRowIndex = 0;
inline constexpr uint16_t kCreateFlagRowIndex = 15;
inline constexpr uint16_t kCreateMaxPingRowIndex = 16;
inline constexpr uint16_t kCreateAlpha152RowIndex = 17;
inline constexpr uint32_t kCreateMaxPingSfxId = 0xBCu;
inline constexpr uint32_t kCreateFocusMoveSfxId = 9u;
inline constexpr const char* kCreateMaxPingLabel = "Max Ping";
inline constexpr const char* kCreateMaxPingHelpText = "Set the maximum ping allowed to join this lobby.";
inline constexpr const char* kCreateAlpha152Label = "Alpha-152";
inline constexpr const char* kCreateAlpha152HelpText =
    "Allow Alpha-152 in character select (matches with her are unranked).";
inline constexpr const char* kCreateAlpha152FirstTimeNotice =
    "Matches in this lobby where Alpha-152 is picked are unranked and will not count for grade points or leaderboard "
    "stats.\nYou will still earn Zack Cash as normal.";

struct CreateLobbyMaxPingStepResult {
  bool handled = false;
  bool entered_row_16 = false;
  bool entered_row_17 = false;
  bool exited_to_flag = false;
  bool exited_to_create = false;
  bool value_changed = false;
  bool alpha152_changed = false;
  bool cancelled = false;
  uint32_t sfx_id = 0;
  uint16_t value_ms = 0;
  bool alpha152_enabled = false;

  bool operator==(const CreateLobbyMaxPingStepResult&) const = default;
};

// Pure state machine for the custom rows appended below row 15 ("Flag") in Create Lobby:
// row 16 ("Max Ping") and row 17 ("Alpha-152"). Navigation wraps 15 (Flag) <-> 16 (Max Ping) <->
// 17 (Alpha-152) <-> 0 (Create); Left/Right/A on row 16 cycle 0 <-> 50 <-> 100 <-> 150 <-> 200
// with SFX 0xBC; Left/Right/A on row 17 toggle No <-> Yes with SFX 0xBC; B cancels uncommitted
// changes. Open() always resets Alpha-152 to false ("No").
class CreateLobbyMaxPingMenuState {
 public:
  void Open(int32_t initial_raw_ms);
  void Reset();

  bool open() const { return open_; }
  bool row_16_focused() const { return row_16_focused_; }
  bool row_17_focused() const { return row_17_focused_; }
  uint16_t value_ms() const { return value_ms_; }
  uint16_t confirmed_ms() const { return confirmed_ms_; }
  std::string value_label() const { return FormatMaxPingLabel(value_ms_); }
  bool alpha152_enabled() const { return alpha152_enabled_; }
  bool confirmed_alpha152() const { return confirmed_alpha152_; }
  std::string alpha152_label() const { return FormatAlpha152Label(alpha152_enabled_); }

  CreateLobbyMaxPingStepResult HandleInput(uint8_t native_focused_row, bool up, bool down, bool left, bool right,
                                           bool confirm_a, bool cancel_b);
  uint16_t Confirm();
  void Cancel();

 private:
  bool open_ = false;
  bool row_16_focused_ = false;
  bool row_17_focused_ = false;
  uint16_t value_ms_ = 0;
  uint16_t confirmed_ms_ = 0;
  bool alpha152_enabled_ = false;
  bool confirmed_alpha152_ = false;
};

// Encodes UTF-8 text into null-terminated big-endian UTF-16 bytes (Xbox 360 guest layout).
// Truncates to at most max_chars UTF-16 code units without splitting a surrogate pair.
std::vector<uint8_t> EncodeUtf16BeNullTerminated(std::string_view text, size_t max_chars = 255);
std::vector<uint8_t> FormatPingRefusalUtf16Be(uint16_t measured_rtt_ms, uint16_t max_ping_ms, size_t max_chars = 255);

// A refused join the player is told the reason of: no public slot was free, no slot at all for a player with an
// invitation (it opens the private ones too), or the ping over the lobby's limit.
struct JoinRefusal {
  uint16_t measured_rtt_ms = 0xFFFF;
  uint16_t max_ping_ms = 0;
  bool no_public_slot = false;
  bool lobby_full = false;
  bool operator==(const JoinRefusal&) const = default;
};
std::vector<uint8_t> FormatJoinRefusalUtf16Be(const JoinRefusal& refusal, size_t max_chars = 255);

// Returns true iff a sub_823B2578 call is a DOA ONLINE join-failure dialog that may consume TakeJoinRefusal().
bool ShouldSwapJoinRefusalDialog(bool online, uint32_t lr, uint32_t r3, uint32_t r4, uint32_t current_page);

// Quick Match offers the first of the game's search results only. `results` is the game's own array (kSearchResultBytes
// each, big-endian) after its ping prune and its sort by ping; the answer is the entries to keep, in order. The first
// of these groups that has an entry: normal lobbies this player can enter, Alpha-152 lobbies (`is_alpha152`) this
// player can enter, full normal ones, full Alpha-152 ones; so it is empty for no results only. The open slots are the
// fields the game shows (and sorts by); a free private slot counts when `invited` says this player holds an
// invitation to that sid.
inline constexpr size_t kSearchResultBytes = 0x88;
std::vector<uint8_t> QuickMatchResults(std::span<const uint8_t> results, const std::function<bool(uint64_t)>& invited,
                                       const std::function<bool(uint64_t)>& is_alpha152 = {});

}  // namespace doa4::rpo

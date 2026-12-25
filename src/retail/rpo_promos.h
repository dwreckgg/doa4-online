// Pure host-testable server-promos state machine and helpers (cash scaling, clamped balance addition, UTF-8 to
// big-endian UTF-16 conversion, and Nikki shop promo decision logic). Zero SDK or guest-memory dependencies.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rpo_wire.h"

namespace doa4::rpo::promos {

inline constexpr uint64_t kMaxZackCash = 999999999ull;
inline constexpr uint32_t kAllLobbiesMask = 0x7FEu;  // bits 1..10
inline constexpr uint8_t kPromoStagePresent = 3u;

enum class ShopAction {
  kNone,
  kDeferStarter,
  kGrantLobby,
  kFreeFallbackPick,
  kSilentClaimAllOwned,
  kAvatarPresent,
};

struct ShopDecision {
  ShopAction action = ShopAction::kNone;
  std::string promo_id;
  uint8_t lobby_id = 0;
  std::string nikki_text;
};

// Scales an online Zack Cash earn delta by zack_cash_pct (defensively clamped to [100, 1000]).
// Returns 0 for base_delta <= 0; otherwise integer-floor(base_delta * pct / 100), clamped to kMaxZackCash.
uint32_t ScaleOnlineCash(int32_t base_delta, uint16_t zack_cash_pct);

// Adds `add` to `current` without unsigned wraparound, saturating / clamping at kMaxZackCash (999,999,999).
uint64_t AddZackCashClamped(uint64_t current, uint32_t add);

// Splits a multi-page login popup message on "\n\n", omitting empty segments.
// Returns a single-element vector for non-empty text without "\n\n", or an empty vector for empty text.
std::vector<std::string> SplitPopupPages(std::string_view text);

// Decodes UTF-8 into big-endian UTF-16 code units stored byte-swapped in host uint16_t values so raw
// std::memcpy(dst, vec.data(), vec.size() * sizeof(uint16_t)) writes UTF-16BE directly into Xbox 360 guest memory.
// Clamps to at most `max_chars` code units before the trailing NUL (0x0000), so returned size is in [1, max_chars + 1]
// and always ends with 0x0000. Invalid UTF-8 sequences and astral code points (> U+FFFF) are replaced with '?' (U+003F).
std::vector<uint16_t> Utf8ToUtf16Be(std::string_view utf8, size_t max_chars);

class PromoState {
 public:
  void ApplyServerPromos(const wire::Promos& msg);
  void Reset();

  uint16_t zack_cash_pct() const { return zack_cash_pct_; }

  std::optional<wire::PromoItem> NextPendingPopup() const;
  void MarkPopupClaimed(std::string_view id);

  ShopDecision DecideShopAction(uint32_t owned_lobby_mask) const;
  void MarkLobbyClaimed(std::string_view id);
  void MarkPresentClaimed(std::string_view id);

 private:
  struct ClaimKey {
    std::string id;
    uint8_t stage = 0;
  };
  bool IsClaimed(std::string_view id, uint8_t stage) const;
  void RecordClaimed(std::string_view id, uint8_t stage);

  uint16_t zack_cash_pct_ = wire::kMinZackCashPct;
  std::vector<wire::PromoItem> promos_;
  std::vector<ClaimKey> claimed_;
};

}  // namespace doa4::rpo::promos

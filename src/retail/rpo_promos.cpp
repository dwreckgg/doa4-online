#include "rpo_promos.h"

#include <algorithm>
#include <bit>

namespace doa4::rpo::promos {

namespace {

uint16_t ToBe16(uint16_t cu) {
  if constexpr (std::endian::native == std::endian::little) {
    return static_cast<uint16_t>((cu >> 8) | (cu << 8));
  } else {
    return cu;
  }
}

bool IsCont(uint8_t b) { return (b & 0xC0u) == 0x80u; }

}  // namespace

uint32_t ScaleOnlineCash(int32_t base_delta, uint16_t zack_cash_pct) {
  if (base_delta <= 0) {
    return 0u;
  }
  const uint16_t pct = std::clamp(zack_cash_pct, wire::kMinZackCashPct, wire::kMaxZackCashPct);
  const uint64_t scaled = (static_cast<uint64_t>(base_delta) * static_cast<uint64_t>(pct)) / 100ull;
  return static_cast<uint32_t>(std::min<uint64_t>(scaled, kMaxZackCash));
}

uint64_t AddZackCashClamped(uint64_t current, uint32_t add) {
  if (current >= kMaxZackCash) {
    return kMaxZackCash;
  }
  const uint64_t room = kMaxZackCash - current;
  if (static_cast<uint64_t>(add) >= room) {
    return kMaxZackCash;
  }
  return current + static_cast<uint64_t>(add);
}

std::vector<std::string> SplitPopupPages(std::string_view text) {
  std::vector<std::string> pages;
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t sep = text.find("\n\n", pos);
    const std::string_view part =
        (sep == std::string_view::npos) ? text.substr(pos) : text.substr(pos, sep - pos);
    if (!part.empty()) {
      pages.emplace_back(part);
    }
    if (sep == std::string_view::npos) {
      break;
    }
    pos = sep + 2;
  }
  return pages;
}

std::vector<uint16_t> Utf8ToUtf16Be(std::string_view utf8, size_t max_chars) {
  std::vector<uint16_t> out;
  out.reserve(std::min(utf8.size(), max_chars) + 1);

  constexpr uint16_t kFallback = static_cast<uint16_t>('?');
  size_t i = 0;
  while (i < utf8.size() && out.size() < max_chars) {
    const uint8_t b0 = static_cast<uint8_t>(utf8[i]);
    if (b0 < 0x80u) {
      out.push_back(ToBe16(static_cast<uint16_t>(b0)));
      ++i;
      continue;
    }

    if ((b0 & 0xE0u) == 0xC0u) {
      if (b0 >= 0xC2u && i + 1 < utf8.size()) {
        const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
        if (IsCont(b1)) {
          const uint32_t cp = (static_cast<uint32_t>(b0 & 0x1Fu) << 6) | static_cast<uint32_t>(b1 & 0x3Fu);
          out.push_back(ToBe16(static_cast<uint16_t>(cp)));
          i += 2;
          continue;
        }
      }
      out.push_back(ToBe16(kFallback));
      ++i;
      continue;
    }

    if ((b0 & 0xF0u) == 0xE0u) {
      if (i + 2 < utf8.size()) {
        const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
        const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
        if (IsCont(b1) && IsCont(b2)) {
          const uint32_t cp = (static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                              (static_cast<uint32_t>(b1 & 0x3Fu) << 6) | static_cast<uint32_t>(b2 & 0x3Fu);
          if (cp >= 0x0800u && !(cp >= 0xD800u && cp <= 0xDFFFu)) {
            out.push_back(ToBe16(static_cast<uint16_t>(cp)));
            i += 3;
            continue;
          }
        }
      }
      out.push_back(ToBe16(kFallback));
      ++i;
      continue;
    }

    if ((b0 & 0xF8u) == 0xF0u) {
      if (b0 <= 0xF4u && i + 3 < utf8.size()) {
        const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
        const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
        const uint8_t b3 = static_cast<uint8_t>(utf8[i + 3]);
        if (IsCont(b1) && IsCont(b2) && IsCont(b3)) {
          const uint32_t cp = (static_cast<uint32_t>(b0 & 0x07u) << 18) |
                              (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
                              (static_cast<uint32_t>(b2 & 0x3Fu) << 6) | static_cast<uint32_t>(b3 & 0x3Fu);
          if (cp >= 0x10000u && cp <= 0x10FFFFu) {
            // Valid astral code point outside BMP: replace cleanly with '?' so a single code unit is emitted.
            out.push_back(ToBe16(kFallback));
            i += 4;
            continue;
          }
        }
      }
      out.push_back(ToBe16(kFallback));
      ++i;
      continue;
    }

    // Invalid lead byte (0x80..0xBF or 0xF8..0xFF).
    out.push_back(ToBe16(kFallback));
    ++i;
  }

  out.push_back(0x0000u);
  return out;
}

bool PromoState::IsClaimed(std::string_view id, uint8_t stage) const {
  for (const ClaimKey& k : claimed_) {
    if (k.id == id && k.stage == stage) {
      return true;
    }
  }
  return false;
}

void PromoState::RecordClaimed(std::string_view id, uint8_t stage) {
  if (id.empty() || IsClaimed(id, stage)) {
    return;
  }
  claimed_.push_back(ClaimKey{std::string(id), stage});
}

void PromoState::ApplyServerPromos(const wire::Promos& msg) {
  zack_cash_pct_ = std::clamp(msg.zack_cash_pct, wire::kMinZackCashPct, wire::kMaxZackCashPct);
  promos_ = msg.items;
  for (wire::PromoItem& item : promos_) {
    if (IsClaimed(item.id, wire::kPromoStagePopup)) {
      item.flags = static_cast<uint8_t>(item.flags & ~wire::kPromoFlagPopupPending);
    }
    if (IsClaimed(item.id, wire::kPromoStageLobby)) {
      item.flags = static_cast<uint8_t>(item.flags & ~wire::kPromoFlagLobbyPending);
    }
    if (IsClaimed(item.id, kPromoStagePresent)) {
      item.flags = static_cast<uint8_t>(item.flags & ~wire::kPromoFlagPresentPending);
    }
  }
}

void PromoState::Reset() {
  zack_cash_pct_ = wire::kMinZackCashPct;
  promos_.clear();
  claimed_.clear();
}

std::optional<wire::PromoItem> PromoState::NextPendingPopup() const {
  for (const wire::PromoItem& item : promos_) {
    if ((item.flags & wire::kPromoFlagPopupPending) != 0u) {
      return item;
    }
  }
  return std::nullopt;
}

void PromoState::MarkPopupClaimed(std::string_view id) {
  RecordClaimed(id, wire::kPromoStagePopup);
  for (wire::PromoItem& item : promos_) {
    if (item.id == id) {
      item.flags = static_cast<uint8_t>(item.flags & ~wire::kPromoFlagPopupPending);
    }
  }
}

ShopDecision PromoState::DecideShopAction(uint32_t owned_lobby_mask) const {
  const wire::PromoItem* chosen = nullptr;
  for (const wire::PromoItem& item : promos_) {
    const bool lobby_pending = (item.flags & wire::kPromoFlagLobbyPending) != 0u;
    const bool popup_pending = (item.flags & wire::kPromoFlagPopupPending) != 0u;
    if (lobby_pending && !popup_pending && item.lobby_id >= 1u && item.lobby_id <= wire::kMaxLobbyId) {
      chosen = &item;
      break;
    }
  }
  if (chosen) {
    const uint32_t owned = owned_lobby_mask & kAllLobbiesMask;
    if (owned == 0u) {
      return ShopDecision{ShopAction::kDeferStarter, chosen->id, chosen->lobby_id, {}};
    }
    if ((owned & (1u << chosen->lobby_id)) == 0u) {
      return ShopDecision{ShopAction::kGrantLobby, chosen->id, chosen->lobby_id, chosen->nikki_grant_text};
    }
    if (owned == kAllLobbiesMask) {
      return ShopDecision{ShopAction::kSilentClaimAllOwned, chosen->id, chosen->lobby_id, {}};
    }
    if ((chosen->flags & wire::kPromoFlagLobbyFallbackPick) != 0u) {
      return ShopDecision{ShopAction::kFreeFallbackPick, chosen->id, chosen->lobby_id, chosen->nikki_pick_text};
    }
    return ShopDecision{ShopAction::kSilentClaimAllOwned, chosen->id, chosen->lobby_id, {}};
  }

  for (const wire::PromoItem& item : promos_) {
    const bool present_pending = (item.flags & wire::kPromoFlagPresentPending) != 0u;
    const bool popup_pending = (item.flags & wire::kPromoFlagPopupPending) != 0u;
    if (present_pending && !popup_pending) {
      const uint32_t owned = owned_lobby_mask & kAllLobbiesMask;
      if (owned == 0u) {
        return ShopDecision{ShopAction::kDeferStarter, item.id, 0u, {}};
      }
      return ShopDecision{ShopAction::kAvatarPresent, item.id, 0u, item.nikki_grant_text};
    }
  }
  return {};
}

void PromoState::MarkLobbyClaimed(std::string_view id) {
  RecordClaimed(id, wire::kPromoStageLobby);
  for (wire::PromoItem& item : promos_) {
    if (item.id == id) {
      item.flags = static_cast<uint8_t>(item.flags & ~wire::kPromoFlagLobbyPending);
    }
  }
}

void PromoState::MarkPresentClaimed(std::string_view id) {
  RecordClaimed(id, kPromoStagePresent);
  for (wire::PromoItem& item : promos_) {
    if (item.id == id) {
      item.flags = static_cast<uint8_t>(item.flags & ~wire::kPromoFlagPresentPending);
    }
  }
}

}  // namespace doa4::rpo::promos

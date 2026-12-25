// Host test for the pure server-promos state machine and helpers (src/retail/rpo_promos.h, rpo_promos.cpp).
// Built and run by run_rpo_promos_test.bat. Pure: no file, no socket, no thread, no SDK headers.

#include "../../src/retail/rpo_promos.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace pm = doa4::rpo::promos;
namespace wire = doa4::rpo::wire;

static void Constants() {
  CHECK(pm::kMaxZackCash == 999999999ull);
  CHECK(pm::kAllLobbiesMask == 0x7FEu);
}

static void ScaleOnlineCashRows() {
  CHECK(pm::ScaleOnlineCash(100, 150) == 150u);
  CHECK(pm::ScaleOnlineCash(101, 150) == 151u);  // integer floor: 151.5 -> 151
  CHECK(pm::ScaleOnlineCash(100, 200) == 200u);
  CHECK(pm::ScaleOnlineCash(100, 100) == 100u);
  CHECK(pm::ScaleOnlineCash(0, 150) == 0u);
  CHECK(pm::ScaleOnlineCash(-50, 150) == 0u);
  CHECK(pm::ScaleOnlineCash(std::numeric_limits<int32_t>::min(), 200) == 0u);

  // Defensive clamping of zack_cash_pct to [100, 1000]
  CHECK(pm::ScaleOnlineCash(100, 0) == 100u);
  CHECK(pm::ScaleOnlineCash(100, 50) == 100u);
  CHECK(pm::ScaleOnlineCash(100, 1500) == 1000u);
  CHECK(pm::ScaleOnlineCash(100, 65535) == 1000u);

  // Overflow clamp to kMaxZackCash (999,999,999)
  CHECK(pm::ScaleOnlineCash(200000000, 1000) == 999999999u);
  CHECK(pm::ScaleOnlineCash(std::numeric_limits<int32_t>::max(), 1000) == 999999999u);
  CHECK(pm::ScaleOnlineCash(std::numeric_limits<int32_t>::max(), 100) == 999999999u);
}

static void AddZackCashClampedRows() {
  CHECK(pm::AddZackCashClamped(0, 0) == 0ull);
  CHECK(pm::AddZackCashClamped(5000, 2500) == 7500ull);
  CHECK(pm::AddZackCashClamped(999995000ull, 10000u) == 999999999ull);
  CHECK(pm::AddZackCashClamped(999999999ull, 0u) == 999999999ull);
  CHECK(pm::AddZackCashClamped(999999999ull, 1u) == 999999999ull);
  CHECK(pm::AddZackCashClamped(std::numeric_limits<uint64_t>::max(), 1u) == 999999999ull);
  CHECK(pm::AddZackCashClamped(std::numeric_limits<uint64_t>::max(), std::numeric_limits<uint32_t>::max()) ==
        999999999ull);
}

static wire::PromoItem MakePromo(std::string id, uint8_t flags, uint8_t lobby_id, uint32_t zack_cash = 0,
                                 std::string popup = "Popup", std::string grant = "Grant text",
                                 std::string pick = "Pick text") {
  wire::PromoItem item;
  item.id = std::move(id);
  item.flags = flags;
  item.zack_cash = zack_cash;
  item.lobby_id = lobby_id;
  item.popup_text = std::move(popup);
  item.nikki_grant_text = std::move(grant);
  item.nikki_pick_text = std::move(pick);
  return item;
}

static void PromoStateLifecycle() {
  pm::PromoState st;
  CHECK(st.zack_cash_pct() == 100u);
  CHECK(!st.NextPendingPopup().has_value());
  CHECK(st.DecideShopAction(1u << 1).action == pm::ShopAction::kNone);

  // ApplyServerPromos clamps zack_cash_pct into [100, 1000]
  wire::Promos low;
  low.zack_cash_pct = 50;
  st.ApplyServerPromos(low);
  CHECK(st.zack_cash_pct() == 100u);

  wire::Promos high;
  high.zack_cash_pct = 2500;
  st.ApplyServerPromos(high);
  CHECK(st.zack_cash_pct() == 1000u);

  // Popup ordering & MarkPopupClaimed
  wire::Promos msg;
  msg.zack_cash_pct = 200;
  msg.items.push_back(MakePromo("p1", wire::kPromoFlagPopupPending | wire::kPromoFlagLobbyPending, 3, 5000,
                                "First popup", "Grant 3", "Pick another"));
  msg.items.push_back(MakePromo("p2", wire::kPromoFlagPopupPending, 0, 1000, "Second popup", "", ""));
  st.ApplyServerPromos(msg);
  CHECK(st.zack_cash_pct() == 200u);

  auto pop1 = st.NextPendingPopup();
  CHECK(pop1.has_value() && pop1->id == "p1" && pop1->popup_text == "First popup");

  st.MarkPopupClaimed("p1");
  auto pop2 = st.NextPendingPopup();
  CHECK(pop2.has_value() && pop2->id == "p2" && pop2->popup_text == "Second popup");

  st.MarkPopupClaimed("p2");
  CHECK(!st.NextPendingPopup().has_value());

  // Reset clears everything and restores 100%
  st.Reset();
  CHECK(st.zack_cash_pct() == 100u);
  CHECK(!st.NextPendingPopup().has_value());
  CHECK(st.DecideShopAction(1u << 1).action == pm::ShopAction::kNone);
}

static void LocallyClaimedSurvivesReconnectSnapshot() {
  pm::PromoState st;
  wire::Promos snap;
  snap.zack_cash_pct = 150;
  snap.items.push_back(MakePromo("holiday-2026",
                                 wire::kPromoFlagPopupPending | wire::kPromoFlagLobbyPending,
                                 8, 50000, "Happy Holidays!", "Welcome!", "Pick!"));
  st.ApplyServerPromos(snap);
  CHECK(st.NextPendingPopup().has_value());

  // Claim Stage 1 locally; a subsequent reconnect snapshot with both flags still set must not re-arm the popup.
  st.MarkPopupClaimed("holiday-2026");
  st.ApplyServerPromos(snap);
  CHECK(!st.NextPendingPopup().has_value());
  auto d1 = st.DecideShopAction(1u << 1);
  CHECK(d1.action == pm::ShopAction::kGrantLobby && d1.promo_id == "holiday-2026" && d1.lobby_id == 8u);

  // Claim Stage 2 locally; a subsequent reconnect snapshot with both flags still set must not re-arm either stage.
  st.MarkLobbyClaimed("holiday-2026");
  st.ApplyServerPromos(snap);
  CHECK(!st.NextPendingPopup().has_value());
  CHECK(st.DecideShopAction(1u << 1).action == pm::ShopAction::kNone);

  // Reset() clears the session claim memory so a fresh sign-in / new session starts clean.
  st.Reset();
  st.ApplyServerPromos(snap);
  CHECK(st.NextPendingPopup().has_value() && st.NextPendingPopup()->id == "holiday-2026");
}

static void DecideShopActionRows() {
  // 1. Ignores promo when popup_pending is still true
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("p1", wire::kPromoFlagPopupPending | wire::kPromoFlagLobbyPending, 5, 0, "Pop",
                                  "Grant 5", "Pick 5"));
    st.ApplyServerPromos(msg);
    CHECK(st.DecideShopAction(1u << 1).action == pm::ShopAction::kNone);

    // Once popup is claimed, shop action becomes active
    st.MarkPopupClaimed("p1");
    auto d = st.DecideShopAction(1u << 1);
    CHECK(d.action == pm::ShopAction::kGrantLobby);
    CHECK(d.promo_id == "p1");
    CHECK(d.lobby_id == 5u);
    CHECK(d.nikki_text == "Grant 5");
  }

  // 2. owned == 0 -> kDeferStarter (also ignores non-lobby bits outside 1..10)
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("p1", wire::kPromoFlagLobbyPending, 4, 0, "", "Grant 4", "Pick 4"));
    st.ApplyServerPromos(msg);
    CHECK(st.DecideShopAction(0u).action == pm::ShopAction::kDeferStarter);
    CHECK(st.DecideShopAction(0xFFFFF801u).action == pm::ShopAction::kDeferStarter);  // bits outside 1..10 only
    // Calling again still defers (not consumed)
    CHECK(st.DecideShopAction(0u).action == pm::ShopAction::kDeferStarter);
  }

  // 3. Does not own lobby_id -> kGrantLobby with nikki_grant_text
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("summer", wire::kPromoFlagLobbyPending | wire::kPromoFlagLobbyFallbackPick, 7, 0, "",
                                  "Enjoy Tropical Beach!", "Pick a free lobby!"));
    st.ApplyServerPromos(msg);
    const uint32_t owned = (1u << 1) | (1u << 2);
    auto d = st.DecideShopAction(owned);
    CHECK(d.action == pm::ShopAction::kGrantLobby);
    CHECK(d.promo_id == "summer");
    CHECK(d.lobby_id == 7u);
    CHECK(d.nikki_text == "Enjoy Tropical Beach!");
  }

  // 4. Owns lobby_id & < 10 owned & fallback_pick -> kFreeFallbackPick with nikki_pick_text
  //    Calling again without MarkLobbyClaimed still returns kFreeFallbackPick (Review Focus #4)
  //    MarkLobbyClaimed clears it to kNone
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("summer", wire::kPromoFlagLobbyPending | wire::kPromoFlagLobbyFallbackPick, 7, 0, "",
                                  "Enjoy Tropical Beach!", "Pick a free lobby!"));
    st.ApplyServerPromos(msg);
    const uint32_t owned = (1u << 1) | (1u << 7);

    auto d1 = st.DecideShopAction(owned);
    CHECK(d1.action == pm::ShopAction::kFreeFallbackPick);
    CHECK(d1.promo_id == "summer");
    CHECK(d1.lobby_id == 7u);
    CHECK(d1.nikki_text == "Pick a free lobby!");

    // Calling again without MarkLobbyClaimed must still return kFreeFallbackPick (player backed out)
    auto d2 = st.DecideShopAction(owned);
    CHECK(d2.action == pm::ShopAction::kFreeFallbackPick);
    CHECK(d2.promo_id == "summer");
    CHECK(d2.lobby_id == 7u);
    CHECK(d2.nikki_text == "Pick a free lobby!");

    // MarkLobbyClaimed clears it to kNone
    st.MarkLobbyClaimed("summer");
    CHECK(st.DecideShopAction(owned).action == pm::ShopAction::kNone);
  }

  // 5. All 10 bits 0x7FE -> kSilentClaimAllOwned (even if fallback_pick is set)
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("all10", wire::kPromoFlagLobbyPending | wire::kPromoFlagLobbyFallbackPick, 7, 0, "",
                                  "Grant", "Pick"));
    st.ApplyServerPromos(msg);
    auto d = st.DecideShopAction(pm::kAllLobbiesMask);
    CHECK(d.action == pm::ShopAction::kSilentClaimAllOwned);
    CHECK(d.promo_id == "all10");
  }

  // 6. Already owns target lobby and NO fallback_pick -> kSilentClaimAllOwned
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("nofallback", wire::kPromoFlagLobbyPending, 3, 0, "", "Grant", "Pick"));
    st.ApplyServerPromos(msg);
    auto d = st.DecideShopAction(1u << 3);
    CHECK(d.action == pm::ShopAction::kSilentClaimAllOwned);
    CHECK(d.promo_id == "nofallback");
  }

  // 7. Out-of-range lobby_id (0 or 11) is skipped
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("zero", wire::kPromoFlagLobbyPending, 0, 0, "", "G0", "P0"));
    msg.items.push_back(MakePromo("eleven", wire::kPromoFlagLobbyPending, 11, 0, "", "G11", "P11"));
    msg.items.push_back(MakePromo("valid", wire::kPromoFlagLobbyPending, 10, 0, "", "G10", "P10"));
    st.ApplyServerPromos(msg);
    auto d = st.DecideShopAction(1u << 1);
    CHECK(d.action == pm::ShopAction::kGrantLobby);
    CHECK(d.promo_id == "valid");
    CHECK(d.lobby_id == 10u);
    CHECK(d.nikki_text == "G10");
  }
}

static std::vector<uint8_t> RawBytes(const std::vector<uint16_t>& words) {
  std::vector<uint8_t> out(words.size() * sizeof(uint16_t));
  if (!out.empty()) {
    std::memcpy(out.data(), words.data(), out.size());
  }
  return out;
}

static void Utf8ToUtf16BeRows() {
  // Empty string -> single NUL word
  {
    auto v = pm::Utf8ToUtf16Be("", 16);
    CHECK(v.size() == 1);
    CHECK(v[0] == 0x0000u);
  }

  // ASCII + '\n' + multi-byte UTF-8 (em-dash U+2014 = UTF-8 E2 80 94) raw byte-order verification
  {
    const std::string s = "A\n\xE2\x80\x94" "Z";
    auto v = pm::Utf8ToUtf16Be(s, 16);
    CHECK(v.size() == 5);  // 4 chars + NUL
    const std::vector<uint8_t> raw = RawBytes(v);
    const std::vector<uint8_t> expected = {
        0x00, 0x41,  // 'A' (U+0041)
        0x00, 0x0A,  // '\n' (U+000A)
        0x20, 0x14,  // em-dash (U+2014)
        0x00, 0x5A,  // 'Z' (U+005A)
        0x00, 0x00,  // NUL
    };
    CHECK(raw == expected);
  }

  // 2-byte UTF-8 (e.g. 'é' U+00E9 = C3 A9)
  {
    const std::string s = "\xC3\xA9";
    auto v = pm::Utf8ToUtf16Be(s, 8);
    CHECK(v.size() == 2);
    const std::vector<uint8_t> raw = RawBytes(v);
    const std::vector<uint8_t> expected = {0x00, 0xE9, 0x00, 0x00};
    CHECK(raw == expected);
  }

  // Truncation at max_chars + NUL termination
  {
    auto v = pm::Utf8ToUtf16Be("ABCDEF", 3);
    CHECK(v.size() == 4);
    const std::vector<uint8_t> raw = RawBytes(v);
    const std::vector<uint8_t> expected = {0x00, 0x41, 0x00, 0x42, 0x00, 0x43, 0x00, 0x00};
    CHECK(raw == expected);
  }

  // max_chars == 0 -> only NUL
  {
    auto v = pm::Utf8ToUtf16Be("Hello", 0);
    CHECK(v.size() == 1);
    CHECK(v[0] == 0x0000u);
  }

  // Invalid UTF-8 and astral code point (U+1F600 = F0 9F 98 80) replaced cleanly with '?' (U+003F)
  {
    const std::string s = "X\xFF\xF0\x9F\x98\x80Y";
    auto v = pm::Utf8ToUtf16Be(s, 16);
    CHECK(v.size() == 5);  // X, ?, ?, Y, NUL
    const std::vector<uint8_t> raw = RawBytes(v);
    const std::vector<uint8_t> expected = {
        0x00, 0x58,  // 'X'
        0x00, 0x3F,  // '?' for invalid 0xFF
        0x00, 0x3F,  // '?' for astral U+1F600
        0x00, 0x59,  // 'Y'
        0x00, 0x00,  // NUL
    };
    CHECK(raw == expected);
  }
}

static void SplitPopupPagesRows() {
  // 3-page holiday message splits into exact 3 strings (preserving single '\n' inside pages).
  {
    const std::string holiday =
        "Happy Holidays from the DoA4 Online team!\nLine two of page 1.\n\n"
        "You received 30,000 Zack Cash!\n\n"
        "Visit Zack's Shop for a free avatar present!";
    const auto pages = pm::SplitPopupPages(holiday);
    CHECK(pages.size() == 3);
    if (pages.size() == 3) {
      CHECK(pages[0] == "Happy Holidays from the DoA4 Online team!\nLine two of page 1.");
      CHECK(pages[1] == "You received 30,000 Zack Cash!");
      CHECK(pages[2] == "Visit Zack's Shop for a free avatar present!");
    }
  }

  // Single-page text without "\n\n" returns 1 string.
  {
    const auto pages = pm::SplitPopupPages("Single page\nwith newline");
    CHECK(pages.size() == 1 && pages[0] == "Single page\nwith newline");
  }

  // Empty text returns empty vector.
  {
    CHECK(pm::SplitPopupPages("").empty());
    CHECK(pm::SplitPopupPages("\n\n").empty());
    CHECK(pm::SplitPopupPages("\n\n\n\n").empty());
  }

  // Consecutive "\n\n\n\n" and leading/trailing separators skip empty segments.
  {
    const auto pages = pm::SplitPopupPages("\n\nFirst\n\n\n\nSecond\n\n");
    CHECK(pages.size() == 2);
    if (pages.size() == 2) {
      CHECK(pages[0] == "First");
      CHECK(pages[1] == "Second");
    }
  }
}

static void DecideShopActionAvatarPresentRows() {
  // 1. Waits while popup_pending is set; once popup is claimed, returns kAvatarPresent with nikki_grant_text.
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("holiday-gift-2026",
                                  wire::kPromoFlagPopupPending | wire::kPromoFlagPresentPending, 0, 30000,
                                  "Page 1\n\nPage 2\n\nPage 3",
                                  "Happy Holidays from the DoA4 Online team!\nPick a present to open!", ""));
    st.ApplyServerPromos(msg);
    CHECK(st.DecideShopAction(1u << 1).action == pm::ShopAction::kNone);

    st.MarkPopupClaimed("holiday-gift-2026");

    // owned_lobby_mask == 0 (or non-lobby bits only) -> kDeferStarter.
    auto defer0 = st.DecideShopAction(0u);
    CHECK(defer0.action == pm::ShopAction::kDeferStarter && defer0.promo_id == "holiday-gift-2026" &&
          defer0.lobby_id == 0u && defer0.nikki_text.empty());
    CHECK(st.DecideShopAction(0xFFFFF801u).action == pm::ShopAction::kDeferStarter);

    // Owns at least one lobby -> kAvatarPresent with nikki_grant_text.
    auto d1 = st.DecideShopAction(1u << 1);
    CHECK(d1.action == pm::ShopAction::kAvatarPresent);
    CHECK(d1.promo_id == "holiday-gift-2026");
    CHECK(d1.lobby_id == 0u);
    CHECK(d1.nikki_text == "Happy Holidays from the DoA4 Online team!\nPick a present to open!");

    // Calling again without MarkPresentClaimed still returns kAvatarPresent.
    auto d2 = st.DecideShopAction(pm::kAllLobbiesMask);
    CHECK(d2.action == pm::ShopAction::kAvatarPresent && d2.promo_id == "holiday-gift-2026");

    // MarkPresentClaimed clears it and survives a fresh ApplyServerPromos snapshot.
    st.MarkPresentClaimed("holiday-gift-2026");
    CHECK(st.DecideShopAction(1u << 1).action == pm::ShopAction::kNone);
    st.ApplyServerPromos(msg);
    CHECK(!st.NextPendingPopup().has_value());
    CHECK(st.DecideShopAction(1u << 1).action == pm::ShopAction::kNone);

    // Reset() clears session claim memory.
    st.Reset();
    st.ApplyServerPromos(msg);
    CHECK(st.NextPendingPopup().has_value() && st.NextPendingPopup()->id == "holiday-gift-2026");
  }

  // 2. Lobby promo beats avatar present when both are pending, even if avatar present appears earlier in items.
  {
    pm::PromoState st;
    wire::Promos msg;
    msg.items.push_back(MakePromo("holiday-gift-2026", wire::kPromoFlagPresentPending, 0, 0, "",
                                  "Pick a present!", ""));
    msg.items.push_back(MakePromo("holiday-2026", wire::kPromoFlagLobbyPending, 8, 0, "",
                                  "Winter Wonderland!", "Pick a lobby!"));
    st.ApplyServerPromos(msg);

    auto first = st.DecideShopAction(1u << 1);
    CHECK(first.action == pm::ShopAction::kGrantLobby);
    CHECK(first.promo_id == "holiday-2026");
    CHECK(first.lobby_id == 8u);

    // Once lobby promo is claimed, avatar present becomes active next.
    st.MarkLobbyClaimed("holiday-2026");
    auto second = st.DecideShopAction(1u << 1);
    CHECK(second.action == pm::ShopAction::kAvatarPresent);
    CHECK(second.promo_id == "holiday-gift-2026");
    CHECK(second.nikki_text == "Pick a present!");
  }
}

int main() {
  Constants();
  ScaleOnlineCashRows();
  AddZackCashClampedRows();
  PromoStateLifecycle();
  LocallyClaimedSurvivesReconnectSnapshot();
  DecideShopActionRows();
  Utf8ToUtf16BeRows();
  SplitPopupPagesRows();
  DecideShopActionAvatarPresentRows();
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}

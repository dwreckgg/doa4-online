// Guest hooks for DOA ONLINE server-driven promos, Nikki Winter Wonderland / free fallback lobby pick,
// avatar-only Zack Shop present flow, online Zack Cash boost scaling, and daily Zack Shop reroll persistence.
#pragma once

#include <string>

namespace doa4::rpo::promos {

// Resets transient in-process modal / Nikki shop hook state (for tests or clean restart).
void ResetHookState();

// Returns the active Zack Shop avatar-present promo ID (empty when no promo present is active).
std::string ActivePresentPromoId();

// Clears active Zack Shop avatar-present promo state once claimed.
void ClearActivePresentPromo();

}  // namespace doa4::rpo::promos

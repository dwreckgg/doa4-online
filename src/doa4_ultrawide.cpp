// See doa4_ultrawide.h. The copies and hooks: doa4_ultrawide_copies.cpp.

#include "doa4_ultrawide.h"

#include <rex/cvar.h>

REXCVAR_DECLARE(bool, doa4_skippable_endings);

namespace doa4::story_skip {
bool Active() { return ultrawide::Lobby() && REXCVAR_GET(doa4_skippable_endings); }
}  // namespace doa4::story_skip

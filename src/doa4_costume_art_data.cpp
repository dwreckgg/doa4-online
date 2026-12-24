// In a file of its own, so that these 10 MB are compiled again only when the pack changes. The compiler lists the pack
// among the files this one is made from, so the build needs no rule for it; ccache does, see CMakeLists.txt.
#include "doa4_costume_art_data.h"

#pragma clang diagnostic ignored "-Wc23-extensions"  // #embed is C23's; clang 19 and later have it in C++ too

namespace doa4::costume_art {

namespace {

const uint8_t kPack[] = {
#embed "../assets/costume_art/christmas.d4art"
};

}  // namespace

std::span<const uint8_t> BuiltInBytes() { return kPack; }

}  // namespace doa4::costume_art

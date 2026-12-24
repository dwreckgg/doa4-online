// Suit converter (Plan 2): the recipe tables. See doa4_suitconv_recipe.h. The rows hold the per-suit and per-girl
// tables, the reference converter's bust strengths, and the verified cross-platform Level::kX046 (proto-4d / all 367)
// output sizes and SHA-1s (367 suits). Python's file names are in comments.

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_recipe.h"

#include <array>

namespace doa4::suitconv {

std::string EntryLabel(const EntryRef& e) { return std::string(ArcName(e.arc)) + " " + std::to_string(e.index); }

namespace {

// DOA4 game files: archive, entry, size, SHA-1.
constexpr EntryRef kGameEntries[] = {
    {ArcId::kChrone, 51, 8574976, "4a269fd7203f6cf0be1e4ff78ad938f57ae6c88d"},  // kas00.tpr
    {ArcId::kChrone, 52, 840240, "5632438e49986549d1e8b54e06ba203b251234a4"},  // kas00.cat
    {ArcId::kChrone, 11, 14624768, "d8dce130e6381f9e4d8d31cb2cd0c019ee931319"},  // tin00.tpr
    {ArcId::kChrone, 12, 1053392, "bf6b9f17ab556c5feee87a11284ae89bf190a590"},  // tin00.cat
    {ArcId::kChrone, 13, 15509504, "4c377f1e74c0411bb85267b82aa74c681fb07b27"},  // tin01.tpr
    {ArcId::kChrone, 14, 1056320, "5b820422d0559dbb24563cfaf566a845ac019727"},  // tin01.cat
    {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"},  // hel05.tpr
    {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"},  // hel05.cat
    {ArcId::kChrtwo, 40, 7481344, "dde5c97bd82900ab8aa1b6bb9af615b99e1eaf7c"},  // hak00.tpr
    {ArcId::kChrtwo, 41, 1129760, "5619b013e65fcaf721180232fbbcb18f96f6493c"},  // hak00.cat
    {ArcId::kChrtwo, 102, 5240832, "2455e7474f14fc76dd957528830ed32552982ef9"},  // lei06.tpr
    {ArcId::kChrtwo, 103, 740736, "391df6b6242f35114fc84d217296c47a380ea8b3"},  // lei06.cat
    {ArcId::kChrtwo, 116, 6625280, "43e8ed7c4e27303e70b7b768a2ce6c4cc97497fc"},  // aya00.tpr
    {ArcId::kChrtwo, 117, 704096, "bd684cd14799e2f29bce2c26e45756b305ee379b"},  // aya00.cat
    {ArcId::kChrthree, 10, 7575552, "d47be31cab77a819982c22760354fae6df46af2f"},  // lis00.tpr
    {ArcId::kChrthree, 11, 892880, "0e4756968dd5a38761220689f387b3908c57660a"},  // lis00.cat
    {ArcId::kChrthree, 54, 10745856, "b5c881d02362aba9f623b296a56e33b45c89365f"},  // cri00.tpr
    {ArcId::kChrthree, 55, 668384, "a72cc2ab91d36907439a9d87590a206415abd54e"},  // cri00.cat
    {ArcId::kChrthree, 72, 10311680, "6a6711bcc58a209c4dfdf5ac7a8292da087f7024"},  // kor02.tpr
    {ArcId::kChrthree, 73, 850832, "cc96e226f8930173a169e80865ad256198eaede5"},  // kor02.cat
    {ArcId::kChrthree, 91, 650768, "00b02a74e4c93171b681e23daad29d9c5b2ad1c8"},  // rtm01.cat
};
static_assert(std::size(kGameEntries) == 21);

#include "doa4_suitconv_recipe_disc.inc"

// The per-girl table. Reference = hand donor except Tina's hands.
// budget_tpr includes accessory headroom for expanded DOA4-native F3/F2 vertex buffers
// (all ceilings remain <= 0x1600000 < 0x1800000 = kDynamicSlotMaxTpr).
constexpr GirlRecipe kGirls[] = {
    {"vks", 5, 2,
     {ArcId::kChrone, 51, 8574976, "4a269fd7203f6cf0be1e4ff78ad938f57ae6c88d"}, {ArcId::kChrone, 52, 840240, "5632438e49986549d1e8b54e06ba203b251234a4"},
     {ArcId::kChrone, 51, 8574976, "4a269fd7203f6cf0be1e4ff78ad938f57ae6c88d"}, {ArcId::kChrone, 52, 840240, "5632438e49986549d1e8b54e06ba203b251234a4"},
     0x1200000, 0x200000, false, false, false, true},
    {"vay", 13, 10,
     {ArcId::kChrtwo, 116, 6625280, "43e8ed7c4e27303e70b7b768a2ce6c4cc97497fc"}, {ArcId::kChrtwo, 117, 704096, "bd684cd14799e2f29bce2c26e45756b305ee379b"},
     {ArcId::kChrtwo, 116, 6625280, "43e8ed7c4e27303e70b7b768a2ce6c4cc97497fc"}, {ArcId::kChrtwo, 117, 704096, "bd684cd14799e2f29bce2c26e45756b305ee379b"},
     0x1200000, 0x200000, false, false, false, false},
    {"vht", 21, 16,
     {ArcId::kChrthree, 72, 10311680, "6a6711bcc58a209c4dfdf5ac7a8292da087f7024"}, {ArcId::kChrthree, 73, 850832, "cc96e226f8930173a169e80865ad256198eaede5"},
     {ArcId::kChrthree, 72, 10311680, "6a6711bcc58a209c4dfdf5ac7a8292da087f7024"}, {ArcId::kChrthree, 73, 850832, "cc96e226f8930173a169e80865ad256198eaede5"},
     0x1200000, 0x200000, false, false, false, false},
    {"vco", 10, 6,
     {ArcId::kChrtwo, 40, 7481344, "dde5c97bd82900ab8aa1b6bb9af615b99e1eaf7c"}, {ArcId::kChrtwo, 41, 1129760, "5619b013e65fcaf721180232fbbcb18f96f6493c"},
     {ArcId::kChrtwo, 40, 7481344, "dde5c97bd82900ab8aa1b6bb9af615b99e1eaf7c"}, {ArcId::kChrtwo, 41, 1129760, "5619b013e65fcaf721180232fbbcb18f96f6493c"},
     0x1100000, 0x300000, false, false, false, true},
    {"vhe", 7, 4,
     {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"}, {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"},
     {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"}, {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"},
     0x11A0000, 0x200000, false, false, false, false},
    {"vls", 15, 12,
     {ArcId::kChrthree, 10, 7575552, "d47be31cab77a819982c22760354fae6df46af2f"}, {ArcId::kChrthree, 11, 892880, "0e4756968dd5a38761220689f387b3908c57660a"},
     {ArcId::kChrthree, 10, 7575552, "d47be31cab77a819982c22760354fae6df46af2f"}, {ArcId::kChrthree, 11, 892880, "0e4756968dd5a38761220689f387b3908c57660a"},
     0xE00000, 0x200000, false, false, false, false},
    {"vcr", 20, 14,
     {ArcId::kChrthree, 54, 10745856, "b5c881d02362aba9f623b296a56e33b45c89365f"}, {ArcId::kChrthree, 55, 668384, "a72cc2ab91d36907439a9d87590a206415abd54e"},
     {ArcId::kChrthree, 54, 10745856, "b5c881d02362aba9f623b296a56e33b45c89365f"}, {ArcId::kChrthree, 55, 668384, "a72cc2ab91d36907439a9d87590a206415abd54e"},
     0x1200000, 0x200000, false, false, false, false},
    {"vle", 12, 8,
     {ArcId::kChrtwo, 102, 5240832, "2455e7474f14fc76dd957528830ed32552982ef9"}, {ArcId::kChrtwo, 103, 740736, "391df6b6242f35114fc84d217296c47a380ea8b3"},
     {ArcId::kChrtwo, 102, 5240832, "2455e7474f14fc76dd957528830ed32552982ef9"}, {ArcId::kChrtwo, 103, 740736, "391df6b6242f35114fc84d217296c47a380ea8b3"},
     0x1200000, 0x200000, true, false, false, true},
    {"vtn", 1, 0,
     {ArcId::kChrone, 11, 14624768, "d8dce130e6381f9e4d8d31cb2cd0c019ee931319"}, {ArcId::kChrone, 12, 1053392, "bf6b9f17ab556c5feee87a11284ae89bf190a590"},
     {ArcId::kChrone, 13, 15509504, "4c377f1e74c0411bb85267b82aa74c681fb07b27"}, {ArcId::kChrone, 14, 1056320, "5b820422d0559dbb24563cfaf566a845ac019727"},
     0x1600000, 0x400000, false, true, true, false},
};
static_assert(std::size(kGirls) == 9);

// X040 + X042: the entries the 0.4.0 and 0.4.2 fixes read, beside (not inside) the tables above. SHA-1s hashed from the
// archives (plan ledger X040-E40; X042 Stage 2 brief); index and size from doax2_work/lists_doa4_chrthree.txt:106,140,154,
// lists_chr.txt:24,55,74, and doax2_work/doa4_unpacked/chrtwo/{00094_lei02,00122_aya03,00125_aya04}.
constexpr EntryRef kFixGameEntries[] = {
    {ArcId::kChrthree, 104, 4048896, "a500f93524659c552873126e17c4e7eee66070e4"},  // kasAA.tpr (neck cover, head fit)
    {ArcId::kChrthree, 138, 2394112, "e5159b5e1a12a2a8a7d961150006cb38b1719b99"},  // ayaAA.tpr (neck cover)
    {ArcId::kChrthree, 152, 3287040, "64a5378821ee649da9e0926a7bc67cbc644c84b1"},  // criAA.tpr (head fit)
    {ArcId::kChrtwo, 94, 11364352, "793a96fe9b9b76fc7ed11b8480427812caae9214"},   // lei02.tpr (X042 Lei retail sheet ref)
    {ArcId::kChrtwo, 95, 864912, "a75efa65c50513940df28f6949510e40f75e3dd2"},     // lei02.cat (X042 Lei retail sheet ref)
    {ArcId::kChrtwo, 125, 694112, "259ef60239cbc62935bcde7670a6ec989f2d7bae"},    // aya04.cat (X042 Lei retail sheet coeff)
    {ArcId::kChrtwo, 122, 6715392, "c5513f2a9e6ce0ea262b0559d289f8ac76953a67"},   // aya03.tpr (X042 Ayane retail sheet ref)
    {ArcId::kChrtwo, 123, 730448, "b29d7afe686119360b2951add892f4c5ded7bced"},    // aya03.cat (X042 Ayane retail sheet ref)
    {ArcId::kChrthree, 164, 7317504, "4d36c87cf6a3d9d621bd87d377717d48b6aba997"},  // hakAA.tpr (head fit, vco_cs_i)
};
static_assert(std::size(kFixGameEntries) == 9);
constexpr EntryRef kFixDiscEntries[] = {
    {ArcId::kChr, 22, 5457920, "05e9c201ea125a18f86b1f9df127c03b14466e39"},  // vksAA.tpr (head fit)
    {ArcId::kChr, 72, 3971072, "5bb8bdf0e6cad300c1ce7eb0621631fa46a14b09"},  // vcrAA.tpr (head fit)
    {ArcId::kChr, 53, 582176, "462c810dcc15ccab5bb0cf94408f812db8a90b54"},   // vleAA.cat (hair shapes)
    {ArcId::kChr, 46, 7256064, "0ee76c6a414d6b944110cb08ebb319cf64e8a9db"},  // vcoAA.tpr (head fit, vco_cs_i)
};
static_assert(std::size(kFixDiscEntries) == 4);

template <size_t N, size_t M>
constexpr std::array<EntryRef, N + M> Joined(const EntryRef (&a)[N], const EntryRef (&b)[M]) {
  std::array<EntryRef, N + M> r{};
  for (size_t i = 0; i < N; ++i) r[i] = a[i];
  for (size_t i = 0; i < M; ++i) r[N + i] = b[i];
  return r;
}
constexpr auto kCheckedDiscEntries = Joined(kDiscEntries, kFixDiscEntries);
constexpr auto kCheckedGameEntries = Joined(kGameEntries, kFixGameEntries);
static_assert(kCheckedDiscEntries.size() == 700 && kCheckedGameEntries.size() == 30);

constexpr bool NoDuplicateDiscEntries() {
  constexpr size_t N = kCheckedDiscEntries.size();
  uint64_t keys[N]{};
  for (size_t i = 0; i < N; ++i)
    keys[i] = (static_cast<uint64_t>(kCheckedDiscEntries[i].arc) << 32) |
              static_cast<uint32_t>(kCheckedDiscEntries[i].index);
  constexpr size_t kGaps[] = {701, 301, 132, 57, 23, 10, 4, 1};
  for (size_t gap : kGaps) {
    for (size_t i = gap; i < N; ++i) {
      const uint64_t v = keys[i];
      size_t j = i;
      while (j >= gap && keys[j - gap] > v) {
        keys[j] = keys[j - gap];
        j -= gap;
      }
      keys[j] = v;
    }
  }
  for (size_t i = 1; i < N; ++i)
    if (keys[i] == keys[i - 1]) return false;
  return true;
}
static_assert(NoDuplicateDiscEntries());

constexpr T1Layout A = T1Layout::kA, B = T1Layout::kB;
constexpr NeckHead nN = NeckHead::kNone, nK = NeckHead::kKasAA, nA = NeckHead::kAyaAA;
constexpr HeadFit hN = HeadFit::kNone, hV = HeadFit::kVks, hC = HeadFit::kVcr, hO = HeadFit::kVco;

#include "doa4_suitconv_recipe_suits.inc"

static_assert(std::size(kSuitFixes) == std::size(kSuits));
constexpr bool FixMatchesSuits() {
  for (size_t i = 0; i < std::size(kSuitFixes); ++i)
    if (std::string_view(kSuitFixes[i].girl) != std::string_view(kSuits[i].girl) ||
        std::string_view(kSuitFixes[i].design) != std::string_view(kSuits[i].design) ||
        kSuitFixes[i].colour != kSuits[i].colour)
      return false;
  return true;
}
static_assert(FixMatchesSuits());
// By sorted keys, as above: comparing every pair of 367 rows passes clang's constexpr step limit with libstdc++ (Linux), whose
// string compare is a loop there. The key is FNV-1a over girl, design and colour: equal rows always meet, and two different
// rows with one key would only stop the build.
constexpr bool NoTripleRepeats() {
  constexpr size_t N = std::size(kSuitFixes);
  uint64_t keys[N]{};
  for (size_t i = 0; i < N; ++i) {
    uint64_t h = 0xCBF29CE484222325u;
    const auto add = [&h](uint8_t byte) { h = (h ^ byte) * 0x100000001B3u; };
    for (const char* s = kSuitFixes[i].girl; *s; ++s) add(static_cast<uint8_t>(*s));
    add(0);
    for (const char* s = kSuitFixes[i].design; *s; ++s) add(static_cast<uint8_t>(*s));
    add(0);
    add(static_cast<uint8_t>(kSuitFixes[i].colour));
    keys[i] = h;
  }
  for (size_t gap = N / 2; gap > 0; gap /= 2) {
    for (size_t i = gap; i < N; ++i) {
      const uint64_t v = keys[i];
      size_t j = i;
      while (j >= gap && keys[j - gap] > v) {
        keys[j] = keys[j - gap];
        j -= gap;
      }
      keys[j] = v;
    }
  }
  for (size_t i = 1; i < N; ++i)
    if (keys[i] == keys[i - 1]) return false;
  return true;
}
static_assert(NoTripleRepeats());  // FixFor looks up (girl, design, colour)

// A (girl, design, colour) not in the table: nothing but T1 at layout A.
constexpr SuitFix kNoFix{"", "", 0, A, false, false, nN, nullptr, false, hN, false, false, false, false, false, false,
                         false, false, false, false, false, false};

}  // namespace

std::span<const GirlRecipe> Girls() { return kGirls; }
std::span<const SuitRecipe> Suits() { return kSuits; }
std::span<const EntryRef> DiscEntries() { return kDiscEntries; }
std::span<const EntryRef> GameEntries() { return kGameEntries; }

EntryRef WaistTemplate(bool tpr) {
  if (tpr) return {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"};
  return {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"};
}
EntryRef GenDonor() { return {ArcId::kWerone, 283, 951312, "3e72583a2644dd21e60d2e54660f69220b1d395c"}; }
EntryRef GenBend() { return {ArcId::kChrthree, 91, 650768, "00b02a74e4c93171b681e23daad29d9c5b2ad1c8"}; }

const EntryRef& LeiRefTpr() { return kFixGameEntries[3]; }
const EntryRef& LeiRefCat() { return kFixGameEntries[4]; }
const EntryRef& AyaCoeffCat() { return kFixGameEntries[5]; }
const EntryRef& AyaRefTpr() { return kFixGameEntries[6]; }
const EntryRef& AyaRefCat() { return kFixGameEntries[7]; }

std::span<const EntryRef> FixGameEntries() { return kFixGameEntries; }
std::span<const EntryRef> FixDiscEntries() { return kFixDiscEntries; }
std::span<const EntryRef> CheckedDiscEntries() { return kCheckedDiscEntries; }
std::span<const EntryRef> CheckedGameEntries() { return kCheckedGameEntries; }
std::span<const SuitFix> SuitFixes() { return kSuitFixes; }
namespace {
constexpr ClothFix kClothFixes[] = {
    {"vks_on_o", true, nullptr, true},   // the babydoll's 18 x 6 sheet; the generated cloth and skirt_k1 stay below kX046
    {"vay_sk_d", true, "", true},        // the denim skirt's 19 x 6 sheet and its two hip chains, not DOA4's aya03 sheet
    {"vco_cs_j", false, "", false},      // the two upper-arm chains; thigh colliders at the authored radius
};
}  // namespace
std::span<const ClothFix> ClothFixes() { return kClothFixes; }
const ClothFix* ClothFixFor(std::string_view design) {
  for (const ClothFix& f : kClothFixes)
    if (design == f.design) return &f;
  return nullptr;
}
const SuitFix& FixFor(const SuitRecipe& suit) {
  const std::string_view g = suit.girl ? suit.girl : "";
  const std::string_view d = suit.design ? suit.design : "";
  for (const SuitFix& f : kSuitFixes)
    if (std::string_view(f.girl) == g && std::string_view(f.design) == d && f.colour == suit.colour) return f;
  return kNoFix;
}

}  // namespace doa4::suitconv

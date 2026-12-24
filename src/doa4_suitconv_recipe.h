// Suit converter (Plan 2): the recipe tables. What to convert (all 367 DOAX2 swimsuits, in picks order), from which archive
// entries (DOAX2 disc, DOA4 game files), with which checksums, budgets and options. Data only: every number here is
// copied from the per-suit and per-girl tables and the options, and from the cross-platform verified Level::kX046 outputs
// (sizes and SHA-1s, plus bust strengths written as the shortest decimal that round-trips, Python's repr). No game bytes. Pure C++.
//
// "Entry" means the AFS entry index; a .cat is the entry after its .tpr. The Python file names are in comments in
// doa4_suitconv_recipe.cpp.

#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace doa4::suitconv {

// The importer's version word, written into the manifest ("converter proto-4e"). A build marker, not converter output: an
// installed manifest with another word gets the re-import line (suits_import::ReimportNote). proto-1e (Task 6c) marked the
// Helena type-2 map fix of Task 6b; proto-2a (X040 Task 2) marks the 0.4.0 fixes level (Level::kX040); proto-2b (X040 Task
// 10c) the 24 extra suits; proto-3a (X041 Task 2) the Stage 1 fixes level (Level::kX041); proto-3b (X042 Task 6) the Stage 2
// fixes level (Level::kX042); proto-3c (X043) the seamless reflection/shadow copy pass (CopyMode::kSlimV2); proto-4w1
// (Wave 1, Level::kX044) expands to 286 swimsuits with core-joint SelectCopy fallback; proto-4w2 (Wave 2, Level::kX044)
// expands to 327 swimsuits with authored-cloth and chain-box extensions; proto-4a (Wave 3, Level::kX044) completes all
// 346 swimsuits with multi-copy tdpack sub-pack selection and standalone root chain accessories; proto-4b (Level::kX045)
// applies each DOAX2 suit's own .cat tag-4 material override list and stamps suit meshes with mat+0x34 = 0xFE501701u so
// DOA4 body .cat tag-4 overrides (e.g. Kasumi's 0x00FFFFFF spec_power=0) do not clobber suit materials; proto-4c
// (Level::kX046) drops the seven suits that were another girl's (339 swimsuits), puts the waist colliders at the waist,
// hangs dresses and sarongs by the leg scales, keeps DOAX2's own skirt cinch and flare, ports the authored sheets of
// vks_on_o and vay_sk_d and the arm chains of vco_cs_j, and scales the specular colour by the dropped specular map;
// proto-4d (still Level::kX046, no release carried 4c) welds the hanging half of a tee to its sleeves as well as to the
// chest piece, which closes the split under the arm of vtn_sh_c and vhe_sh_a, and stores every vertex against the game's
// own bone joints (core::SnapBoneJoints, core::SnapDoaxBody), which closes the hairline cracks at necks, shoulders,
// elbows and wrists on every girl but Helena, whose files had none, and puts Kokoro's and Hitomi's necks exactly on the
// edge of DOA4's head part (core::WeldToRetailNeck). It also adds the Chinese dress and sailor uniform files DOAX2 shares
// between the girls of one body type to the girls who had none (367 swimsuits); the 339 older ones keep their bytes; proto-4e joins the 0.4.46 line and takes
// over its proto-2c: rule H2 head_fit on Kokoro's fur bikini (vco_cs_i), so her ears sit flush on her head instead of
// following the torso map (that one suit changes, the other 366 keep their bytes).
// The oracles' manifests carry their own word (oracle_042's says "converter x042-oracle"), so the gated oracle comparisons
// treat the converter line as their one exception. The online checksum (suits::ImportChecksum) never reads it.
inline constexpr std::string_view kConverterWord = "proto-4e";

// A cooperative cancel flag, shared by the caller and the converter's worker threads.
class CancelToken {
 public:
  void Cancel() { flag_.store(true, std::memory_order_relaxed); }
  bool cancelled() const { return flag_.load(std::memory_order_relaxed); }

 private:
  std::atomic<bool> flag_{false};
};

// The archives the converter reads. chr, werone, wertwo and itm are the DOAX2 disc's; chrone, chrtwo and chrthree
// are the DOA4 game files'.
enum class ArcId : uint8_t { kChr, kWerone, kWertwo, kItm, kChrone, kChrtwo, kChrthree };

inline constexpr const char* ArcName(ArcId a) {
  switch (a) {
    case ArcId::kChr: return "chr";
    case ArcId::kWerone: return "werone";
    case ArcId::kWertwo: return "wertwo";
    case ArcId::kItm: return "itm";
    case ArcId::kChrone: return "chrone";
    case ArcId::kChrtwo: return "chrtwo";
    case ArcId::kChrthree: return "chrthree";
  }
  return "?";
}
inline constexpr const char* ArcFileName(ArcId a) {
  switch (a) {
    case ArcId::kChr: return "chr.afs";
    case ArcId::kWerone: return "werone.afs";
    case ArcId::kWertwo: return "wertwo.afs";
    case ArcId::kItm: return "itm.afs";
    case ArcId::kChrone: return "chrone.afs";
    case ArcId::kChrtwo: return "chrtwo.afs";
    case ArcId::kChrthree: return "chrthree.afs";
  }
  return "?";
}
inline constexpr bool ArcIsDisc(ArcId a) {
  return a == ArcId::kChr || a == ArcId::kWerone || a == ArcId::kWertwo || a == ArcId::kItm;
}

// One archive entry the converter reads: its place, its exact size and its SHA-1 (40 lowercase hex digits).
struct EntryRef {
  ArcId arc;
  uint32_t index;
  uint64_t size;
  const char* sha1;
};

// The stable label of an entry in reports: "<arc> <index>", e.g. "werone 283".
std::string EntryLabel(const EntryRef& e);

// One girl's recipe (the per-girl table). `character` is her charId in the picks table (doa4_suits_picks.h).
// body_index is her DOAX2 body .tpr in chr.afs (the .cat follows). ref_* is the reference model and hand_* the hand
// donor (the same entry except Tina's hands). budget_*: a converted file larger than its budget fails R7.
struct GirlRecipe {
  const char* girl;
  uint8_t character;
  uint32_t body_index;
  EntryRef ref_tpr, ref_cat, hand_tpr, hand_cat;
  uint64_t budget_tpr, budget_cat;
  bool leg_midline, carry_head, head_physics, hair_spares;
};

// One suit: DOAX2 design and colour, the girl who wears it (the picks table's character, which is not always the
// design's prefix: vks_wi_b is Hitomi's), the DOAX2 archive and .tpr entry, the per-design options, and the checksums
// of the two files the Stage 2 (0.4.2 / oracle_042) oracle holds for it.
struct SuitRecipe {
  const char* design;
  int colour;
  const char* girl;
  ArcId arc;
  uint32_t tpr_index;
  double bust_down, bust_up;
  bool port_cloth, gen_cloth, fit_leg_colliders, unstick_cloth;
  double back_margin, sink_hamstrings, strap_fade;
  uint64_t out_tpr_size;
  const char* out_tpr_sha1;
  uint64_t out_cat_size;
  const char* out_cat_sha1;
};

std::span<const GirlRecipe> Girls();         // 9, in the per-girl table's order
std::span<const SuitRecipe> Suits();         // 367, picks order (51 of X040 + 228 Wave 1 + 41 Wave 2 + 19 Wave 3 + 28 Wave 4)
std::span<const EntryRef> DiscEntries();     // 696: 18 bodies, then 339 deduplicated suit .tpr/.cat pairs
std::span<const EntryRef> GameEntries();     // 21

// The 0.4.0 / 0.4.2 fixes' extra entries, in tables of their own so DiscEntries()/GameEntries() keep their layout:
std::span<const EntryRef> FixGameEntries();  // 9: DOA4 heads (chrthree 104, 138, 152, and last 164) + 5 Stage 2 sheet refs (chrtwo 94, 95, 125, 122, 123)
std::span<const EntryRef> FixDiscEntries();  // 4: chr 22 vksAA, 72 vcrAA, 53 vleAA.cat, 46 vcoAA (DOAX2 heads, Lei's hair)
// What the import checks: DiscEntries() then FixDiscEntries() (700), GameEntries() then FixGameEntries() (30).
std::span<const EntryRef> CheckedDiscEntries();
std::span<const EntryRef> CheckedGameEntries();

// X042 Stage 2 retail-sheet DOA4 game inputs (chrtwo.afs entries 94, 95, 125, 122, 123).
const EntryRef& LeiRefTpr();
const EntryRef& LeiRefCat();
const EntryRef& AyaCoeffCat();
const EntryRef& AyaRefTpr();
const EntryRef& AyaRefCat();

// The 0.4.0 per-suit fixes (Level::kX040), one row per suit in Suits() order, from the Python builds' flags
// (doax2_work/oracle_058/flags.tsv). The W, rest-pull and chain values are constants in the pass that uses them.
enum class T1Layout : uint8_t { kA, kB };                 // the forearm layout the T1 wrist twist expects
enum class NeckHead : uint8_t { kNone, kKasAA, kAyaAA };  // --neck-cover head (with --neck-top-snap)
enum class HeadFit : uint8_t { kNone, kVks, kVcr, kVco };  // --head-fit: DOAX2 head + DOA4 head (kasAA / criAA / hakAA)
struct SuitFix {
  const char* girl;         // girl wearing the suit ("vks", ...); with design & colour: the row's suit
  const char* design;       // same order as Suits()
  int colour;               // with girl & design: the row's suit
  T1Layout t1;              // expected layout; every suit gets T1
  bool wrist_w;             // --wrist-sleeve 3 4 1 1 --hand-tuck 0 0 0 0 --hand-pose-fade 20 45
  bool holder_palette_ref;  // --holder-palette-ref
  NeckHead neck;            // --neck-cover <head> --neck-top-snap
  const char* port_chains;  // --port-chains: nullptr = none, "" = all, else the list ("36", "0,1,38")
  bool chain_head_on_neck;  // --chain-head-on-neck (vks_cs_a)
  HeadFit head_fit;         // --head-fit (vks_cs_a kVks, vcr_cs_g kVcr, vco_cs_i kVco)
  bool chain_rest_pull;     // --chain-rest-pull 0 0.10 -0.02 (vco_cs_i)
  bool hair_shapes;         // --port-hair-shapes vleAA.cat (Lei's 24)
  bool slim;                // kX041: slim::AddCopies after T1 (all 367 suits)
  bool soft_hem;            // kX041: cloth_gen --soft-hem 0.05 (vks_on_o c0)
  bool skirt_k1;            // kX041: skirt::FitChunk + unstick_cloth (vks_on_o c0)
  bool bust_cover;          // kX041: bustcover::FollowTop (vks_on_o c0)
  bool sarong_s2f;          // kX041: sarong::ApplyChunk + RelaxFree + unstick_cloth (vco_sk_c c0)
  bool sarong_helena;       // kX042: Helena-style smooth sarong + pre-slim bikini tuck (vco_sk_c c0)
  bool retail_sheet_lei;         // kX042: Lei Fang rs5 retail kind-2 sheet + post-slim trim (vle_sk_h c0)
  bool retail_sheet_ayane;       // kX042: Ayane as1_v2 G1+K1+soft_hem+unstick + retail kind-2 sheet (vay_sk_d c0)
  bool retarget_chest_colliders; // kX044: retarget original bone-0 MULTI_CLOTH colliders through maps.At(0) (vht_sp_g, vco_cs_j, vle_tk_d)
  bool port_sheets;              // kX044: port DOAX2 authored kind-2 cloth sheets from .cat +8 (sailor uniforms, vco_cs_j)
  bool cull_sleeve_skin = false; // kX044: cull interior shoulder skin covered by sleeves (sailor uniforms, vhe_sh_a)
  bool tuck_pelvis_back = false; // kX044: tuck covered back-hip pelvis skin/underwear radially inward behind cloth skirt (vhe_on_r)
  bool fit_pelvis_back = false;  // kX044: fit bone-2 back pelvis colliders to converted back body/bikini + unstick (vle_tk_d)
  bool prune_unused_textures = false; // kX044: drop unreferenced TX2D textures and remap mesh texture indices (vco_cs_j; the maple dress of Kokoro and Lisa)
  bool fit_hip_balls = false;  // kX046: the dress's two hip shapes moved to cover her hips (cloth::FitClothChunk, hip_skin)
  bool pack_large_rgba = false;  // kX046: store the 512 x 2048 8_8_8_8 print as DXT1, as the dress's other colours are (Lisa's maple dress)
};
std::span<const SuitFix> SuitFixes();  // 367, Suits() order
// The row whose (girl, design, colour) matches the suit; a triple not in the table (a synthetic suit or a design not
// yet present for that girl) gets an all-off row (t1 = kA).
const SuitFix& FixFor(const SuitRecipe& suit);

// kX046: a design's cloth changes on top of its kSuits / kSuitFixes rows, for every colour (EffectiveRowsAt applies them).
struct ClothFix {
  const char* design;
  bool authored_sheet;      // a colour whose rows generate cloth (gen_cloth) or borrow DOA4's sheet (retail_sheet_ayane)
                            // ports DOAX2's own kind-2 sheet and its colliders instead (port_sheets)
  const char* port_chains;  // SuitFix::port_chains for the colours the row changes: nullptr = keep the row's
  bool thigh_margin;        // false: no extra 8 mm on the sheet's thigh colliders
};
std::span<const ClothFix> ClothFixes();
const ClothFix* ClothFixFor(std::string_view design);  // null: no row

EntryRef WaistTemplate(bool tpr);  // DOA4 chrtwo 20 / 21 (hel05)
EntryRef GenDonor();               // DOAX2 werone 283: vhe_sk_a's own .cat, the generated cloth's donor
EntryRef GenBend();                // DOA4 chrthree 91 (rtm01.cat): the bend limit block

}  // namespace doa4::suitconv
